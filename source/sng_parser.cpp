#include "sng_parser.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace ss {

static std::string toLowerStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

template <typename T>
static bool readLE(FILE* f, T& out) {
    return std::fread(&out, sizeof(T), 1, f) == 1;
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

    // Metadata section
    uint64_t metaLen = 0;
    uint64_t metaCount = 0;
    if (!readLE(f, metaLen) || !readLE(f, metaCount)) {
        std::fclose(f);
        return false;
    }

    // Clamp unreasonable counts to guard against corrupted files
    if (metaCount > 4096) {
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
        metadata[toLowerStr(key)] = val;
    }

    // FileIndex section
    uint64_t fileMetaLen = 0;
    uint64_t fileCount = 0;
    if (!readLE(f, fileMetaLen) || !readLE(f, fileCount)) {
        std::fclose(f);
        return false;
    }

    if (fileCount > 1024) {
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
        entry.filename = fname;
        if (!readLE(f, entry.contentsLen) || !readLE(f, entry.contentsIndex)) {
            std::fclose(f);
            return false;
        }
        files.push_back(std::move(entry));
    }

    std::fclose(f);
    return true;
}

bool SngArchive::extractFile(const std::string& filename, std::vector<uint8_t>& outData) const {
    std::string target = toLowerStr(filename);
    const SngFileEntry* found = nullptr;
    for (const auto& entry : files) {
        if (toLowerStr(entry.filename) == target) {
            found = &entry;
            break;
        }
    }
    if (!found) return false;

    // Guard against huge files exceeding Switch homebrew RAM budget (64 MB cap per stem)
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

    // Unmask using SNG specification: fileBytes[i] = masked[i] ^ (xorMask[i % 16] ^ (i & 0xFF))
    for (size_t i = 0; i < outData.size(); ++i) {
        uint8_t xorKey = static_cast<uint8_t>(xorMask[i & 15] ^ (i & 0xFF));
        outData[i] ^= xorKey;
    }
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

bool SngArchive::findBestAudioFile(std::string& outName) const {
    static const char* kCandidates[] = {
        "song.ogg", "song.opus", "song.mp3", "song.wav",
        "guitar.ogg", "guitar.opus", "guitar.mp3", "guitar.wav",
        "rhythm.ogg", "rhythm.opus", "rhythm.mp3",
        "drums.ogg", "drums.opus", "drums.mp3"
    };
    for (const char* cand : kCandidates) {
        for (const auto& f : files) {
            if (toLowerStr(f.filename) == cand) {
                outName = f.filename;
                return true;
            }
        }
    }
    return false;
}

} // namespace ss
