#include "game.hpp"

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

bool Game::init() {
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
    return true;
}

void Game::shutdown() {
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

    // Pick closest available difficulty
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

bool Game::tick(float dt) {
    dt = std::clamp(dt, 0.001f, 0.05f);
    m_timeSec += dt;

    float instFps = 1.0f / dt;
    m_fpsSmooth = m_fpsSmooth * 0.92f + instFps * 0.08f;

    m_input.update(dt, m_settings);

    std::string savedPath;
    if (m_enchor.consumeDownloadComplete(savedPath)) {
        m_audio.playSfx(SfxType::CalibrateDone);
        refreshLocalSongs();
    }

    switch (m_screen) {
        case AppScreen::AppletWarning: updateAppletWarning(dt); break;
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
    ensureValidDifficultyForSelected();
    m_activeSong = m_localSongs[std::clamp(m_songIdx, 0, static_cast<int>(m_localSongs.size()) - 1)];

    if (requireCalibrationCheck &&
        m_input.getControlMode() == ControlMode::JoyConMotion &&
        !m_input.isMotionCalibrated()) {
        m_pendingLaunch = true;
        m_calReturnTo   = AppScreen::SongSelect;
        m_calStarted    = false;
        m_screen        = AppScreen::Calibration;
        return;
    }

    beginGameplayNow();
}

void Game::beginGameplayNow() {
    m_halves.clear();
    m_sparks.clear();
    m_popups.clear();
    m_score      = ScoreState{};
    m_songFailed = false;

    bool loaded = false;
    if (m_activeSong.builtinIdx >= 0) {
        m_activeMap = generateBuiltinBeatmap(m_activeSong.builtinIdx, m_difficulty);
        m_audio.startBuiltinTrack(m_activeSong.builtinIdx, m_activeMap.bpm, m_activeMap.durationSec);
        loaded = true;
    } else if (!m_activeSong.sngPath.empty()) {
        std::vector<uint8_t> audioBytes;
        std::string audioExt;
        if (loadBeatmapFromSng(m_activeSong.sngPath, m_difficulty, m_activeMap, audioBytes, audioExt)) {
            if (!audioBytes.empty() && m_audio.startExternalAudio(audioBytes, audioExt)) {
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
        m_audio.playSfx(SfxType::MenuMove);
    }
    if (m_input.pressed(HidNpadButton_A) || m_input.pressed(HidNpadButton_B) || m_input.pressed(HidNpadButton_Plus)) {
        m_shouldExit = true;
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

void Game::updateSongSelect(float dt) {
    (void)dt;
    int count = static_cast<int>(m_localSongs.size());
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
        m_audio.playSfx(SfxType::MenuMove);
        m_screen = AppScreen::MainMenu;
    }
}

void Game::updateEnchorBrowser(float dt) {
    (void)dt;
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

    if (m_input.pressed(HidNpadButton_Y) && !m_enchor.isBusy()) {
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
        m_enchorPage++;
        m_enchorIdx = 0;
        m_audio.playSfx(SfxType::MenuMove);
        m_enchor.searchAsync(m_enchorQuery, m_enchorPage);
    } else if ((m_input.pressed(HidNpadButton_L) || m_input.pressed(HidNpadButton_AnyLeft)) &&
               m_enchorPage > 1 && !m_enchor.isBusy()) {
        m_enchorPage--;
        m_enchorIdx = 0;
        m_audio.playSfx(SfxType::MenuMove);
        m_enchor.searchAsync(m_enchorQuery, m_enchorPage);
    }

    if (m_input.pressed(HidNpadButton_A) && count > 0 && !m_enchor.isBusy()) {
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
        m_audio.playSfx(SfxType::MenuMove);
        m_screen = AppScreen::MainMenu;
    }
}

void Game::updateThemeSelect(float dt) {
    (void)dt;
    constexpr int kThemeCount = static_cast<int>(StageTheme::Count);
    if (m_input.pressed(HidNpadButton_AnyLeft) || m_input.pressed(HidNpadButton_L) || m_input.pressed(HidNpadButton_AnyUp)) {
        m_themeIdx = (m_themeIdx + kThemeCount - 1) % kThemeCount;
        m_settings.theme = static_cast<StageTheme>(m_themeIdx);
        m_audio.playSfx(SfxType::MenuMove);
    } else if (m_input.pressed(HidNpadButton_AnyRight) || m_input.pressed(HidNpadButton_R) || m_input.pressed(HidNpadButton_AnyDown)) {
        m_themeIdx = (m_themeIdx + 1) % kThemeCount;
        m_settings.theme = static_cast<StageTheme>(m_themeIdx);
        m_audio.playSfx(SfxType::MenuMove);
    } else if (m_input.pressed(HidNpadButton_A) || m_input.pressed(HidNpadButton_B)) {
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

    if (!m_calStarted) {
        if (m_input.pressed(HidNpadButton_A)) {
            m_calStarted   = true;
            m_calTickTimer = 0.0f;
            m_input.beginCalibration();
            m_audio.playSfx(SfxType::CalibrateTick);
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

    float songTime = m_audio.getSongTimeSec() + (m_settings.audioOffsetMs * 0.001f);

    checkSaberHits(m_input.getLeftSaber(),  SaberSide::Left,  songTime);
    checkSaberHits(m_input.getRightSaber(), SaberSide::Right, songTime);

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
        beginGameplayNow();
    } else if (m_input.pressed(HidNpadButton_B)) {
        m_audio.playSfx(SfxType::MenuMove);
        m_screen = AppScreen::SongSelect;
    }
}

void Game::updateSettings(float dt) {
    (void)dt;
    constexpr int kCount = 11;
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
            case 1: {
                int n = static_cast<int>(StageTheme::Count);
                int cur = (static_cast<int>(m_settings.theme) + dir + n) % n;
                m_settings.theme = static_cast<StageTheme>(cur);
                break;
            }
            case 2: {
                int n = static_cast<int>(VisualizerStyle::Count);
                int cur = (static_cast<int>(m_settings.visualizer) + dir + n) % n;
                m_settings.visualizer = static_cast<VisualizerStyle>(cur);
                break;
            }
            case 3: m_settings.sideFlashLights   = !m_settings.sideFlashLights; break;
            case 4: m_settings.sliceSfxEnabled   = !m_settings.sliceSfxEnabled; break;
            case 5: m_settings.failMode          = !m_settings.failMode; break;
            case 6: m_settings.motionSensitivity = std::clamp(m_settings.motionSensitivity + dir * 0.1f, 0.5f, 2.2f); break;
            case 7: m_settings.analogSensitivity = std::clamp(m_settings.analogSensitivity + dir * 0.1f, 0.5f, 1.8f); break;
            case 8: m_settings.noteSpeed         = std::clamp(m_settings.noteSpeed + dir * 1.0f, 10.0f, 26.0f); break;
            case 9: m_settings.audioOffsetMs     = std::clamp(m_settings.audioOffsetMs + dir * 10.0f, -150.0f, 150.0f); break;
            case 10: m_settings.hapticFeedback   = !m_settings.hapticFeedback; break;
        }
    }

    if (m_input.pressed(HidNpadButton_B)) {
        m_audio.playSfx(SfxType::MenuMove);
        m_screen = AppScreen::MainMenu;
    }
}

void Game::updateAbout(float dt) {
    (void)dt;
    if (m_input.pressed(HidNpadButton_Y)) {
        m_settings.language = (m_settings.language == Language::English) ? Language::Indonesian : Language::English;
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
               ? L("DETACHED JOY-CON MOTION [CALIBRATED]",       "JOY-CON LEPAS: SENSOR GERAK [TERKALIBRASI]")
               : L("DETACHED JOY-CON MOTION [NEEDS CALIBRATION]", "JOY-CON LEPAS: SENSOR GERAK [PERLU KALIBRASI]"))
        : L("ATTACHED MODE: DUAL ANALOG STICKS", "MODE TERPASANG: DUA ANALOG STICK");

    glm::vec3 badgeCol = isMotion
        ? (m_input.isMotionCalibrated() ? palette::NeonGreen : palette::ElectricYel)
        : spec.leftColor;

    m_renderer.drawText(24.0f, 14.0f, 2.1f, modeBadge, glm::vec4(badgeCol, 1.0f), true);

    char rightInfo[80];
    std::snprintf(rightInfo, sizeof(rightInfo), "%s  |  %dP  |  %d FPS",
                  (m_settings.language == Language::Indonesian ? "ID" : "EN"),
                  m_renderer.getHeight(), static_cast<int>(std::round(m_fpsSmooth)));
    m_renderer.drawText(960.0f, 14.0f, 2.1f, rightInfo, glm::vec4(palette::White, 0.94f));
}

void Game::renderAppletWarning() {
    m_renderer.renderStage(m_timeSec, 0.15f, 3.0f, m_settings.theme);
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

void Game::renderMainMenu() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    float beat = 0.25f + 0.20f * std::sin(m_timeSec * 4.4f);
    m_renderer.renderStage(m_timeSec, beat, 9.0f, m_settings.theme);
    m_renderer.renderMenuShowcaseSabers(m_timeSec, beat, m_settings.theme);

    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawTextCentered(485.0f, 72.0f, 7.6f, "SWITCH", glm::vec4(spec.leftColor, 1.0f), true);
    m_renderer.drawTextCentered(815.0f, 72.0f, 7.6f, "SABER",  glm::vec4(spec.rightColor, 1.0f), true);
    m_renderer.drawTextCentered(640.0f, 140.0f, 2.2f,
                                L("3D RHYTHM SABER  //  ENCHOR.US READY  //  V2.0",
                                  "GAME RITME 3D  //  DUKUNGAN ENCHOR.US  //  V2.0"),
                                glm::vec4(palette::White, 0.92f));

    m_renderer.drawNeonPanel(350.0f, 178.0f, 580.0f, 470.0f, spec.accentColor, 0.85f);

    const char* items[7] = {
        L("PLAY LOCAL TRACKS",         "MAIN LAGU LOKAL"),
        L("ENCHOR.US ONLINE SONGS",    "LAGU ONLINE ENCHOR.US"),
        L("STAGE THEMES",              "TEMA PANGGUNG"),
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
    m_renderer.renderStage(m_timeSec, 0.25f, 6.0f, m_settings.theme);
    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawText(55.0f, 64.0f, 4.0f, L("SONG LIBRARY", "KOLEKSI LAGU"), glm::vec4(spec.leftColor, 1.0f), true);
    m_renderer.drawText(55.0f, 106.0f, 2.0f,
                        L("BUILT-IN SYNTH + DOWNLOADED ENCHOR.US TRACKS",
                          "LAGU BAWAAN + LAGU UNDUHAN ENCHOR.US"),
                        glm::vec4(palette::White, 0.90f));

    // Dynamic Enchor.us Difficulty Selector Panel
    m_renderer.drawNeonPanel(760.0f, 58.0f, 465.0f, 74.0f, spec.rightColor, 0.88f);
    std::string diffTxt = std::string("< ") + L("LEVEL: ", "LEVEL: ") + diffLabel(m_difficulty) + " >";
    m_renderer.drawTextCentered(992.0f, 70.0f, 2.4f, diffTxt, glm::vec4(palette::ElectricYel, 1.0f), true);

    // Visual available difficulty badges matching selected song's Enchor.us chart levels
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

    // Track preview detail card
    m_renderer.drawNeonPanel(845.0f, 148.0f, 380.0f, 495.0f, spec.accentColor, 0.86f);
    if (!m_localSongs.empty()) {
        const auto& s = m_localSongs[std::clamp(m_songIdx, 0, static_cast<int>(m_localSongs.size()) - 1)];
        m_renderer.drawText(870.0f, 176.0f, 2.7f, truncateText(s.title, 18), glm::vec4(palette::White, 1.0f), true);
        m_renderer.drawText(870.0f, 216.0f, 2.0f, std::string(L("ARTIST: ", "ARTIS: ")) + truncateText(s.artist, 18),
                            glm::vec4(spec.leftColor, 1.0f));
        m_renderer.drawText(870.0f, 248.0f, 2.0f, std::string("AUTHOR: ") + truncateText(s.author, 18),
                            glm::vec4(0.86f, 0.90f, 0.98f, 1.0f));

        char meta[64];
        std::snprintf(meta, sizeof(meta), "TEMPO: %d BPM", static_cast<int>(s.bpm));
        m_renderer.drawText(870.0f, 288.0f, 2.1f, meta, glm::vec4(palette::ElectricYel, 1.0f));

        std::snprintf(meta, sizeof(meta), "%s: %d:%02d", L("LENGTH", "DURASI"),
                      static_cast<int>(s.durationSec) / 60, static_cast<int>(s.durationSec) % 60);
        m_renderer.drawText(870.0f, 324.0f, 2.1f, meta, glm::vec4(palette::NeonGreen, 1.0f));

        m_renderer.drawText(870.0f, 368.0f, 1.9f, L("AVAILABLE LEVELS:", "LEVEL TERSEDIA:"),
                            glm::vec4(0.75f, 0.82f, 0.94f, 1.0f));
        m_renderer.drawText(870.0f, 396.0f, 2.1f, formatDiffBadges(s.availableDiffMask),
                            glm::vec4(palette::ElectricYel, 1.0f));

        m_renderer.drawText(870.0f, 440.0f, 1.9f, L("SOURCE:", "SUMBER:"), glm::vec4(0.70f, 0.76f, 0.88f, 1.0f));
        m_renderer.drawText(870.0f, 468.0f, 2.1f,
                            (s.builtinIdx >= 0) ? L("BUILT-IN SYNTH", "SYNTH BAWAAN") : "ENCHOR.US SNG",
                            glm::vec4(spec.rightColor, 1.0f));

        m_renderer.drawNeonPanel(872.0f, 550.0f, 326.0f, 62.0f, palette::NeonGreen, 0.92f);
        m_renderer.drawTextCentered(1035.0f, 571.0f, 2.6f, L("PRESS A TO PLAY", "TEKAN A UNTUK MAIN"),
                                    glm::vec4(palette::White, 1.0f), true);
    }

    m_renderer.drawRect(0.0f, 668.0f, 1280.0f, 52.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    m_renderer.drawTextCentered(640.0f, 686.0f, 2.0f,
                                L("[A] PLAY    [L/R] DIFFICULTY    [X] CALIBRATE    [B] BACK",
                                  "[A] MAIN    [L/R] LEVEL    [X] KALIBRASI    [B] KEMBALI"),
                                glm::vec4(spec.leftColor, 0.95f));
    m_renderer.endUI();
}

void Game::renderEnchorBrowser() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    m_renderer.renderStage(m_timeSec, 0.2f, 5.0f, m_settings.theme);
    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawText(55.0f, 62.0f, 3.8f, "ENCHOR.US ONLINE", glm::vec4(spec.rightColor, 1.0f), true);

    std::string qLabel = m_enchorQuery.empty()
        ? L("QUERY: [TRENDING]", "PENCARIAN: [POPULER]")
        : (std::string(L("QUERY: \"", "CARI: \"")) + truncateText(m_enchorQuery, 20) + "\"");
    m_renderer.drawNeonPanel(750.0f, 58.0f, 475.0f, 48.0f, spec.leftColor, 0.88f);
    m_renderer.drawText(770.0f, 74.0f, 2.1f, qLabel, glm::vec4(palette::White, 1.0f));

    // Status & download progress bar
    m_renderer.drawNeonPanel(55.0f, 118.0f, 1170.0f, 46.0f, spec.accentColor, 0.88f);
    m_renderer.drawText(76.0f, 134.0f, 2.0f, truncateText(m_enchor.getStatusMessage(), 72),
                        glm::vec4(palette::ElectricYel, 1.0f));
    if (m_enchor.isBusy() && m_enchor.getDownloadProgress() > 0.0f) {
        m_renderer.drawProgressBar(920.0f, 128.0f, 280.0f, 24.0f, m_enchor.getDownloadProgress(), palette::NeonGreen);
    }

    // Results list (with Author + Available Difficulty pills)
    m_renderer.drawNeonPanel(55.0f, 174.0f, 1170.0f, 424.0f, spec.leftColor, 0.86f);
    auto results = m_enchor.getResults();
    int maxVisible = 6;
    int startIdx = std::max(0, m_enchorIdx - 2);
    for (int i = 0; i < maxVisible && (startIdx + i) < static_cast<int>(results.size()); ++i) {
        int idx = startIdx + i;
        const auto& r = results[idx];
        float y = 188.0f + static_cast<float>(i) * 66.0f;
        bool sel = (idx == m_enchorIdx);

        if (sel) {
            m_renderer.drawNeonPanel(74.0f, y, 1132.0f, 58.0f, spec.rightColor, 0.94f);
        } else {
            m_renderer.drawRect(78.0f, y, 1124.0f, 56.0f, glm::vec4(0.06f, 0.07f, 0.14f, 0.68f));
        }

        m_renderer.drawText(96.0f, y + 10.0f, 2.2f, truncateText(r.name + " - " + r.artist, 48),
                            glm::vec4(palette::White, 1.0f), sel);
        m_renderer.drawText(96.0f, y + 36.0f, 1.7f,
                            truncateText("AUTHOR: " + r.author + "  |  " + r.genre + "  |  LVL: " + formatDiffBadges(r.availableDiffMask), 62),
                            glm::vec4(spec.leftColor, 0.90f));

        std::string badge = r.downloaded ? L("[PLAY READY]", "[SIAP MAIN]") : L("[DOWNLOAD .SNG]", "[UNDUH .SNG]");
        glm::vec3 bCol = r.downloaded ? palette::NeonGreen : palette::ElectricYel;
        m_renderer.drawText(985.0f, y + 20.0f, 1.9f, badge, glm::vec4(bCol, 1.0f), sel);
    }

    // Active Pagination Bar (always clearly visible!)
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
    m_renderer.drawTextCentered(640.0f, 686.0f, 2.0f,
                                L("[Y] SEARCH KEYBOARD    [A] DOWNLOAD / PLAY    [L/R] PAGE    [B] BACK",
                                  "[Y] CARI KEYBOARD    [A] UNDUH / MAIN    [L/R] HALAMAN    [B] KEMBALI"),
                                glm::vec4(spec.leftColor, 0.95f));
    m_renderer.endUI();
}

void Game::renderThemeSelect() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    float beat = 0.25f + 0.22f * std::sin(m_timeSec * 4.0f);

    // Live full-screen 3D world preview behind compact selector card!
    m_renderer.renderStage(m_timeSec, beat, 10.0f, m_settings.theme);
    m_renderer.renderMenuShowcaseSabers(m_timeSec, beat, m_settings.theme);

    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawNeonPanel(210.0f, 64.0f, 860.0f, 138.0f, spec.leftColor, 0.86f);
    m_renderer.drawTextCentered(640.0f, 84.0f, 3.6f,
                                L("STAGE THEME SELECTOR", "PILIH TEMA PANGGUNG"),
                                glm::vec4(spec.leftColor, 1.0f), true);

    std::string themeTitle = std::string("<  ") + L(spec.nameEn, spec.nameId) + "  >";
    m_renderer.drawTextCentered(640.0f, 128.0f, 3.0f, themeTitle, glm::vec4(palette::ElectricYel, 1.0f), true);
    m_renderer.drawTextCentered(640.0f, 168.0f, 1.9f, L(spec.descEn, spec.descId), glm::vec4(palette::White, 0.92f));

    // Bottom theme pills strip
    constexpr int kThemeCount = static_cast<int>(StageTheme::Count);
    float pillW = 224.0f;
    float startX = 640.0f - (static_cast<float>(kThemeCount) * pillW + static_cast<float>(kThemeCount - 1) * 12.0f) * 0.5f;
    for (int i = 0; i < kThemeCount; ++i) {
        const ThemeSpec ts = getThemeSpec(static_cast<StageTheme>(i));
        float px = startX + static_cast<float>(i) * (pillW + 12.0f);
        bool sel = (i == m_themeIdx);
        if (sel) {
            m_renderer.drawNeonPanel(px, 578.0f, pillW, 66.0f, ts.leftColor, 0.94f);
        } else {
            m_renderer.drawRect(px, 582.0f, pillW, 58.0f, glm::vec4(0.04f, 0.05f, 0.10f, 0.78f));
        }
        // Color preview swatches (Left Saber + Sky + Right Saber)
        m_renderer.drawRect(px + 14.0f, 592.0f, 22.0f, 12.0f, glm::vec4(ts.leftColor, 1.0f));
        m_renderer.drawRect(px + 40.0f, 592.0f, 22.0f, 12.0f, glm::vec4(ts.skyHorizon, 1.0f));
        m_renderer.drawRect(px + 66.0f, 592.0f, 22.0f, 12.0f, glm::vec4(ts.rightColor, 1.0f));
        m_renderer.drawText(px + 14.0f, 614.0f, 1.65f, truncateText(L(ts.nameEn, ts.nameId), 19),
                            glm::vec4(sel ? palette::White : glm::vec3(0.75f, 0.80f, 0.90f), 1.0f), sel);
    }

    m_renderer.drawRect(0.0f, 668.0f, 1280.0f, 52.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    m_renderer.drawTextCentered(640.0f, 686.0f, 2.0f,
                                L("[LEFT/RIGHT] PREVIEW THEME    [A / B] APPLY & BACK",
                                  "[KIRI/KANAN] PRATINJAU TEMA    [A / B] TERAPKAN & KEMBALI"),
                                glm::vec4(spec.leftColor, 0.95f));
    m_renderer.endUI();
}

void Game::renderCalibration() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    m_renderer.renderStage(m_timeSec, 0.2f, 4.0f, m_settings.theme);
    m_renderer.renderCalibrationPreview(m_input.getLeftSaber(), m_input.getRightSaber(),
                                        m_calStarted ? m_input.getCalibrationProgress() : 0.0f,
                                        m_settings.theme);

    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawNeonPanel(190.0f, 78.0f, 900.0f, 185.0f, spec.leftColor, 0.88f);
    m_renderer.drawTextCentered(640.0f, 102.0f, 3.6f,
                                L("JOY-CON SENSOR CALIBRATION", "KALIBRASI SENSOR JOY-CON"),
                                glm::vec4(spec.leftColor, 1.0f), true);

    if (m_input.getControlMode() == ControlMode::DualAnalog) {
        m_renderer.drawTextCentered(640.0f, 154.0f, 2.1f,
                                    L("JOY-CONS ARE ATTACHED (DUAL ANALOG MODE ACTIVE)",
                                      "JOY-CON TERPASANG (MODE DUA ANALOG AKTIF)"),
                                    glm::vec4(palette::ElectricYel, 1.0f));
        m_renderer.drawTextCentered(640.0f, 192.0f, 1.9f,
                                    L("DETACH BOTH JOY-CONS TO CALIBRATE MOTION SENSORS, OR PRESS B",
                                      "LEPAS KEDUA JOY-CON UNTUK KALIBRASI SENSOR GERAK, ATAU TEKAN B"),
                                    glm::vec4(0.85f, 0.90f, 0.98f, 1.0f));
    } else if (!m_calStarted) {
        m_renderer.drawTextCentered(640.0f, 152.0f, 2.2f,
                                    L("POINT BOTH JOY-CONS STRAIGHT AT THE SCREEN",
                                      "ARAHKAN KEDUA JOY-CON LURUS KE LAYAR"),
                                    glm::vec4(palette::White, 1.0f), true);
        m_renderer.drawTextCentered(640.0f, 194.0f, 2.0f,
                                    L("HOLD STEADY AND PRESS [A] TO LOCK ORIENTATION",
                                      "TAHAN DIAM DAN TEKAN [A] UNTUK MENGUNCI ORIENTASI"),
                                    glm::vec4(palette::NeonGreen, 1.0f));
    } else {
        m_renderer.drawTextCentered(640.0f, 152.0f, 2.4f,
                                    L("CALIBRATING GYROSCOPE... HOLD STEADY!",
                                      "MENGKALIBRASI GYROSCOPE... TAHAN DIAM!"),
                                    glm::vec4(palette::NeonGreen, 1.0f), true);
        m_renderer.drawProgressBar(310.0f, 198.0f, 660.0f, 32.0f,
                                   m_input.getCalibrationProgress(), palette::NeonGreen);
    }

    m_renderer.drawRect(0.0f, 668.0f, 1280.0f, 52.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    m_renderer.drawTextCentered(640.0f, 686.0f, 2.0f,
                                L("[A] START CALIBRATION    [X] QUICK RECENTER    [B] BACK",
                                  "[A] MULAI KALIBRASI    [X] RECENTER CEPAT    [B] KEMBALI"),
                                glm::vec4(spec.leftColor, 0.95f));
    m_renderer.endUI();
}

void Game::renderGameplay() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    float songTime   = m_audio.getSongTimeSec() + (m_settings.audioOffsetMs * 0.001f);
    float beat       = m_audio.getBeatEnergy();
    float drumEnergy = m_audio.getDrumEnergy();

    std::array<float, 16> spectrum{};
    std::array<float, 32> waveform{};
    m_audio.getSpectrum(spectrum);
    m_audio.getWaveform(waveform);

    m_renderer.renderStage(m_timeSec, beat, m_settings.noteSpeed * 0.75f, m_settings.theme);
    m_renderer.renderMusicVisualizer(m_settings.visualizer, spectrum, waveform, m_timeSec, beat, m_settings.theme);
    if (m_settings.sideFlashLights) {
        m_renderer.renderSideFlash3D(drumEnergy, m_timeSec, m_settings.theme);
    }
    m_renderer.renderBeatNotes(m_activeMap.notes, songTime, m_settings.noteSpeed, m_settings.theme);
    m_renderer.renderEffects(m_halves, m_sparks);
    m_renderer.renderSaber(m_input.getLeftSaber(),  spec.leftColor);
    m_renderer.renderSaber(m_input.getRightSaber(), spec.rightColor);

    m_renderer.beginUI();

    // Eye-safe drum-reactive soft edge flash overlay
    if (m_settings.sideFlashLights) {
        m_renderer.drawSideFlashOverlay(drumEnergy, m_settings.theme);
    }

    // Left HUD: Score & Combo
    m_renderer.drawNeonPanel(22.0f, 22.0f, 268.0f, 124.0f, spec.leftColor, 0.78f);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%07d", m_score.score);
    m_renderer.drawText(40.0f, 38.0f, 3.2f, buf, glm::vec4(palette::White, 1.0f), true);

    std::snprintf(buf, sizeof(buf), "%s %d  (x%d)", L("COMBO", "KOMBO"), m_score.combo, m_score.multiplier);
    m_renderer.drawText(40.0f, 84.0f, 2.0f, buf, glm::vec4(spec.leftColor, 1.0f));

    std::snprintf(buf, sizeof(buf), "%s %.1f%%  [%s]", L("ACC", "AKUR"), m_score.getAccuracyPct(), m_score.getRank());
    m_renderer.drawText(40.0f, 114.0f, 2.0f, buf, glm::vec4(palette::ElectricYel, 1.0f));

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
    m_renderer.renderStage(m_timeSec, 0.1f, 0.0f, m_settings.theme);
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
    m_renderer.renderStage(m_timeSec, 0.25f, 4.0f, m_settings.theme);
    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawNeonPanel(240.0f, 92.0f, 800.0f, 520.0f, m_songFailed ? palette::Magenta : spec.leftColor, 0.90f);
    m_renderer.drawTextCentered(640.0f, 122.0f, 4.2f,
                                m_songFailed ? L("STAGE FAILED", "GAGAL") : L("STAGE CLEARED!", "LAGU SELESAI!"),
                                glm::vec4(m_songFailed ? palette::Magenta : palette::NeonGreen, 1.0f), true);
    m_renderer.drawTextCentered(640.0f, 174.0f, 2.3f, m_activeMap.title, glm::vec4(palette::White, 1.0f));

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
    m_renderer.renderStage(m_timeSec, 0.2f, 5.0f, m_settings.theme);
    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawText(70.0f, 62.0f, 3.8f, L("SETTINGS & CONTROLS", "PENGATURAN & KONTROL"),
                        glm::vec4(spec.leftColor, 1.0f), true);
    m_renderer.drawNeonPanel(70.0f, 118.0f, 1140.0f, 526.0f, spec.accentColor, 0.88f);

    const char* labels[11] = {
        L("LANGUAGE",                  "BAHASA"),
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

    std::string vals[11];
    vals[0] = (m_settings.language == Language::Indonesian) ? "BAHASA INDONESIA" : "ENGLISH";
    vals[1] = L(spec.nameEn, spec.nameId);
    vals[2] = visualizerLabel(m_settings.visualizer);
    vals[3] = m_settings.sideFlashLights ? L("ON", "AKTIF") : L("OFF", "MATI");
    vals[4] = m_settings.sliceSfxEnabled ? L("ON", "AKTIF") : L("OFF", "MATI");
    vals[5] = m_settings.failMode        ? L("ON", "AKTIF") : L("OFF", "MATI");

    char numBuf[32];
    std::snprintf(numBuf, sizeof(numBuf), "%.1fX", m_settings.motionSensitivity); vals[6] = numBuf;
    std::snprintf(numBuf, sizeof(numBuf), "%.1fX", m_settings.analogSensitivity); vals[7] = numBuf;
    std::snprintf(numBuf, sizeof(numBuf), "%.0f",  m_settings.noteSpeed);         vals[8] = numBuf;
    std::snprintf(numBuf, sizeof(numBuf), "%+.0f MS", m_settings.audioOffsetMs);  vals[9] = numBuf;
    vals[10] = m_settings.hapticFeedback ? L("ON", "AKTIF") : L("OFF", "MATI");

    constexpr int kVisible = 8;
    int startIdx = std::clamp(m_settingsIdx - 3, 0, 11 - kVisible);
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
        m_renderer.drawText(1158.0f - vw, y + 16.0f, 2.2f, vStr, glm::vec4(palette::ElectricYel, 1.0f), sel);
    }

    m_renderer.drawText(104.0f, 608.0f, 1.8f,
                        L("DETACHED MODE: PRESS [-] OR [L3+R3] ANYTIME TO RECENTER SABERS",
                          "MODE LEPAS: TEKAN [-] ATAU [L3+R3] KAPAN SAJA UNTUK RECENTER SABER"),
                        glm::vec4(palette::NeonGreen, 0.95f));

    m_renderer.drawRect(0.0f, 668.0f, 1280.0f, 52.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    m_renderer.drawTextCentered(640.0f, 686.0f, 2.0f,
                                L("[UP/DOWN] SELECT    [LEFT/RIGHT/A] CHANGE    [B] BACK",
                                  "[ATAS/BAWAH] PILIH    [KIRI/KANAN/A] UBAH    [B] KEMBALI"),
                                glm::vec4(spec.leftColor, 0.95f));
    m_renderer.endUI();
}

void Game::renderAbout() {
    const ThemeSpec spec = getThemeSpec(m_settings.theme);
    m_renderer.renderStage(m_timeSec, 0.22f, 4.5f, m_settings.theme);
    m_renderer.renderMenuShowcaseSabers(m_timeSec, 0.22f, m_settings.theme);
    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawNeonPanel(115.0f, 70.0f, 1050.0f, 574.0f, spec.leftColor, 0.88f);
    m_renderer.drawTextCentered(640.0f, 96.0f, 4.0f,
                                L("ABOUT SWITCHSABER", "TENTANG SWITCHSABER"),
                                glm::vec4(spec.leftColor, 1.0f), true);

    m_renderer.drawText(160.0f, 162.0f, 2.3f, "SWITCHSABER V2.0.0  -  NINTENDO SWITCH 3D RHYTHM HOMEBREW",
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
