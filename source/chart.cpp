#include "chart.hpp"
#include "sng_parser.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sstream>
#include <sys/stat.h>

namespace ss {

namespace {

struct TempoEvent {
    uint64_t tick    = 0;
    double   bpm     = 120.0;
    double   timeSec = 0.0;
};

struct RawNoteEvent {
    uint64_t tick = 0;
    int      fret = 0;
};

double tickToSeconds(uint64_t tick, uint32_t resolution, const std::vector<TempoEvent>& tempos) {
    if (tempos.empty() || resolution == 0) {
        return (static_cast<double>(tick) / 192.0) * 0.5;
    }
    const TempoEvent* active = &tempos.front();
    for (const auto& t : tempos) {
        if (t.tick <= tick) active = &t;
        else break;
    }
    double deltaTicks = static_cast<double>(tick - active->tick);
    double secPerBeat = 60.0 / std::max(20.0, active->bpm);
    return active->timeSec + (deltaTicks / static_cast<double>(resolution)) * secPerBeat;
}

void finalizeTempoMap(uint32_t resolution, std::vector<TempoEvent>& tempos) {
    if (tempos.empty()) {
        tempos.push_back({0, 120.0, 0.0});
        return;
    }
    std::sort(tempos.begin(), tempos.end(), [](const TempoEvent& a, const TempoEvent& b) {
        return a.tick < b.tick;
    });
    if (tempos.front().tick > 0) {
        tempos.insert(tempos.begin(), {0, tempos.front().bpm, 0.0});
    }
    tempos[0].timeSec = 0.0;
    for (size_t i = 1; i < tempos.size(); ++i) {
        double dt = static_cast<double>(tempos[i].tick - tempos[i - 1].tick);
        double secPerBeat = 60.0 / std::max(20.0, tempos[i - 1].bpm);
        tempos[i].timeSec = tempos[i - 1].timeSec + (dt / static_cast<double>(resolution)) * secPerBeat;
    }
}

uint32_t readBE32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8)  |
           (static_cast<uint32_t>(p[3]));
}

uint16_t readBE16(const uint8_t* p) {
    return static_cast<uint16_t>((p[0] << 8) | p[1]);
}

bool readVarLen(const uint8_t* data, size_t len, size_t& pos, uint32_t& outVal) {
    outVal = 0;
    for (int i = 0; i < 4; ++i) {
        if (pos >= len) return false;
        uint8_t b = data[pos++];
        outVal = (outVal << 7) | (b & 0x7F);
        if ((b & 0x80) == 0) return true;
    }
    return true;
}

// Multi-angle ergonomic rhythm saber choreographer:
// Generates varied forehand/backhand flows, X-crossovers, inward/outward claps,
// diagonal arcs, vertical double-stacks, wide bars, and occasional dodge mines.
void choreographNotes(const std::vector<std::pair<float, int>>& rawTimedNotes, Difficulty diff, Beatmap& outMap) {
    outMap.notes.clear();
    if (rawTimedNotes.empty()) return;

    float minSpacing = 0.44f;
    if (diff == Difficulty::Medium) minSpacing = 0.32f;
    if (diff == Difficulty::Hard)   minSpacing = 0.21f;
    if (diff == Difficulty::Expert) minSpacing = 0.135f;

    bool leftWasDown   = false;
    bool rightWasDown  = false;
    float lastLeftTime  = -10.0f;
    float lastRightTime = -10.0f;

    auto pushNote = [&](float t, int lane, int row, SaberSide side, CutDirection dir, BlockShape shape) {
        BeatNote n;
        n.timeSec   = t;
        n.lane      = std::clamp(lane, 0, 3);
        n.row       = std::clamp(row, 0, 2);
        n.side      = side;
        n.direction = dir;
        n.shape     = shape;
        n.angleDeg  = cutDirectionAngleDeg(dir);
        outMap.notes.push_back(n);
    };

    size_t i = 0;
    uint32_t phrase = 0;
    while (i < rawTimedNotes.size()) {
        float t = rawTimedNotes[i].first;
        if (t < 1.2f) {
            ++i;
            continue;
        }

        std::vector<int> frets;
        frets.push_back(rawTimedNotes[i].second);
        size_t j = i + 1;
        while (j < rawTimedNotes.size() && (rawTimedNotes[j].first - t) < 0.025f) {
            frets.push_back(rawTimedNotes[j].second);
            ++j;
        }
        i = j;

        std::sort(frets.begin(), frets.end());
        frets.erase(std::unique(frets.begin(), frets.end()), frets.end());

        // Dual-hand chord motifs (claps, X-crossovers, parallel diagonal slashes, wide slam bars)
        if (frets.size() >= 2 && (t - lastLeftTime) >= minSpacing && (t - lastRightTime) >= minSpacing) {
            uint32_t motif = phrase % 6;
            if (motif == 0) {
                // Heavy dual downward slam
                pushNote(t, 0, 0, SaberSide::Left,  CutDirection::Down, BlockShape::WideBar);
                pushNote(t, 3, 0, SaberSide::Right, CutDirection::Down, BlockShape::WideBar);
                leftWasDown = rightWasDown = true;
            } else if (motif == 1) {
                // Upward wing flare (diagonals outward)
                pushNote(t, 0, 2, SaberSide::Left,  CutDirection::UpLeft,  BlockShape::Diamond);
                pushNote(t, 3, 2, SaberSide::Right, CutDirection::UpRight, BlockShape::Diamond);
                leftWasDown = rightWasDown = false;
            } else if (motif == 2) {
                // Inward center clap
                pushNote(t, 1, 1, SaberSide::Left,  CutDirection::Right, BlockShape::Cube);
                pushNote(t, 2, 1, SaberSide::Right, CutDirection::Left,  BlockShape::Cube);
            } else if (motif == 3 && diff >= Difficulty::Hard) {
                // X-crossover (Left reaches right-inner, Right reaches left-inner)
                pushNote(t, 2, 0, SaberSide::Left,  CutDirection::DownRight, BlockShape::Diamond);
                pushNote(t, 1, 2, SaberSide::Right, CutDirection::UpLeft,    BlockShape::Diamond);
                leftWasDown = true; rightWasDown = false;
            } else if (motif == 4) {
                // Outward horizontal sweep
                pushNote(t, 0, 1, SaberSide::Left,  CutDirection::Left,  BlockShape::WideBar);
                pushNote(t, 3, 1, SaberSide::Right, CutDirection::Right, BlockShape::WideBar);
            } else {
                // Opposite-hand vertical contrast (one down, one up)
                pushNote(t, 1, 0, SaberSide::Left,  CutDirection::DownLeft, BlockShape::Diamond);
                pushNote(t, 2, 2, SaberSide::Right, CutDirection::UpRight,  BlockShape::Diamond);
                leftWasDown = true; rightWasDown = false;
            }
            lastLeftTime = lastRightTime = t;
            phrase++;
            continue;
        }

        // Single note with rich multi-angle directional flow
        int fret = frets[0] % 5;
        SaberSide side = (fret <= 1) ? SaberSide::Left
                       : (fret >= 3) ? SaberSide::Right
                       : ((phrase % 2 == 0) ? SaberSide::Left : SaberSide::Right);

        float& lastHandTime = (side == SaberSide::Left) ? lastLeftTime : lastRightTime;
        if (t - lastHandTime < minSpacing) {
            side = (side == SaberSide::Left) ? SaberSide::Right : SaberSide::Left;
            float& otherTime = (side == SaberSide::Left) ? lastLeftTime : lastRightTime;
            if (t - otherTime < minSpacing * 0.85f) {
                continue;
            }
        }

        float& activeTime = (side == SaberSide::Left) ? lastLeftTime : lastRightTime;
        bool&  activeDown = (side == SaberSide::Left) ? leftWasDown  : rightWasDown;
        float  gap        = t - activeTime;

        bool isLeft = (side == SaberSide::Left);
        int baseLane = isLeft ? ((fret == 0) ? 0 : 1) : ((fret >= 4) ? 3 : 2);
        uint32_t style = (phrase + static_cast<uint32_t>(fret) * 3u) % 10u;

        // Fast stream: clean alternating Up/Down or omni-dot flow
        if (gap < minSpacing * 1.18f && diff == Difficulty::Expert) {
            CutDirection d = (!activeDown) ? CutDirection::Down : CutDirection::Up;
            if (style == 4 || style == 9) d = CutDirection::Any;
            pushNote(t, baseLane, activeDown ? 2 : 0, side, d, BlockShape::Cube);
            activeDown = !activeDown;
        } else if (!activeDown) {
            // Downward / Inward / Diagonal-Down stroke family
            if (style == 0 || style == 5) {
                pushNote(t, baseLane, 0, side, CutDirection::Down, BlockShape::Cube);
            } else if (style == 1 || style == 6) {
                CutDirection d = isLeft ? CutDirection::DownLeft : CutDirection::DownRight;
                pushNote(t, isLeft ? 0 : 3, 0, side, d, BlockShape::Diamond);
            } else if (style == 2) {
                CutDirection d = isLeft ? CutDirection::DownRight : CutDirection::DownLeft;
                // Subtle crossover to center lane on Hard/Expert
                int lane = (diff >= Difficulty::Hard) ? (isLeft ? 2 : 1) : baseLane;
                pushNote(t, lane, 0, side, d, BlockShape::Diamond);
            } else if (style == 3) {
                CutDirection d = isLeft ? CutDirection::Right : CutDirection::Left;
                pushNote(t, baseLane, 1, side, d, BlockShape::Cube);
            } else if (style == 7 && diff >= Difficulty::Hard) {
                // Vertical double-stack tower sliced in one clean downward swipe!
                pushNote(t, baseLane, 1, side, CutDirection::Down, BlockShape::Cube);
                pushNote(t, baseLane, 0, side, CutDirection::Down, BlockShape::Cube);
            } else if (style == 8) {
                pushNote(t, baseLane, 1, side, CutDirection::Any, BlockShape::WideBar);
            } else {
                CutDirection d = isLeft ? CutDirection::Left : CutDirection::Right;
                pushNote(t, isLeft ? 0 : 3, 1, side, d, BlockShape::Cube);
            }
            activeDown = true;
        } else {
            // Upward / Outward / Diagonal-Up recovery stroke family
            if (style == 0 || style == 5) {
                pushNote(t, baseLane, 2, side, CutDirection::Up, BlockShape::Cube);
            } else if (style == 1 || style == 6) {
                CutDirection d = isLeft ? CutDirection::UpLeft : CutDirection::UpRight;
                pushNote(t, isLeft ? 0 : 3, 2, side, d, BlockShape::Diamond);
            } else if (style == 2) {
                CutDirection d = isLeft ? CutDirection::UpRight : CutDirection::UpLeft;
                pushNote(t, isLeft ? 1 : 2, 2, side, d, BlockShape::Diamond);
            } else if (style == 3 || style == 7) {
                CutDirection d = isLeft ? CutDirection::Left : CutDirection::Right;
                pushNote(t, isLeft ? 0 : 3, 1, side, d, BlockShape::Cube);
            } else if (style == 8 && diff >= Difficulty::Hard) {
                // Upward double-stack slash
                pushNote(t, baseLane, 1, side, CutDirection::Up, BlockShape::Cube);
                pushNote(t, baseLane, 2, side, CutDirection::Up, BlockShape::Cube);
            } else {
                pushNote(t, baseLane, 2, side, CutDirection::Any, BlockShape::Cube);
            }
            activeDown = false;
        }

        // Occasional dodge mine in an unused lane on Hard/Expert
        if (diff >= Difficulty::Hard && (phrase % 19 == 13)) {
            int mineLane = isLeft ? 3 : 0;
            pushNote(t + 0.08f, mineLane, 1, side, CutDirection::Any, BlockShape::Mine);
        }

        activeTime = t;
        phrase++;
    }

    std::sort(outMap.notes.begin(), outMap.notes.end(), [](const BeatNote& a, const BeatNote& b) {
        return a.timeSec < b.timeSec;
    });

    if (!outMap.notes.empty()) {
        outMap.durationSec = std::max(outMap.durationSec, outMap.notes.back().timeSec + 3.0f);
    }
}

} // namespace

std::vector<SongEntry> getBuiltinSongs() {
    std::vector<SongEntry> list;

    SongEntry s0;
    s0.id                = "builtin_neon_overdrive";
    s0.title             = "NEON OVERDRIVE";
    s0.artist            = "SWITCHSABER SYNTH";
    s0.author            = "IPUNGSX";
    s0.genre             = "CYBERPUNK SYNTHWAVE";
    s0.bpm               = 128.0f;
    s0.durationSec       = 76.0f;
    s0.builtinIdx        = 0;
    s0.availableDiffMask = kDiffAll;
    s0.isDownloaded      = true;
    list.push_back(s0);

    SongEntry s1;
    s1.id                = "builtin_cyber_pulse";
    s1.title             = "CYBER PULSE";
    s1.artist            = "SWITCHSABER SYNTH";
    s1.author            = "IPUNGSX";
    s1.genre             = "ELECTRO DARKSYNTH";
    s1.bpm               = 142.0f;
    s1.durationSec       = 82.0f;
    s1.builtinIdx        = 1;
    s1.availableDiffMask = kDiffAll;
    s1.isDownloaded      = true;
    list.push_back(s1);

    SongEntry s2;
    s2.id                = "builtin_hypergrid";
    s2.title             = "HYPERGRID FINALE";
    s2.artist            = "SWITCHSABER SYNTH";
    s2.author            = "IPUNGSX";
    s2.genre             = "HARDSTYLE CYBERCORE";
    s2.bpm               = 160.0f;
    s2.durationSec       = 86.0f;
    s2.builtinIdx        = 2;
    s2.availableDiffMask = kDiffAll;
    s2.isDownloaded      = true;
    list.push_back(s2);

    return list;
}

Beatmap generateBuiltinBeatmap(int builtinIdx, Difficulty diff) {
    auto builtins = getBuiltinSongs();
    int idx = std::clamp(builtinIdx, 0, static_cast<int>(builtins.size()) - 1);
    const auto& song = builtins[idx];

    Beatmap map;
    map.title       = song.title;
    map.artist      = song.artist;
    map.bpm         = song.bpm;
    map.durationSec = song.durationSec;

    float beatSec = 60.0f / song.bpm;
    int totalBeats = static_cast<int>((song.durationSec - 4.0f) / beatSec);

    auto addNote = [&](float beat, int lane, int row, SaberSide side, CutDirection dir, BlockShape shape) {
        BeatNote n;
        n.timeSec   = 2.0f + beat * beatSec;
        n.lane      = lane;
        n.row       = row;
        n.side      = side;
        n.direction = dir;
        n.shape     = shape;
        n.angleDeg  = cutDirectionAngleDeg(dir);
        map.notes.push_back(n);
    };

    // Rich multi-angle rhythm choreography tailored to Easy / Medium / Hard / Expert
    for (int b = 0; b < totalBeats; ++b) {
        int bar     = b / 4;
        int step    = b % 4;
        int section = (bar / 4) % 4;

        if (diff == Difficulty::Easy && (b % 2 == 1)) {
            continue; // Half-time relaxed rhythm for Easy
        }

        if (section == 0) {
            // Groove intro: crisp cardinal + 45-degree diagonal sweeps
            if (step == 0) {
                addNote(static_cast<float>(b), 1, 0, SaberSide::Left,  CutDirection::Down, BlockShape::Cube);
            } else if (step == 1) {
                addNote(static_cast<float>(b), 2, 0, SaberSide::Right, CutDirection::Down, BlockShape::Cube);
            } else if (step == 2) {
                addNote(static_cast<float>(b), 0, 2, SaberSide::Left,  CutDirection::UpLeft, BlockShape::Diamond);
            } else if (step == 3) {
                addNote(static_cast<float>(b), 3, 2, SaberSide::Right, CutDirection::UpRight, BlockShape::Diamond);
            }
            if (diff >= Difficulty::Hard && (step == 1 || step == 3)) {
                addNote(static_cast<float>(b) + 0.5f, (step == 1) ? 1 : 2, 1,
                        (step == 1) ? SaberSide::Left : SaberSide::Right,
                        (step == 1) ? CutDirection::Right : CutDirection::Left,
                        BlockShape::Cube);
            }
        } else if (section == 1) {
            // X-Crossovers, Center Claps, and Wing Flares
            if (step == 0) {
                addNote(static_cast<float>(b), 0, 0, SaberSide::Left,  CutDirection::DownLeft,  BlockShape::WideBar);
                addNote(static_cast<float>(b), 3, 0, SaberSide::Right, CutDirection::DownRight, BlockShape::WideBar);
            } else if (step == 1) {
                addNote(static_cast<float>(b), 1, 1, SaberSide::Left,  CutDirection::Right, BlockShape::Cube);
                if (diff >= Difficulty::Medium)
                    addNote(static_cast<float>(b), 2, 1, SaberSide::Right, CutDirection::Left, BlockShape::Cube);
            } else if (step == 2) {
                // Crossover diagonal
                int lLane = (diff >= Difficulty::Hard) ? 2 : 1;
                int rLane = (diff >= Difficulty::Hard) ? 1 : 2;
                addNote(static_cast<float>(b), lLane, 0, SaberSide::Left,  CutDirection::DownRight, BlockShape::Diamond);
                addNote(static_cast<float>(b), rLane, 2, SaberSide::Right, CutDirection::UpLeft,    BlockShape::Diamond);
            } else if (step == 3) {
                addNote(static_cast<float>(b), 0, 2, SaberSide::Left,  CutDirection::Up, BlockShape::Diamond);
                addNote(static_cast<float>(b), 3, 2, SaberSide::Right, CutDirection::Up, BlockShape::Diamond);
            }
            if (diff == Difficulty::Expert) {
                addNote(static_cast<float>(b) + 0.5f, (step % 2 == 0) ? 2 : 1, 1,
                        (step % 2 == 0) ? SaberSide::Right : SaberSide::Left,
                        (step % 2 == 0) ? CutDirection::DownRight : CutDirection::DownLeft,
                        BlockShape::Diamond);
            }
        } else if (section == 2) {
            // Vertical Double-Stacks & Sweeping Arcs
            if (step == 0) {
                addNote(static_cast<float>(b), 0, 1, SaberSide::Left, CutDirection::Down, BlockShape::Cube);
                if (diff >= Difficulty::Hard) {
                    addNote(static_cast<float>(b), 0, 0, SaberSide::Left, CutDirection::Down, BlockShape::Cube);
                    addNote(static_cast<float>(b) + 0.5f, 3, 1, SaberSide::Right, CutDirection::Down, BlockShape::Cube);
                }
            } else if (step == 1) {
                addNote(static_cast<float>(b), 1, 2, SaberSide::Left, CutDirection::UpRight, BlockShape::Diamond);
                if (diff >= Difficulty::Hard)
                    addNote(static_cast<float>(b) + 0.5f, 2, 2, SaberSide::Right, CutDirection::UpLeft, BlockShape::Diamond);
            } else if (step == 2) {
                addNote(static_cast<float>(b), 0, 0, SaberSide::Left,  CutDirection::Any, BlockShape::Cube);
                addNote(static_cast<float>(b), 3, 0, SaberSide::Right, CutDirection::Any, BlockShape::Cube);
                if (diff >= Difficulty::Hard && (bar % 2 == 1)) {
                    addNote(static_cast<float>(b), 1, 1, SaberSide::Left, CutDirection::Any, BlockShape::Mine);
                }
            } else if (step == 3) {
                addNote(static_cast<float>(b), 1, 0, SaberSide::Left,  CutDirection::Left,  BlockShape::WideBar);
                addNote(static_cast<float>(b), 2, 0, SaberSide::Right, CutDirection::Right, BlockShape::WideBar);
            }
        } else {
            // High-energy Climax Drop with alternating 8th-note patterns
            bool evenBar = (bar % 2 == 0);
            if (step == 0) {
                addNote(static_cast<float>(b), 1, 0, SaberSide::Left,  CutDirection::Down, BlockShape::WideBar);
                addNote(static_cast<float>(b), 2, 0, SaberSide::Right, CutDirection::Down, BlockShape::WideBar);
            } else if (step == 1) {
                addNote(static_cast<float>(b), evenBar ? 0 : 1, 2, SaberSide::Left, CutDirection::UpLeft, BlockShape::Diamond);
                if (diff == Difficulty::Expert) {
                    addNote(static_cast<float>(b) + 0.5f, 3, 0, SaberSide::Right, CutDirection::DownRight, BlockShape::Diamond);
                }
            } else if (step == 2) {
                addNote(static_cast<float>(b), evenBar ? 3 : 2, 2, SaberSide::Right, CutDirection::UpRight, BlockShape::Diamond);
                if (diff >= Difficulty::Hard) {
                    addNote(static_cast<float>(b) + 0.5f, 0, 1, SaberSide::Left, CutDirection::Right, BlockShape::Cube);
                }
            } else if (step == 3) {
                addNote(static_cast<float>(b), 1, 1, SaberSide::Left,  CutDirection::Left,  BlockShape::Cube);
                addNote(static_cast<float>(b), 2, 1, SaberSide::Right, CutDirection::Right, BlockShape::Cube);
            }
        }
    }

    std::sort(map.notes.begin(), map.notes.end(), [](const BeatNote& a, const BeatNote& b) {
        return a.timeSec < b.timeSec;
    });

    return map;
}

uint8_t detectChartDifficultyMask(const std::string& chartText) {
    uint8_t mask = 0;
    std::istringstream iss(chartText);
    std::string line, section;
    while (std::getline(iss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ' || line.back() == '\t'))
            line.pop_back();
        size_t s = 0;
        while (s < line.size() && (line[s] == ' ' || line[s] == '\t')) ++s;
        if (s > 0) line = line.substr(s);
        if (line.empty()) continue;

        if (line.front() == '[' && line.back() == ']') {
            section = line.substr(1, line.size() - 2);
            continue;
        }
        if (line.find("= N ") != std::string::npos || line.find("=N ") != std::string::npos) {
            if (section == "EasySingle" || section == "EasyDrums" || section == "EasyDoubleBass")       mask |= kDiffEasy;
            else if (section == "MediumSingle" || section == "MediumDrums" || section == "MediumDoubleBass") mask |= kDiffMedium;
            else if (section == "HardSingle" || section == "HardDrums" || section == "HardDoubleBass")   mask |= kDiffHard;
            else if (section == "ExpertSingle" || section == "ExpertDrums" || section == "ExpertDoubleBass") mask |= kDiffExpert;
        }
    }
    return (mask != 0) ? mask : kDiffExpert;
}

uint8_t detectMidiDifficultyMask(const std::vector<uint8_t>& midiBytes) {
    if (midiBytes.size() < 14 || std::memcmp(midiBytes.data(), "MThd", 4) != 0) return kDiffExpert;
    uint32_t headerLen = readBE32(midiBytes.data() + 4);
    uint16_t numTracks = readBE16(midiBytes.data() + 10);
    size_t pos = 8 + static_cast<size_t>(headerLen);
    if (pos > midiBytes.size()) return kDiffExpert;
    uint8_t mask = 0;

    for (uint16_t trk = 0; trk < numTracks && pos + 8 <= midiBytes.size(); ++trk) {
        if (std::memcmp(midiBytes.data() + pos, "MTrk", 4) != 0) break;
        uint32_t trkLen = readBE32(midiBytes.data() + pos + 4);
        pos += 8;
        size_t trkEnd = pos + std::min(static_cast<size_t>(trkLen), midiBytes.size() - pos);
        std::string trackName;
        uint8_t runningStatus = 0;

        while (pos < trkEnd) {
            uint32_t delta = 0;
            if (!readVarLen(midiBytes.data(), trkEnd, pos, delta)) break;
            if (pos >= trkEnd) break;
            uint8_t status = midiBytes[pos];
            if (status < 0x80) status = runningStatus;
            else { pos++; if (status < 0xF0) runningStatus = status; }

            if (status == 0xFF) {
                if (pos >= trkEnd) break;
                uint8_t metaType = midiBytes[pos++];
                uint32_t mLen = 0;
                if (!readVarLen(midiBytes.data(), trkEnd, pos, mLen)) break;
                if (pos + mLen > trkEnd) { pos = trkEnd; break; }
                if (metaType == 0x03 && mLen > 0) {
                    trackName.assign(reinterpret_cast<const char*>(midiBytes.data() + pos), mLen);
                }
                pos += mLen;
            } else if (status == 0xF0 || status == 0xF7) {
                uint32_t sLen = 0;
                if (!readVarLen(midiBytes.data(), trkEnd, pos, sLen)) break;
                pos = std::min(pos + sLen, trkEnd);
            } else {
                uint8_t cmd = status & 0xF0;
                int dataBytes = (cmd == 0xC0 || cmd == 0xD0) ? 1 : 2;
                if (pos + dataBytes > trkEnd) { pos = trkEnd; break; }
                uint8_t d1 = midiBytes[pos];
                uint8_t d2 = (dataBytes == 2) ? midiBytes[pos + 1] : 0;
                pos += dataBytes;

                bool isInst = (trackName == "PART GUITAR" || trackName == "PART DRUMS" ||
                               trackName == "T1 GEMS" || trackName == "PART BASS");
                if (isInst && cmd == 0x90 && d2 > 0) {
                    if (d1 >= 96 && d1 <= 100)      mask |= kDiffExpert;
                    else if (d1 >= 84 && d1 <= 88)  mask |= kDiffHard;
                    else if (d1 >= 72 && d1 <= 76)  mask |= kDiffMedium;
                    else if (d1 >= 60 && d1 <= 64)  mask |= kDiffEasy;
                }
            }
        }
        pos = trkEnd;
    }
    return (mask != 0) ? mask : kDiffExpert;
}

bool parseChartToBeatmap(const std::string& chartText, Difficulty diff, Beatmap& outMap) {
    uint32_t resolution = 192;
    double   offsetSec  = 0.0;
    std::vector<TempoEvent> tempos;

    std::vector<RawNoteEvent> expertNotes, hardNotes, mediumNotes, easyNotes;
    std::vector<RawNoteEvent> expertDrums, hardDrums, mediumDrums, easyDrums;

    std::istringstream iss(chartText);
    std::string line, section;

    while (std::getline(iss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ' || line.back() == '\t'))
            line.pop_back();
        size_t start = 0;
        while (start < line.size() && (line[start] == ' ' || line[start] == '\t')) ++start;
        if (start > 0) line = line.substr(start);
        if (line.empty() || line == "{" || line == "}") continue;

        if (line.front() == '[' && line.back() == ']') {
            section = line.substr(1, line.size() - 2);
            continue;
        }

        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;

        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);
        while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) key.pop_back();
        size_t vs = 0;
        while (vs < val.size() && (val[vs] == ' ' || val[vs] == '\t')) ++vs;
        val = val.substr(vs);

        if (section == "Song") {
            auto stripQuotes = [](std::string s) {
                if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
                    return s.substr(1, s.size() - 2);
                return s;
            };
            if (key == "Resolution") {
                int r = std::atoi(val.c_str());
                if (r > 0) resolution = static_cast<uint32_t>(r);
            } else if (key == "Offset") {
                offsetSec = std::atof(val.c_str());
            } else if (key == "Name" && outMap.title.empty()) {
                outMap.title = stripQuotes(val);
            } else if (key == "Artist" && outMap.artist.empty()) {
                outMap.artist = stripQuotes(val);
            }
        } else if (section == "SyncTrack") {
            uint64_t tick = static_cast<uint64_t>(std::strtoull(key.c_str(), nullptr, 10));
            if (!val.empty() && val[0] == 'B') {
                long bpmMilli = std::atol(val.c_str() + 1);
                if (bpmMilli > 0) {
                    tempos.push_back({tick, static_cast<double>(bpmMilli) / 1000.0, 0.0});
                }
            }
        } else {
            std::vector<RawNoteEvent>* target = nullptr;
            if (section == "ExpertSingle")      target = &expertNotes;
            else if (section == "HardSingle")   target = &hardNotes;
            else if (section == "MediumSingle") target = &mediumNotes;
            else if (section == "EasySingle")   target = &easyNotes;
            else if (section == "ExpertDrums")  target = &expertDrums;
            else if (section == "HardDrums")    target = &hardDrums;
            else if (section == "MediumDrums")  target = &mediumDrums;
            else if (section == "EasyDrums")    target = &easyDrums;

            if (target && !val.empty() && val[0] == 'N') {
                uint64_t tick = static_cast<uint64_t>(std::strtoull(key.c_str(), nullptr, 10));
                int fret = 0, sustain = 0;
                if (std::sscanf(val.c_str() + 1, "%d %d", &fret, &sustain) >= 1) {
                    if (fret >= 0 && fret <= 4) {
                        target->push_back({tick, fret});
                    }
                }
            }
        }
    }

    finalizeTempoMap(resolution, tempos);
    if (!tempos.empty()) outMap.bpm = static_cast<float>(tempos.front().bpm);

    auto pickFirst = [](std::initializer_list<const std::vector<RawNoteEvent>*> opts) -> const std::vector<RawNoteEvent>* {
        for (auto* v : opts) {
            if (v && !v->empty()) return v;
        }
        return nullptr;
    };

    const std::vector<RawNoteEvent>* chosen = nullptr;
    switch (diff) {
        case Difficulty::Easy:
            chosen = pickFirst({&easyNotes, &easyDrums, &mediumNotes, &mediumDrums, &hardNotes, &expertNotes, &expertDrums});
            break;
        case Difficulty::Medium:
            chosen = pickFirst({&mediumNotes, &mediumDrums, &hardNotes, &easyNotes, &expertNotes, &expertDrums});
            break;
        case Difficulty::Hard:
            chosen = pickFirst({&hardNotes, &hardDrums, &expertNotes, &mediumNotes, &expertDrums, &easyNotes});
            break;
        case Difficulty::Expert:
        default:
            chosen = pickFirst({&expertNotes, &expertDrums, &hardNotes, &hardDrums, &mediumNotes, &easyNotes});
            break;
    }

    if (!chosen || chosen->empty()) return false;

    std::vector<std::pair<float, int>> timed;
    timed.reserve(chosen->size());
    for (const auto& ev : *chosen) {
        double sec = tickToSeconds(ev.tick, resolution, tempos) + offsetSec;
        if (sec >= 0.0) {
            timed.push_back({static_cast<float>(sec), ev.fret});
        }
    }

    choreographNotes(timed, diff, outMap);
    return !outMap.notes.empty();
}

bool parseMidiToBeatmap(const std::vector<uint8_t>& midiBytes, Difficulty diff, Beatmap& outMap) {
    if (midiBytes.size() < 14 || std::memcmp(midiBytes.data(), "MThd", 4) != 0) return false;

    uint32_t headerLen = readBE32(midiBytes.data() + 4);
    uint16_t numTracks = readBE16(midiBytes.data() + 10);
    uint16_t division  = readBE16(midiBytes.data() + 12);
    if (division == 0 || (division & 0x8000)) return false;

    size_t pos = 8 + static_cast<size_t>(headerLen);
    if (pos > midiBytes.size()) return false;
    std::vector<TempoEvent> tempos;
    std::vector<RawNoteEvent> expertNotes, hardNotes, mediumNotes, easyNotes;

    for (uint16_t trk = 0; trk < numTracks && pos + 8 <= midiBytes.size(); ++trk) {
        if (std::memcmp(midiBytes.data() + pos, "MTrk", 4) != 0) break;
        uint32_t trkLen = readBE32(midiBytes.data() + pos + 4);
        pos += 8;
        size_t trkEnd = pos + std::min(static_cast<size_t>(trkLen), midiBytes.size() - pos);

        std::string trackName;
        uint64_t absTick = 0;
        uint8_t runningStatus = 0;

        while (pos < trkEnd) {
            uint32_t delta = 0;
            if (!readVarLen(midiBytes.data(), trkEnd, pos, delta)) break;
            absTick += delta;
            if (pos >= trkEnd) break;

            uint8_t status = midiBytes[pos];
            if (status < 0x80) status = runningStatus;
            else { pos++; if (status < 0xF0) runningStatus = status; }

            if (status == 0xFF) {
                if (pos >= trkEnd) break;
                uint8_t metaType = midiBytes[pos++];
                uint32_t mLen = 0;
                if (!readVarLen(midiBytes.data(), trkEnd, pos, mLen)) break;
                if (pos + mLen > trkEnd) { pos = trkEnd; break; }

                if (metaType == 0x03 && mLen > 0) {
                    trackName.assign(reinterpret_cast<const char*>(midiBytes.data() + pos), mLen);
                } else if (metaType == 0x51 && mLen == 3) {
                    uint32_t mpq = (static_cast<uint32_t>(midiBytes[pos]) << 16) |
                                   (static_cast<uint32_t>(midiBytes[pos + 1]) << 8) |
                                   static_cast<uint32_t>(midiBytes[pos + 2]);
                    if (mpq > 0) {
                        tempos.push_back({absTick, 60000000.0 / static_cast<double>(mpq), 0.0});
                    }
                }
                pos += mLen;
            } else if (status == 0xF0 || status == 0xF7) {
                uint32_t sLen = 0;
                if (!readVarLen(midiBytes.data(), trkEnd, pos, sLen)) break;
                pos = std::min(pos + sLen, trkEnd);
            } else {
                uint8_t cmd = status & 0xF0;
                int dataBytes = (cmd == 0xC0 || cmd == 0xD0) ? 1 : 2;
                if (pos + dataBytes > trkEnd) { pos = trkEnd; break; }
                uint8_t d1 = midiBytes[pos];
                uint8_t d2 = (dataBytes == 2) ? midiBytes[pos + 1] : 0;
                pos += dataBytes;

                bool isInstrumentTrack = (trackName == "PART GUITAR" || trackName == "PART DRUMS" ||
                                          trackName == "T1 GEMS" || trackName == "PART BASS");
                if (isInstrumentTrack && cmd == 0x90 && d2 > 0) {
                    if (d1 >= 96 && d1 <= 100)      expertNotes.push_back({absTick, d1 - 96});
                    else if (d1 >= 84 && d1 <= 88)  hardNotes.push_back({absTick, d1 - 84});
                    else if (d1 >= 72 && d1 <= 76)  mediumNotes.push_back({absTick, d1 - 72});
                    else if (d1 >= 60 && d1 <= 64)  easyNotes.push_back({absTick, d1 - 60});
                }
            }
        }
        pos = trkEnd;
    }

    finalizeTempoMap(division, tempos);
    if (!tempos.empty()) outMap.bpm = static_cast<float>(tempos.front().bpm);

    auto pickFirst = [](std::initializer_list<const std::vector<RawNoteEvent>*> opts) -> const std::vector<RawNoteEvent>* {
        for (auto* v : opts) {
            if (v && !v->empty()) return v;
        }
        return nullptr;
    };

    const std::vector<RawNoteEvent>* chosen = nullptr;
    switch (diff) {
        case Difficulty::Easy:   chosen = pickFirst({&easyNotes, &mediumNotes, &hardNotes, &expertNotes}); break;
        case Difficulty::Medium: chosen = pickFirst({&mediumNotes, &hardNotes, &easyNotes, &expertNotes}); break;
        case Difficulty::Hard:   chosen = pickFirst({&hardNotes, &expertNotes, &mediumNotes, &easyNotes}); break;
        case Difficulty::Expert: chosen = pickFirst({&expertNotes, &hardNotes, &mediumNotes, &easyNotes}); break;
    }

    if (!chosen || chosen->empty()) return false;

    std::vector<std::pair<float, int>> timed;
    timed.reserve(chosen->size());
    for (const auto& ev : *chosen) {
        double sec = tickToSeconds(ev.tick, division, tempos);
        timed.push_back({static_cast<float>(sec), ev.fret});
    }

    choreographNotes(timed, diff, outMap);
    return !outMap.notes.empty();
}

bool loadBeatmapFromSng(const std::string& sngPath, Difficulty diff, Beatmap& outMap,
                        std::vector<AudioStemData>& outStems) {
    SngArchive archive;
    if (!archive.parseHeaderAndIndex(sngPath)) return false;

    if (auto it = archive.metadata.find("name"); it != archive.metadata.end())
        outMap.title = it->second;
    if (auto it = archive.metadata.find("artist"); it != archive.metadata.end())
        outMap.artist = it->second;
    if (auto it = archive.metadata.find("song_length"); it != archive.metadata.end()) {
        int ms = std::atoi(it->second.c_str());
        if (ms > 0) outMap.durationSec = static_cast<float>(ms) / 1000.0f;
    }

    std::string chartFile;
    if (!archive.findBestChartFile(chartFile)) return false;

    std::vector<uint8_t> chartBytes;
    if (!archive.extractFile(chartFile, chartBytes)) return false;

    bool parsed = false;
    if (chartFile.size() >= 6 && chartFile.substr(chartFile.size() - 6) == ".chart") {
        std::string text(reinterpret_cast<const char*>(chartBytes.data()), chartBytes.size());
        parsed = parseChartToBeatmap(text, diff, outMap);
    } else {
        parsed = parseMidiToBeatmap(chartBytes, diff, outMap);
    }
    if (!parsed) return false;

    // Extract ALL audio stems (song, vocals, guitar, bass, drums, keys, etc.) within a 96 MB combined RAM budget
    outStems.clear();
    constexpr size_t kMaxTotalStemBytes = 96ULL * 1024ULL * 1024ULL;
    size_t totalStemBytes = 0;
    auto stemFiles = archive.findAllAudioStems();
    for (const auto& stemName : stemFiles) {
        const SngFileEntry* entry = archive.findEntry(stemName);
        if (!entry || entry->contentsLen == 0) continue;
        if (entry->contentsLen > kMaxTotalStemBytes - totalStemBytes) continue;

        AudioStemData stem;
        if (archive.extractFile(stemName, stem.bytes) && !stem.bytes.empty()) {
            size_t dot = stemName.rfind('.');
            if (dot != std::string::npos) {
                totalStemBytes += stem.bytes.size();
                stem.ext = stemName.substr(dot + 1);
                outStems.push_back(std::move(stem));
            }
        }
    }

    return true;
}

std::vector<SongEntry> scanDownloadedSongs(const std::string& songsDir) {
    std::vector<SongEntry> results;
    DIR* dir = opendir(songsDir.c_str());
    if (!dir) return results;

    struct dirent* ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
        std::string name = ent->d_name;
        if (name.size() < 5 || name.substr(name.size() - 4) != ".sng") continue;

        std::string fullPath = songsDir + "/" + name;
        SngArchive arc;
        if (!arc.parseHeaderAndIndex(fullPath)) continue;

        SongEntry entry;
        entry.id           = name.substr(0, name.size() - 4);
        entry.sngPath      = fullPath;
        entry.isDownloaded = true;
        entry.builtinIdx   = -1;
        entry.title        = arc.metadata.count("name")    ? arc.metadata["name"]    : entry.id;
        entry.artist       = arc.metadata.count("artist")  ? arc.metadata["artist"]  : "Unknown Artist";
        entry.author       = arc.metadata.count("charter") ? arc.metadata["charter"] : "Enchor.us";
        entry.genre        = arc.metadata.count("genre")   ? arc.metadata["genre"]   : "Custom";
        if (arc.metadata.count("song_length")) {
            int ms = std::atoi(arc.metadata["song_length"].c_str());
            if (ms > 0) entry.durationSec = static_cast<float>(ms) / 1000.0f;
        }

        // Detect exact difficulties present in the chart file inside this .sng package
        entry.availableDiffMask = kDiffExpert;
        std::string chartFile;
        if (arc.findBestChartFile(chartFile)) {
            std::vector<uint8_t> chartBytes;
            if (arc.extractFile(chartFile, chartBytes)) {
                if (chartFile.size() >= 6 && chartFile.substr(chartFile.size() - 6) == ".chart") {
                    std::string text(reinterpret_cast<const char*>(chartBytes.data()), chartBytes.size());
                    entry.availableDiffMask = detectChartDifficultyMask(text);
                } else {
                    entry.availableDiffMask = detectMidiDifficultyMask(chartBytes);
                }
            }
        }

        results.push_back(std::move(entry));
    }
    closedir(dir);
    return results;
}

} // namespace ss
