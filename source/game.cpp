#include "game.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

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

const char* difficultyName(Difficulty d) {
    switch (d) {
        case Difficulty::Normal: return "NORMAL";
        case Difficulty::Hard:   return "HARD";
        case Difficulty::Expert: return "EXPERT";
    }
    return "HARD";
}

std::string truncateText(const std::string& s, size_t maxLen) {
    if (s.size() <= maxLen) return s;
    return s.substr(0, maxLen - 3) + "...";
}

} // namespace

Game::Game() = default;

Game::~Game() {
    shutdown();
}

bool Game::init() {
    if (!m_renderer.init()) return false;
    m_input.init();
    m_audio.init();
    refreshLocalSongs();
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
}

bool Game::tick(float dt) {
    dt = std::clamp(dt, 0.001f, 0.05f);
    m_timeSec += dt;

    float instFps = 1.0f / dt;
    m_fpsSmooth = m_fpsSmooth * 0.92f + instFps * 0.08f;

    m_input.update(dt, m_settings);

    // Check if background Enchor.us download just finished
    std::string savedPath;
    if (m_enchor.consumeDownloadComplete(savedPath)) {
        m_audio.playSfx(SfxType::CalibrateDone);
        refreshLocalSongs();
    }

    switch (m_screen) {
        case AppScreen::MainMenu:      updateMainMenu(dt);      break;
        case AppScreen::SongSelect:    updateSongSelect(dt);    break;
        case AppScreen::EnchorBrowser: updateEnchorBrowser(dt); break;
        case AppScreen::Calibration:   updateCalibration(dt);   break;
        case AppScreen::Gameplay:      updateGameplay(dt);      break;
        case AppScreen::Pause:         updatePause(dt);         break;
        case AppScreen::Results:       updateResults(dt);       break;
        case AppScreen::Settings:      updateSettings(dt);      break;
    }

    float beatEnergy = m_audio.isPlaying() ? m_audio.getBeatEnergy()
                                           : (0.25f + 0.2f * std::sin(m_timeSec * 4.2f));
    m_renderer.beginFrame(m_timeSec, beatEnergy);

    switch (m_screen) {
        case AppScreen::MainMenu:      renderMainMenu();      break;
        case AppScreen::SongSelect:    renderSongSelect();    break;
        case AppScreen::EnchorBrowser: renderEnchorBrowser(); break;
        case AppScreen::Calibration:   renderCalibration();   break;
        case AppScreen::Gameplay:      renderGameplay();      break;
        case AppScreen::Pause:         renderPause();         break;
        case AppScreen::Results:       renderResults();       break;
        case AppScreen::Settings:      renderSettings();      break;
    }

    m_renderer.endFrame();
    return !m_shouldExit;
}

void Game::startSelectedSong(bool requireCalibrationCheck) {
    if (m_localSongs.empty()) return;
    m_activeSong = m_localSongs[std::clamp(m_songIdx, 0, static_cast<int>(m_localSongs.size()) - 1)];

    // Mandatory calibration prompt before gameplay when Joy-Cons are detached and not yet calibrated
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
    m_score = ScoreState{};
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
                // Fallback to beat-synced synth clock if audio codec inside .sng is missing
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

void Game::updateMainMenu(float dt) {
    (void)dt;
    constexpr int kMenuCount = 5;
    if (m_input.pressed(HidNpadButton_AnyUp)) {
        m_menuIdx = (m_menuIdx + kMenuCount - 1) % kMenuCount;
        m_audio.playSfx(SfxType::MenuMove);
    } else if (m_input.pressed(HidNpadButton_AnyDown)) {
        m_menuIdx = (m_menuIdx + 1) % kMenuCount;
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
                m_pendingLaunch = false;
                m_calReturnTo   = AppScreen::MainMenu;
                m_calStarted    = false;
                m_screen        = AppScreen::Calibration;
                break;
            case 3:
                m_screen = AppScreen::Settings;
                break;
            case 4:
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
            m_audio.playSfx(SfxType::MenuMove);
        } else if (m_input.pressed(HidNpadButton_AnyDown)) {
            m_songIdx = (m_songIdx + 1) % count;
            m_audio.playSfx(SfxType::MenuMove);
        }
    }

    if (m_input.pressed(HidNpadButton_AnyLeft) || m_input.pressed(HidNpadButton_L)) {
        int d = (static_cast<int>(m_difficulty) + 2) % 3;
        m_difficulty = static_cast<Difficulty>(d);
        m_audio.playSfx(SfxType::MenuMove);
    } else if (m_input.pressed(HidNpadButton_AnyRight) || m_input.pressed(HidNpadButton_R)) {
        int d = (static_cast<int>(m_difficulty) + 1) % 3;
        m_difficulty = static_cast<Difficulty>(d);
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

    // Search with native Switch keyboard
    if (m_input.pressed(HidNpadButton_Y) && !m_enchor.isBusy()) {
        std::string typed;
        if (m_input.showKeyboard("Search Enchor.us Songs / Artists", m_enchorQuery, typed)) {
            m_enchorQuery = typed;
            m_enchorPage  = 1;
            m_enchorIdx   = 0;
            m_enchor.searchAsync(m_enchorQuery, m_enchorPage);
        }
    }

    // Pagination
    if (m_input.pressed(HidNpadButton_R) && !m_enchor.isBusy()) {
        m_enchorPage++;
        m_enchorIdx = 0;
        m_enchor.searchAsync(m_enchorQuery, m_enchorPage);
    } else if (m_input.pressed(HidNpadButton_L) && m_enchorPage > 1 && !m_enchor.isBusy()) {
        m_enchorPage--;
        m_enchorIdx = 0;
        m_enchor.searchAsync(m_enchorQuery, m_enchorPage);
    }

    // Download or Play selected track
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

    // Check dual saber collisions against active rhythm blocks
    checkSaberHits(m_input.getLeftSaber(),  SaberSide::Left,  songTime);
    checkSaberHits(m_input.getRightSaber(), SaberSide::Right, songTime);

    // Detect missed notes passing behind player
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
                addPopup("MISS", palette::Magenta, n.lane, n.row);
            }
        }
    }

    updateEffects(dt);

    // Check fail condition
    if (!m_settings.noFailMode && m_score.health <= 0.001f) {
        m_songFailed = true;
        m_audio.stopTrack();
        m_screen = AppScreen::Results;
        return;
    }

    // Check song completion
    if (!m_audio.isPlaying() || songTime >= m_activeMap.durationSec) {
        m_audio.stopTrack();
        m_screen = AppScreen::Results;
    }
}

void Game::checkSaberHits(const SaberPose& saber, SaberSide side, float songTime) {
    for (auto& n : m_activeMap.notes) {
        if (n.hit || n.missed) continue;

        float dt = n.timeSec - songTime;
        if (dt > 0.16f || dt < -0.16f) continue;

        float z = -dt * m_settings.noteSpeed;
        glm::vec3 notePos = Renderer::noteWorldPosition(n.lane, n.row, z);

        float distSq = segmentPointDistSq(saber.hiltPos, saber.tipPos, notePos);
        float hitRadius = (n.shape == BlockShape::WideBar) ? 0.56f : 0.48f;
        if (distSq > hitRadius * hitRadius) continue;

        // Hazard mine hit
        if (n.shape == BlockShape::Mine) {
            n.hit = true;
            m_score.combo = 0;
            m_score.multiplier = 1;
            m_score.health = std::max(0.0f, m_score.health - 0.15f);
            m_audio.playSfx(SfxType::SaberMiss);
            m_input.pulseRumble(side, 0.8f, m_settings.hapticFeedback);
            addPopup("MINE!", glm::vec3(1.0f, 0.3f, 0.0f), n.lane, n.row);
            continue;
        }

        // Must match saber side color
        if (n.side != side) continue;

        // Require a real swing motion (relaxed slightly for Dual Analog responsiveness)
        float minSpeed = (m_input.getControlMode() == ControlMode::JoyConMotion) ? 1.1f : 0.45f;
        if (saber.swingSpeed < minSpeed && std::fabs(dt) > 0.08f) continue;

        n.hit = true;

        // Validate cut direction angle
        bool angleOk = true;
        if (n.direction != CutDirection::Any && saber.swingSpeed > 0.35f) {
            glm::vec2 cutDir = cutDirectionVector(n.direction);
            glm::vec2 swing2D = glm::normalize(glm::vec2(saber.tipVelocity.x, saber.tipVelocity.y));
            float alignment = glm::dot(swing2D, cutDir);
            angleOk = (alignment >= 0.32f);
        }

        glm::vec3 col = (side == SaberSide::Left) ? palette::Cyan : palette::Magenta;
        spawnSliceVfx(notePos, saber.tipVelocity, col);
        m_input.pulseRumble(side, angleOk ? 0.55f : 0.25f, m_settings.hapticFeedback);

        if (angleOk) {
            m_score.combo++;
            if (m_score.combo > m_score.maxCombo) m_score.maxCombo = m_score.combo;
            m_score.multiplier = std::min(8, 1 + m_score.combo / 8);

            float timingErr = std::fabs(dt);
            if (timingErr <= 0.075f) {
                m_score.perfectHits++;
                m_score.score += 115 * m_score.multiplier;
                m_score.accuracySum += 1.0f;
                addPopup("PERFECT +115", palette::NeonGreen, n.lane, n.row);
            } else {
                m_score.goodHits++;
                m_score.score += 80 * m_score.multiplier;
                m_score.accuracySum += 0.78f;
                addPopup("GOOD +80", palette::ElectricYel, n.lane, n.row);
            }
            m_score.health = std::min(1.0f, m_score.health + 0.04f);
            m_audio.playSfx(SfxType::SaberSlice);
        } else {
            m_score.badAngleHits++;
            m_score.score += 25;
            m_score.accuracySum += 0.30f;
            m_score.combo = 0;
            m_score.multiplier = 1;
            m_audio.playSfx(SfxType::SaberMiss);
            addPopup("WRONG ANGLE", palette::Magenta, n.lane, n.row);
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
        h.vel     = glm::vec3(perp.x * 2.2f * s, perp.y * 1.8f * s + 1.2f, -2.5f);
        h.rot     = glm::vec3(0.0f);
        h.rotVel  = glm::vec3(4.5f * s, 6.2f * s, 5.0f * s);
        h.color   = color;
        h.life    = 0.65f;
        h.maxLife = 0.65f;
        m_halves.push_back(h);
    }

    for (int i = 0; i < 14; ++i) {
        float a = static_cast<float>(i) * (6.2831853f / 14.0f) + m_timeSec * 3.0f;
        float spd = 2.8f + static_cast<float>(i % 4) * 1.3f;
        SparkParticle sp{};
        sp.pos     = pos;
        sp.vel     = glm::vec3(std::cos(a) * spd, std::sin(a) * spd + 0.8f, -1.5f + static_cast<float>(i % 3));
        sp.color   = (i % 3 == 0) ? palette::White : color;
        sp.life    = 0.38f;
        sp.maxLife = 0.38f;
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
    constexpr int kCount = 6;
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
            case 0: m_settings.motionSensitivity = std::clamp(m_settings.motionSensitivity + dir * 0.1f, 0.5f, 2.2f); break;
            case 1: m_settings.analogSensitivity = std::clamp(m_settings.analogSensitivity + dir * 0.1f, 0.5f, 1.8f); break;
            case 2: m_settings.noteSpeed         = std::clamp(m_settings.noteSpeed + dir * 1.0f, 10.0f, 26.0f); break;
            case 3: m_settings.audioOffsetMs     = std::clamp(m_settings.audioOffsetMs + dir * 10.0f, -150.0f, 150.0f); break;
            case 4: m_settings.hapticFeedback    = !m_settings.hapticFeedback; break;
            case 5: m_settings.noFailMode        = !m_settings.noFailMode; break;
        }
    }

    if (m_input.pressed(HidNpadButton_B)) {
        m_audio.playSfx(SfxType::MenuMove);
        m_screen = AppScreen::MainMenu;
    }
}

//-----------------------------------------------------------------------------
// Rendering (HD Cyberpunk 3D + Neon UI)
//-----------------------------------------------------------------------------

void Game::renderTopStatusBar() {
    m_renderer.drawRect(0.0f, 0.0f, 1280.0f, 44.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    m_renderer.drawRect(0.0f, 43.0f, 1280.0f, 1.5f, glm::vec4(palette::Cyan, 0.55f));

    bool isMotion = (m_input.getControlMode() == ControlMode::JoyConMotion);
    std::string modeBadge = isMotion
        ? (m_input.isMotionCalibrated() ? "DETACHED JOY-CON MOTION [CALIBRATED]" : "DETACHED JOY-CON MOTION [NEEDS CALIBRATION]")
        : "ATTACHED MODE: DUAL ANALOG STICKS";

    glm::vec3 badgeCol = isMotion
        ? (m_input.isMotionCalibrated() ? palette::NeonGreen : palette::ElectricYel)
        : palette::Cyan;

    m_renderer.drawText(24.0f, 14.0f, 2.2f, modeBadge, glm::vec4(badgeCol, 1.0f), true);

    char rightInfo[64];
    std::snprintf(rightInfo, sizeof(rightInfo), "%dP  |  %d FPS",
                  m_renderer.getHeight(), static_cast<int>(std::round(m_fpsSmooth)));
    m_renderer.drawText(1035.0f, 14.0f, 2.2f, rightInfo, glm::vec4(palette::White, 0.92f));
}

void Game::renderMainMenu() {
    float beat = 0.25f + 0.22f * std::sin(m_timeSec * 4.4f);
    m_renderer.renderCyberpunkStage(m_timeSec, beat, 9.0f);
    m_renderer.renderMenuShowcaseSabers(m_timeSec, beat);

    m_renderer.beginUI();
    renderTopStatusBar();

    // Glowing Cyberpunk Hero Title
    m_renderer.drawTextCentered(485.0f, 92.0f, 8.2f, "SWITCH", glm::vec4(palette::Cyan, 1.0f), true);
    m_renderer.drawTextCentered(820.0f, 92.0f, 8.2f, "SABER",  glm::vec4(palette::Magenta, 1.0f), true);
    m_renderer.drawTextCentered(640.0f, 166.0f, 2.4f, "3D CYBERPUNK RHYTHM  //  ENCHOR.US READY",
                                glm::vec4(0.75f, 0.85f, 1.0f, 0.9f));

    // Semi-dark neon menu container
    m_renderer.drawNeonPanel(365.0f, 215.0f, 550.0f, 385.0f, palette::Purple, 0.82f);

    static const char* kItems[5] = {
        "PLAY LOCAL TRACKS",
        "ENCHOR.US ONLINE SONGS",
        "CALIBRATE JOY-CON SENSORS",
        "SETTINGS & CONTROLS",
        "EXIT TO HOMEBREW MENU"
    };

    for (int i = 0; i < 5; ++i) {
        float y = 242.0f + static_cast<float>(i) * 68.0f;
        bool sel = (i == m_menuIdx);
        glm::vec3 accent = (i % 2 == 0) ? palette::Cyan : palette::Magenta;

        if (sel) {
            float pulse = 0.85f + 0.15f * std::sin(m_timeSec * 8.0f);
            m_renderer.drawNeonPanel(392.0f, y, 496.0f, 54.0f, accent * pulse, 0.92f);
            m_renderer.drawText(415.0f, y + 17.0f, 2.8f, ">", glm::vec4(accent, 1.0f), true);
            m_renderer.drawText(448.0f, y + 17.0f, 2.7f, kItems[i], glm::vec4(palette::White, 1.0f), true);
        } else {
            m_renderer.drawRect(398.0f, y, 484.0f, 52.0f, glm::vec4(0.06f, 0.07f, 0.14f, 0.65f));
            m_renderer.drawText(448.0f, y + 17.0f, 2.5f, kItems[i], glm::vec4(0.68f, 0.74f, 0.86f, 0.9f));
        }
    }

    // Bottom neon control bar
    m_renderer.drawRect(0.0f, 668.0f, 1280.0f, 52.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    m_renderer.drawTextCentered(640.0f, 686.0f, 2.2f,
                                "[UP/DOWN] NAVIGATE    [A] SELECT    [+] EXIT",
                                glm::vec4(palette::Cyan, 0.92f));

    m_renderer.endUI();
}

void Game::renderSongSelect() {
    m_renderer.renderCyberpunkStage(m_timeSec, 0.25f, 6.0f);
    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawText(55.0f, 68.0f, 4.2f, "SONG LIBRARY", glm::vec4(palette::Cyan, 1.0f), true);
    m_renderer.drawText(55.0f, 110.0f, 2.1f, "BUILT-IN SYNTH + DOWNLOADED ENCHOR.US TRACKS",
                        glm::vec4(0.7f, 0.78f, 0.92f, 0.9f));

    // Difficulty selector badge
    m_renderer.drawNeonPanel(845.0f, 64.0f, 380.0f, 64.0f, palette::Magenta, 0.86f);
    std::string diffTxt = std::string("< DIFFICULTY: ") + difficultyName(m_difficulty) + " >";
    m_renderer.drawTextCentered(1035.0f, 86.0f, 2.5f, diffTxt, glm::vec4(palette::ElectricYel, 1.0f), true);

    // Song list panel
    m_renderer.drawNeonPanel(55.0f, 148.0f, 760.0f, 490.0f, palette::Cyan, 0.84f);

    int maxVisible = 7;
    int startIdx = std::max(0, m_songIdx - 3);
    for (int i = 0; i < maxVisible && (startIdx + i) < static_cast<int>(m_localSongs.size()); ++i) {
        int idx = startIdx + i;
        const auto& s = m_localSongs[idx];
        float y = 166.0f + static_cast<float>(i) * 65.0f;
        bool sel = (idx == m_songIdx);

        if (sel) {
            m_renderer.drawNeonPanel(72.0f, y, 726.0f, 56.0f, palette::Magenta, 0.92f);
        } else {
            m_renderer.drawRect(76.0f, y, 718.0f, 54.0f, glm::vec4(0.06f, 0.07f, 0.14f, 0.65f));
        }

        m_renderer.drawText(92.0f, y + 10.0f, 2.4f, truncateText(s.title, 34),
                            glm::vec4(sel ? palette::White : glm::vec3(0.8f, 0.85f, 0.95f), 1.0f), sel);
        m_renderer.drawText(92.0f, y + 34.0f, 1.8f, truncateText(s.artist + "  //  " + s.genre, 46),
                            glm::vec4(palette::Cyan, 0.85f));
    }

    // Track detail preview card
    m_renderer.drawNeonPanel(845.0f, 148.0f, 380.0f, 490.0f, palette::Purple, 0.84f);
    if (!m_localSongs.empty()) {
        const auto& s = m_localSongs[std::clamp(m_songIdx, 0, static_cast<int>(m_localSongs.size()) - 1)];
        m_renderer.drawText(870.0f, 178.0f, 2.8f, truncateText(s.title, 18), glm::vec4(palette::White, 1.0f), true);
        m_renderer.drawText(870.0f, 218.0f, 2.0f, "ARTIST: " + truncateText(s.artist, 18), glm::vec4(palette::Cyan, 1.0f));
        m_renderer.drawText(870.0f, 250.0f, 2.0f, "CHARTER: " + truncateText(s.charter, 17), glm::vec4(0.8f, 0.85f, 0.95f, 1.0f));

        char meta[64];
        std::snprintf(meta, sizeof(meta), "TEMPO: %d BPM", static_cast<int>(s.bpm));
        m_renderer.drawText(870.0f, 290.0f, 2.2f, meta, glm::vec4(palette::ElectricYel, 1.0f));

        std::snprintf(meta, sizeof(meta), "LENGTH: %d:%02d",
                      static_cast<int>(s.durationSec) / 60, static_cast<int>(s.durationSec) % 60);
        m_renderer.drawText(870.0f, 326.0f, 2.2f, meta, glm::vec4(palette::NeonGreen, 1.0f));

        m_renderer.drawText(870.0f, 385.0f, 2.0f, "SOURCE:", glm::vec4(0.65f, 0.7f, 0.85f, 1.0f));
        m_renderer.drawText(870.0f, 412.0f, 2.2f,
                            (s.builtinIdx >= 0) ? "BUILT-IN CYBER SYNTH" : "ENCHOR.US SNG CHART",
                            glm::vec4(palette::Magenta, 1.0f));

        m_renderer.drawNeonPanel(872.0f, 540.0f, 326.0f, 64.0f, palette::NeonGreen, 0.9f);
        m_renderer.drawTextCentered(1035.0f, 562.0f, 2.8f, "PRESS A TO PLAY", glm::vec4(palette::White, 1.0f), true);
    }

    m_renderer.drawRect(0.0f, 668.0f, 1280.0f, 52.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    m_renderer.drawTextCentered(640.0f, 686.0f, 2.1f,
                                "[A] PLAY    [L/R] DIFFICULTY    [X] CALIBRATE    [B] BACK",
                                glm::vec4(palette::Cyan, 0.92f));
    m_renderer.endUI();
}

void Game::renderEnchorBrowser() {
    m_renderer.renderCyberpunkStage(m_timeSec, 0.2f, 5.0f);
    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawText(55.0f, 66.0f, 4.0f, "ENCHOR.US ONLINE", glm::vec4(palette::Magenta, 1.0f), true);

    std::string qLabel = m_enchorQuery.empty() ? "QUERY: [TRENDING]" : ("QUERY: \"" + truncateText(m_enchorQuery, 22) + "\"");
    m_renderer.drawNeonPanel(750.0f, 62.0f, 475.0f, 52.0f, palette::Cyan, 0.85f);
    m_renderer.drawText(770.0f, 80.0f, 2.2f, qLabel, glm::vec4(palette::White, 1.0f));

    // Status & progress bar
    m_renderer.drawNeonPanel(55.0f, 126.0f, 1170.0f, 52.0f, palette::Purple, 0.86f);
    m_renderer.drawText(76.0f, 144.0f, 2.1f, truncateText(m_enchor.getStatusMessage(), 72),
                        glm::vec4(palette::ElectricYel, 1.0f));
    if (m_enchor.isBusy() && m_enchor.getDownloadProgress() > 0.0f) {
        m_renderer.drawProgressBar(920.0f, 138.0f, 280.0f, 26.0f, m_enchor.getDownloadProgress(), palette::NeonGreen);
    }

    // Results list
    m_renderer.drawNeonPanel(55.0f, 192.0f, 1170.0f, 456.0f, palette::Cyan, 0.84f);
    auto results = m_enchor.getResults();
    int maxVisible = 7;
    int startIdx = std::max(0, m_enchorIdx - 3);
    for (int i = 0; i < maxVisible && (startIdx + i) < static_cast<int>(results.size()); ++i) {
        int idx = startIdx + i;
        const auto& r = results[idx];
        float y = 208.0f + static_cast<float>(i) * 61.0f;
        bool sel = (idx == m_enchorIdx);

        if (sel) {
            m_renderer.drawNeonPanel(74.0f, y, 1132.0f, 54.0f, palette::Magenta, 0.92f);
        } else {
            m_renderer.drawRect(78.0f, y, 1124.0f, 52.0f, glm::vec4(0.06f, 0.07f, 0.14f, 0.65f));
        }

        m_renderer.drawText(96.0f, y + 9.0f, 2.3f, truncateText(r.name + " - " + r.artist, 52),
                            glm::vec4(palette::White, 1.0f), sel);
        m_renderer.drawText(96.0f, y + 33.0f, 1.8f, truncateText("CHARTER: " + r.charter + "  |  " + r.genre, 56),
                            glm::vec4(palette::Cyan, 0.85f));

        std::string badge = r.downloaded ? "[PLAY READY]" : "[DOWNLOAD .SNG]";
        glm::vec3 bCol = r.downloaded ? palette::NeonGreen : palette::ElectricYel;
        m_renderer.drawText(975.0f, y + 18.0f, 2.0f, badge, glm::vec4(bCol, 1.0f), sel);
    }

    m_renderer.drawRect(0.0f, 668.0f, 1280.0f, 52.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    m_renderer.drawTextCentered(640.0f, 686.0f, 2.1f,
                                "[Y] SEARCH KEYBOARD    [A] DOWNLOAD / PLAY    [L/R] PAGE    [B] BACK",
                                glm::vec4(palette::Cyan, 0.92f));
    m_renderer.endUI();
}

void Game::renderCalibration() {
    m_renderer.renderCyberpunkStage(m_timeSec, 0.2f, 4.0f);
    m_renderer.renderCalibrationPreview(m_input.getLeftSaber(), m_input.getRightSaber(),
                                        m_calStarted ? m_input.getCalibrationProgress() : 0.0f);

    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawNeonPanel(210.0f, 78.0f, 860.0f, 185.0f, palette::Cyan, 0.86f);
    m_renderer.drawTextCentered(640.0f, 102.0f, 3.8f, "JOY-CON SENSOR CALIBRATION",
                                glm::vec4(palette::Cyan, 1.0f), true);

    if (m_input.getControlMode() == ControlMode::DualAnalog) {
        m_renderer.drawTextCentered(640.0f, 155.0f, 2.2f,
                                    "JOY-CONS ARE CURRENTLY ATTACHED (DUAL ANALOG MODE)",
                                    glm::vec4(palette::ElectricYel, 1.0f));
        m_renderer.drawTextCentered(640.0f, 192.0f, 2.0f,
                                    "DETACH BOTH JOY-CONS TO CALIBRATE MOTION SENSORS, OR PRESS B",
                                    glm::vec4(0.8f, 0.85f, 0.95f, 1.0f));
    } else if (!m_calStarted) {
        m_renderer.drawTextCentered(640.0f, 154.0f, 2.3f,
                                    "POINT BOTH JOY-CONS STRAIGHT AT THE SCREEN",
                                    glm::vec4(palette::White, 1.0f), true);
        m_renderer.drawTextCentered(640.0f, 194.0f, 2.1f,
                                    "HOLD STEADY AND PRESS [A] TO LOCK ZERO-DRIFT ORIENTATION",
                                    glm::vec4(palette::NeonGreen, 1.0f));
    } else {
        m_renderer.drawTextCentered(640.0f, 152.0f, 2.5f,
                                    "CALIBRATING GYROSCOPE & ORIENTATION... HOLD STEADY!",
                                    glm::vec4(palette::NeonGreen, 1.0f), true);
        m_renderer.drawProgressBar(310.0f, 198.0f, 660.0f, 32.0f,
                                   m_input.getCalibrationProgress(), palette::NeonGreen);
    }

    m_renderer.drawRect(0.0f, 668.0f, 1280.0f, 52.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    m_renderer.drawTextCentered(640.0f, 686.0f, 2.1f,
                                "[A] START CALIBRATION    [X] QUICK RECENTER    [B] BACK",
                                glm::vec4(palette::Cyan, 0.92f));
    m_renderer.endUI();
}

void Game::renderGameplay() {
    float songTime = m_audio.getSongTimeSec() + (m_settings.audioOffsetMs * 0.001f);
    float beat = m_audio.getBeatEnergy();

    m_renderer.renderCyberpunkStage(m_timeSec, beat, m_settings.noteSpeed * 0.75f);
    m_renderer.renderBeatNotes(m_activeMap.notes, songTime, m_settings.noteSpeed);
    m_renderer.renderEffects(m_halves, m_sparks);
    m_renderer.renderSaber(m_input.getLeftSaber(),  palette::Cyan);
    m_renderer.renderSaber(m_input.getRightSaber(), palette::Magenta);

    m_renderer.beginUI();

    // Left HUD: Score & Combo
    m_renderer.drawNeonPanel(22.0f, 22.0f, 260.0f, 124.0f, palette::Cyan, 0.75f);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%07d", m_score.score);
    m_renderer.drawText(40.0f, 38.0f, 3.2f, buf, glm::vec4(palette::White, 1.0f), true);

    std::snprintf(buf, sizeof(buf), "COMBO %d  (x%d)", m_score.combo, m_score.multiplier);
    m_renderer.drawText(40.0f, 84.0f, 2.1f, buf, glm::vec4(palette::Cyan, 1.0f));

    std::snprintf(buf, sizeof(buf), "ACC %.1f%%  [%s]", m_score.getAccuracyPct(), m_score.getRank());
    m_renderer.drawText(40.0f, 114.0f, 2.0f, buf, glm::vec4(palette::ElectricYel, 1.0f));

    // Right HUD: Song info, FPS & Control badge
    m_renderer.drawNeonPanel(985.0f, 22.0f, 273.0f, 96.0f, palette::Magenta, 0.75f);
    m_renderer.drawText(1002.0f, 36.0f, 2.0f, truncateText(m_activeMap.title, 18), glm::vec4(palette::White, 1.0f));
    m_renderer.drawText(1002.0f, 62.0f, 1.8f,
                        (m_input.getControlMode() == ControlMode::JoyConMotion) ? "JOY-CON MOTION" : "DUAL ANALOG",
                        glm::vec4(palette::Magenta, 1.0f));
    if (m_settings.showFps) {
        std::snprintf(buf, sizeof(buf), "%d FPS  |  [+] PAUSE", static_cast<int>(std::round(m_fpsSmooth)));
        m_renderer.drawText(1002.0f, 88.0f, 1.8f, buf, glm::vec4(palette::NeonGreen, 1.0f));
    }

    // Bottom Center: Energy Health Bar & Song Progress
    float progress = std::clamp(songTime / std::max(1.0f, m_activeMap.durationSec), 0.0f, 1.0f);
    glm::vec3 hpCol = (m_score.health > 0.35f) ? palette::NeonGreen : palette::Magenta;
    m_renderer.drawText(340.0f, 650.0f, 1.8f, "ENERGY", glm::vec4(hpCol, 1.0f));
    m_renderer.drawProgressBar(430.0f, 646.0f, 420.0f, 18.0f, m_score.health, hpCol);
    m_renderer.drawProgressBar(340.0f, 676.0f, 600.0f, 10.0f, progress, palette::Cyan);

    // Floating hit judgment popups
    for (const auto& p : m_popups) {
        float a = std::clamp(p.life / p.maxLife, 0.0f, 1.0f);
        m_renderer.drawTextCentered(p.screenPos.x, p.screenPos.y, 2.6f, p.text, glm::vec4(p.color, a), true);
    }

    m_renderer.endUI();
}

void Game::renderPause() {
    m_renderer.renderCyberpunkStage(m_timeSec, 0.1f, 0.0f);
    m_renderer.beginUI();

    m_renderer.drawRect(0.0f, 0.0f, 1280.0f, 720.0f, glm::vec4(0.02f, 0.025f, 0.06f, 0.72f));
    m_renderer.drawNeonPanel(415.0f, 165.0f, 450.0f, 385.0f, palette::Magenta, 0.92f);
    m_renderer.drawTextCentered(640.0f, 195.0f, 4.2f, "PAUSED", glm::vec4(palette::Magenta, 1.0f), true);

    static const char* kPauseItems[4] = {
        "RESUME",
        "RESTART TRACK",
        "RECALIBRATE JOY-CON",
        "QUIT TO SONG LIST"
    };
    for (int i = 0; i < 4; ++i) {
        float y = 275.0f + static_cast<float>(i) * 62.0f;
        bool sel = (i == m_pauseIdx);
        if (sel) {
            m_renderer.drawNeonPanel(455.0f, y, 370.0f, 48.0f, palette::Cyan, 0.94f);
        }
        m_renderer.drawTextCentered(640.0f, y + 15.0f, 2.5f, kPauseItems[i],
                                    glm::vec4(sel ? palette::White : glm::vec3(0.75f, 0.8f, 0.9f), 1.0f), sel);
    }

    m_renderer.endUI();
}

void Game::renderResults() {
    m_renderer.renderCyberpunkStage(m_timeSec, 0.25f, 4.0f);
    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawNeonPanel(250.0f, 92.0f, 780.0f, 520.0f, m_songFailed ? palette::Magenta : palette::Cyan, 0.88f);
    m_renderer.drawTextCentered(640.0f, 122.0f, 4.4f,
                                m_songFailed ? "STAGE FAILED" : "STAGE CLEARED!",
                                glm::vec4(m_songFailed ? palette::Magenta : palette::NeonGreen, 1.0f), true);
    m_renderer.drawTextCentered(640.0f, 174.0f, 2.4f, m_activeMap.title, glm::vec4(palette::White, 1.0f));

    // Rank badge
    m_renderer.drawNeonPanel(310.0f, 225.0f, 180.0f, 170.0f, palette::ElectricYel, 0.9f);
    m_renderer.drawTextCentered(400.0f, 245.0f, 2.2f, "RANK", glm::vec4(palette::Cyan, 1.0f));
    m_renderer.drawTextCentered(400.0f, 285.0f, 8.5f, m_score.getRank(), glm::vec4(palette::ElectricYel, 1.0f), true);

    // Score breakdown
    char buf[96];
    std::snprintf(buf, sizeof(buf), "FINAL SCORE:  %d", m_score.score);
    m_renderer.drawText(535.0f, 232.0f, 2.7f, buf, glm::vec4(palette::White, 1.0f), true);

    std::snprintf(buf, sizeof(buf), "ACCURACY:     %.1f%%", m_score.getAccuracyPct());
    m_renderer.drawText(535.0f, 276.0f, 2.4f, buf, glm::vec4(palette::Cyan, 1.0f));

    std::snprintf(buf, sizeof(buf), "MAX COMBO:    %d", m_score.maxCombo);
    m_renderer.drawText(535.0f, 314.0f, 2.4f, buf, glm::vec4(palette::ElectricYel, 1.0f));

    std::snprintf(buf, sizeof(buf), "PERFECT: %d   GOOD: %d", m_score.perfectHits, m_score.goodHits);
    m_renderer.drawText(535.0f, 360.0f, 2.2f, buf, glm::vec4(palette::NeonGreen, 1.0f));

    std::snprintf(buf, sizeof(buf), "WRONG ANGLE: %d   MISS: %d", m_score.badAngleHits, m_score.misses);
    m_renderer.drawText(535.0f, 396.0f, 2.2f, buf, glm::vec4(palette::Magenta, 1.0f));

    m_renderer.drawTextCentered(640.0f, 540.0f, 2.4f,
                                "[A] PLAY AGAIN        [B] SONG LIBRARY",
                                glm::vec4(palette::Cyan, 1.0f), true);
    m_renderer.endUI();
}

void Game::renderSettings() {
    m_renderer.renderCyberpunkStage(m_timeSec, 0.2f, 5.0f);
    m_renderer.beginUI();
    renderTopStatusBar();

    m_renderer.drawText(80.0f, 70.0f, 4.0f, "SETTINGS & CONTROLS", glm::vec4(palette::Cyan, 1.0f), true);
    m_renderer.drawNeonPanel(80.0f, 130.0f, 1120.0f, 495.0f, palette::Purple, 0.86f);

    char vals[6][32];
    std::snprintf(vals[0], sizeof(vals[0]), "%.1fX", m_settings.motionSensitivity);
    std::snprintf(vals[1], sizeof(vals[1]), "%.1fX", m_settings.analogSensitivity);
    std::snprintf(vals[2], sizeof(vals[2]), "%.0f",  m_settings.noteSpeed);
    std::snprintf(vals[3], sizeof(vals[3]), "%+.0f MS", m_settings.audioOffsetMs);
    std::snprintf(vals[4], sizeof(vals[4]), "%s", m_settings.hapticFeedback ? "ON" : "OFF");
    std::snprintf(vals[5], sizeof(vals[5]), "%s", m_settings.noFailMode ? "ON" : "OFF");

    static const char* kLabels[6] = {
        "JOY-CON MOTION SENSITIVITY",
        "DUAL ANALOG SENSITIVITY",
        "NOTE APPROACH SPEED",
        "AUDIO SYNC OFFSET",
        "JOY-CON HD RUMBLE",
        "NO-FAIL PRACTICE MODE"
    };

    for (int i = 0; i < 6; ++i) {
        float y = 160.0f + static_cast<float>(i) * 68.0f;
        bool sel = (i == m_settingsIdx);
        if (sel) {
            m_renderer.drawNeonPanel(110.0f, y, 1060.0f, 54.0f, palette::Cyan, 0.92f);
        } else {
            m_renderer.drawRect(114.0f, y, 1052.0f, 52.0f, glm::vec4(0.06f, 0.07f, 0.14f, 0.65f));
        }
        m_renderer.drawText(140.0f, y + 17.0f, 2.4f, kLabels[i], glm::vec4(palette::White, 1.0f), sel);
        m_renderer.drawText(950.0f, y + 17.0f, 2.5f, std::string("< ") + vals[i] + " >",
                            glm::vec4(palette::ElectricYel, 1.0f), sel);
    }

    m_renderer.drawText(115.0f, 580.0f, 1.9f,
                        "DETACHED MODE: PRESS [-] OR [L3+R3] ANYTIME TO RECENTER SABERS",
                        glm::vec4(palette::NeonGreen, 0.95f));

    m_renderer.drawRect(0.0f, 668.0f, 1280.0f, 52.0f, glm::vec4(0.03f, 0.035f, 0.08f, 0.88f));
    m_renderer.drawTextCentered(640.0f, 686.0f, 2.1f,
                                "[LEFT/RIGHT] ADJUST    [B] BACK TO MENU",
                                glm::vec4(palette::Cyan, 0.92f));
    m_renderer.endUI();
}

} // namespace ss
