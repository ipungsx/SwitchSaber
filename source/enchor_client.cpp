#include "enchor_client.hpp"
#include "sng_parser.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <curl/curl.h>
#include <jansson.h>
#include <sys/stat.h>

namespace ss {

namespace {

constexpr size_t    kMaxSearchResponseBytes = 2ULL * 1024ULL * 1024ULL;
constexpr size_t    kMaxRangeResponseBytes  = 1ULL * 1024ULL * 1024ULL;
constexpr curl_off_t kMaxSngDownloadBytes   = 128LL * 1024LL * 1024LL;

bool isValidHexMd5(const std::string& s) {
    if (s.size() != 32) return false;
    for (unsigned char c : s) {
        if (!std::isxdigit(c)) return false;
    }
    return true;
}

struct BoundedStringCtx {
    std::string* out = nullptr;
    size_t       maxBytes = kMaxSearchResponseBytes;
};

size_t curlWriteStringBounded(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<BoundedStringCtx*>(userdata);
    if (!ctx || !ctx->out || size == 0 || nmemb > (SIZE_MAX / size)) return 0;
    size_t n = size * nmemb;
    if (ctx->out->size() + n > ctx->maxBytes) return 0; // Abort oversized response
    ctx->out->append(static_cast<const char*>(ptr), n);
    return n;
}

struct BoundedBytesCtx {
    std::vector<uint8_t>* out = nullptr;
    size_t                maxBytes = kMaxRangeResponseBytes;
};

size_t curlWriteBytesBounded(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<BoundedBytesCtx*>(userdata);
    if (!ctx || !ctx->out || size == 0 || nmemb > (SIZE_MAX / size)) return 0;
    size_t n = size * nmemb;
    if (ctx->out->size() + n > ctx->maxBytes) return 0; // Abort oversized range response
    const auto* p = static_cast<const uint8_t*>(ptr);
    ctx->out->insert(ctx->out->end(), p, p + n);
    return n;
}

struct BoundedFileCtx {
    FILE*  file = nullptr;
    size_t written = 0;
    size_t maxBytes = static_cast<size_t>(kMaxSngDownloadBytes);
};

size_t curlWriteFileBounded(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<BoundedFileCtx*>(userdata);
    if (!ctx || !ctx->file || size == 0 || nmemb > (SIZE_MAX / size)) return 0;
    size_t n = size * nmemb;
    if (ctx->written + n > ctx->maxBytes) return 0; // Abort oversized download
    size_t w = std::fwrite(ptr, 1, n, ctx->file);
    ctx->written += w;
    return w;
}

struct ProgressCtx {
    std::atomic<float>* progress = nullptr;
    std::atomic<bool>*  cancel   = nullptr;
};

int curlProgressCb(void* clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) {
    auto* ctx = static_cast<ProgressCtx*>(clientp);
    if (ctx && ctx->cancel && ctx->cancel->load()) {
        return 1; // Immediately abort libcurl transfer on shutdown
    }
    if (ctx && ctx->progress && dltotal > 0) {
        float ratio = static_cast<float>(dlnow) / static_cast<float>(dltotal);
        ctx->progress->store(std::clamp(ratio, 0.0f, 1.0f));
    }
    return 0;
}

void applyStrictHttpsOptions(CURL* curl) {
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, CURLPROTO_HTTPS);
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTPS);
#endif
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "SwitchSaber/3.0.1");
}

bool fetchHttpRange(const std::string& url, uint64_t startByte, uint64_t endByte,
                    std::vector<uint8_t>& outBytes, std::atomic<bool>* cancelFlag) {
    outBytes.clear();
    if (cancelFlag && cancelFlag->load()) return false;
    CURL* curl = curl_easy_init();
    if (!curl) return false;

    char rangeStr[64];
    std::snprintf(rangeStr, sizeof(rangeStr), "%llu-%llu",
                  static_cast<unsigned long long>(startByte),
                  static_cast<unsigned long long>(endByte));

    BoundedBytesCtx bctx{&outBytes, kMaxRangeResponseBytes};
    ProgressCtx pctx{nullptr, cancelFlag};

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_RANGE, rangeStr);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteBytesBounded);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &bctx);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curlProgressCb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &pctx);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    applyStrictHttpsOptions(curl);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 6L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);

    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);
    return (res == CURLE_OK && code >= 200 && code < 300 && !outBytes.empty());
}

void mkdirRecursive(const std::string& dir) {
    std::string cur;
    for (size_t i = 0; i < dir.size(); ++i) {
        cur.push_back(dir[i]);
        if (dir[i] == '/' && cur.size() > 1 && cur.back() == '/') {
            mkdir(cur.c_str(), 0755);
        }
    }
    mkdir(dir.c_str(), 0755);
}

uint8_t parseEnchorDifficultyMask(json_t* item) {
    uint8_t mask = 0;
    json_t* notesData = json_object_get(item, "notesData");
    if (notesData && json_is_object(notesData)) {
        json_t* counts = json_object_get(notesData, "noteCounts");
        if (counts && json_is_array(counts)) {
            size_t n = json_array_size(counts);
            for (size_t i = 0; i < n; ++i) {
                json_t* entry = json_array_get(counts, i);
                if (!json_is_object(entry)) continue;
                json_t* cnt = json_object_get(entry, "count");
                json_t* dif = json_object_get(entry, "difficulty");
                if (!cnt || !dif || !json_is_integer(cnt) || !json_is_string(dif)) continue;
                if (json_integer_value(cnt) <= 0) continue;

                const char* d = json_string_value(dif);
                if (std::strcmp(d, "easy") == 0)        mask |= kDiffEasy;
                else if (std::strcmp(d, "medium") == 0) mask |= kDiffMedium;
                else if (std::strcmp(d, "hard") == 0)   mask |= kDiffHard;
                else if (std::strcmp(d, "expert") == 0) mask |= kDiffExpert;
            }
        }
    }
    return (mask != 0) ? mask : kDiffExpert;
}

} // namespace

EnchorClient::EnchorClient() {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    ensureSongsDirectory();
}

EnchorClient::~EnchorClient() {
    m_cancel.store(true);
    if (m_worker.joinable()) {
        m_worker.join();
    }
    curl_global_cleanup();
}

void EnchorClient::ensureSongsDirectory() {
    mkdirRecursive(m_songsDir);
}

bool EnchorClient::fileExists(const std::string& path) const {
    struct stat st{};
    return stat(path.c_str(), &st) == 0 && st.st_size > 64;
}

void EnchorClient::markNotDownloaded(const std::string& md5) {
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto& r : m_results) {
        if (r.md5 == md5) r.downloaded = false;
    }
}

std::string EnchorClient::getStatusMessage() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_status;
}

std::vector<EnchorSongInfo> EnchorClient::getResults() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_results;
}

bool EnchorClient::consumeDownloadComplete(std::string& outSavedPath) {
    if (!m_downloadFinished.exchange(false)) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    outSavedPath = m_lastSavedPath;
    return true;
}

bool EnchorClient::consumePreviewReady(std::vector<AudioStemData>& outStems, std::string& outSongName) {
    if (!m_previewReady.exchange(false)) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    outStems    = std::move(m_previewStems);
    outSongName = m_previewSongName;
    m_previewStems.clear();
    return !outStems.empty();
}

void EnchorClient::searchAsync(const std::string& query, int page) {
    if (m_busy.load() || m_cancel.load()) return;
    if (m_worker.joinable()) m_worker.join();

    page = std::max(1, page);
    m_busy.store(true);
    m_progress.store(0.0f);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_status = query.empty()
            ? ("Loading Enchor.us page " + std::to_string(page) + "...")
            : ("Searching \"" + query + "\" (page " + std::to_string(page) + ")...");
    }

    m_worker = std::thread([this, query, page]() {
        CURL* curl = curl_easy_init();
        std::string responseBody;
        bool ok = false;

        if (curl) {
            json_t* reqObj = json_object();
            json_object_set_new(reqObj, "search", json_string(query.c_str()));
            json_object_set_new(reqObj, "per_page", json_integer(kPerPage));
            json_object_set_new(reqObj, "page", json_integer(page));
            char* reqStr = json_dumps(reqObj, JSON_COMPACT);
            json_decref(reqObj);

            struct curl_slist* headers = nullptr;
            headers = curl_slist_append(headers, "Content-Type: application/json");

            BoundedStringCtx sctx{&responseBody, kMaxSearchResponseBytes};
            ProgressCtx pctx{nullptr, &m_cancel};

            curl_easy_setopt(curl, CURLOPT_URL, "https://api.enchor.us/search");
            curl_easy_setopt(curl, CURLOPT_POST, 1L);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, reqStr ? reqStr : "{}");
            curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteStringBounded);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sctx);
            curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curlProgressCb);
            curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &pctx);
            curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(curl, CURLOPT_TIMEOUT, 12L);
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 6L);
            applyStrictHttpsOptions(curl);

            CURLcode res = curl_easy_perform(curl);
            long httpCode = 0;
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
            if (res == CURLE_OK && httpCode >= 200 && httpCode < 300) ok = true;

            curl_slist_free_all(headers);
            if (reqStr) free(reqStr);
            curl_easy_cleanup(curl);
        }

        if (!ok || m_cancel.load()) {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_status = "Connection failed. Check Switch Wi-Fi and try again.";
            m_busy.store(false);
            return;
        }

        json_error_t err;
        json_t* root = json_loads(responseBody.c_str(), 0, &err);
        std::vector<EnchorSongInfo> parsed;
        int totalFound = 0;
        int actualPage = page;

        if (root && json_is_object(root)) {
            json_t* foundVal = json_object_get(root, "found");
            if (foundVal && json_is_integer(foundVal)) {
                totalFound = static_cast<int>(json_integer_value(foundVal));
            }
            json_t* pageVal = json_object_get(root, "page");
            if (pageVal && json_is_integer(pageVal)) {
                actualPage = std::max(1, static_cast<int>(json_integer_value(pageVal)));
            }

            json_t* dataArr = json_object_get(root, "data");
            if (dataArr && json_is_array(dataArr)) {
                size_t count = json_array_size(dataArr);
                parsed.reserve(count);
                for (size_t i = 0; i < count; ++i) {
                    json_t* item = json_array_get(dataArr, i);
                    if (!json_is_object(item)) continue;

                    auto getStr = [&](const char* k, const char* def) -> std::string {
                        json_t* v = json_object_get(item, k);
                        return (v && json_is_string(v)) ? json_string_value(v) : def;
                    };
                    auto getInt = [&](const char* k, int def) -> int {
                        json_t* v = json_object_get(item, k);
                        return (v && json_is_integer(v)) ? static_cast<int>(json_integer_value(v)) : def;
                    };

                    EnchorSongInfo info;
                    info.name              = getStr("name", "Untitled");
                    info.artist            = getStr("artist", "Unknown");
                    info.author            = getStr("charter", "Enchor.us");
                    info.genre             = getStr("genre", "Rhythm");
                    info.md5               = getStr("md5", "");
                    info.lengthMs          = getInt("song_length", 0);
                    info.availableDiffMask = parseEnchorDifficultyMask(item);

                    // Strictly validate 32-char hex MD5 to prevent path traversal or URL injection
                    if (isValidHexMd5(info.md5)) {
                        std::string localPath = m_songsDir + "/" + info.md5 + ".sng";
                        info.downloaded = fileExists(localPath);
                        parsed.push_back(std::move(info));
                    }
                }
            }
        }
        if (root) json_decref(root);

        int pages = std::max(1, (totalFound + kPerPage - 1) / kPerPage);
        m_totalResults.store(totalFound);
        m_currentPage.store(actualPage);
        m_totalPages.store(pages);

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_results = std::move(parsed);
            if (m_results.empty()) {
                m_status = "No tracks found on enchor.us. Press Y to search again.";
            } else {
                m_status = "Found " + std::to_string(totalFound) + " tracks - [X] Preview  [A] Download";
            }
        }
        m_busy.store(false);
    });
}

void EnchorClient::previewAsync(const EnchorSongInfo& song) {
    if (m_busy.load() || m_cancel.load() || !isValidHexMd5(song.md5)) return;
    if (m_worker.joinable()) m_worker.join();

    m_busy.store(true);
    m_previewLoading.store(true);
    m_progress.store(0.0f);

    std::string url = "https://files.enchor.us/" + song.md5 + ".sng";
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_status = "Streaming preview for \"" + song.name + "\"...";
    }

    m_worker = std::thread([this, url, song]() {
        std::vector<AudioStemData> fetchedStems;
        std::vector<uint8_t> headerBytes;

        // Step 1: Fetch only the first 24 KB of the .sng archive via HTTP Range to read FileIndex
        if (fetchHttpRange(url, 0, 24575, headerBytes, &m_cancel)) {
            SngArchive arc;
            if (arc.parseHeaderAndIndexFromMemory(headerBytes.data(), headerBytes.size())) {
                // Option A: Dedicated preview.* file inside .sng
                std::string prevName;
                if (arc.findPreviewAudioFile(prevName)) {
                    const SngFileEntry* e = arc.findEntry(prevName);
                    if (e && e->contentsLen > 0) {
                        uint64_t fetchLen = std::min<uint64_t>(e->contentsLen, 768ULL * 1024ULL);
                        AudioStemData st;
                        if (fetchHttpRange(url, e->contentsIndex, e->contentsIndex + fetchLen - 1, st.bytes, &m_cancel)) {
                            arc.unmaskBuffer(st.bytes.data(), st.bytes.size(), 0);
                            size_t dot = prevName.rfind('.');
                            st.ext = (dot != std::string::npos) ? prevName.substr(dot + 1) : "opus";
                            fetchedStems.push_back(std::move(st));
                        }
                    }
                }

                // Option B: Stream first ~260 KB (~18s) of up to 5 core stems (song, vocals, guitar, drums, bass)
                if (fetchedStems.empty() && !m_cancel.load()) {
                    auto allStems = arc.findAllAudioStems();
                    std::vector<std::string> picked;
                    static const char* kPref[] = {"song", "vocals", "guitar", "drums", "bass", "rhythm", "keys"};
                    for (const char* pref : kPref) {
                        for (const auto& s : allStems) {
                            std::string low = s;
                            for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                            if (low.rfind(pref, 0) == 0 && picked.size() < 5) {
                                picked.push_back(s);
                                break;
                            }
                        }
                    }
                    if (picked.empty() && !allStems.empty()) picked.push_back(allStems.front());

                    for (const auto& name : picked) {
                        if (m_cancel.load()) break;
                        const SngFileEntry* e = arc.findEntry(name);
                        if (!e || e->contentsLen == 0) continue;
                        uint64_t fetchLen = std::min<uint64_t>(e->contentsLen, 260ULL * 1024ULL);
                        AudioStemData st;
                        if (fetchHttpRange(url, e->contentsIndex, e->contentsIndex + fetchLen - 1, st.bytes, &m_cancel)) {
                            arc.unmaskBuffer(st.bytes.data(), st.bytes.size(), 0);
                            size_t dot = name.rfind('.');
                            st.ext = (dot != std::string::npos) ? name.substr(dot + 1) : "opus";
                            fetchedStems.push_back(std::move(st));
                        }
                    }
                }
            }
        }

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (!fetchedStems.empty() && !m_cancel.load()) {
                m_previewStems    = std::move(fetchedStems);
                m_previewSongName = song.name;
                m_status          = "Playing preview: \"" + song.name + "\" ([X] to Stop)";
                m_previewReady.store(true);
            } else {
                m_status = "Preview unavailable for \"" + song.name + "\".";
            }
        }
        m_previewLoading.store(false);
        m_busy.store(false);
    });
}

void EnchorClient::downloadAsync(const EnchorSongInfo& song) {
    if (m_busy.load() || m_cancel.load() || !isValidHexMd5(song.md5)) return;
    if (m_worker.joinable()) m_worker.join();

    m_busy.store(true);
    m_progress.store(0.0f);
    ensureSongsDirectory();

    std::string destPath = m_songsDir + "/" + song.md5 + ".sng";
    std::string tmpPath  = destPath + ".part";
    std::string url      = "https://files.enchor.us/" + song.md5 + ".sng";

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_status = "Downloading " + song.name + " from enchor.us...";
    }

    m_worker = std::thread([this, url, destPath, tmpPath, song]() {
        FILE* f = std::fopen(tmpPath.c_str(), "wb");
        bool ok = false;

        if (f) {
            CURL* curl = curl_easy_init();
            if (curl) {
                BoundedFileCtx fctx{f, 0, static_cast<size_t>(kMaxSngDownloadBytes)};
                ProgressCtx pctx{&m_progress, &m_cancel};
                curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
                curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteFileBounded);
                curl_easy_setopt(curl, CURLOPT_WRITEDATA, &fctx);
                curl_easy_setopt(curl, CURLOPT_MAXFILESIZE_LARGE, kMaxSngDownloadBytes);
                curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curlProgressCb);
                curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &pctx);
                curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
                applyStrictHttpsOptions(curl);
                curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
                curl_easy_setopt(curl, CURLOPT_TIMEOUT, 120L);

                CURLcode res = curl_easy_perform(curl);
                long httpCode = 0;
                curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
                ok = (res == CURLE_OK && httpCode >= 200 && httpCode < 300 && !m_cancel.load());
                curl_easy_cleanup(curl);
            }
            if (std::fclose(f) != 0) ok = false;
        }

        if (ok) {
            std::remove(destPath.c_str());
            std::rename(tmpPath.c_str(), destPath.c_str());
            std::lock_guard<std::mutex> lock(m_mutex);
            for (auto& r : m_results) {
                if (r.md5 == song.md5) r.downloaded = true;
            }
            m_lastSavedPath = destPath;
            m_status = "Downloaded \"" + song.name + "\"! Press A to Play.";
            m_downloadFinished.store(true);
        } else {
            std::remove(tmpPath.c_str());
            std::lock_guard<std::mutex> lock(m_mutex);
            m_status = "Download failed for \"" + song.name + "\". Try another track.";
        }

        m_progress.store(ok ? 1.0f : 0.0f);
        m_busy.store(false);
    });
}

} // namespace ss
