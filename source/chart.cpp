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
    uint64_t tick = 0;
    double   bpm  = 120.0;
    double   timeSec = 0.0;
};

struct RawNoteEvent {
    uint64_t tick = 0;
    int      fret = 0; // 0..4
};

// Convert musical tick to seconds using integrated tempo map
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

// Ergonomic choreographer: converts raw timed musical note lanes into flowing multi-angle saber blocks
void choreographNotes(const std::vector<std::pair<float, int>>& rawTimedNotes, Difficulty diff, Beatmap& outMap) {
    outMap.notes.clear();
    if (rawTimedNotes.empty()) return;

    // Minimum spacing between notes per difficulty so charts feel fun and readable at 60 FPS
    float minSpacing = 0.34f;
    if (diff == Difficulty::Hard)   minSpacing = 0.22f;
    if (diff == Difficulty::Expert) minSpacing = 0.14f;

    // Track last swing state per hand to enforce natural forehand/backhand alternation
    bool leftWasDown  = false;
    bool rightWasDown = false;
    float lastLeftTime  = -10.0f;
    float lastRightTime = -10.0f;

    // Group simultaneous notes (chords within 25ms)
    size_t i = 0;
    uint32_t phraseCounter = 0;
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

        // Sort unique frets
        std::sort(frets.begin(), frets.end());
        frets.erase(std::unique(frets.begin(), frets.end()), frets.end());

        // Chord (2+ notes at once): dual-saber hit!
        if (frets.size() >= 2 && (t - lastLeftTime) >= minSpacing && (t - lastRightTime) >= minSpacing) {
            bool downStroke = (phraseCounter % 2 == 0);
            bool diagAccent = (phraseCounter % 4 == 3);

            BeatNote leftNote;
            leftNote.timeSec = t;
            leftNote.lane    = (frets.front() <= 1) ? 0 : 1;
            leftNote.row     = downStroke ? 0 : 2;
            leftNote.side    = SaberSide::Left;
            if (diagAccent) {
                leftNote.direction = downStroke ? CutDirection::DownLeft : CutDirection::UpLeft;
                leftNote.shape     = BlockShape::Diamond;
            } else {
                leftNote.direction = downStroke ? CutDirection::Down : CutDirection::Up;
                leftNote.shape     = BlockShape::WideBar;
            }
            leftNote.angleDeg = cutDirectionAngleDeg(leftNote.direction);

            BeatNote rightNote;
            rightNote.timeSec = t;
            rightNote.lane    = (frets.back() >= 3) ? 3 : 2;
            rightNote.row     = downStroke ? 0 : 2;
            rightNote.side    = SaberSide::Right;
            if (diagAccent) {
                rightNote.direction = downStroke ? CutDirection::DownRight : CutDirection::UpRight;
                rightNote.shape     = BlockShape::Diamond;
            } else {
                rightNote.direction = downStroke ? CutDirection::Down : CutDirection::Up;
                rightNote.shape     = BlockShape::WideBar;
            }
            rightNote.angleDeg = cutDirectionAngleDeg(rightNote.direction);

            outMap.notes.push_back(leftNote);
            outMap.notes.push_back(rightNote);

            leftWasDown  = downStroke;
            rightWasDown = downStroke;
            lastLeftTime  = t;
            lastRightTime = t;
            phraseCounter++;
            continue;
        }

        // Single note
        int fret = frets[0] % 5;
        SaberSide side = (fret <= 1) ? SaberSide::Left
                       : (fret >= 3) ? SaberSide::Right
                       : ((phraseCounter % 2 == 0) ? SaberSide::Left : SaberSide::Right);

        float& lastHandTime = (side == SaberSide::Left) ? lastLeftTime : lastRightTime;

        float dtHand = t - lastHandTime;
        if (dtHand < minSpacing) {
            // Try opposite hand if fast stream
            side = (side == SaberSide::Left) ? SaberSide::Right : SaberSide::Left;
            float& otherTime = (side == SaberSide::Left) ? lastLeftTime : lastRightTime;
            if (t - otherTime < minSpacing * 0.85f) {
                continue; // Thin excessive spam
            }
        }

        float& activeTime = (side == SaberSide::Left) ? lastLeftTime : lastRightTime;
        bool&  activeDown = (side == SaberSide::Left) ? leftWasDown  : rightWasDown;
        float  gap        = t - activeTime;

        BeatNote note;
        note.timeSec = t;
        note.side    = side;

        // Map fret + phrase to 4x3 grid and musical angles
        if (side == SaberSide::Left) {
            note.lane = (fret == 0) ? 0 : 1;
        } else {
            note.lane = (fret >= 4) ? 3 : 2;
        }

        if (gap < minSpacing * 1.15f && diff == Difficulty::Expert) {
            // Fast stream: omni-directional dot block for smooth flow
            note.direction = CutDirection::Any;
            note.shape     = BlockShape::Cube;
            note.row       = 1;
        } else {
            // Alternate vertical flow with diagonal and horizontal sweeps
            uint32_t pattern = (phraseCounter + static_cast<uint32_t>(fret)) % 8;
            if (!activeDown) {
                // Downward / inward stroke
                if (pattern == 2 || pattern == 6) {
                    note.direction = (side == SaberSide::Left) ? CutDirection::DownLeft : CutDirection::DownRight;
                    note.shape     = BlockShape::Diamond;
                    note.row       = 0;
                } else if (pattern == 4) {
                    note.direction = (side == SaberSide::Left) ? CutDirection::Right : CutDirection::Left;
                    note.shape     = BlockShape::Cube;
                    note.row       = 1;
                } else {
                    note.direction = CutDirection::Down;
                    note.shape     = BlockShape::Cube;
                    note.row       = 0;
                }
                activeDown = true;
            } else {
                // Upward / outward recovery stroke
                if (pattern == 1 || pattern == 5) {
                    note.direction = (side == SaberSide::Left) ? CutDirection::UpLeft : CutDirection::UpRight;
                    note.shape     = BlockShape::Diamond;
                    note.row       = 2;
                } else if (pattern == 7) {
                    note.direction = (side == SaberSide::Left) ? CutDirection::Left : CutDirection::Right;
                    note.shape     = BlockShape::Cube;
                    note.row       = 1;
                } else {
                    note.direction = CutDirection::Up;
                    note.shape     = BlockShape::Cube;
                    note.row       = 2;
                }
                activeDown = false;
            }
        }

        note.angleDeg = cutDirectionAngleDeg(note.direction);
        outMap.notes.push_back(note);
        activeTime = t;
        phraseCounter++;
    }

    if (!outMap.notes.empty()) {
        outMap.durationSec = std::max(outMap.durationSec, outMap.notes.back().timeSec + 3.0f);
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

} // namespace

std::vector<SongEntry> getBuiltinSongs() {
    std::vector<SongEntry> list;

    SongEntry s0;
    s0.id          = "builtin_neon_overdrive";
    s0.title       = "NEON OVERDRIVE";
    s0.artist      = "SWITCHSABER SYNTH";
    s0.charter     = "BUILT-IN";
    s0.genre       = "CYBERPUNK SYNTHWAVE";
    s0.bpm         = 128.0f;
    s0.durationSec = 76.0f;
    s0.builtinIdx  = 0;
    s0.isDownloaded = true;
    list.push_back(s0);

    SongEntry s1;
    s1.id          = "builtin_cyber_pulse";
    s1.title       = "CYBER PULSE";
    s1.artist      = "SWITCHSABER SYNTH";
    s1.charter     = "BUILT-IN";
    s1.genre       = "ELECTRO DARKSYNTH";
    s1.bpm         = 142.0f;
    s1.durationSec = 82.0f;
    s1.builtinIdx  = 1;
    s1.isDownloaded = true;
    list.push_back(s1);

    SongEntry s2;
    s2.id          = "builtin_hypergrid";
    s2.title       = "HYPERGRID FINALE";
    s2.artist      = "SWITCHSABER SYNTH";
    s2.charter     = "BUILT-IN";
    s2.genre       = "HARDSTYLE CYBERCORE";
    s2.bpm         = 160.0f;
    s2.durationSec = 86.0f;
    s2.builtinIdx  = 2;
    s2.isDownloaded = true;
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

    // Rich multi-angle, multi-shape choreography synced to 4-bar musical phrases
    for (int b = 0; b < totalBeats; ++b) {
        int bar  = b / 4;
        int step = b % 4;
        int section = (bar / 4) % 4;

        if (section == 0) {
            // Groove intro: alternating Down/Up and diagonal sweeps
            if (step == 0) {
                addNote(static_cast<float>(b), 1, 0, SaberSide::Left, CutDirection::Down, BlockShape::Cube);
            } else if (step == 1) {
                addNote(static_cast<float>(b), 2, 0, SaberSide::Right, CutDirection::Down, BlockShape::Cube);
            } else if (step == 2) {
                addNote(static_cast<float>(b), 0, 2, SaberSide::Left, CutDirection::UpLeft, BlockShape::Diamond);
            } else if (step == 3) {
                addNote(static_cast<float>(b), 3, 2, SaberSide::Right, CutDirection::UpRight, BlockShape::Diamond);
            }
            if (diff >= Difficulty::Hard && (step == 1 || step == 3)) {
                addNote(static_cast<float>(b) + 0.5f, (step == 1) ? 1 : 2, 1,
                        (step == 1) ? SaberSide::Left : SaberSide::Right,
                        CutDirection::Any, BlockShape::Cube);
            }
        } else if (section == 1) {
            // Cross-slash & wide bar accents
            if (step == 0) {
                addNote(static_cast<float>(b), 0, 0, SaberSide::Left,  CutDirection::DownLeft,  BlockShape::WideBar);
                addNote(static_cast<float>(b), 3, 0, SaberSide::Right, CutDirection::DownRight, BlockShape::WideBar);
            } else if (step == 1) {
                addNote(static_cast<float>(b), 1, 1, SaberSide::Left,  CutDirection::Right, BlockShape::Cube);
            } else if (step == 2) {
                addNote(static_cast<float>(b), 2, 1, SaberSide::Right, CutDirection::Left,  BlockShape::Cube);
            } else if (step == 3) {
                addNote(static_cast<float>(b), 1, 2, SaberSide::Left,  CutDirection::Up, BlockShape::Diamond);
                addNote(static_cast<float>(b), 2, 2, SaberSide::Right, CutDirection::Up, BlockShape::Diamond);
            }
            if (diff == Difficulty::Expert) {
                addNote(static_cast<float>(b) + 0.5f, (step % 2 == 0) ? 2 : 1, 1,
                        (step % 2 == 0) ? SaberSide::Right : SaberSide::Left,
                        (step % 2 == 0) ? CutDirection::DownRight : CutDirection::DownLeft,
                        BlockShape::Diamond);
            }
        } else if (section == 2) {
            // High-energy stream with omni-dots and diagonal climbs
            if (step == 0) {
                addNote(static_cast<float>(b), 0, 1, SaberSide::Left, CutDirection::Down, BlockShape::Cube);
                if (diff >= Difficulty::Hard)
                    addNote(static_cast<float>(b) + 0.5f, 3, 1, SaberSide::Right, CutDirection::Down, BlockShape::Cube);
            } else if (step == 1) {
                addNote(static_cast<float>(b), 1, 2, SaberSide::Left, CutDirection::UpRight, BlockShape::Diamond);
                if (diff >= Difficulty::Hard)
                    addNote(static_cast<float>(b) + 0.5f, 2, 2, SaberSide::Right, CutDirection::UpLeft, BlockShape::Diamond);
            } else if (step == 2) {
                addNote(static_cast<float>(b), 0, 0, SaberSide::Left, CutDirection::Any, BlockShape::Cube);
                addNote(static_cast<float>(b), 3, 0, SaberSide::Right, CutDirection::Any, BlockShape::Cube);
            } else if (step == 3) {
                addNote(static_cast<float>(b), 1, 0, SaberSide::Left,  CutDirection::Down, BlockShape::WideBar);
                addNote(static_cast<float>(b), 2, 0, SaberSide::Right, CutDirection::Down, BlockShape::WideBar);
            }
        } else {
            // Climax drop: alternating 8th-note slashes & mines on Expert
            bool evenBar = (bar % 2 == 0);
            if (step == 0) {
                addNote(static_cast<float>(b), 1, 0, SaberSide::Left,  CutDirection::Down, BlockShape::WideBar);
                addNote(static_cast<float>(b), 2, 0, SaberSide::Right, CutDirection::Down, BlockShape::WideBar);
            } else if (step == 1) {
                addNote(static_cast<float>(b), evenBar ? 0 : 1, 2, SaberSide::Left,  CutDirection::UpLeft,  BlockShape::Diamond);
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

bool parseChartToBeatmap(const std::string& chartText, Difficulty diff, Beatmap& outMap) {
    uint32_t resolution = 192;
    double   offsetSec  = 0.0;
    std::vector<TempoEvent> tempos;

    std::vector<RawNoteEvent> expertNotes, hardNotes, mediumNotes, easyNotes, drumNotes;

    std::istringstream iss(chartText);
    std::string line;
    std::string section;

    while (std::getline(iss, line)) {
        // Trim whitespace & CR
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
            else if (section == "ExpertDrums")  target = &drumNotes;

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
    if (!tempos.empty()) {
        outMap.bpm = static_cast<float>(tempos.front().bpm);
    }

    // Pick best matching difficulty track
    const std::vector<RawNoteEvent>* chosen = nullptr;
    if (diff == Difficulty::Expert) {
        if (!expertNotes.empty()) chosen = &expertNotes;
        else if (!hardNotes.empty()) chosen = &hardNotes;
        else if (!drumNotes.empty()) chosen = &drumNotes;
        else if (!mediumNotes.empty()) chosen = &mediumNotes;
        else if (!easyNotes.empty()) chosen = &easyNotes;
    } else if (diff == Difficulty::Hard) {
        if (!hardNotes.empty()) chosen = &hardNotes;
        else if (!expertNotes.empty()) chosen = &expertNotes;
        else if (!mediumNotes.empty()) chosen = &mediumNotes;
        else if (!drumNotes.empty()) chosen = &drumNotes;
        else if (!easyNotes.empty()) chosen = &easyNotes;
    } else {
        if (!mediumNotes.empty()) chosen = &mediumNotes;
        else if (!easyNotes.empty()) chosen = &easyNotes;
        else if (!hardNotes.empty()) chosen = &hardNotes;
        else if (!expertNotes.empty()) chosen = &expertNotes;
        else if (!drumNotes.empty()) chosen = &drumNotes;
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
    if (midiBytes.size() < 14 || std::memcmp(midiBytes.data(), "MThd", 4) != 0) {
        return false;
    }

    uint32_t headerLen  = readBE32(midiBytes.data() + 4);
    uint16_t numTracks  = readBE16(midiBytes.data() + 10);
    uint16_t division   = readBE16(midiBytes.data() + 12);
    if (division == 0 || (division & 0x8000)) return false;

    size_t pos = 8 + headerLen;
    std::vector<TempoEvent> tempos;
    std::vector<RawNoteEvent> expertNotes, hardNotes, mediumNotes, easyNotes;

    for (uint16_t trk = 0; trk < numTracks && pos + 8 <= midiBytes.size(); ++trk) {
        if (std::memcmp(midiBytes.data() + pos, "MTrk", 4) != 0) break;
        uint32_t trkLen = readBE32(midiBytes.data() + pos + 4);
        pos += 8;
        size_t trkEnd = std::min(pos + trkLen, midiBytes.size());

        std::string trackName;
        uint64_t absTick = 0;
        uint8_t runningStatus = 0;

        while (pos < trkEnd) {
            uint32_t delta = 0;
            if (!readVarLen(midiBytes.data(), trkEnd, pos, delta)) break;
            absTick += delta;
            if (pos >= trkEnd) break;

            uint8_t status = midiBytes[pos];
            if (status < 0x80) {
                status = runningStatus;
            } else {
                pos++;
                if (status < 0xF0) runningStatus = status;
            }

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
                    // Clone Hero / Rock Band MIDI pitch ranges:
                    // Expert: 96..100, Hard: 84..88, Medium: 72..76, Easy: 60..64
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
    if (!tempos.empty()) {
        outMap.bpm = static_cast<float>(tempos.front().bpm);
    }

    const std::vector<RawNoteEvent>* chosen = nullptr;
    if (diff == Difficulty::Expert) {
        chosen = !expertNotes.empty() ? &expertNotes : !hardNotes.empty() ? &hardNotes : !mediumNotes.empty() ? &mediumNotes : &easyNotes;
    } else if (diff == Difficulty::Hard) {
        chosen = !hardNotes.empty() ? &hardNotes : !expertNotes.empty() ? &expertNotes : !mediumNotes.empty() ? &mediumNotes : &easyNotes;
    } else {
        chosen = !mediumNotes.empty() ? &mediumNotes : !easyNotes.empty() ? &easyNotes : !hardNotes.empty() ? &hardNotes : &expertNotes;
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
                        std::vector<uint8_t>& outAudioData, std::string& outAudioExt) {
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

    outAudioData.clear();
    outAudioExt.clear();
    std::string audioFile;
    if (archive.findBestAudioFile(audioFile)) {
        if (archive.extractFile(audioFile, outAudioData)) {
            size_t dot = audioFile.rfind('.');
            if (dot != std::string::npos) {
                outAudioExt = audioFile.substr(dot + 1);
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
        entry.charter      = arc.metadata.count("charter") ? arc.metadata["charter"] : "Enchor.us";
        entry.genre        = arc.metadata.count("genre")   ? arc.metadata["genre"]   : "Custom";
        if (arc.metadata.count("song_length")) {
            int ms = std::atoi(arc.metadata["song_length"].c_str());
            if (ms > 0) entry.durationSec = static_cast<float>(ms) / 1000.0f;
        }
        results.push_back(std::move(entry));
    }
    closedir(dir);
    return results;
}

} // namespace ss
