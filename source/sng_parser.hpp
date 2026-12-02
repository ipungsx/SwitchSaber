#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ss {

struct SngFileEntry {
    std::string filename;
    uint64_t    contentsLen   = 0;
    uint64_t    contentsIndex = 0;
};

struct SngArchive {
    uint32_t                           version = 0;
    uint8_t                            xorMask[16]{};
    std::map<std::string, std::string> metadata;
    std::vector<SngFileEntry>          files;
    std::string                        path;

    bool parseHeaderAndIndex(const std::string& filePath);
    bool extractFile(const std::string& filename, std::vector<uint8_t>& outData) const;
    bool findBestChartFile(std::string& outName) const;
    bool findBestAudioFile(std::string& outName) const;
};

} // namespace ss
