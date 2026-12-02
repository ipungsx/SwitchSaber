#include "enchor_client.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <curl/curl.h>
#include <jansson.h>
#include <sys/stat.h>

namespace ss {

namespace {

size_t curlWriteString(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* str = static_cast<std::string*>(userdata);
    str->append(static_cast<const char*>(ptr), size * nmemb);
    return size * nmemb;
}

size_t curlWriteFile(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* f = static_cast<FILE*>(userdata);
    return std::fwrite(ptr, size, nmemb, f);
}

struct ProgressCtx {
    std::atomic<float>* progress = nullptr;
};

int curlProgressCb(void* clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) {
    auto* ctx = static_cast<ProgressCtx*>(clientp);
    if (ctx && ctx->progress && dltotal > 0) {
        float ratio = static_cast<float>(dlnow) / static_cast<float>(dltotal);
        ctx->progress->store(std::clamp(ratio, 0.0f, 1.0f));
    }
    return 0;
}

void mkdirRecursive(const std::string& dir) {
    std::string cur;
    for (size_t i = 0; i < dir.size(); ++i) {
        cur.push_back(dir[i]);
        if (dir[i] == '/' && cur.size() > 1 && cur.back() == '/') {
            mkdir(cur.c_str(), 0777);
        }
    }
    mkdir(dir.c_str(), 0777);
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
    if (m_worker.joinable()) {
        m_worker.join();
    }
    curl_global_cleanup();
}

void EnchorClient::setSongsDirectory(const std::string& dir) {
    m_songsDir = dir;
    ensureSongsDirectory();
}

void EnchorClient::ensureSongsDirectory() {
    mkdirRecursive(m_songsDir);
}

bool EnchorClient::fileExists(const std::string& path) const {
    struct stat st{};
    return stat(path.c_str(), &st) == 0 && st.st_size > 64;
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

void EnchorClient::searchAsync(const std::string& query, int page) {
    if (m_busy.load()) return;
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
            headers = curl_slist_append(headers, "User-Agent: SwitchSaber/2.0");

            curl_easy_setopt(curl, CURLOPT_URL, "https://api.enchor.us/search");
            curl_easy_setopt(curl, CURLOPT_POST, 1L);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, reqStr ? reqStr : "{}");
            curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteString);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &responseBody);
            curl_easy_setopt(curl, CURLOPT_TIMEOUT, 12L);
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 6L);
            curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);

            CURLcode res = curl_easy_perform(curl);
            long httpCode = 0;
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
            if (res == CURLE_OK && httpCode >= 200 && httpCode < 300) {
                ok = true;
            }

            curl_slist_free_all(headers);
            if (reqStr) free(reqStr);
            curl_easy_cleanup(curl);
        }

        if (!ok) {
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

                    if (!info.md5.empty()) {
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
                m_status = "Found " + std::to_string(totalFound) + " tracks - Page " +
                           std::to_string(actualPage) + " / " + std::to_string(pages);
            }
        }
        m_busy.store(false);
    });
}

void EnchorClient::downloadAsync(const EnchorSongInfo& song) {
    if (m_busy.load() || song.md5.empty()) return;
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
                ProgressCtx pctx{&m_progress};
                curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
                curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteFile);
                curl_easy_setopt(curl, CURLOPT_WRITEDATA, f);
                curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curlProgressCb);
                curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &pctx);
                curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
                curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
                curl_easy_setopt(curl, CURLOPT_USERAGENT, "SwitchSaber/2.0");
                curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
                curl_easy_setopt(curl, CURLOPT_TIMEOUT, 120L);

                CURLcode res = curl_easy_perform(curl);
                long httpCode = 0;
                curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
                ok = (res == CURLE_OK && httpCode >= 200 && httpCode < 300);
                curl_easy_cleanup(curl);
            }
            std::fclose(f);
        }

        if (ok) {
            std::remove(destPath.c_str());
            std::rename(tmpPath.c_str(), destPath.c_str());
            std::lock_guard<std::mutex> lock(m_mutex);
            for (auto& r : m_results) {
                if (r.md5 == song.md5) r.downloaded = true;
            }
            m_lastSavedPath = destPath;
            m_status = "Downloaded \"" + song.name + "\"! Ready to play.";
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
