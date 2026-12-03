#pragma once

#include "audio.hpp"
#include "chart.hpp"
#include "enchor_client.hpp"
#include "input.hpp"
#include "renderer.hpp"
#include "types.hpp"

#include <string>
#include <vector>

namespace ss {

class Game {
public:
    Game();
    ~Game();

    bool init();
    void shutdown();
    bool tick(float dt);

private:
    const char* L(const char* en, const char* id) const;
    const char* diffLabel(Difficulty d) const;
    const char* visualizerLabel(VisualizerStyle v) const;
    const char* playStyleLabel(PlayStyle p) const;

    void refreshLocalSongs();
    void ensureValidDifficultyForSelected();
    void cycleDifficultyForSelected(int delta);
    void startSelectedSong(bool requireCalibrationCheck);
    void beginGameplayNow();
    void adaptChartForHandMode();
    void stopEnchorPreview();
    bool deleteSelectedLocalSong();

    // Update handlers
    void updateAppletWarning(float dt);
    void updateSafetyIntro(float dt);
    void updateMainMenu(float dt);
    void updateSongSelect(float dt);
    void updateEnchorBrowser(float dt);
    void updateThemeSelect(float dt);
    void updateCalibration(float dt);
    void updateGameplay(float dt);
    void updatePause(float dt);
    void updateResults(float dt);
    void updateSettings(float dt);
    void updateAbout(float dt);
    void updateEffects(float dt);

    // Render handlers
    void renderAppletWarning();
    void renderSafetyIntro();
    void renderMainMenu();
    void renderSongSelect();
    void renderEnchorBrowser();
    void renderThemeSelect();
    void renderCalibration();
    void renderGameplay();
    void renderPause();
    void renderResults();
    void renderSettings();
    void renderAbout();
    void renderTopStatusBar();

    // Gameplay slash / Hand Mode (Beta) helpers
    void checkSaberHits(const SaberPose& saber, SaberSide side, float songTime);
    void checkHandModeHits(float songTime, float dt);
    void spawnSliceVfx(const glm::vec3& pos, const glm::vec3& vel, const glm::vec3& color);
    void addPopup(const std::string& text, const glm::vec3& color, int lane, int row);

    Renderer     m_renderer;
    InputManager m_input;
    AudioEngine  m_audio;
    EnchorClient m_enchor;

    AppScreen m_screen        = AppScreen::SafetyIntro;
    AppScreen m_calReturnTo   = AppScreen::MainMenu;
    bool      m_pendingLaunch = false;
    bool      m_shouldExit    = false;
    bool      m_isAppletMode  = false;

    float m_timeSec      = 0.0f;
    float m_scrollDist   = 0.0f;
    float m_fpsSmooth    = 60.0f;
    float m_safetyTimer  = 0.0f;
    float m_drumFlashVis = 0.0f;

    // Navigation cursors
    int         m_menuIdx           = 0;
    int         m_songIdx           = 0;
    int         m_enchorIdx         = 0;
    int         m_enchorPage        = 1;
    int         m_themeIdx          = 0;
    int         m_pauseIdx          = 0;
    int         m_settingsIdx       = 0;
    Difficulty  m_difficulty        = Difficulty::Hard;
    bool        m_enchorLoaded      = false;
    bool        m_confirmDeleteSong = false;
    float       m_songToastTimer    = 0.0f;
    std::string m_songToastText;
    std::string m_enchorQuery;
    std::string m_previewingMd5;
    std::string m_previewingName;

    // Song library & active gameplay state
    std::vector<SongEntry> m_localSongs;
    SongEntry              m_activeSong;
    Beatmap                m_activeMap;
    GameplaySettings       m_settings;
    ScoreState             m_score;

    bool  m_calStarted   = false;
    float m_calTickTimer = 0.0f;
    bool  m_songFailed   = false;

    std::vector<SlicedHalf>    m_halves;
    std::vector<SparkParticle> m_sparks;
    std::vector<FloatingPopup> m_popups;
};

} // namespace ss
