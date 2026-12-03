#pragma once

#include "types.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace ss {

struct Beatmap {
    std::string           title;
    std::string           artist;
    float                 bpm         = 128.0f;
    float                 durationSec = 90.0f;
    std::vector<BeatNote> notes;
};

std::vector<SongEntry> getBuiltinSongs();

Beatmap generateBuiltinBeatmap(int builtinIdx, Difficulty diff);

bool parseChartToBeatmap(const std::string& chartText, Difficulty diff, Beatmap& outMap);

bool parseMidiToBeatmap(const std::vector<uint8_t>& midiBytes, Difficulty diff, Beatmap& outMap);

// Extracts ALL audio stems from .sng so vocals, guitar, bass, drums, and backing mix cleanly together
bool loadBeatmapFromSng(const std::string& sngPath, Difficulty diff, Beatmap& outMap,
                        std::vector<AudioStemData>& outStems);

std::vector<SongEntry> scanDownloadedSongs(const std::string& songsDir);

uint8_t detectChartDifficultyMask(const std::string& chartText);
uint8_t detectMidiDifficultyMask(const std::vector<uint8_t>& midiBytes);

} // namespace ss
