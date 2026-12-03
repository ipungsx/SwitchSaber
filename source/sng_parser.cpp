#include "sng_parser.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace ss {

namespace {

std::string toLowerStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

template <typename T>
bool readLE(FILE* f, T& out) {
    return std::fread(&out, sizeof(T), 1, f) == 1;
}

template <typename T>
bool readMemLE(const uint8_t* data, size_t size, size_t& pos, T& out) {
    if (pos + sizeof(T) > size) return false;
    std::memcpy(&out, data + pos, sizeof(T));
    pos += sizeof(T);
    return true;
}

bool isSupportedAudioExt(const std::string& lowerName) {
    auto endsWith = [&](const char* suf) {
        size_t sl = std::strlen(suf);
        return lowerName.size() >= sl && lowerName.compare(lowerName.size() - sl, sl, suf) == 0;
    };
    return endsWith(".ogg") || endsWith(".opus") || endsWith(".mp3") || endsWith(".wav");
}

bool isPreviewAudioName(const std::string& lowerName) {
    return lowerName.rfind("preview.", 0) == 0 && isSupportedAudioExt(lowerName);
}

bool isKnownStemAudioName(const std::string& lowerName) {
    if (!isSupportedAudioExt(lowerName) || isPreviewAudioName(lowerName)) return false;
    static const char* kPrefixes[] = {
        "song.", "guitar.", "bass.", "rhythm.", "vocals.", "vocals_1.", "vocals_2.",
        "drums.", "drums_1.", "drums_2.", "drums_3.", "drums_4.", "keys.", "crowd."
    };
    for (const char* p : kPrefixes) {
        if (lowerName.rfind(p, 0) == 0) return true;
    }
    return false;
}

} // namespace

void SngArchive::unmaskBuffer(uint8_t* data, size_t len, size_t startOffsetInEntry) const {
    for (size_t i = 0; i < len; ++i) {
        size_t idx = startOffsetInEntry + i;
        uint8_t xorKey = static_cast<uint8_t>(xorMask[idx & 15] ^ (idx & 0xFF));
        data[i] ^= xorKey;
    }
}

bool SngArchive::parseHeaderAndIndexFromMemory(const uint8_t* data, size_t size) {
    metadata.clear();
    files.clear();
    if (!data || size < 42) return false;
    if (std::memcmp(data, "SNGPKG", 6) != 0) return false;

    size_t pos = 6;
    if (!readMemLE(data, size, pos, version)) return false;
    if (pos + 16 > size) return false;
    std::memcpy(xorMask, data + pos, 16);
    pos += 16;

    uint64_t metaLen = 0, metaCount = 0;
    if (!readMemLE(data, size, pos, metaLen) || !readMemLE(data, size, pos, metaCount)) return false;
    if (metaCount > 4096) return false;

    for (uint64_t i = 0; i < metaCount; ++i) {
        int32_t keyLen = 0;
        if (!readMemLE(data, size, pos, keyLen) || keyLen < 0 || keyLen > 65536) return false;
        if (pos + static_cast<size_t>(keyLen) > size) return false;
        std::string key(reinterpret_cast<const char*>(data + pos), static_cast<size_t>(keyLen));
        pos += static_cast<size_t>(keyLen);

        int32_t valLen = 0;
        if (!readMemLE(data, size, pos, valLen) || valLen < 0 || valLen > 262144) return false;
        if (pos + static_cast<size_t>(valLen) > size) return false;
        std::string val(reinterpret_cast<const char*>(data + pos), static_cast<size_t>(valLen));
        pos += static_cast<size_t>(valLen);

        metadata[toLowerStr(key)] = std::move(val);
    }

    uint64_t fileMetaLen = 0, fileCount = 0;
    if (!readMemLE(data, size, pos, fileMetaLen) || !readMemLE(data, size, pos, fileCount)) return false;
    if (fileCount > 1024) return false;

    files.reserve(static_cast<size_t>(fileCount));
    for (uint64_t i = 0; i < fileCount; ++i) {
        uint8_t nameLen = 0;
        if (!readMemLE(data, size, pos, nameLen)) return false;
        if (pos + nameLen > size) return false;
        std::string fname(reinterpret_cast<const char*>(data + pos), nameLen);
        pos += nameLen;

        SngFileEntry entry;
        entry.filename = std::move(fname);
        if (!readMemLE(data, size, pos, entry.contentsLen) || !readMemLE(data, size, pos, entry.contentsIndex))
            return false;
        files.push_back(std::move(entry));
    }

    return true;
}

bool SngArchive::parseHeaderAndIndex(const std::string& filePath) {
    path = filePath;
    metadata.clear();
    files.clear();

    FILE* f = std::fopen(filePath.c_str(), "rb");
    if (!f) return false;

    char magic[6]{};
    if (std::fread(magic, 1, 6, f) != 6 || std::memcmp(magic, "SNGPKG", 6) != 0) {
        std::fclose(f);
        return false;
    }

    if (!readLE(f, version)) {
        std::fclose(f);
        return false;
    }

    if (std::fread(xorMask, 1, 16, f) != 16) {
        std::fclose(f);
        return false;
    }

    uint64_t metaLen = 0, metaCount = 0;
    if (!readLE(f, metaLen) || !readLE(f, metaCount) || metaCount > 4096) {
        std::fclose(f);
        return false;
    }

    for (uint64_t i = 0; i < metaCount; ++i) {
        int32_t keyLen = 0;
        if (!readLE(f, keyLen) || keyLen < 0 || keyLen > 65536) {
            std::fclose(f);
            return false;
        }
        std::string key(static_cast<size_t>(keyLen), '\0');
        if (keyLen > 0 && std::fread(key.data(), 1, static_cast<size_t>(keyLen), f) != static_cast<size_t>(keyLen)) {
            std::fclose(f);
            return false;
        }

        int32_t valLen = 0;
        if (!readLE(f, valLen) || valLen < 0 || valLen > 262144) {
            std::fclose(f);
            return false;
        }
        std::string val(static_cast<size_t>(valLen), '\0');
        if (valLen > 0 && std::fread(val.data(), 1, static_cast<size_t>(valLen), f) != static_cast<size_t>(valLen)) {
            std::fclose(f);
            return false;
        }
        metadata[toLowerStr(key)] = std::move(val);
    }

    uint64_t fileMetaLen = 0, fileCount = 0;
    if (!readLE(f, fileMetaLen) || !readLE(f, fileCount) || fileCount > 1024) {
        std::fclose(f);
        return false;
    }

    files.reserve(static_cast<size_t>(fileCount));
    for (uint64_t i = 0; i < fileCount; ++i) {
        uint8_t nameLen = 0;
        if (!readLE(f, nameLen)) {
            std::fclose(f);
            return false;
        }
        std::string fname(nameLen, '\0');
        if (nameLen > 0 && std::fread(fname.data(), 1, nameLen, f) != nameLen) {
            std::fclose(f);
            return false;
        }

        SngFileEntry entry;
        entry.filename = std::move(fname);
        if (!readLE(f, entry.contentsLen) || !readLE(f, entry.contentsIndex)) {
            std::fclose(f);
            return false;
        }
        files.push_back(std::move(entry));
    }

    std::fclose(f);
    return true;
}

const SngFileEntry* SngArchive::findEntry(const std::string& filename) const {
    std::string target = toLowerStr(filename);
    for (const auto& entry : files) {
        if (toLowerStr(entry.filename) == target) return &entry;
    }
    return nullptr;
}

bool SngArchive::extractFile(const std::string& filename, std::vector<uint8_t>& outData) const {
    const SngFileEntry* found = findEntry(filename);
    if (!found) return false;
    if (found->contentsLen > 64ULL * 1024ULL * 1024ULL) return false;

    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;

    if (std::fseek(f, static_cast<long>(found->contentsIndex), SEEK_SET) != 0) {
        std::fclose(f);
        return false;
    }

    outData.resize(static_cast<size_t>(found->contentsLen));
    size_t readBytes = std::fread(outData.data(), 1, outData.size(), f);
    std::fclose(f);
    if (readBytes != outData.size()) {
        outData.clear();
        return false;
    }

    unmaskBuffer(outData.data(), outData.size(), 0);
    return true;
}

bool SngArchive::findBestChartFile(std::string& outName) const {
    for (const auto& f : files) {
        if (toLowerStr(f.filename) == "notes.chart") {
            outName = f.filename;
            return true;
        }
    }
    for (const auto& f : files) {
        if (toLowerStr(f.filename) == "notes.mid") {
            outName = f.filename;
            return true;
        }
    }
    return false;
}

bool SngArchive::findPreviewAudioFile(std::string& outName) const {
    for (const auto& f : files) {
        if (isPreviewAudioName(toLowerStr(f.filename))) {
            outName = f.filename;
            return true;
        }
    }
    return false;
}

std::vector<std::string> SngArchive::findAllAudioStems() const {
    std::vector<std::string> stems;
    for (const auto& f : files) {
        std::string low = toLowerStr(f.filename);
        if (isKnownStemAudioName(low)) {
            stems.push_back(f.filename);
        }
    }
    // Fallback: include any non-preview audio file if non-standard naming was used
    if (stems.empty()) {
        for (const auto& f : files) {
            std::string low = toLowerStr(f.filename);
            if (isSupportedAudioExt(low) && !isPreviewAudioName(low)) {
                stems.push_back(f.filename);
            }
        }
    }
    return stems;
}

bool SngArchive::findBestAudioFile(std::string& outName) const {
    auto all = findAllAudioStems();
    if (!all.empty()) {
        outName = all.front();
        return true;
    }
    return false;
}

} // namespace ss
