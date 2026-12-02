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

// Built-in starter songs (synthesized cyberpunk audio + hand-crafted rhythm maps)
std::vector<SongEntry> getBuiltinSongs();

// Generate a rich multi-angle Beatmap for a built-in track
Beatmap generateBuiltinBeatmap(int builtinIdx, Difficulty diff);

// Parse Clone Hero notes.chart text and convert to SwitchSaber 3D directional Beatmap
bool parseChartToBeatmap(const std::string& chartText, Difficulty diff, Beatmap& outMap);

// Parse Standard MIDI notes.mid binary and convert to SwitchSaber 3D directional Beatmap
bool parseMidiToBeatmap(const std::vector<uint8_t>& midiBytes, Difficulty diff, Beatmap& outMap);

// Load a song from a downloaded Enchor.us .sng archive
bool loadBeatmapFromSng(const std::string& sngPath, Difficulty diff, Beatmap& outMap, std::vector<uint8_t>& outAudioData, std::string& outAudioExt);

// Scan SD card folder for downloaded .sng songs
std::vector<SongEntry> scanDownloadedSongs(const std::string& songsDir);

} // namespace ss
