#include "game.hpp"
#include "settings_io.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <switch.h>

namespace ss {

namespace {

float segmentPointDistSq(const glm::vec3& a, const glm::vec3& b, const glm::vec3& p) {
    glm::vec3 ab = b - a;
    float denom = glm::dot(ab, ab);
    if (denom < 1e-6f) return glm::dot(p - a, p - a);
    float t = std::clamp(glm::dot(p - a, ab) / denom, 0.0f, 1.0f);
    glm::vec3 closest = a + ab * t;
    glm::vec3 diff = p - closest;
    return glm::dot(diff, diff);
}

std::string truncateText(const std::string& s, size_t maxLen) {
    if (s.size() <= maxLen) return s;
    return s.substr(0, maxLen - 3) + "...";
}

std::string formatDiffBadges(uint8_t mask) {
    std::string out;
    if (mask & kDiffEasy)   out += "E ";
    if (mask & kDiffMedium) out += "M ";
    if (mask & kDiffHard)   out += "H ";
    if (mask & kDiffExpert) out += "X ";
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? "X" : out;
}

} // namespace

Game::Game() = default;

Game::~Game() {
    shutdown();
}

const char* Game::L(const char* en, const char* id) const {
    return (m_settings.language == Language::Indonesian) ? id : en;
}

const char* Game::diffLabel(Difficulty d) const {
    switch (d) {
        case Difficulty::Easy:   return L("EASY",   "MUDAH");
        case Difficulty::Medium: return L("MEDIUM", "SEDANG");
        case Difficulty::Hard:   return L("HARD",   "SULIT");
        case Difficulty::Expert: return L("EXPERT", "AHLI");
    }
    return "HARD";
}

const char* Game::visualizerLabel(VisualizerStyle v) const {
    switch (v) {
        case VisualizerStyle::Off:           return L("OFF",            "MATI");
        case VisualizerStyle::SpectrumBars:  return L("SPECTRUM BARS",  "BAR SPEKTRUM");
        case VisualizerStyle::PulseRings:    return L("PULSE RINGS",    "CINCIN DENYUT");
        case VisualizerStyle::WaveRibbon:    return L("WAVE RIBBON",    "PITA GELOMBANG");
        case VisualizerStyle::AuroraColumns: return L("AURORA SKY",     "CAHAYA AURORA");
        default:                             return "OFF";
    }
}

const char* Game::playStyleLabel(PlayStyle p) const {
    return (p == PlayStyle::HandModeBeta)
        ? L("HAND MODE (BETA)", "MODE TANGAN (BETA)")
        : L("SABER MODE",       "MODE SABER");
}

bool Game::init() {
    // Load persistent user settings from SD card before initializing UI screens
    loadSettings(m_settings);
    m_themeIdx = static_cast<int>(m_settings.theme);

    if (!m_renderer.init()) return false;
    m_input.init();
    m_audio.init();

    // Validate Full Memory Mode (Title Override / Application) vs Applet Mode (Album)
    AppletType appType = appletGetAppletType();
    m_isAppletMode = (appType != AppletType_Application && appType != AppletType_SystemApplication);
    if (m_isAppletMode) {
        m_screen = AppScreen::AppletWarning;
        return true;
    }

    refreshLocalSongs();
    ensureValidDifficultyForSelected();

    // Always display Nintendo-style Joy-Con wrist strap safety intro at launch
    m_safetyTimer = 0.0f;
    m_screen = AppScreen::SafetyIntro;
    return true;
}

void Game::shutdown() {
    saveSettings(m_settings);
    m_audio.shutdown();
    m_input.shutdown();
    m_renderer.shutdown();
}

void Game::refreshLocalSongs() {
    m_localSongs = getBuiltinSongs();
    auto downloaded = scanDownloadedSongs(m_enchor.getSongsDirectory());
    m_localSongs.insert(m_localSongs.end(), downloaded.begin(), downloaded.end());
    if (m_songIdx >= static_cast<int>(m_localSongs.size())) {
        m_songIdx = 0;
    }
    ensureValidDifficultyForSelected();
}

void Game::ensureValidDifficultyForSelected() {
    if (m_localSongs.empty()) return;
    uint8_t mask = m_localSongs[std::clamp(m_songIdx, 0, static_cast<int>(m_localSongs.size()) - 1)].availableDiffMask;
    if (mask == 0) mask = kDiffExpert;
    if (mask & difficultyBit(m_difficulty)) return;

    int cur = static_cast<int>(m_difficulty);
    for (int dist = 1; dist <= 3; ++dist) {
        if (cur - dist >= 0 && (mask & (1u << (cur - dist)))) {
            m_difficulty = static_cast<Difficulty>(cur - dist);
            return;
        }
        if (cur + dist <= 3 && (mask & (1u << (cur + dist)))) {
            m_difficulty = static_cast<Difficulty>(cur + dist);
            return;
        }
    }
}

void Game::cycleDifficultyForSelected(int delta) {
    if (m_localSongs.empty()) return;
    uint8_t mask = m_localSongs[std::clamp(m_songIdx, 0, static_cast<int>(m_localSongs.size()) - 1)].availableDiffMask;
    if (mask == 0) mask = kDiffExpert;

    int cur = static_cast<int>(m_difficulty);
    for (int step = 1; step <= 4; ++step) {
        int next = (cur + delta * step + 16) % 4;
        if (mask & (1u << next)) {
            m_difficulty = static_cast<Difficulty>(next);
            return;
        }
    }
}

void Game::stopEnchorPreview() {
    if (!m_previewingMd5.empty() || (m_screen == AppScreen::EnchorBrowser && m_audio.isPlaying())) {
        m_audio.stopTrack();
    }
    m_previewingMd5.clear();
    m_previewingName.clear();
}

bool Game::tick(float dt) {
    dt = std::clamp(dt, 0.001f, 0.05f);
    m_timeSec += dt;

    float instFps = 1.0f / dt;
    m_fpsSmooth = m_fpsSmooth * 0.92f + instFps * 0.08f;

    // Advance monotonic stage scroll distance cleanly so theme props NEVER snap or morph
    float scrollSpeed = 5.0f;
    switch (m_screen) {
        case AppScreen::Gameplay:      scrollSpeed = m_settings.noteSpeed * 0.78f; break;
        case AppScreen::Pause:         scrollSpeed = 0.0f;  break;
        case AppScreen::ThemeSelect:   scrollSpeed = 10.0f; break;
        case AppScreen::MainMenu:      scrollSpeed = 8.5f;  break;
        case AppScreen::SafetyIntro:   scrollSpeed = 3.2f;  break;
        case AppScreen::AppletWarning: scrollSpeed = 2.8f;  break;
        default:                       scrollSpeed = 5.0f;  break;
    }
    m_scrollDist += scrollSpeed * dt;

    m_input.update(dt, m_settings);

    std::string savedPath;
    if (m_enchor.consumeDownloadComplete(savedPath)) {
        m_audio.playSfx(SfxType::CalibrateDone);
        refreshLocalSongs();
    }

    std::vector<AudioStemData> previewStems;
    std::string previewName;
    if (m_enchor.consumePreviewReady(previewStems, previewName)) {
        if (m_screen == AppScreen::EnchorBrowser) {
            if (m_audio.startPreviewStems(previewStems)) {
                m_previewingName = previewName;
            } else {
                m_previewingMd5.clear();
                m_previewingName.clear();
            }
        }
    }

    switch (m_screen) {
        case AppScreen::AppletWarning: updateAppletWarning(dt); break;
        case AppScreen::SafetyIntro:   updateSafetyIntro(dt);   break;
        case AppScreen::MainMenu:      updateMainMenu(dt);      break;
        case AppScreen::SongSelect:    updateSongSelect(dt);    break;
        case AppScreen::EnchorBrowser: updateEnchorBrowser(dt); break;
        case AppScreen::ThemeSelect:   updateThemeSelect(dt);   break;
        case AppScreen::Calibration:   updateCalibration(dt);   break;
        case AppScreen::Gameplay:      updateGameplay(dt);      break;
        case AppScreen::Pause:         updatePause(dt);         break;
        case AppScreen::Results:       updateResults(dt);       break;
        case AppScreen::Settings:      updateSettings(dt);      break;
        case AppScreen::About:         updateAbout(dt);         break;
    }

    float beatEnergy = m_audio.isPlaying() ? m_audio.getBeatEnergy()
                                           : (0.25f + 0.18f * std::sin(m_timeSec * 4.2f));
    m_renderer.beginFrame(m_timeSec, beatEnergy, m_settings.theme);

    switch (m_screen) {
        case AppScreen::AppletWarning: renderAppletWarning(); break;
        case AppScreen::SafetyIntro:   renderSafetyIntro();   break;
        case AppScreen::MainMenu:      renderMainMenu();      break;
        case AppScreen::SongSelect:    renderSongSelect();    break;
        case AppScreen::EnchorBrowser: renderEnchorBrowser(); break;
        case AppScreen::ThemeSelect:   renderThemeSelect();   break;
        case AppScreen::Calibration:   renderCalibration();   break;
        case AppScreen::Gameplay:      renderGameplay();      break;
        case AppScreen::Pause:         renderPause();         break;
        case AppScreen::Results:       renderResults();       break;
        case AppScreen::Settings:      renderSettings();      break;
        case AppScreen::About:         renderAbout();         break;
    }

    m_renderer.endFrame();
    return !m_shouldExit;
}

void Game::startSelectedSong(bool requireCalibrationCheck) {
    if (m_localSongs.empty()) return;
    stopEnchorPreview();
    ensureValidDifficultyForSelected();
    m_activeSong = m_localSongs[std::clamp(m_songIdx, 0, static_cast<int>(m_localSongs.size()) - 1)];

    // Always present the Joy-Con Calibration / Pre-Flight check page before gameplay starts
    if (requireCalibrationCheck) {
        m_pendingLaunch = true;
        m_calReturnTo   = (m_screen == AppScreen::EnchorBrowser) ? AppScreen::EnchorBrowser : AppScreen::SongSelect;
        m_calStarted    = false;
        m_screen        = AppScreen::Calibration;
        return;
    }

    beginGameplayNow();
}

void Game::adaptChartForHandMode() {
    auto& notes = m_activeMap.notes;
    if (notes.empty()) return;

    std::sort(notes.begin(), notes.end(),
              [](const BeatNote& a, const BeatNote& b) { return a.timeSec < b.timeSec; });

    std::vector<BeatNote> adapted;
    adapted.reserve(notes.size());

    int chordCounter = 0;
    int singleCounter = 0;

    for (size_t i = 0; i < notes.size(); ++i) {
        BeatNote cur = notes[i];
        if (cur.shape == BlockShape::Mine) {
            adapted.push_back(cur);
            continue;
        }

        // Pair simultaneous notes (within 25ms) into Dual-Hand Purple targets or Flux Rod Tether bars
        if (i + 1 < notes.size() &&
            notes[i + 1].shape != BlockShape::Mine &&
            std::fabs(notes[i + 1].timeSec - cur.timeSec) <= 0.025f &&
            notes[i + 1].side != cur.side) {

            const BeatNote& nxt = notes[i + 1];
            chordCounter++;

            BeatNote merged = cur;
            merged.direction = CutDirection::Any;
            merged.angleDeg  = 0.0f;

            if (cur.shape == BlockShape::WideBar || nxt.shape == BlockShape::WideBar || (chordCounter % 3 == 0)) {
                // Horizontal Flux Rod bar: slice using the crackling Flux Tether beam between both hands
                merged.shape            = BlockShape::WideBar;
                merged.isDualHandTarget = false;
                merged.lane             = (chordCounter % 2 == 0) ? 1 : 2;
                merged.row              = std::clamp((cur.row + nxt.row) / 2, 0, 2);
            } else {
                // Purple Dual-Hand Smash target: punch with both glowing fists together
                merged.shape            = BlockShape::Diamond;
                merged.isDualHandTarget = true;
                merged.lane             = std::clamp((cur.lane + nxt.lane) / 2, 1, 2);
                merged.row              = std::clamp((cur.row + nxt.row) / 2, 0, 2);
            }

            adapted.push_back(merged);
            ++i; // Consume paired note
            continue;
        }

        // Single punch target (or occasional Flux Rod bar for continuous tether rhythm)
        singleCounter++;
        cur.direction        = CutDirection::Any;
        cur.angleDeg         = 0.0f;
        cur.isDualHandTarget = false;
        if (cur.shape == BlockShape::WideBar || (singleCounter % 10 == 0)) {
            cur.shape = BlockShape::WideBar;
            cur.lane  = (singleCounter % 20 == 0) ? 2 : 1;
        } else {
            cur.shape = BlockShape::Cube;
        }
        adapted.push_back(cur);
    }

    notes = std::move(adapted);
}

void Game::beginGameplayNow() {
    stopEnchorPreview();
    m_halves.clear();
    m_sparks.clear();
    m_popups.clear();
    m_score        = ScoreState{};
    m_songFailed   = false;
    m_drumFlashVis = 0.0f;

    bool loaded = false;
    if (m_activeSong.builtinIdx >= 0) {
        m_activeMap = generateBuiltinBeatmap(m_activeSong.builtinIdx, m_difficulty);
        m_audio.startBuiltinTrack(m_activeSong.builtinIdx, m_activeMap.bpm, m_activeMap.durationSec);
        loaded = true;
    } else if (!m_activeSong.sngPath.empty()) {
        std::vector<AudioStemData> stems;
        if (loadBeatmapFromSng(m_activeSong.sngPath, m_difficulty, m_activeMap, stems)) {
            if (!stems.empty() && m_audio.startExternalAudioStems(stems)) {
                loaded = true;
            } else {
                m_audio.startBuiltinTrack(0, m_activeMap.bpm, m_activeMap.durationSec);
                loaded = true;
            }
        }
    }

    if (!loaded) {
        m_activeMap = generateBuiltinBeatmap(0, m_difficulty);
        m_audio.startBuiltinTrack(0, m_activeMap.bpm, m_activeMap.durationSec);
    }

    if (m_settings.playStyle == PlayStyle::HandModeBeta) {
        adaptChartForHandMode();
    }

    m_score.totalNotes = static_cast<int>(m_activeMap.notes.size());
    m_screen = AppScreen::Gameplay;
}

//-----------------------------------------------------------------------------
// Update Logic
//-----------------------------------------------------------------------------

void Game::updateAppletWarning(float dt) {
    (void)dt;
    if (m_input.pressed(HidNpadButton_Y)) {
        m_settings.language = (m_settings.language == Language::English) ? Language::Indonesian : Language::English;
        saveSettings(m_settings);
        m_audio.playSfx(SfxType::MenuMove);
    }
    if (m_input.pressed(HidNpadButton_A) || m_input.pressed(HidNpadButton_B) || m_input.pressed(HidNpadButton_Plus)) {
        m_shouldExit = true;
    }
}

void Game::updateSafetyIntro(float dt) {
    m_safetyTimer += dt;
    if (m_input.pressed(HidNpadButton_Y)) {
        m_settings.language = (m_settings.language == Language::English) ? Language::Indonesian : Language::English;
        saveSettings(m_settings);
        m_audio.playSfx(SfxType::MenuMove);
    }
    if (m_safetyTimer >= 0.30f &&
        (m_input.pressed(HidNpadButton_A) || m_input.pressed(HidNpadButton_Plus))) {
        m_audio.playSfx(SfxType::MenuConfirm);
        m_screen = AppScreen::MainMenu;
    }
}

void Game::updateMainMenu(float dt) {
    (void)dt;
    constexpr int kMenuCount = 7;
    if (m_input.pressed(HidNpadButton_AnyUp)) {
        m_menuIdx = (m_menuIdx + kMenuCount - 1) % kMenuCount;
        m_audio.playSfx(SfxType::MenuMove);
    } else if (m_input.pressed(HidNpadButton_AnyDown)) {
        m_menuIdx = (m_menuIdx + 1) % kMenuCount;
        m_audio.playSfx(SfxType::MenuMove);
    } else if (m_input.pressed(HidNpadButton_Y)) {
        m_settings.language = (m_settings.language == Language::English) ? Language::Indonesian : Language::English;
        saveSettings(m_settings);
        m_audio.playSfx(SfxType::MenuMove);
    } else if (m_input.pressed(HidNpadButton_A)) {
        m_audio.playSfx(SfxType::MenuConfirm);
        switch (m_menuIdx) {
            case 0:
                refreshLocalSongs();
                m_screen = AppScreen::SongSelect;
                break;
            case 1:
                m_screen = AppScreen::EnchorBrowser;
                if (!m_enchorLoaded && !m_enchor.isBusy()) {
                    m_enchorLoaded = true;
                    m_enchor.searchAsync(m_enchorQuery, m_enchorPage);
                }
                break;
            case 2:
                m_themeIdx = static_cast<int>(m_settings.theme);
                m_screen   = AppScreen::ThemeSelect;
                break;
            case 3:
                m_pendingLaunch = false;
                m_calReturnTo   = AppScreen::MainMenu;
                m_calStarted    = false;
                m_screen        = AppScreen::Calibration;
                break;
            case 4:
                m_screen = AppScreen::Settings;
                break;
            case 5:
                m_screen = AppScreen::About;
                break;
            case 6:
                m_shouldExit = true;
                break;
        }
    } else if (m_input.pressed(HidNpadButton_Plus)) {
        m_shouldExit = true;
    }
}

bool Game::deleteSelectedLocalSong() {
    if (m_localSongs.empty()) return false;
    int idx = std::clamp(m_songIdx, 0, static_cast<int>(m_localSongs.size()) - 1);
    const SongEntry song = m_localSongs[idx];

    if (song.builtinIdx >= 0 || song.sngPath.empty()) return false;

    // Defense-in-depth: only allow deleting .sng files inside the songs directory
    const std::string prefix = m_enchor.getSongsDirectory() + "/";
    if (song.sngPath.rfind(prefix, 0) != 0) return false;
    if (song.sngPath.size() < 5 || song.sngPath.compare(song.sngPath.size() - 4, 4, ".sng") != 0) return false;
    if (song.sngPath.find("..") != std::string::npos) return false;

    bool removed = (std::remove(song.sngPath.c_str()) == 0);
    std::string partPath = song.sngPath + ".part";
    std::remove(partPath.c_str());

    if (removed) {
        m_enchor.markNotDownloaded(song.id);
        refreshLocalSongs();
        if (m_songIdx >= static_cast<int>(m_localSongs.size()) && !m_localSongs.empty()) {
            m_songIdx = static_cast<int>(m_localSongs.size()) - 1;
        }
        ensureValidDifficultyForSelected();
        m_songToastText  = std::string(L("DELETED: ", "DIHAPUS: ")) + truncateText(song.title, 28);
        m_songToastTimer = 2.6f;
        return true;
    }

    m_songToastText  = L("FAILED TO DELETE FILE.", "GAGAL MENGHAPUS FILE.");
    m_songToastTimer = 2.6f;
    return false;
}

void Game::updateSongSelect(float dt) {
    if (m_songToastTimer > 0.0f) {
        m_songToastTimer = std::max(0.0f, m_songToastTimer - dt);
    }

    int count = static_cast<int>(m_localSongs.size());

    // Delete Confirmation Modal active
    if (m_confirmDeleteSong) {
        if (m_input.pressed(HidNpadButton_A)) {
            m_confirmDeleteSong = false;
            if (deleteSelectedLocalSong()) {
                m_audio.playSfx(SfxType::CalibrateDone);
            } else {
                m_audio.playSfx(SfxType::SaberMiss);
            }
        } else if (m_input.pressed(HidNpadButton_B) || m_input.pressed(HidNpadButton_Minus)) {
            m_confirmDeleteSong = false;
            m_audio.playSfx(SfxType::MenuMove);
        }
        return;
    }

    if (count > 0) {
        if (m_input.pressed(HidNpadButton_AnyUp)) {
            m_songIdx = (m_songIdx + count - 1) % count;
            ensureValidDifficultyForSelected();
            m_audio.playSfx(SfxType::MenuMove);
        } else if (m_input.pressed(HidNpadButton_AnyDown)) {
            m_songIdx = (m_songIdx + 1) % count;
            ensureValidDifficultyForSelected();
            m_audio.playSfx(SfxType::MenuMove);
        }
    }

    if (m_input.pressed(HidNpadButton_AnyLeft) || m_input.pressed(HidNpadButton_L)) {
        cycleDifficultyForSelected(-1);
        m_audio.playSfx(SfxType::MenuMove);
    } else if (m_input.pressed(HidNpadButton_AnyRight) || m_input.pressed(HidNpadButton_R)) {
        cycleDifficultyForSelected(1);
        m_audio.playSfx(SfxType::MenuMove);
    }

    if (m_input.pressed(HidNpadButton_Y)) {
        m_settings.playStyle = (m_settings.playStyle == PlayStyle::SaberMode)
                                   ? PlayStyle::HandModeBeta
                                   : PlayStyle::SaberMode;
        saveSettings(m_settings);
        m_audio.playSfx(SfxType::MenuMove);
    }

    if ((m_input.pressed(HidNpadButton_Minus) || m_input.pressed(HidNpadButton_ZL)) && count > 0) {
        const auto& selSong = m_localSongs[std::clamp(m_songIdx, 0, count - 1)];
        if (selSong.builtinIdx < 0 && !selSong.sngPath.empty()) {
            m_confirmDeleteSong = true;
            m_audio.playSfx(SfxType::MenuMove);
        } else {
            m_songToastText  = L("BUILT-IN TRACKS CANNOT BE DELETED.", "LAGU BAWAAN TIDAK BISA DIHAPUS.");
            m_songToastTimer = 2.2f;
            m_audio.playSfx(SfxType::SaberMiss);
        }
        return;
    }

    if (m_input.pressed(HidNpadButton_A) && count > 0) {
        m_audio.playSfx(SfxType::MenuConfirm);
        startSelectedSong(true);
    } else if (m_input.pressed(HidNpadButton_X)) {
        m_audio.playSfx(SfxType::MenuConfirm);
        m_pendingLaunch = false;
        m_calReturnTo   = AppScreen::SongSelect;
        m_calStarted    = false;
        m_screen        = AppScreen::Calibration;
    } else if (m_input.pressed(HidNpadButton_B)) {
        m_confirmDeleteSong = false;
        m_audio.playSfx(SfxType::MenuMove);
        m_screen = AppScreen::MainMenu;
    }
}

void Game::updateEnchorBrowser(float dt) {
    (void)dt;
    if (!m_previewingMd5.empty() && !m_audio.isPlaying() && !m_enchor.isPreviewLoading()) {
        m_previewingMd5.clear();
        m_previewingName.clear();
    }

    auto results = m_enchor.getResults();
    int count = static_cast<int>(results.size());
    if (m_enchorIdx >= count && count > 0) m_enchorIdx = count - 1;

    if (count > 0) {
        if (m_input.pressed(HidNpadButton_AnyUp)) {
            m_enchorIdx = (m_enchorIdx + count - 1) % count;
            m_audio.playSfx(SfxType::MenuMove);
        } else if (m_input.pressed(HidNpadButton_AnyDown)) {
            m_enchorIdx = (m_enchorIdx + 1) % count;
            m_audio.playSfx(SfxType::MenuMove);
        }
    }

    // [X] Play / Stop Song Preview directly from Enchor.us before downloading!
    if (m_input.pressed(HidNpadButton_X) && count > 0 && !m_enchor.isBusy() && !m_enchor.isPreviewLoading()) {
        const auto& chosen = results[m_enchorIdx];
        if (!m_previewingMd5.empty() && m_previewingMd5 == chosen.md5 && m_audio.isPlaying()) {
            stopEnchorPreview();
            m_audio.playSfx(SfxType::MenuMove);
        } else {
            stopEnchorPreview();
            m_previewingMd5  = chosen.md5;
            m_previewingName = chosen.name;
            m_audio.playSfx(SfxType::MenuConfirm);
            m_enchor.previewAsync(chosen);
        }
    }

    if (m_input.pressed(HidNpadButton_Y) && !m_enchor.isBusy()) {
        stopEnchorPreview();
        std::string typed;
        if (m_input.showKeyboard(L("Search Enchor.us Songs / Artists", "Cari Lagu / Artis di Enchor.us"), m_enchorQuery, typed)) {
            m_enchorQuery = typed;
            m_enchorPage  = 1;
            m_enchorIdx   = 0;
            m_enchor.searchAsync(m_enchorQuery, m_enchorPage);
        }
    }

    int totalPages = std::max(1, m_enchor.getTotalPages());
    if ((m_input.pressed(HidNpadButton_R) || m_input.pressed(HidNpadButton_AnyRight)) &&
        m_enchorPage < totalPages && !m_enchor.isBusy()) {
        stopEnchorPreview();
        m_enchorPage++;
        m_enchorIdx = 0;
        m_audio.playSfx(SfxType::MenuMove);
        m_enchor.searchAsync(m_enchorQuery, m_enchorPage);
    } else if ((m_input.pressed(HidNpadButton_L) || m_input.pressed(HidNpadButton_AnyLeft)) &&
               m_enchorPage > 1 && !m_enchor.isBusy()) {
        stopEnchorPreview();
        m_enchorPage--;
        m_enchorIdx = 0;
        m_audio.playSfx(SfxType::MenuMove);
        m_enchor.searchAsync(m_enchorQuery, m_enchorPage);
    }

    if (m_input.pressed(HidNpadButton_A) && count > 0 && !m_enchor.isBusy()) {
        stopEnchorPreview();
        const auto& chosen = results[m_enchorIdx];
        if (chosen.downloaded) {
            m_audio.playSfx(SfxType::MenuConfirm);
            refreshLocalSongs();
            for (size_t i = 0; i < m_localSongs.size(); ++i) {
                if (m_localSongs[i].id == chosen.md5) {
                    m_songIdx = static_cast<int>(i);
                    break;
                }
            }
            ensureValidDifficultyForSelected();
            startSelectedSong(true);
        } else {
            m_audio.playSfx(SfxType::MenuConfirm);
            m_enchor.downloadAsync(chosen);
        }
    }

    if (m_input.pressed(HidNpadButton_B)) {
        stopEnchorPreview();
        m_audio.playSfx(SfxType::MenuMove);
        m_screen = AppScreen::MainMenu;
    }
}

void Game::updateThemeSelect(float dt) {
    (void)dt;
    constexpr int kThemeCount = static_cast<int>(StageTheme::Count);
    bool changed = false;

    if (m_input.pressed(HidNpadButton_AnyLeft) || m_input.pressed(HidNpadButton_L)) {
        m_themeIdx = (m_themeIdx + kThemeCount - 1) % kThemeCount;
        changed = true;
    } else if (m_input.pressed(HidNpadButton_AnyRight) || m_input.pressed(HidNpadButton_R)) {
        m_themeIdx = (m_themeIdx + 1) % kThemeCount;
        changed = true;
    } else if (m_input.pressed(HidNpadButton_AnyUp) || m_input.pressed(HidNpadButton_AnyDown)) {
        // Jump cleanly between Row 1 (3 Dark Themes) and Row 2 (3 Bright Themes)
        m_themeIdx = (m_themeIdx + 3) % kThemeCount;
        changed = true;
    }

    if (changed) {
        m_settings.theme = static_cast<StageTheme>(m_themeIdx);
        saveSettings(m_settings);
        m_audio.playSfx(SfxType::MenuMove);
    }

    if (m_input.pressed(HidNpadButton_A) || m_input.pressed(HidNpadButton_B)) {
        saveSettings(m_settings);
        m_audio.playSfx(SfxType::MenuConfirm);
        m_screen = AppScreen::MainMenu;
    }
}

void Game::updateCalibration(float dt) {
    if (m_input.pressed(HidNpadButton_B)) {
        m_calStarted    = false;
        m_pendingLaunch = false;
        m_audio.playSfx(SfxType::MenuMove);
        m_screen = m_calReturnTo;
        return;
    }

    const bool isAttached = (m_input.getControlMode() == ControlMode::DualAnalog);

    if (!m_calStarted) {
        if (m_input.pressed(HidNpadButton_A)) {
            if (isAttached) {
                // Attached mode: continue directly into gameplay (or return if opened from menu)
                m_audio.playSfx(SfxType::MenuConfirm);
                if (m_pendingLaunch) {
                    m_pendingLaunch = false;
                    beginGameplayNow();
                } else {
                    m_screen = m_calReturnTo;
                }
            } else {
                // Detached Joy-Con mode: run precision gyroscope + zero-orientation lock
                m_calStarted   = true;
                m_calTickTimer = 0.0f;
                m_input.beginCalibration();
                m_audio.playSfx(SfxType::CalibrateTick);
            }
        } else if (m_input.pressed(HidNpadButton_X)) {
            m_input.recenterNow();
            m_audio.playSfx(SfxType::CalibrateDone);
            if (m_pendingLaunch) {
                m_pendingLaunch = false;
                beginGameplayNow();
            } else {
                m_screen = m_calReturnTo;
            }
        }
    } else {
        m_calTickTimer += dt;
        if (m_calTickTimer >= 0.22f) {
            m_calTickTimer = 0.0f;
            m_audio.playSfx(SfxType::CalibrateTick);
        }

        if (m_input.updateCalibration(dt)) {
            m_calStarted = false;
            m_audio.playSfx(SfxType::CalibrateDone);
            if (m_pendingLaunch) {
                m_pendingLaunch = false;
                beginGameplayNow();
            } else {
                m_screen = m_calReturnTo;
            }
        }
    }
}

void Game::updateGameplay(float dt) {
    if (m_input.pressed(HidNpadButton_Plus)) {
        m_audio.setPaused(true);
        m_pauseIdx = 0;
        m_screen   = AppScreen::Pause;
        return;
    }

    // Smooth visual follower for Drum Side Flash Lights so kick transients stay punchy & visible
    float rawDrum = m_audio.getDrumEnergy();
    if (rawDrum > m_drumFlashVis) {
        m_drumFlashVis = rawDrum;
    } else {
        m_drumFlashVis = std::max(0.0f, m_drumFlashVis - dt * 2.4f);
    }

    float songTime = m_audio.getSongTimeSec() + (m_settings.audioOffsetMs * 0.001f);

    if (m_settings.playStyle == PlayStyle::HandModeBeta) {
        checkHandModeHits(songTime, dt);
    } else {
        checkSaberHits(m_input.getLeftSaber(),  SaberSide::Left,  songTime);
        checkSaberHits(m_input.getRightSaber(), SaberSide::Right, songTime);
    }

    for (auto& n : m_activeMap.notes) {
        if (n.hit || n.missed) continue;
        if (songTime - n.timeSec > 0.19f) {
            n.missed = true;
            if (n.shape != BlockShape::Mine) {
                m_score.misses++;
                m_score.combo      = 0;
                m_score.multiplier = 1;
                m_score.health     = std::max(0.0f, m_score.health - 0.08f);
                m_audio.playSfx(SfxType::SaberMiss);
                addPopup(L("MISS", "LUPUT"), palette::Magenta, n.lane, n.row);
            }
        }
    }

    updateEffects(dt);

    // Only fail the song if Fail Mode is explicitly enabled (default OFF)
    if (m_settings.failMode && m_score.health <= 0.001f) {
        m_songFailed = true;
        m_audio.stopTrack();
        m_screen = AppScreen::Results;
        return;
    }

    if (!m_audio.isPlaying() || songTime >= m_activeMap.durationSec) {
        m_audio.stopTrack();
        m_screen = AppScreen::Results;
    }
}

void Game::checkSaberHits(const SaberPose& saber, SaberSide side, float songTime) {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);

    for (auto& n : m_activeMap.notes) {
        if (n.hit || n.missed) continue;

        float dt = n.timeSec - songTime;
        if (dt > 0.16f || dt < -0.16f) continue;

        float z = -dt * m_settings.noteSpeed;
        glm::vec3 notePos = Renderer::noteWorldPosition(n.lane, n.row, z);

        float distSq = segmentPointDistSq(saber.hiltPos, saber.tipPos, notePos);
        float hitRadius = (n.shape == BlockShape::WideBar) ? 0.56f : 0.48f;
        if (distSq > hitRadius * hitRadius) continue;

        if (n.shape == BlockShape::Mine) {
            n.hit = true;
            m_score.combo = 0;
            m_score.multiplier = 1;
            m_score.health = std::max(0.0f, m_score.health - 0.15f);
            m_audio.playSfx(SfxType::SaberMiss);
            m_input.pulseRumble(side, 0.8f, m_settings.hapticFeedback);
            addPopup(L("MINE!", "RANJAU!"), glm::vec3(1.0f, 0.3f, 0.0f), n.lane, n.row);
            continue;
        }

        if (n.side != side) continue;

        float minSpeed = (m_input.getControlMode() == ControlMode::JoyConMotion) ? 1.05f : 0.42f;
        if (saber.swingSpeed < minSpeed && std::fabs(dt) > 0.08f) continue;

        n.hit = true;

        bool angleOk = true;
        if (n.direction != CutDirection::Any && saber.swingSpeed > 0.35f) {
            glm::vec2 cutDir = cutDirectionVector(n.direction);
            glm::vec2 swing2D = glm::normalize(glm::vec2(saber.tipVelocity.x, saber.tipVelocity.y));
            float alignment = glm::dot(swing2D, cutDir);
            angleOk = (alignment >= 0.30f);
        }

        glm::vec3 col = (side == SaberSide::Left) ? spec.leftColor : spec.rightColor;
        spawnSliceVfx(notePos, saber.tipVelocity, col);
        m_input.pulseRumble(side, angleOk ? 0.58f : 0.25f, m_settings.hapticFeedback);

        if (angleOk) {
            m_score.combo++;
            if (m_score.combo > m_score.maxCombo) m_score.maxCombo = m_score.combo;
            m_score.multiplier = std::min(8, 1 + m_score.combo / 8);

            float timingErr = std::fabs(dt);
            if (timingErr <= 0.075f) {
                m_score.perfectHits++;
                m_score.score += 115 * m_score.multiplier;
                m_score.accuracySum += 1.0f;
                addPopup(L("PERFECT +115", "SEMPURNA +115"), palette::NeonGreen, n.lane, n.row);
            } else {
                m_score.goodHits++;
                m_score.score += 80 * m_score.multiplier;
                m_score.accuracySum += 0.78f;
                addPopup(L("GOOD +80", "BAGUS +80"), palette::ElectricYel, n.lane, n.row);
            }
            m_score.health = std::min(1.0f, m_score.health + 0.04f);
            if (m_settings.sliceSfxEnabled) {
                m_audio.playSfx(SfxType::SaberSlice);
            }
        } else {
            m_score.badAngleHits++;
            m_score.score += 25;
            m_score.accuracySum += 0.30f;
            m_score.combo = 0;
            m_score.multiplier = 1;
            m_audio.playSfx(SfxType::SaberMiss);
            addPopup(L("WRONG ANGLE", "ARAH SALAH"), palette::Magenta, n.lane, n.row);
        }
    }
}

void Game::checkHandModeHits(float songTime, float dt) {
    const ThemeSpec spec  = getThemeSpec(m_settings.theme);
    const SaberPose& left  = m_input.getLeftSaber();
    const SaberPose& right = m_input.getRightSaber();

    // Jolt Surge (2X Multiplier): squeeze ZL or ZR when charged >= 30%
    if (!m_score.joltActive && m_score.joltEnergy >= 0.30f && m_input.isJoltSqueezed()) {
        m_score.joltActive = true;
        m_audio.playSfx(SfxType::JoltActivate);
        m_input.pulseRumble(SaberSide::Left,  0.75f, m_settings.hapticFeedback);
        m_input.pulseRumble(SaberSide::Right, 0.75f, m_settings.hapticFeedback);
        addPopup(L("JOLT SURGE 2X!", "JOLT SURGE 2X!"), palette::ElectricYel, 1, 2);
    }

    if (m_score.joltActive) {
        m_score.joltEnergy -= dt * 0.25f;
        if (m_score.joltEnergy <= 0.0f) {
            m_score.joltEnergy = 0.0f;
            m_score.joltActive = false;
        }
    }

    const int joltMul = m_score.joltActive ? 2 : 1;

    for (auto& n : m_activeMap.notes) {
        if (n.hit || n.missed) continue;

        float timeDelta = n.timeSec - songTime;
        if (timeDelta > 0.17f || timeDelta < -0.17f) continue;

        float z = -timeDelta * m_settings.noteSpeed;
        glm::vec3 notePos = Renderer::noteWorldPosition(n.lane, n.row, z);

        // 1. Mine hazard avoidance
        if (n.shape == BlockShape::Mine) {
            float dL = glm::length(left.handPos  - notePos);
            float dR = glm::length(right.handPos - notePos);
            if (dL < 0.42f || dR < 0.42f) {
                n.hit = true;
                m_score.combo      = 0;
                m_score.multiplier = 1;
                m_score.health     = std::max(0.0f, m_score.health - 0.15f);
                m_audio.playSfx(SfxType::SaberMiss);
                m_input.pulseRumble(dL < dR ? SaberSide::Left : SaberSide::Right, 0.8f, m_settings.hapticFeedback);
                addPopup(L("MINE!", "RANJAU!"), glm::vec3(1.0f, 0.3f, 0.0f), n.lane, n.row);
            }
            continue;
        }

        // 2. Flux Rod Bar: sliced by the glowing Flux Tether beam stretched between both hands
        if (n.shape == BlockShape::WideBar) {
            float handSpan = glm::length(right.handPos - left.handPos);
            float tetherDistSq = segmentPointDistSq(left.handPos, right.handPos, notePos);
            if (handSpan >= 0.35f && tetherDistSq <= 0.62f * 0.62f) {
                n.hit = true;
                m_score.combo++;
                if (m_score.combo > m_score.maxCombo) m_score.maxCombo = m_score.combo;
                m_score.multiplier = std::min(8, 1 + m_score.combo / 8);

                int pts = 130 * m_score.multiplier * joltMul;
                m_score.score += pts;
                m_score.perfectHits++;
                m_score.accuracySum += 1.0f;
                m_score.health = std::min(1.0f, m_score.health + 0.05f);
                if (!m_score.joltActive) {
                    m_score.joltEnergy = std::min(1.0f, m_score.joltEnergy + 0.10f);
                }

                glm::vec3 avgVel = (left.handVelocity + right.handVelocity) * 0.5f;
                spawnSliceVfx(notePos, avgVel, palette::ElectricYel);
                m_input.pulseRumble(SaberSide::Left,  0.55f, m_settings.hapticFeedback);
                m_input.pulseRumble(SaberSide::Right, 0.55f, m_settings.hapticFeedback);
                if (m_settings.sliceSfxEnabled) m_audio.playSfx(SfxType::SaberSlice);
                addPopup(L("FLUX TETHER!", "TETHER FLUX!"), palette::ElectricYel, n.lane, n.row);
            }
            continue;
        }

        // 3. Purple Dual-Hand Target: punch with both Cyber Fists together
        if (n.isDualHandTarget) {
            float dL = glm::length(left.handPos  - notePos);
            float dR = glm::length(right.handPos - notePos);
            bool bothClose = (dL <= 0.85f && dR <= 0.85f);
            bool directSmash = (std::min(dL, dR) <= 0.52f && (dL + dR) <= 1.65f);
            if (bothClose || directSmash) {
                n.hit = true;
                m_score.combo++;
                if (m_score.combo > m_score.maxCombo) m_score.maxCombo = m_score.combo;
                m_score.multiplier = std::min(8, 1 + m_score.combo / 8);

                int pts = 140 * m_score.multiplier * joltMul;
                m_score.score += pts;
                m_score.perfectHits++;
                m_score.accuracySum += 1.0f;
                m_score.health = std::min(1.0f, m_score.health + 0.05f);
                if (!m_score.joltActive) {
                    m_score.joltEnergy = std::min(1.0f, m_score.joltEnergy + 0.12f);
                }

                glm::vec3 avgVel = (left.handVelocity + right.handVelocity) * 0.5f;
                spawnSliceVfx(notePos, avgVel, palette::FluxViolet);
                m_input.pulseRumble(SaberSide::Left,  0.65f, m_settings.hapticFeedback);
                m_input.pulseRumble(SaberSide::Right, 0.65f, m_settings.hapticFeedback);
                if (m_settings.sliceSfxEnabled) m_audio.playSfx(SfxType::SaberSlice);
                addPopup(L("DUAL SMASH!", "HANTAMAN GANDA!"), palette::FluxViolet, n.lane, n.row);
            }
            continue;
        }

        // 4. Single Left / Right Cyber Fist Punch Target
        const SaberPose& hand = (n.side == SaberSide::Left) ? left : right;
        float dist = glm::length(hand.handPos - notePos);
        if (dist <= 0.60f) {
            n.hit = true;
            m_score.combo++;
            if (m_score.combo > m_score.maxCombo) m_score.maxCombo = m_score.combo;
            m_score.multiplier = std::min(8, 1 + m_score.combo / 8);

            float timingErr = std::fabs(timeDelta);
            glm::vec3 col = (n.side == SaberSide::Left) ? spec.leftColor : spec.rightColor;
            spawnSliceVfx(notePos, hand.handVelocity, m_score.joltActive ? palette::ElectricYel : col);
            m_input.pulseRumble(n.side, 0.55f, m_settings.hapticFeedback);

            if (timingErr <= 0.085f) {
                m_score.perfectHits++;
                m_score.score += 115 * m_score.multiplier * joltMul;
                m_score.accuracySum += 1.0f;
                addPopup(L("PUNCH +115", "PUKULAN +115"), palette::NeonGreen, n.lane, n.row);
            } else {
                m_score.goodHits++;
                m_score.score += 80 * m_score.multiplier * joltMul;
                m_score.accuracySum += 0.80f;
                addPopup(L("HIT +80", "KENA +80"), palette::ElectricYel, n.lane, n.row);
            }

            m_score.health = std::min(1.0f, m_score.health + 0.04f);
            if (!m_score.joltActive) {
                m_score.joltEnergy = std::min(1.0f, m_score.joltEnergy + 0.07f);
            }
            if (m_settings.sliceSfxEnabled) m_audio.playSfx(SfxType::SaberSlice);
        }
    }
}

void Game::spawnSliceVfx(const glm::vec3& pos, const glm::vec3& vel, const glm::vec3& color) {
    glm::vec2 swing2D(vel.x, vel.y);
    glm::vec2 perp = (glm::length(swing2D) > 0.1f)
                         ? glm::normalize(glm::vec2(-swing2D.y, swing2D.x))
                         : glm::vec2(1.0f, 0.0f);

    for (int s = -1; s <= 1; s += 2) {
        SlicedHalf h{};
        h.pos     = pos + glm::vec3(perp.x * 0.12f * s, perp.y * 0.12f * s, 0.0f);
        h.vel     = glm::vec3(perp.x * 2.3f * s, perp.y * 1.9f * s + 1.25f, -2.6f);
        h.rot     = glm::vec3(0.0f);
        h.rotVel  = glm::vec3(4.5f * s, 6.2f * s, 5.0f * s);
        h.color   = color;
        h.life    = 0.65f;
        h.maxLife = 0.65f;
        m_halves.push_back(h);
    }

    for (int i = 0; i < 16; ++i) {
        float a   = static_cast<float>(i) * (6.2831853f / 16.0f) + m_timeSec * 3.0f;
        float spd = 2.9f + static_cast<float>(i % 4) * 1.4f;
        SparkParticle sp{};
        sp.pos     = pos;
        sp.vel     = glm::vec3(std::cos(a) * spd, std::sin(a) * spd + 0.8f, -1.5f + static_cast<float>(i % 3));
        sp.color   = (i % 3 == 0) ? palette::White : color;
        sp.life    = 0.40f;
        sp.maxLife = 0.40f;
        m_sparks.push_back(sp);
    }
}

void Game::addPopup(const std::string& text, const glm::vec3& color, int lane, int row) {
    FloatingPopup p{};
    p.text      = text;
    p.color     = color;
    p.screenPos = glm::vec2(390.0f + static_cast<float>(lane) * 165.0f,
                            460.0f - static_cast<float>(row) * 95.0f);
    p.life      = 0.65f;
    p.maxLife   = 0.65f;
    m_popups.push_back(p);
    if (m_popups.size() > 8) m_popups.erase(m_popups.begin());
}

void Game::updateEffects(float dt) {
    for (auto& h : m_halves) {
        h.pos += h.vel * dt;
        h.vel.y -= 9.5f * dt;
        h.rot += h.rotVel * dt;
        h.life -= dt;
    }
    m_halves.erase(std::remove_if(m_halves.begin(), m_halves.end(),
                                  [](const SlicedHalf& h) { return h.life <= 0.0f; }),
                   m_halves.end());

    for (auto& sp : m_sparks) {
        sp.pos += sp.vel * dt;
        sp.vel.y -= 6.0f * dt;
        sp.life -= dt;
    }
    m_sparks.erase(std::remove_if(m_sparks.begin(), m_sparks.end(),
                                  [](const SparkParticle& s) { return s.life <= 0.0f; }),
                   m_sparks.end());

    for (auto& p : m_popups) {
        p.screenPos.y -= 55.0f * dt;
        p.life -= dt;
    }
    m_popups.erase(std::remove_if(m_popups.begin(), m_popups.end(),
                                  [](const FloatingPopup& p) { return p.life <= 0.0f; }),
                   m_popups.end());
}

void Game::updatePause(float dt) {
    (void)dt;
    constexpr int kCount = 4;
    if (m_input.pressed(HidNpadButton_AnyUp)) {
        m_pauseIdx = (m_pauseIdx + kCount - 1) % kCount;
        m_audio.playSfx(SfxType::MenuMove);
    } else if (m_input.pressed(HidNpadButton_AnyDown)) {
        m_pauseIdx = (m_pauseIdx + 1) % kCount;
        m_audio.playSfx(SfxType::MenuMove);
    } else if (m_input.pressed(HidNpadButton_B) || m_input.pressed(HidNpadButton_Plus)) {
        m_audio.setPaused(false);
        m_screen = AppScreen::Gameplay;
    } else if (m_input.pressed(HidNpadButton_A)) {
        m_audio.playSfx(SfxType::MenuConfirm);
        if (m_pauseIdx == 0) {
            m_audio.setPaused(false);
            m_screen = AppScreen::Gameplay;
        } else if (m_pauseIdx == 1) {
            beginGameplayNow();
        } else if (m_pauseIdx == 2) {
            m_pendingLaunch = false;
            m_calReturnTo   = AppScreen::Pause;
            m_calStarted    = false;
            m_screen        = AppScreen::Calibration;
        } else {
            m_audio.stopTrack();
            m_screen = AppScreen::SongSelect;
        }
    }
}

void Game::updateResults(float dt) {
    (void)dt;
    if (m_input.pressed(HidNpadButton_A)) {
        m_audio.playSfx(SfxType::MenuConfirm);
        startSelectedSong(true);
    } else if (m_input.pressed(HidNpadButton_B)) {
        m_audio.playSfx(SfxType::MenuMove);
        m_screen = AppScreen::SongSelect;
    }
}

void Game::updateSettings(float dt) {
    (void)dt;
    constexpr int kCount = 12;
    if (m_input.pressed(HidNpadButton_AnyUp)) {
        m_settingsIdx = (m_settingsIdx + kCount - 1) % kCount;
        m_audio.playSfx(SfxType::MenuMove);
    } else if (m_input.pressed(HidNpadButton_AnyDown)) {
        m_settingsIdx = (m_settingsIdx + 1) % kCount;
        m_audio.playSfx(SfxType::MenuMove);
    }

    int dir = 0;
    if (m_input.pressed(HidNpadButton_AnyLeft))  dir = -1;
    if (m_input.pressed(HidNpadButton_AnyRight) || m_input.pressed(HidNpadButton_A)) dir = 1;

    if (dir != 0) {
        m_audio.playSfx(SfxType::MenuMove);
        switch (m_settingsIdx) {
            case 0:
                m_settings.language = (m_settings.language == Language::English) ? Language::Indonesian : Language::English;
                break;
            case 1:
                m_settings.playStyle = (m_settings.playStyle == PlayStyle::SaberMode)
                                           ? PlayStyle::HandModeBeta
                                           : PlayStyle::SaberMode;
                break;
            case 2: {
                int n = static_cast<int>(StageTheme::Count);
                int cur = (static_cast<int>(m_settings.theme) + dir + n) % n;
                m_settings.theme = static_cast<StageTheme>(cur);
                m_themeIdx = cur;
                break;
            }
            case 3: {
                int n = static_cast<int>(VisualizerStyle::Count);
                int cur = (static_cast<int>(m_settings.visualizer) + dir + n) % n;
                m_settings.visualizer = static_cast<VisualizerStyle>(cur);
                break;
            }
            case 4:  m_settings.sideFlashLights   = !m_settings.sideFlashLights; break;
            case 5:  m_settings.sliceSfxEnabled   = !m_settings.sliceSfxEnabled; break;
            case 6:  m_settings.failMode          = !m_settings.failMode; break;
            case 7:  m_settings.motionSensitivity = std::clamp(m_settings.motionSensitivity + dir * 0.1f, 0.5f, 2.2f); break;
            case 8:  m_settings.analogSensitivity = std::clamp(m_settings.analogSensitivity + dir * 0.1f, 0.5f, 1.8f); break;
            case 9:  m_settings.noteSpeed         = std::clamp(m_settings.noteSpeed + dir * 1.0f, 10.0f, 26.0f); break;
            case 10: m_settings.audioOffsetMs     = std::clamp(m_settings.audioOffsetMs + dir * 10.0f, -150.0f, 150.0f); break;
            case 11: m_settings.hapticFeedback    = !m_settings.hapticFeedback; break;
        }
        saveSettings(m_settings);
    }

    if (m_input.pressed(HidNpadButton_B)) {
        saveSettings(m_settings);
        m_audio.playSfx(SfxType::MenuMove);
        m_screen = AppScreen::MainMenu;
    }
}

void Game::updateAbout(float dt) {
    (void)dt;
    if (m_input.pressed(HidNpadButton_Y)) {
        m_settings.language = (m_settings.language == Language::English) ? Language::Indonesian : Language::English;
        saveSettings(m_settings);
        m_audio.playSfx(SfxType::MenuMove);
    }
    if (m_input.pressed(HidNpadButton_B) || m_input.pressed(HidNpadButton_A)) {
        m_audio.playSfx(SfxType::MenuMove);
        m_screen = AppScreen::MainMenu;
    }
}

//-----------------------------------------------------------------------------
// Rendering
//-----------------------------------------------------------------------------

void Game::renderTopStatusBar() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    m_renderer.drawRect(0.0f, 0.0f, 1280.0f, 44.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    m_renderer.drawRect(0.0f, 43.0f, 1280.0f, 1.5f, glm::vec4(spec.leftColor, 0.65f));

    bool isMotion = (m_input.getControlMode() == ControlMode::JoyConMotion);
    std::string modeBadge = isMotion
        ? (m_input.isMotionCalibrated()
               ? L("DETACHED JOY-CON [CALIBRATED]",       "JOY-CON LEPAS [TERKALIBRASI]")
               : L("DETACHED JOY-CON [NEEDS CALIBRATION]", "JOY-CON LEPAS [PERLU KALIBRASI]"))
        : L("ATTACHED: DUAL ANALOG", "TERPASANG: DUA ANALOG");

    if (m_settings.playStyle == PlayStyle::HandModeBeta) {
        modeBadge += "  |  ";
        modeBadge += L("HAND MODE (BETA)", "MODE TANGAN (BETA)");
    }

    glm::vec3 badgeCol = isMotion
        ? (m_input.isMotionCalibrated() ? palette::NeonGreen : palette::ElectricYel)
        : spec.leftColor;
    if (m_settings.playStyle == PlayStyle::HandModeBeta) {
        badgeCol = palette::FluxViolet;
    }

    m_renderer.drawText(24.0f, 14.0f, 2.0f, modeBadge, glm::vec4(badgeCol, 1.0f), true);

    char rightInfo[80];
    std::snprintf(rightInfo, sizeof(rightInfo), "%s  |  %dP  |  %d FPS",
                  (m_settings.language == Language::Indonesian ? "ID" : "EN"),
                  m_renderer.getHeight(), static_cast<int>(std::round(m_fpsSmooth)));
    m_renderer.drawText(970.0f, 14.0f, 2.0f, rightInfo, glm::vec4(palette::White, 0.94f));
}

void Game::renderAppletWarning() {
    m_renderer.renderStage(m_timeSec, m_scrollDist, 0.15f, m_settings.theme);
    m_renderer.beginUI();

    m_renderer.drawRect(0.0f, 0.0f, 1280.0f, 720.0f, glm::vec4(0.02f, 0.02f, 0.05f, 0.78f));
    m_renderer.drawNeonPanel(145.0f, 105.0f, 990.0f, 510.0f, palette::Magenta, 0.94f);

    m_renderer.drawTextCentered(640.0f, 142.0f, 4.4f,
                                L("FULL MEMORY MODE REQUIRED", "BUTUH MODE FULL MEMORY"),
                                glm::vec4(palette::Magenta, 1.0f), true);

    m_renderer.drawTextCentered(640.0f, 210.0f, 2.3f,
                                L("SWITCHSABER CANNOT RUN IN APPLET MODE (ALBUM).",
                                  "SWITCHSABER TIDAK BISA JALAN DI APPLET MODE (ALBUM)."),
                                glm::vec4(palette::ElectricYel, 1.0f));

    m_renderer.drawTextCentered(640.0f, 250.0f, 2.0f,
                                L("FULL RAM IS NEEDED FOR 60 FPS 3D RENDERING & ENCHOR.US AUDIO.",
                                  "RAM PENUH DIPERLUKAN UNTUK 60 FPS 3D & AUDIO ENCHOR.US."),
                                glm::vec4(0.85f, 0.90f, 0.98f, 1.0f));

    m_renderer.drawNeonPanel(215.0f, 305.0f, 850.0f, 185.0f, palette::Cyan, 0.85f);
    m_renderer.drawText(248.0f, 332.0f, 2.2f,
                        L("HOW TO LAUNCH WITH FULL MEMORY:", "CARA MENJALANKAN DI FULL MEMORY:"),
                        glm::vec4(palette::Cyan, 1.0f), true);
    m_renderer.drawText(248.0f, 372.0f, 2.0f,
                        L("1. PRESS [B] OR [+] TO EXIT TO HOMEBREW MENU.",
                          "1. TEKAN [B] ATAU [+] UNTUK KELUAR KE HOMEBREW MENU."),
                        glm::vec4(palette::White, 1.0f));
    m_renderer.drawText(248.0f, 408.0f, 2.0f,
                        L("2. HOLD [R] WHILE OPENING ANY INSTALLED SWITCH GAME.",
                          "2. TAHAN TOMBOL [R] SAAT MEMBUKA GAME SWITCH APA SAJA."),
                        glm::vec4(palette::White, 1.0f));
    m_renderer.drawText(248.0f, 444.0f, 2.0f,
                        L("3. LAUNCH SWITCHSABER AGAIN FROM HOMEBREW MENU.",
                          "3. BUKA KEMBALI SWITCHSABER DARI HOMEBREW MENU."),
                        glm::vec4(palette::NeonGreen, 1.0f));

    m_renderer.drawTextCentered(640.0f, 540.0f, 2.3f,
                                L("[A / B / +] EXIT    |    [Y] SWITCH LANGUAGE (EN/ID)",
                                  "[A / B / +] KELUAR    |    [Y] GANTI BAHASA (EN/ID)"),
                                glm::vec4(palette::Cyan, 1.0f), true);

    m_renderer.endUI();
}

void Game::renderSafetyIntro() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    m_renderer.renderStage(m_timeSec, m_scrollDist, 0.16f, m_settings.theme);
    m_renderer.beginUI();

    m_renderer.drawRect(0.0f, 0.0f, 1280.0f, 720.0f, glm::vec4(0.02f, 0.025f, 0.06f, 0.78f));
    m_renderer.drawNeonPanel(115.0f, 64.0f, 1050.0f, 590.0f, palette::ElectricYel, 0.94f);

    // Warning header banner
    m_renderer.drawRect(145.0f, 92.0f, 990.0f, 54.0f, glm::vec4(1.00f, 0.78f, 0.12f, 0.18f));
    m_renderer.drawNeonBorder(145.0f, 92.0f, 990.0f, 54.0f, 2.0f, glm::vec4(palette::ElectricYel, 0.92f));
    m_renderer.drawTextCentered(640.0f, 107.0f, 3.4f,
                                L("! JOY-CON WRIST STRAP SAFETY NOTICE !",
                                  "! PERINGATAN KEAMANAN TALI JOY-CON !"),
                                glm::vec4(palette::ElectricYel, 1.0f), true);

    // Nintendo-style illustrated Left & Right Joy-Cons with wrist straps & tightener locks
    m_renderer.drawJoyConStrapDiagram(640.0f, 250.0f, m_timeSec);

    m_renderer.drawTextCentered(640.0f, 392.0f, 2.5f,
                                L("ATTACH BOTH JOY-CON WRIST STRAPS SECURELY BEFORE PLAYING.",
                                  "PASANG KEDUA TALI JOY-CON (STRAP) DENGAN ERAT SEBELUM BERMAIN."),
                                glm::vec4(palette::White, 1.0f), true);

    m_renderer.drawNeonPanel(175.0f, 434.0f, 930.0f, 118.0f, spec.leftColor, 0.85f);
    m_renderer.drawText(205.0f, 454.0f, 1.95f,
                        L("- SLIP THE WRIST STRAPS ONTO YOUR WRISTS AND TIGHTEN THE STRAP LOCK.",
                          "- MASUKKAN TALI KE PERGELANGAN TANGAN DAN KENCANGKAN PENGUNCINYA."),
                        glm::vec4(palette::NeonGreen, 0.98f));
    m_renderer.drawText(205.0f, 486.0f, 1.95f,
                        L("- HOLD JOY-CONS FIRMLY SO THEY DO NOT SLIP OUT WHILE SWINGING.",
                          "- PEGANG JOY-CON DENGAN KUAT AGAR TIDAK TERLEPAS SAAT MENGAYUN."),
                        glm::vec4(palette::White, 0.94f));
    m_renderer.drawText(205.0f, 518.0f, 1.95f,
                        L("- KEEP ENOUGH CLEAR SPACE FROM PEOPLE, OBJECTS, AND YOUR TV / SWITCH.",
                          "- PASTIKAN JARAK AMAN DARI ORANG, BARANG, DAN LAYAR TV / SWITCH."),
                        glm::vec4(0.86f, 0.91f, 0.98f, 0.94f));

    float pulse = 0.72f + 0.28f * std::sin(m_timeSec * 5.2f);
    m_renderer.drawNeonPanel(365.0f, 574.0f, 550.0f, 54.0f, palette::NeonGreen * pulse, 0.94f);
    m_renderer.drawTextCentered(640.0f, 592.0f, 2.5f,
                                L("PRESS [A] TO CONTINUE", "TEKAN [A] UNTUK LANJUT"),
                                glm::vec4(palette::White, 1.0f), true);

    m_renderer.drawText(955.0f, 608.0f, 1.8f, L("[Y] BAHASA ID", "[Y] ENGLISH"),
                        glm::vec4(spec.leftColor, 0.95f));

    m_renderer.endUI();
}

void Game::renderMainMenu() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    float beat = 0.25f + 0.20f * std::sin(m_timeSec * 4.4f);
    m_renderer.renderStage(m_timeSec, m_scrollDist, beat, m_settings.theme);
    m_renderer.renderMenuShowcaseSabers(m_timeSec, beat, m_settings.theme);

    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawTextCentered(485.0f, 70.0f, 7.6f, "SWITCH", glm::vec4(spec.leftColor, 1.0f), true);
    m_renderer.drawTextCentered(815.0f, 70.0f, 7.6f, "SABER",  glm::vec4(spec.rightColor, 1.0f), true);
    m_renderer.drawTextCentered(640.0f, 138.0f, 2.2f,
                                L("3D RHYTHM SABER  //  ENCHOR.US READY  //  V3.0.1",
                                  "GAME RITME 3D  //  DUKUNGAN ENCHOR.US  //  V3.0.1"),
                                glm::vec4(palette::White, 0.92f));

    m_renderer.drawNeonPanel(350.0f, 178.0f, 580.0f, 470.0f, spec.accentColor, 0.85f);

    const char* items[7] = {
        L("PLAY LOCAL TRACKS",         "MAIN LAGU LOKAL"),
        L("ENCHOR.US ONLINE SONGS",    "LAGU ONLINE ENCHOR.US"),
        L("STAGE THEMES (6 WORLDS)",   "TEMA PANGGUNG (6 DUNIA)"),
        L("CALIBRATE JOY-CON SENSORS", "KALIBRASI SENSOR JOY-CON"),
        L("SETTINGS & CONTROLS",       "PENGATURAN & KONTROL"),
        L("ABOUT",                     "TENTANG"),
        L("EXIT TO HOMEBREW MENU",     "KELUAR KE HOMEBREW MENU")
    };

    for (int i = 0; i < 7; ++i) {
        float y = 198.0f + static_cast<float>(i) * 62.0f;
        bool sel = (i == m_menuIdx);
        glm::vec3 accent = (i % 2 == 0) ? spec.leftColor : spec.rightColor;

        if (sel) {
            float pulse = 0.88f + 0.12f * std::sin(m_timeSec * 8.0f);
            m_renderer.drawNeonPanel(376.0f, y, 528.0f, 50.0f, accent * pulse, 0.94f);
            m_renderer.drawText(398.0f, y + 15.0f, 2.5f, ">", glm::vec4(accent, 1.0f), true);
            m_renderer.drawText(430.0f, y + 15.0f, 2.5f, items[i], glm::vec4(palette::White, 1.0f), true);
        } else {
            m_renderer.drawRect(382.0f, y, 516.0f, 48.0f, glm::vec4(0.06f, 0.07f, 0.14f, 0.68f));
            m_renderer.drawText(430.0f, y + 15.0f, 2.3f, items[i], glm::vec4(0.74f, 0.80f, 0.92f, 0.94f));
        }
    }

    m_renderer.drawRect(0.0f, 668.0f, 1280.0f, 52.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    m_renderer.drawTextCentered(640.0f, 686.0f, 2.1f,
                                L("[UP/DOWN] NAVIGATE    [A] SELECT    [Y] EN/ID    [+] EXIT",
                                  "[ATAS/BAWAH] PILIH    [A] MASUK    [Y] EN/ID    [+] KELUAR"),
                                glm::vec4(spec.leftColor, 0.95f));
    m_renderer.endUI();
}

void Game::renderSongSelect() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    m_renderer.renderStage(m_timeSec, m_scrollDist, 0.25f, m_settings.theme);
    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawText(55.0f, 62.0f, 4.0f, L("SONG LIBRARY", "KOLEKSI LAGU"), glm::vec4(spec.leftColor, 1.0f), true);
    m_renderer.drawText(55.0f, 106.0f, 1.95f,
                        L("BUILT-IN SYNTH + DOWNLOADED ENCHOR.US TRACKS",
                          "LAGU BAWAAN + LAGU UNDUHAN ENCHOR.US"),
                        glm::vec4(palette::White, 0.90f));

    // Dynamic Enchor.us Difficulty Selector Panel
    m_renderer.drawNeonPanel(760.0f, 56.0f, 465.0f, 76.0f, spec.rightColor, 0.88f);
    std::string diffTxt = std::string("< LEVEL: ") + diffLabel(m_difficulty) + " >";
    m_renderer.drawTextCentered(992.0f, 68.0f, 2.3f, diffTxt, glm::vec4(palette::ElectricYel, 1.0f), true);

    uint8_t mask = (!m_localSongs.empty())
                       ? m_localSongs[std::clamp(m_songIdx, 0, static_cast<int>(m_localSongs.size()) - 1)].availableDiffMask
                       : kDiffAll;
    const char* shortNames[4] = {"EASY", "MED", "HARD", "EXPERT"};
    for (int d = 0; d < 4; ++d) {
        bool avail = (mask & (1u << d)) != 0;
        bool active = (static_cast<int>(m_difficulty) == d);
        float px = 782.0f + static_cast<float>(d) * 108.0f;
        glm::vec4 bg = active ? glm::vec4(spec.leftColor, 0.35f)
                              : (avail ? glm::vec4(0.14f, 0.17f, 0.28f, 0.85f) : glm::vec4(0.06f, 0.06f, 0.10f, 0.55f));
        glm::vec4 fg = active ? glm::vec4(palette::White, 1.0f)
                              : (avail ? glm::vec4(palette::NeonGreen, 0.95f) : glm::vec4(0.35f, 0.38f, 0.45f, 0.65f));
        m_renderer.drawRect(px, 100.0f, 98.0f, 24.0f, bg);
        m_renderer.drawTextCentered(px + 49.0f, 106.0f, 1.6f, shortNames[d], fg, active);
    }

    // Song list panel
    m_renderer.drawNeonPanel(55.0f, 148.0f, 760.0f, 495.0f, spec.leftColor, 0.86f);

    int maxVisible = 7;
    int startIdx = std::max(0, m_songIdx - 3);
    for (int i = 0; i < maxVisible && (startIdx + i) < static_cast<int>(m_localSongs.size()); ++i) {
        int idx = startIdx + i;
        const auto& s = m_localSongs[idx];
        float y = 166.0f + static_cast<float>(i) * 66.0f;
        bool sel = (idx == m_songIdx);

        if (sel) {
            m_renderer.drawNeonPanel(72.0f, y, 726.0f, 57.0f, spec.rightColor, 0.94f);
        } else {
            m_renderer.drawRect(76.0f, y, 718.0f, 55.0f, glm::vec4(0.06f, 0.07f, 0.14f, 0.68f));
        }

        m_renderer.drawText(92.0f, y + 10.0f, 2.3f, truncateText(s.title, 30),
                            glm::vec4(sel ? palette::White : glm::vec3(0.82f, 0.87f, 0.96f), 1.0f), sel);
        m_renderer.drawText(92.0f, y + 35.0f, 1.7f, truncateText(s.artist + "  |  AUTHOR: " + s.author, 44),
                            glm::vec4(spec.leftColor, 0.90f));
        m_renderer.drawText(665.0f, y + 20.0f, 1.8f, "[" + formatDiffBadges(s.availableDiffMask) + "]",
                            glm::vec4(palette::ElectricYel, 0.95f));
    }

    // Track preview detail card + Play Style switcher (Saber Mode / Hand Mode BETA)
    m_renderer.drawNeonPanel(845.0f, 148.0f, 380.0f, 495.0f, spec.accentColor, 0.86f);
    if (!m_localSongs.empty()) {
        const auto& s = m_localSongs[std::clamp(m_songIdx, 0, static_cast<int>(m_localSongs.size()) - 1)];
        m_renderer.drawText(870.0f, 172.0f, 2.6f, truncateText(s.title, 18), glm::vec4(palette::White, 1.0f), true);
        m_renderer.drawText(870.0f, 210.0f, 1.95f, std::string(L("ARTIST: ", "ARTIS: ")) + truncateText(s.artist, 18),
                            glm::vec4(spec.leftColor, 1.0f));
        m_renderer.drawText(870.0f, 240.0f, 1.95f, std::string("AUTHOR: ") + truncateText(s.author, 18),
                            glm::vec4(0.86f, 0.90f, 0.98f, 1.0f));

        char meta[64];
        std::snprintf(meta, sizeof(meta), "TEMPO: %d BPM", static_cast<int>(s.bpm));
        m_renderer.drawText(870.0f, 276.0f, 2.0f, meta, glm::vec4(palette::ElectricYel, 1.0f));

        std::snprintf(meta, sizeof(meta), "%s: %d:%02d", L("LENGTH", "DURASI"),
                      static_cast<int>(s.durationSec) / 60, static_cast<int>(s.durationSec) % 60);
        m_renderer.drawText(870.0f, 308.0f, 2.0f, meta, glm::vec4(palette::NeonGreen, 1.0f));

        m_renderer.drawText(870.0f, 348.0f, 1.85f, L("AVAILABLE LEVELS:", "LEVEL TERSEDIA:"),
                            glm::vec4(0.75f, 0.82f, 0.94f, 1.0f));
        m_renderer.drawText(870.0f, 374.0f, 2.0f, formatDiffBadges(s.availableDiffMask),
                            glm::vec4(palette::ElectricYel, 1.0f));

        // Play Mode Card (Saber Mode vs Hand Mode BETA)
        bool isHand = (m_settings.playStyle == PlayStyle::HandModeBeta);
        glm::vec3 pmCol = isHand ? palette::FluxViolet : spec.leftColor;
        m_renderer.drawNeonPanel(870.0f, 408.0f, 330.0f, 82.0f, pmCol, 0.90f);
        m_renderer.drawText(886.0f, 418.0f, 1.65f, L("PLAY MODE [Y TO SWITCH]:", "MODE MAIN [Y GANTI]:"),
                            glm::vec4(0.82f, 0.87f, 0.96f, 0.92f));
        m_renderer.drawText(886.0f, 442.0f, 2.15f, playStyleLabel(m_settings.playStyle),
                            glm::vec4(isHand ? palette::ElectricYel : spec.leftColor, 1.0f), true);
        m_renderer.drawText(886.0f, 469.0f, 1.4f,
                            isHand ? L("PUNCH + FLUX TETHER + JOLT 2X", "TINJU + TETHER FLUX + JOLT 2X")
                                   : L("CLASSIC DUAL LIGHTSABERS",      "DUA LIGHTSABER KLASIK"),
                            glm::vec4(palette::White, 0.85f));

        // Show Delete Local Song action for downloaded Enchor.us tracks
        if (s.builtinIdx < 0 && !s.sngPath.empty()) {
            m_renderer.drawNeonPanel(870.0f, 502.0f, 330.0f, 40.0f, palette::Magenta, 0.88f);
            m_renderer.drawTextCentered(1035.0f, 515.0f, 1.85f,
                                        L("[- / ZL] DELETE LOCAL SONG", "[- / ZL] HAPUS LAGU LOKAL"),
                                        glm::vec4(palette::Magenta, 1.0f), true);
        }

        m_renderer.drawNeonPanel(870.0f, 556.0f, 330.0f, 58.0f, palette::NeonGreen, 0.92f);
        m_renderer.drawTextCentered(1035.0f, 575.0f, 2.5f, L("PRESS A TO PLAY", "TEKAN A UNTUK MAIN"),
                                    glm::vec4(palette::White, 1.0f), true);
    }

    if (m_songToastTimer > 0.0f && !m_songToastText.empty()) {
        float alpha = std::min(1.0f, m_songToastTimer * 1.5f);
        m_renderer.drawNeonPanel(340.0f, 608.0f, 600.0f, 44.0f, palette::ElectricYel, 0.94f * alpha);
        m_renderer.drawTextCentered(640.0f, 623.0f, 1.95f, m_songToastText, glm::vec4(palette::White, alpha), true);
    }

    m_renderer.drawRect(0.0f, 668.0f, 1280.0f, 52.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    m_renderer.drawTextCentered(640.0f, 686.0f, 1.85f,
                                L("[A] PLAY  [L/R] LEVEL  [Y] MODE  [-] DELETE  [X] CALIBRATE  [B] BACK",
                                  "[A] MAIN  [L/R] LEVEL  [Y] MODE  [-] HAPUS  [X] KALIBRASI  [B] KEMBALI"),
                                glm::vec4(spec.leftColor, 0.95f));

    // Delete Confirmation Modal
    if (m_confirmDeleteSong && !m_localSongs.empty()) {
        const auto& s = m_localSongs[std::clamp(m_songIdx, 0, static_cast<int>(m_localSongs.size()) - 1)];
        m_renderer.drawRect(0.0f, 0.0f, 1280.0f, 720.0f, glm::vec4(0.01f, 0.015f, 0.04f, 0.78f));
        m_renderer.drawNeonPanel(285.0f, 200.0f, 710.0f, 300.0f, palette::Magenta, 0.96f);

        m_renderer.drawTextCentered(640.0f, 232.0f, 3.2f,
                                    L("DELETE DOWNLOADED SONG?", "HAPUS LAGU LOKAL?"),
                                    glm::vec4(palette::Magenta, 1.0f), true);

        m_renderer.drawTextCentered(640.0f, 294.0f, 2.4f, truncateText(s.title, 30),
                                    glm::vec4(palette::White, 1.0f), true);
        m_renderer.drawTextCentered(640.0f, 330.0f, 1.9f, truncateText(s.artist + " - " + s.author, 40),
                                    glm::vec4(spec.leftColor, 0.95f));

        m_renderer.drawTextCentered(640.0f, 372.0f, 1.8f,
                                    L("THIS WILL PERMANENTLY REMOVE THE .SNG FILE FROM SD CARD.",
                                      "FILE .SNG AKAN DIHAPUS PERMANEN DARI MICROSD."),
                                    glm::vec4(palette::ElectricYel, 0.95f));

        m_renderer.drawNeonPanel(345.0f, 422.0f, 265.0f, 52.0f, palette::Magenta, 0.94f);
        m_renderer.drawTextCentered(477.5f, 440.0f, 2.2f, L("[A] DELETE", "[A] HAPUS"),
                                    glm::vec4(palette::White, 1.0f), true);

        m_renderer.drawNeonPanel(670.0f, 422.0f, 265.0f, 52.0f, spec.leftColor, 0.94f);
        m_renderer.drawTextCentered(802.5f, 440.0f, 2.2f, L("[B] CANCEL", "[B] BATAL"),
                                    glm::vec4(palette::White, 1.0f), true);
    }

    m_renderer.endUI();
}

void Game::renderEnchorBrowser() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    float beat = m_audio.isPlaying() ? m_audio.getBeatEnergy() : 0.2f;
    m_renderer.renderStage(m_timeSec, m_scrollDist, beat, m_settings.theme);
    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawText(55.0f, 62.0f, 3.8f, "ENCHOR.US ONLINE", glm::vec4(spec.rightColor, 1.0f), true);

    std::string qLabel = m_enchorQuery.empty()
        ? L("QUERY: [TRENDING]", "PENCARIAN: [POPULER]")
        : (std::string(L("QUERY: \"", "CARI: \"")) + truncateText(m_enchorQuery, 20) + "\"");
    m_renderer.drawNeonPanel(750.0f, 58.0f, 475.0f, 48.0f, spec.leftColor, 0.88f);
    m_renderer.drawText(770.0f, 74.0f, 2.1f, qLabel, glm::vec4(palette::White, 1.0f));

    // Status, preview indicator & download progress bar
    m_renderer.drawNeonPanel(55.0f, 118.0f, 1170.0f, 46.0f, spec.accentColor, 0.88f);
    std::string statusLine = m_enchor.getStatusMessage();
    if (!m_previewingMd5.empty() && m_audio.isPlaying()) {
        statusLine = std::string(L("NOW PREVIEWING: ", "MEMUTAR PREVIEW: ")) + m_previewingName +
                     L("  (PRESS [X] TO STOP)", "  (TEKAN [X] BERHENTI)");
    }
    m_renderer.drawText(76.0f, 134.0f, 2.0f, truncateText(statusLine, 74),
                        glm::vec4((!m_previewingMd5.empty() && m_audio.isPlaying()) ? palette::NeonGreen : palette::ElectricYel, 1.0f));
    if (m_enchor.isBusy() && m_enchor.getDownloadProgress() > 0.0f) {
        m_renderer.drawProgressBar(920.0f, 128.0f, 280.0f, 24.0f, m_enchor.getDownloadProgress(), palette::NeonGreen);
    }

    // Results list (with Author, Available Levels, Preview status & Download badge)
    m_renderer.drawNeonPanel(55.0f, 174.0f, 1170.0f, 424.0f, spec.leftColor, 0.86f);
    auto results = m_enchor.getResults();
    int maxVisible = 6;
    int startIdx = std::max(0, m_enchorIdx - 2);
    for (int i = 0; i < maxVisible && (startIdx + i) < static_cast<int>(results.size()); ++i) {
        int idx = startIdx + i;
        const auto& r = results[idx];
        float y = 188.0f + static_cast<float>(i) * 66.0f;
        bool sel = (idx == m_enchorIdx);
        bool isPrev = (!m_previewingMd5.empty() && m_previewingMd5 == r.md5);

        if (sel) {
            m_renderer.drawNeonPanel(74.0f, y, 1132.0f, 58.0f, isPrev ? palette::NeonGreen : spec.rightColor, 0.94f);
        } else {
            m_renderer.drawRect(78.0f, y, 1124.0f, 56.0f, glm::vec4(0.06f, 0.07f, 0.14f, 0.68f));
        }

        m_renderer.drawText(96.0f, y + 10.0f, 2.2f, truncateText(r.name + " - " + r.artist, 45),
                            glm::vec4(palette::White, 1.0f), sel);
        m_renderer.drawText(96.0f, y + 36.0f, 1.7f,
                            truncateText("AUTHOR: " + r.author + "  |  " + r.genre + "  |  LVL: " + formatDiffBadges(r.availableDiffMask), 58),
                            glm::vec4(spec.leftColor, 0.90f));

        if (isPrev) {
            std::string prevTag = m_enchor.isPreviewLoading()
                ? L("[LOADING...]", "[MEMUAT...]")
                : L("[> PREVIEW]",  "[> PREVIEW]");
            m_renderer.drawText(812.0f, y + 20.0f, 1.8f, prevTag, glm::vec4(palette::NeonGreen, 1.0f), true);
        }

        std::string badge = r.downloaded ? L("[PLAY READY]", "[SIAP MAIN]") : L("[DOWNLOAD .SNG]", "[UNDUH .SNG]");
        glm::vec3 bCol = r.downloaded ? palette::NeonGreen : palette::ElectricYel;
        m_renderer.drawText(985.0f, y + 20.0f, 1.9f, badge, glm::vec4(bCol, 1.0f), sel);
    }

    // Active Pagination Bar
    int curPage    = m_enchor.getCurrentPage();
    int totalPages = std::max(1, m_enchor.getTotalPages());
    int totalFound = m_enchor.getTotalResults();
    m_renderer.drawNeonPanel(55.0f, 608.0f, 1170.0f, 48.0f, spec.accentColor, 0.88f);

    glm::vec4 prevCol = (curPage > 1) ? glm::vec4(spec.leftColor, 1.0f) : glm::vec4(0.42f, 0.45f, 0.55f, 0.7f);
    glm::vec4 nextCol = (curPage < totalPages) ? glm::vec4(spec.leftColor, 1.0f) : glm::vec4(0.42f, 0.45f, 0.55f, 0.7f);
    m_renderer.drawText(80.0f, 624.0f, 2.0f, L("[L] < PREV", "[L] < SEBELUM"), prevCol);

    char pageInfo[96];
    std::snprintf(pageInfo, sizeof(pageInfo), "%s %d / %d   (%d %s)",
                  L("PAGE", "HALAMAN"), curPage, totalPages, totalFound, L("TRACKS", "LAGU"));
    m_renderer.drawTextCentered(640.0f, 624.0f, 2.2f, pageInfo, glm::vec4(palette::White, 1.0f), true);

    m_renderer.drawText(1045.0f, 624.0f, 2.0f, L("NEXT > [R]", "LANJUT > [R]"), nextCol);

    m_renderer.drawRect(0.0f, 668.0f, 1280.0f, 52.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    bool previewActive = (!m_previewingMd5.empty() && m_audio.isPlaying());
    m_renderer.drawTextCentered(640.0f, 686.0f, 1.92f,
                                previewActive
                                    ? L("[X] STOP PREVIEW   [Y] SEARCH   [A] DOWNLOAD/PLAY   [L/R] PAGE   [B] BACK",
                                        "[X] STOP PREVIEW   [Y] CARI   [A] UNDUH/MAIN   [L/R] HALAMAN   [B] KEMBALI")
                                    : L("[X] PREVIEW SONG   [Y] SEARCH   [A] DOWNLOAD/PLAY   [L/R] PAGE   [B] BACK",
                                        "[X] PREVIEW LAGU   [Y] CARI   [A] UNDUH/MAIN   [L/R] HALAMAN   [B] KEMBALI"),
                                glm::vec4(spec.leftColor, 0.95f));
    m_renderer.endUI();
}

void Game::renderThemeSelect() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    float beat = 0.25f + 0.22f * std::sin(m_timeSec * 4.0f);

    // Live full-screen 3D world preview behind sleek 2x3 theme selector (3 Dark + 3 Bright)
    m_renderer.renderStage(m_timeSec, m_scrollDist, beat, m_settings.theme);
    m_renderer.renderMenuShowcaseSabers(m_timeSec, beat, m_settings.theme);

    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawNeonPanel(210.0f, 60.0f, 860.0f, 134.0f, spec.leftColor, 0.86f);
    m_renderer.drawTextCentered(640.0f, 78.0f, 3.4f,
                                L("STAGE THEME SELECTOR (3 DARK + 3 BRIGHT)", "PILIH TEMA PANGGUNG (3 GELAP + 3 TERANG)"),
                                glm::vec4(spec.leftColor, 1.0f), true);

    std::string themeTitle = std::string("<  ") + L(spec.nameEn, spec.nameId) + "  >";
    m_renderer.drawTextCentered(640.0f, 120.0f, 2.9f, themeTitle, glm::vec4(palette::ElectricYel, 1.0f), true);
    m_renderer.drawTextCentered(640.0f, 158.0f, 1.85f, L(spec.descEn, spec.descId), glm::vec4(palette::White, 0.92f));

    // Clean 2-row x 3-column selector grid: Row 0 = 3 DARK worlds, Row 1 = 3 BRIGHT worlds
    constexpr int kCols = 3;
    float cardW = 356.0f;
    float cardH = 62.0f;
    float gapX  = 22.0f;
    float startX = 640.0f - (kCols * cardW + (kCols - 1) * gapX) * 0.5f;

    m_renderer.drawText(startX, 492.0f, 1.7f, L("DARK STAGES:", "TEMA GELAP:"), glm::vec4(palette::Cyan, 0.95f), true);
    m_renderer.drawText(startX, 578.0f, 1.7f, L("BRIGHT STAGES:", "TEMA TERANG:"), glm::vec4(palette::ElectricYel, 0.95f), true);

    for (int i = 0; i < static_cast<int>(StageTheme::Count); ++i) {
        int row = i / kCols;
        int col = i % kCols;
        float px = startX + static_cast<float>(col) * (cardW + gapX);
        float py = (row == 0) ? 512.0f : 598.0f;

        const ThemeSpec ts = getThemeSpec(static_cast<StageTheme>(i));
        bool sel = (i == m_themeIdx);
        if (sel) {
            m_renderer.drawNeonPanel(px, py, cardW, cardH, ts.leftColor, 0.94f);
        } else {
            m_renderer.drawRect(px, py, cardW, cardH - 4.0f, glm::vec4(0.04f, 0.05f, 0.10f, 0.80f));
        }

        // Color swatches (Left Saber + Horizon + Right Saber)
        m_renderer.drawRect(px + 14.0f, py + 12.0f, 24.0f, 12.0f, glm::vec4(ts.leftColor, 1.0f));
        m_renderer.drawRect(px + 42.0f, py + 12.0f, 24.0f, 12.0f, glm::vec4(ts.skyHorizon, 1.0f));
        m_renderer.drawRect(px + 70.0f, py + 12.0f, 24.0f, 12.0f, glm::vec4(ts.rightColor, 1.0f));

        m_renderer.drawText(px + 258.0f, py + 12.0f, 1.5f,
                            ts.isBright ? L("[BRIGHT]", "[TERANG]") : L("[DARK]", "[GELAP]"),
                            glm::vec4(ts.isBright ? palette::ElectricYel : palette::Cyan, 0.92f));

        m_renderer.drawText(px + 14.0f, py + 34.0f, 1.95f, truncateText(L(ts.nameEn, ts.nameId), 24),
                            glm::vec4(sel ? palette::White : glm::vec3(0.76f, 0.82f, 0.92f), 1.0f), sel);
    }

    m_renderer.drawRect(0.0f, 668.0f, 1280.0f, 52.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    m_renderer.drawTextCentered(640.0f, 686.0f, 2.0f,
                                L("[D-PAD / L / R] PREVIEW THEME    [A / B] SAVE & BACK",
                                  "[ARAH / L / R] PRATINJAU TEMA    [A / B] SIMPAN & KEMBALI"),
                                glm::vec4(spec.leftColor, 0.95f));
    m_renderer.endUI();
}

void Game::renderCalibration() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    m_renderer.renderStage(m_timeSec, m_scrollDist, 0.2f, m_settings.theme);
    m_renderer.renderCalibrationPreview(m_input.getLeftSaber(), m_input.getRightSaber(),
                                        m_calStarted ? m_input.getCalibrationProgress() : 0.0f,
                                        m_settings.theme);

    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawNeonPanel(170.0f, 72.0f, 940.0f, 204.0f, spec.leftColor, 0.88f);
    m_renderer.drawTextCentered(640.0f, 94.0f, 3.5f,
                                m_pendingLaunch
                                    ? L("PRE-GAME JOY-CON CALIBRATION", "KALIBRASI JOY-CON SEBELUM MAIN")
                                    : L("JOY-CON SENSOR CALIBRATION",   "KALIBRASI SENSOR JOY-CON"),
                                glm::vec4(spec.leftColor, 1.0f), true);

    if (m_pendingLaunch && !m_activeSong.title.empty()) {
        std::string upNext = std::string(L("NEXT TRACK: ", "LAGU BERIKUTNYA: ")) +
                             truncateText(m_activeSong.title, 28) + "  [" +
                             playStyleLabel(m_settings.playStyle) + "]";
        m_renderer.drawTextCentered(640.0f, 134.0f, 1.85f, upNext, glm::vec4(palette::ElectricYel, 1.0f));
    }

    if (m_input.getControlMode() == ControlMode::DualAnalog) {
        m_renderer.drawTextCentered(640.0f, 168.0f, 2.15f,
                                    L("JOY-CONS ARE ATTACHED (DUAL ANALOG MODE READY)",
                                      "JOY-CON TERPASANG (MODE DUA ANALOG SIAP)"),
                                    glm::vec4(palette::NeonGreen, 1.0f), true);
        m_renderer.drawTextCentered(640.0f, 206.0f, 1.9f,
                                    m_pendingLaunch
                                        ? L("DETACH BOTH JOY-CONS TO CALIBRATE MOTION, OR PRESS [A] TO START GAME",
                                            "LEPAS KEDUA JOY-CON UNTUK KALIBRASI SENSOR, ATAU TEKAN [A] MULAI MAIN")
                                        : L("DETACH BOTH JOY-CONS TO CALIBRATE MOTION SENSORS, OR PRESS [B]",
                                            "LEPAS KEDUA JOY-CON UNTUK KALIBRASI SENSOR GERAK, ATAU TEKAN [B]"),
                                    glm::vec4(0.88f, 0.92f, 0.98f, 1.0f));
    } else if (!m_calStarted) {
        m_renderer.drawTextCentered(640.0f, 168.0f, 2.2f,
                                    L("POINT BOTH JOY-CONS STRAIGHT AT THE SCREEN",
                                      "ARAHKAN KEDUA JOY-CON LURUS KE LAYAR"),
                                    glm::vec4(palette::White, 1.0f), true);
        m_renderer.drawTextCentered(640.0f, 208.0f, 2.0f,
                                    m_pendingLaunch
                                        ? L("HOLD STEADY & PRESS [A] TO CALIBRATE & PLAY   (OR [X] QUICK PLAY)",
                                            "TAHAN DIAM & TEKAN [A] KALIBRASI & MAIN   (ATAU [X] LANGSUNG MAIN)")
                                        : L("HOLD STEADY AND PRESS [A] TO LOCK ORIENTATION",
                                            "TAHAN DIAM DAN TEKAN [A] UNTUK MENGUNCI ORIENTASI"),
                                    glm::vec4(palette::NeonGreen, 1.0f));
    } else {
        m_renderer.drawTextCentered(640.0f, 168.0f, 2.35f,
                                    L("CALIBRATING GYROSCOPE... HOLD STEADY!",
                                      "MENGKALIBRASI GYROSCOPE... TAHAN DIAM!"),
                                    glm::vec4(palette::NeonGreen, 1.0f), true);
        m_renderer.drawProgressBar(310.0f, 212.0f, 660.0f, 32.0f,
                                   m_input.getCalibrationProgress(), palette::NeonGreen);
    }

    m_renderer.drawRect(0.0f, 668.0f, 1280.0f, 52.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    const char* calFooter = (m_input.getControlMode() == ControlMode::DualAnalog && m_pendingLaunch)
        ? L("[A] START GAMEPLAY (DUAL ANALOG)    [B] CANCEL",
            "[A] MULAI GAMEPLAY (DUA ANALOG)    [B] BATAL")
        : L("[A] START CALIBRATION    [X] QUICK RECENTER    [B] BACK",
            "[A] MULAI KALIBRASI    [X] RECENTER CEPAT    [B] KEMBALI");
    m_renderer.drawTextCentered(640.0f, 686.0f, 2.0f, calFooter, glm::vec4(spec.leftColor, 0.95f));
    m_renderer.endUI();
}

void Game::renderGameplay() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    float songTime = m_audio.getSongTimeSec() + (m_settings.audioOffsetMs * 0.001f);
    float beat     = m_audio.getBeatEnergy();

    std::array<float, 16> spectrum{};
    std::array<float, 32> waveform{};
    m_audio.getSpectrum(spectrum);
    m_audio.getWaveform(waveform);

    m_renderer.renderStage(m_timeSec, m_scrollDist, beat, m_settings.theme);
    m_renderer.renderMusicVisualizer(m_settings.visualizer, spectrum, waveform, m_timeSec, beat, m_settings.theme);
    if (m_settings.sideFlashLights) {
        m_renderer.renderSideFlash3D(m_drumFlashVis, m_timeSec, m_settings.theme);
    }
    m_renderer.renderBeatNotes(m_activeMap.notes, songTime, m_settings.noteSpeed, m_settings.theme, m_settings.playStyle);
    m_renderer.renderEffects(m_halves, m_sparks);

    if (m_settings.playStyle == PlayStyle::HandModeBeta) {
        m_renderer.renderHandModeHandsAndTether(m_input.getLeftSaber(), m_input.getRightSaber(),
                                                m_score.joltActive, m_timeSec, m_settings.theme);
    } else {
        m_renderer.renderSaber(m_input.getLeftSaber(),  spec.leftColor);
        m_renderer.renderSaber(m_input.getRightSaber(), spec.rightColor);
    }

    m_renderer.beginUI();

    // High-visibility eye-safe drum-reactive side flash overlay (when enabled in Settings)
    if (m_settings.sideFlashLights) {
        m_renderer.drawSideFlashOverlay(m_drumFlashVis, m_settings.theme);
    }

    // Left HUD: Score & Combo
    m_renderer.drawNeonPanel(22.0f, 22.0f, 268.0f, 124.0f, spec.leftColor, 0.78f);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%07d", m_score.score);
    m_renderer.drawText(40.0f, 38.0f, 3.2f, buf, glm::vec4(palette::White, 1.0f), true);

    int displayMul = m_score.multiplier * (m_score.joltActive ? 2 : 1);
    std::snprintf(buf, sizeof(buf), "%s %d  (x%d)", L("COMBO", "KOMBO"), m_score.combo, displayMul);
    m_renderer.drawText(40.0f, 84.0f, 2.0f, buf, glm::vec4(m_score.joltActive ? palette::ElectricYel : spec.leftColor, 1.0f));

    std::snprintf(buf, sizeof(buf), "%s %.1f%%  [%s]", L("ACC", "AKUR"), m_score.getAccuracyPct(), m_score.getRank());
    m_renderer.drawText(40.0f, 114.0f, 2.0f, buf, glm::vec4(palette::ElectricYel, 1.0f));

    // Top-Center HUD for Hand Mode (BETA) + Jolt Surge (2X) Meter
    if (m_settings.playStyle == PlayStyle::HandModeBeta) {
        glm::vec3 joltCol = m_score.joltActive ? palette::ElectricYel : palette::FluxViolet;
        m_renderer.drawNeonPanel(455.0f, 18.0f, 370.0f, 76.0f, joltCol, 0.80f);
        m_renderer.drawTextCentered(640.0f, 28.0f, 1.85f,
                                    L("HAND MODE (BETA)", "MODE TANGAN (BETA)"),
                                    glm::vec4(palette::FluxViolet, 1.0f), true);

        const char* joltTxt = m_score.joltActive
            ? L("JOLT SURGE 2X ACTIVE!", "JOLT SURGE 2X AKTIF!")
            : (m_score.joltEnergy >= 0.30f
                   ? L("SQUEEZE [ZL/ZR] FOR JOLT 2X!", "TEKAN [ZL/ZR] UNTUK JOLT 2X!")
                   : L("JOLT METER", "METERAN JOLT"));
        m_renderer.drawTextCentered(640.0f, 52.0f, 1.55f, joltTxt,
                                    glm::vec4(m_score.joltActive || m_score.joltEnergy >= 0.30f ? palette::ElectricYel : palette::White, 0.95f));
        m_renderer.drawProgressBar(478.0f, 74.0f, 324.0f, 12.0f, m_score.joltEnergy,
                                   m_score.joltActive ? palette::ElectricYel : palette::FluxViolet);
    }

    // Right HUD: Song title, level, mode & FPS
    m_renderer.drawNeonPanel(972.0f, 22.0f, 286.0f, 108.0f, spec.rightColor, 0.78f);
    m_renderer.drawText(990.0f, 34.0f, 1.9f, truncateText(m_activeMap.title, 20), glm::vec4(palette::White, 1.0f));
    m_renderer.drawText(990.0f, 58.0f, 1.7f,
                        std::string(diffLabel(m_difficulty)) + "  |  " +
                        ((m_input.getControlMode() == ControlMode::JoyConMotion) ? "JOY-CON" : "ANALOG"),
                        glm::vec4(spec.rightColor, 1.0f));
    if (m_settings.showFps) {
        std::snprintf(buf, sizeof(buf), "%d FPS  |  [+] %s",
                      static_cast<int>(std::round(m_fpsSmooth)), L("PAUSE", "JEDA"));
        m_renderer.drawText(990.0f, 84.0f, 1.7f, buf, glm::vec4(palette::NeonGreen, 1.0f));
    }

    // Bottom Center: Energy Bar & Song Progress
    float progress = std::clamp(songTime / std::max(1.0f, m_activeMap.durationSec), 0.0f, 1.0f);
    glm::vec3 hpCol = (m_score.health > 0.35f) ? palette::NeonGreen : spec.rightColor;
    m_renderer.drawText(330.0f, 650.0f, 1.8f, L("ENERGY", "ENERGI"), glm::vec4(hpCol, 1.0f));
    m_renderer.drawProgressBar(430.0f, 646.0f, 420.0f, 18.0f, m_score.health, hpCol);
    if (!m_settings.failMode) {
        m_renderer.drawText(862.0f, 650.0f, 1.6f, L("NO-FAIL", "ANTI-GAGAL"), glm::vec4(palette::ElectricYel, 0.9f));
    }
    m_renderer.drawProgressBar(330.0f, 676.0f, 620.0f, 10.0f, progress, spec.leftColor);

    for (const auto& p : m_popups) {
        float a = std::clamp(p.life / p.maxLife, 0.0f, 1.0f);
        m_renderer.drawTextCentered(p.screenPos.x, p.screenPos.y, 2.5f, p.text, glm::vec4(p.color, a), true);
    }

    m_renderer.endUI();
}

void Game::renderPause() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    m_renderer.renderStage(m_timeSec, m_scrollDist, 0.1f, m_settings.theme);
    m_renderer.beginUI();

    m_renderer.drawRect(0.0f, 0.0f, 1280.0f, 720.0f, glm::vec4(0.02f, 0.025f, 0.06f, 0.74f));
    m_renderer.drawNeonPanel(415.0f, 165.0f, 450.0f, 385.0f, spec.rightColor, 0.92f);
    m_renderer.drawTextCentered(640.0f, 195.0f, 4.2f, L("PAUSED", "JEDA"), glm::vec4(spec.rightColor, 1.0f), true);

    const char* pauseItems[4] = {
        L("RESUME",              "LANJUTKAN"),
        L("RESTART TRACK",       "ULANGI LAGU"),
        L("RECALIBRATE JOY-CON", "KALIBRASI ULANG JOY-CON"),
        L("QUIT TO SONG LIST",   "KEMBALI KE DAFTAR LAGU")
    };
    for (int i = 0; i < 4; ++i) {
        float y = 275.0f + static_cast<float>(i) * 62.0f;
        bool sel = (i == m_pauseIdx);
        if (sel) {
            m_renderer.drawNeonPanel(448.0f, y, 384.0f, 48.0f, spec.leftColor, 0.94f);
        }
        m_renderer.drawTextCentered(640.0f, y + 15.0f, 2.3f, pauseItems[i],
                                    glm::vec4(sel ? palette::White : glm::vec3(0.75f, 0.8f, 0.9f), 1.0f), sel);
    }

    m_renderer.endUI();
}

void Game::renderResults() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    m_renderer.renderStage(m_timeSec, m_scrollDist, 0.25f, m_settings.theme);
    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawNeonPanel(240.0f, 92.0f, 800.0f, 520.0f, m_songFailed ? palette::Magenta : spec.leftColor, 0.90f);
    m_renderer.drawTextCentered(640.0f, 122.0f, 4.2f,
                                m_songFailed ? L("STAGE FAILED", "GAGAL") : L("STAGE CLEARED!", "LAGU SELESAI!"),
                                glm::vec4(m_songFailed ? palette::Magenta : palette::NeonGreen, 1.0f), true);
    m_renderer.drawTextCentered(640.0f, 174.0f, 2.2f,
                                m_activeMap.title + "  [" + playStyleLabel(m_settings.playStyle) + "]",
                                glm::vec4(palette::White, 1.0f));

    m_renderer.drawNeonPanel(300.0f, 225.0f, 180.0f, 170.0f, palette::ElectricYel, 0.92f);
    m_renderer.drawTextCentered(390.0f, 245.0f, 2.2f, L("RANK", "PERINGKAT"), glm::vec4(spec.leftColor, 1.0f));
    m_renderer.drawTextCentered(390.0f, 285.0f, 8.5f, m_score.getRank(), glm::vec4(palette::ElectricYel, 1.0f), true);

    char buf[96];
    std::snprintf(buf, sizeof(buf), "%s:  %d", L("FINAL SCORE", "SKOR AKHIR"), m_score.score);
    m_renderer.drawText(525.0f, 232.0f, 2.5f, buf, glm::vec4(palette::White, 1.0f), true);

    std::snprintf(buf, sizeof(buf), "%s:  %.1f%%", L("ACCURACY", "AKURASI"), m_score.getAccuracyPct());
    m_renderer.drawText(525.0f, 276.0f, 2.3f, buf, glm::vec4(spec.leftColor, 1.0f));

    std::snprintf(buf, sizeof(buf), "%s:  %d", L("MAX COMBO", "KOMBO MAKS"), m_score.maxCombo);
    m_renderer.drawText(525.0f, 314.0f, 2.3f, buf, glm::vec4(palette::ElectricYel, 1.0f));

    std::snprintf(buf, sizeof(buf), "%s: %d   %s: %d", L("PERFECT", "SEMPURNA"), m_score.perfectHits, L("GOOD", "BAGUS"), m_score.goodHits);
    m_renderer.drawText(525.0f, 360.0f, 2.0f, buf, glm::vec4(palette::NeonGreen, 1.0f));

    std::snprintf(buf, sizeof(buf), "%s: %d   %s: %d", L("BAD ANGLE", "ARAH SALAH"), m_score.badAngleHits, L("MISS", "LUPUT"), m_score.misses);
    m_renderer.drawText(525.0f, 396.0f, 2.0f, buf, glm::vec4(spec.rightColor, 1.0f));

    m_renderer.drawTextCentered(640.0f, 540.0f, 2.3f,
                                L("[A] PLAY AGAIN        [B] SONG LIBRARY",
                                  "[A] MAIN LAGI        [B] KOLEKSI LAGU"),
                                glm::vec4(spec.leftColor, 1.0f), true);
    m_renderer.endUI();
}

void Game::renderSettings() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    m_renderer.renderStage(m_timeSec, m_scrollDist, 0.2f, m_settings.theme);
    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawText(70.0f, 62.0f, 3.8f, L("SETTINGS & CONTROLS", "PENGATURAN & KONTROL"),
                        glm::vec4(spec.leftColor, 1.0f), true);
    m_renderer.drawText(790.0f, 76.0f, 1.85f, L("AUTO-SAVED TO SD CARD", "OTOMATIS TERSIMPAN DI SD CARD"),
                        glm::vec4(palette::NeonGreen, 0.92f));
    m_renderer.drawNeonPanel(70.0f, 118.0f, 1140.0f, 526.0f, spec.accentColor, 0.88f);

    const char* labels[12] = {
        L("LANGUAGE",                  "BAHASA"),
        L("PLAY MODE",                 "MODE BERMAIN"),
        L("STAGE THEME",               "TEMA PANGGUNG"),
        L("GAMEPLAY VISUALIZER",       "VISUALISER MUSIK"),
        L("DRUM SIDE FLASH LIGHTS",    "CAHAYA FLASH SAMPING (DRUM)"),
        L("BLOCK SLICE SOUND EFFECT",  "SUARA TEBASAN BALOK"),
        L("FAIL MODE (0% ENERGY)",     "MODE GAGAL (ENERGI 0%)"),
        L("JOY-CON MOTION SENSITIVITY","SENSITIVITAS SENSOR JOY-CON"),
        L("DUAL ANALOG SENSITIVITY",   "SENSITIVITAS DUA ANALOG"),
        L("NOTE APPROACH SPEED",       "KECEPATAN BALOK"),
        L("AUDIO SYNC OFFSET",         "OFFSET SINKRON AUDIO"),
        L("JOY-CON HD RUMBLE",         "GETARAN HD RUMBLE")
    };

    std::string vals[12];
    vals[0] = (m_settings.language == Language::Indonesian) ? "BAHASA INDONESIA" : "ENGLISH";
    vals[1] = playStyleLabel(m_settings.playStyle);
    vals[2] = L(spec.nameEn, spec.nameId);
    vals[3] = visualizerLabel(m_settings.visualizer);
    vals[4] = m_settings.sideFlashLights ? L("ON", "AKTIF") : L("OFF", "MATI");
    vals[5] = m_settings.sliceSfxEnabled ? L("ON", "AKTIF") : L("OFF", "MATI");
    vals[6] = m_settings.failMode        ? L("ON", "AKTIF") : L("OFF", "MATI");

    char numBuf[32];
    std::snprintf(numBuf, sizeof(numBuf), "%.1fX", m_settings.motionSensitivity); vals[7] = numBuf;
    std::snprintf(numBuf, sizeof(numBuf), "%.1fX", m_settings.analogSensitivity); vals[8] = numBuf;
    std::snprintf(numBuf, sizeof(numBuf), "%.0f",  m_settings.noteSpeed);         vals[9] = numBuf;
    std::snprintf(numBuf, sizeof(numBuf), "%+.0f MS", m_settings.audioOffsetMs);  vals[10] = numBuf;
    vals[11] = m_settings.hapticFeedback ? L("ON", "AKTIF") : L("OFF", "MATI");

    constexpr int kTotal = 12;
    constexpr int kVisible = 8;
    int startIdx = std::clamp(m_settingsIdx - 3, 0, kTotal - kVisible);
    for (int row = 0; row < kVisible; ++row) {
        int i = startIdx + row;
        float y = 136.0f + static_cast<float>(row) * 58.0f;
        bool sel = (i == m_settingsIdx);
        if (sel) {
            m_renderer.drawNeonPanel(96.0f, y, 1088.0f, 50.0f, spec.leftColor, 0.94f);
        } else {
            m_renderer.drawRect(100.0f, y, 1080.0f, 48.0f, glm::vec4(0.06f, 0.07f, 0.14f, 0.68f));
        }
        m_renderer.drawText(124.0f, y + 16.0f, 2.2f, labels[i], glm::vec4(palette::White, 1.0f), sel);
        std::string vStr = "< " + vals[i] + " >";
        float vw = m_renderer.measureTextWidth(2.2f, vStr);
        glm::vec3 vCol = (i == 1 && m_settings.playStyle == PlayStyle::HandModeBeta)
                             ? palette::FluxViolet
                             : palette::ElectricYel;
        m_renderer.drawText(1158.0f - vw, y + 16.0f, 2.2f, vStr, glm::vec4(vCol, 1.0f), sel);
    }

    m_renderer.drawText(104.0f, 608.0f, 1.8f,
                        L("DETACHED MODE: PRESS [-] OR [L3+R3] ANYTIME TO RECENTER SABERS / HANDS",
                          "MODE LEPAS: TEKAN [-] ATAU [L3+R3] KAPAN SAJA UNTUK RECENTER"),
                        glm::vec4(palette::NeonGreen, 0.95f));

    m_renderer.drawRect(0.0f, 668.0f, 1280.0f, 52.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    m_renderer.drawTextCentered(640.0f, 686.0f, 2.0f,
                                L("[UP/DOWN] SELECT    [LEFT/RIGHT/A] CHANGE & SAVE    [B] BACK",
                                  "[ATAS/BAWAH] PILIH    [KIRI/KANAN/A] UBAH & SIMPAN    [B] KEMBALI"),
                                glm::vec4(spec.leftColor, 0.95f));
    m_renderer.endUI();
}

void Game::renderAbout() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    m_renderer.renderStage(m_timeSec, m_scrollDist, 0.22f, m_settings.theme);
    m_renderer.renderMenuShowcaseSabers(m_timeSec, 0.22f, m_settings.theme);
    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawNeonPanel(115.0f, 70.0f, 1050.0f, 574.0f, spec.leftColor, 0.88f);
    m_renderer.drawTextCentered(640.0f, 96.0f, 4.0f,
                                L("ABOUT SWITCHSABER", "TENTANG SWITCHSABER"),
                                glm::vec4(spec.leftColor, 1.0f), true);

    m_renderer.drawText(160.0f, 162.0f, 2.3f, "SWITCHSABER V3.0.1  -  NINTENDO SWITCH 3D RHYTHM HOMEBREW",
                        glm::vec4(palette::ElectricYel, 1.0f), true);
    m_renderer.drawText(160.0f, 200.0f, 2.2f, L("AUTHOR & DEVELOPER:  IPUNGSX", "AUTHOR & PENGEMBANG:  IPUNGSX"),
                        glm::vec4(palette::NeonGreen, 1.0f));
    m_renderer.drawText(160.0f, 232.0f, 2.0f, "REPOSITORY:  GITHUB.COM/IPUNGSX/SWITCHSABER",
                        glm::vec4(spec.leftColor, 0.95f));
    m_renderer.drawText(160.0f, 264.0f, 2.0f, L("LICENSE:  MIT OPEN SOURCE LICENSE (COPYRIGHT 2026 IPUNGSX)",
                                                "LISENSI:  MIT OPEN SOURCE LICENSE (HAK CIPTA 2026 IPUNGSX)"),
                        glm::vec4(palette::White, 0.95f));

    // Legal & Third-Party Notice Box
    m_renderer.drawNeonPanel(155.0f, 308.0f, 970.0f, 212.0f, spec.rightColor, 0.84f);
    m_renderer.drawText(182.0f, 328.0f, 2.2f, L("LEGAL NOTICE & DISCLAIMER", "PEMBERITAHUAN LEGAL & DISCLAIMER"),
                        glm::vec4(spec.rightColor, 1.0f), true);

    m_renderer.drawText(182.0f, 366.0f, 1.85f,
                        L("- INDEPENDENT NON-COMMERCIAL HOMEBREW PROJECT FOR NINTENDO SWITCH.",
                          "- PROYEK HOMEBREW INDEPENDEN NON-KOMERSIAL UNTUK NINTENDO SWITCH."),
                        glm::vec4(palette::White, 0.92f));
    m_renderer.drawText(182.0f, 396.0f, 1.85f,
                        L("- NOT AFFILIATED WITH OR ENDORSED BY NINTENDO CO., LTD. OR BEAT GAMES.",
                          "- TIDAK BERAFILIASI DENGAN NINTENDO CO., LTD. ATAU BEAT GAMES."),
                        glm::vec4(palette::White, 0.92f));
    m_renderer.drawText(182.0f, 426.0f, 1.85f,
                        L("- ONLINE CHARTS ARE FETCHED FROM ENCHOR.US; ALL MUSIC & CHARTS BELONG",
                          "- LAGU ONLINE DIAMBIL DARI ENCHOR.US; HAK CIPTA LAGU & CHART MILIK"),
                        glm::vec4(0.84f, 0.89f, 0.98f, 0.95f));
    m_renderer.drawText(182.0f, 454.0f, 1.85f,
                        L("  TO THEIR RESPECTIVE ARTISTS AND CHART AUTHORS.",
                          "  MASING-MASING ARTIS DAN AUTHOR PEMBUAT CHART."),
                        glm::vec4(0.84f, 0.89f, 0.98f, 0.95f));
    m_renderer.drawText(182.0f, 486.0f, 1.85f,
                        L("- BUILT WITH LIBNX, OPENGL 3.3 MESA, SDL2, LIBCURL, JANSSON & VORBIS/OPUS.",
                          "- DIBANGUN DENGAN LIBNX, OPENGL 3.3 MESA, SDL2, LIBCURL, JANSSON & VORBIS."),
                        glm::vec4(spec.leftColor, 0.92f));

    m_renderer.drawTextCentered(640.0f, 554.0f, 2.0f,
                                L("TARGET: 60 FPS STOCK CLOCKS  |  720P HANDHELD / 1080P DOCKED TV",
                                  "TARGET: 60 FPS TANPA OVERCLOCK  |  720P HANDHELD / 1080P DOCKED TV"),
                                glm::vec4(palette::NeonGreen, 0.95f));

    m_renderer.drawTextCentered(640.0f, 598.0f, 2.2f,
                                L("[Y] LANGUAGE (EN/ID)        [A / B] BACK TO MAIN MENU",
                                  "[Y] GANTI BAHASA (EN/ID)        [A / B] KEMBALI KE MENU UTAMA"),
                                glm::vec4(spec.leftColor, 1.0f), true);

    m_renderer.endUI();
}

} // namespace ss
