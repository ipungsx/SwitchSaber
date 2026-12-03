#pragma once

#include <cstdint>
#include <string>
#include <vector>

#define GLM_FORCE_PURE
#include <glm/glm.hpp>

namespace ss {

enum class AppScreen {
    AppletWarning,
    SafetyIntro,
    MainMenu,
    SongSelect,
    EnchorBrowser,
    ThemeSelect,
    Calibration,
    Gameplay,
    Pause,
    Results,
    Settings,
    About
};

enum class ControlMode {
    DualAnalog,   // Handheld / Attached Joy-Con / Pro Controller
    JoyConMotion  // Detached Dual Joy-Con with 6-axis IMU sensors
};

enum class PlayStyle : uint8_t {
    SaberMode    = 0,
    HandModeBeta = 1 // Punch targets + Flux Tether + Jolt Surge (Beta)
};

enum class Language : uint8_t {
    English    = 0,
    Indonesian = 1
};

// 6 Stage Themes: 3 Dark (CyberpunkCity, MidnightSakura, CosmicNebula)
//               + 3 Bright (AlpineMountains, SunsetVillage, EmeraldValley)
enum class StageTheme : uint8_t {
    CyberpunkCity   = 0, // Dark 1
    MidnightSakura  = 1, // Dark 2
    CosmicNebula    = 2, // Dark 3
    AlpineMountains = 3, // Bright 1
    SunsetVillage   = 4, // Bright 2
    EmeraldValley   = 5, // Bright 3
    Count           = 6
};

enum class VisualizerStyle : uint8_t {
    Off           = 0,
    SpectrumBars  = 1,
    PulseRings    = 2,
    WaveRibbon    = 3,
    AuroraColumns = 4,
    Count         = 5
};

enum class SaberSide : uint8_t {
    Left  = 0,
    Right = 1
};

enum class CutDirection : uint8_t {
    Up        = 0,
    Down      = 1,
    Left      = 2,
    Right     = 3,
    UpLeft    = 4,
    UpRight   = 5,
    DownLeft  = 6,
    DownRight = 7,
    Any       = 8
};

enum class BlockShape : uint8_t {
    Cube    = 0,
    Diamond = 1,
    WideBar = 2,
    Mine    = 3
};

enum class Difficulty : uint8_t {
    Easy   = 0,
    Medium = 1,
    Hard   = 2,
    Expert = 3
};

constexpr uint8_t kDiffEasy   = (1u << 0);
constexpr uint8_t kDiffMedium = (1u << 1);
constexpr uint8_t kDiffHard   = (1u << 2);
constexpr uint8_t kDiffExpert = (1u << 3);
constexpr uint8_t kDiffAll    = (kDiffEasy | kDiffMedium | kDiffHard | kDiffExpert);

inline uint8_t difficultyBit(Difficulty d) {
    return static_cast<uint8_t>(1u << static_cast<uint8_t>(d));
}

struct AudioStemData {
    std::vector<uint8_t> bytes;
    std::string          ext;
};

struct ThemeSpec {
    const char* nameEn;
    const char* nameId;
    const char* descEn;
    const char* descId;
    bool        isBright;
    glm::vec3   skyTop;
    glm::vec3   skyHorizon;
    glm::vec3   fogColor;
    glm::vec3   gridPrimary;
    glm::vec3   gridSecondary;
    glm::vec3   leftColor;
    glm::vec3   rightColor;
    glm::vec3   accentColor;
    glm::vec3   panelTopBg;
    glm::vec3   panelBotBg;
    glm::vec3   flashLeft;
    glm::vec3   flashRight;
};

inline ThemeSpec getThemeSpec(StageTheme t) {
    switch (t) {
        case StageTheme::MidnightSakura:
            return {
                "MIDNIGHT SAKURA", "SAKURA MALAM",
                "[DARK] MOONLIT PAGODAS, LANTERN GLOW & DRIFTING PETALS",
                "[GELAP] PAGODA BULAN PURNAMA, LAMPION & KELOPAK SAKURA",
                false,
                {0.03f, 0.025f, 0.09f}, {0.16f, 0.06f, 0.20f}, {0.10f, 0.045f, 0.14f},
                {1.00f, 0.44f, 0.72f}, {0.48f, 0.26f, 0.88f},
                {0.18f, 0.84f, 1.00f}, {1.00f, 0.24f, 0.56f}, {1.00f, 0.55f, 0.78f},
                {0.08f, 0.045f, 0.13f}, {0.04f, 0.025f, 0.08f},
                {0.25f, 0.85f, 1.00f}, {1.00f, 0.34f, 0.68f}
            };
        case StageTheme::CosmicNebula:
            return {
                "COSMIC NEBULA", "GALAKSI NEBULA",
                "[DARK] DEEP SPACE STARFIELD, PLANET RINGS & CRYSTALS",
                "[GELAP] LUAR ANGKASA, CINCIN PLANET & KRISTAL NEBULA",
                false,
                {0.015f, 0.018f, 0.055f}, {0.06f, 0.12f, 0.24f}, {0.04f, 0.075f, 0.16f},
                {0.15f, 0.96f, 0.86f}, {0.62f, 0.24f, 1.00f},
                {0.08f, 0.98f, 0.82f}, {0.96f, 0.22f, 0.92f}, {0.52f, 0.36f, 1.00f},
                {0.04f, 0.065f, 0.14f}, {0.02f, 0.03f, 0.075f},
                {0.10f, 0.98f, 0.86f}, {0.98f, 0.25f, 0.92f}
            };
        case StageTheme::AlpineMountains:
            return {
                "ALPINE MOUNTAINS", "PEGUNUNGAN ALPEN",
                "[BRIGHT] CRISP SNOW PEAKS, PINE FORESTS & GLACIER TRACK",
                "[TERANG] PUNCAK SALJU CERAH, HUTAN PINUS & JALUR GLETSER",
                true,
                {0.16f, 0.46f, 0.86f}, {0.72f, 0.88f, 0.98f}, {0.68f, 0.84f, 0.95f},
                {0.10f, 0.52f, 0.92f}, {0.82f, 0.92f, 1.00f},
                {0.00f, 0.62f, 1.00f}, {0.95f, 0.16f, 0.28f}, {0.22f, 0.78f, 0.98f},
                {0.06f, 0.12f, 0.22f}, {0.03f, 0.06f, 0.13f},
                {0.15f, 0.75f, 1.00f}, {1.00f, 0.30f, 0.35f}
            };
        case StageTheme::SunsetVillage:
            return {
                "SUNSET VILLAGE", "PEDESAAN SENJA",
                "[BRIGHT] GOLDEN HILLS, COTTAGES & WARM SUNSET SKY",
                "[TERANG] BUKIT EMAS, RUMAH PEDESAAN & LANGIT SENJA",
                true,
                {0.24f, 0.18f, 0.46f}, {0.96f, 0.54f, 0.24f}, {0.88f, 0.50f, 0.28f},
                {0.98f, 0.74f, 0.28f}, {0.42f, 0.58f, 0.28f},
                {0.08f, 0.56f, 0.98f}, {0.98f, 0.20f, 0.32f}, {1.00f, 0.68f, 0.22f},
                {0.12f, 0.08f, 0.14f}, {0.06f, 0.04f, 0.09f},
                {1.00f, 0.72f, 0.20f}, {1.00f, 0.28f, 0.38f}
            };
        case StageTheme::EmeraldValley:
            return {
                "EMERALD VALLEY", "LEMBAH HIJAU",
                "[BRIGHT] SUNNY DAYTIME SKY, MEADOW HILLS & CRYSTALS",
                "[TERANG] LANGIT SIANG CERAH, PERBUKITAN HIJAU & KRISTAL",
                true,
                {0.12f, 0.55f, 0.92f}, {0.65f, 0.92f, 0.88f}, {0.58f, 0.86f, 0.80f},
                {0.12f, 0.78f, 0.46f}, {0.88f, 0.96f, 0.62f},
                {0.02f, 0.54f, 0.98f}, {0.98f, 0.26f, 0.16f}, {0.18f, 0.86f, 0.55f},
                {0.05f, 0.13f, 0.14f}, {0.03f, 0.07f, 0.09f},
                {0.14f, 0.95f, 0.65f}, {1.00f, 0.48f, 0.18f}
            };
        case StageTheme::CyberpunkCity:
        default:
            return {
                "CYBERPUNK CITY", "KOTA CYBERPUNK",
                "[DARK] MIDNIGHT NEON SKYLINE, SYNTHWAVE GRID & ARCHES",
                "[GELAP] KOTA NEON MALAM, GRID SYNTHWAVE & GERBANG LASER",
                false,
                {0.02f, 0.025f, 0.065f}, {0.08f, 0.04f, 0.16f}, {0.05f, 0.035f, 0.11f},
                {0.00f, 0.94f, 1.00f}, {0.58f, 0.14f, 1.00f},
                {0.00f, 0.94f, 1.00f}, {1.00f, 0.12f, 0.45f}, {0.58f, 0.14f, 1.00f},
                {0.055f, 0.065f, 0.135f}, {0.025f, 0.030f, 0.070f},
                {0.00f, 0.96f, 1.00f}, {1.00f, 0.14f, 0.52f}
            };
    }
}

struct BeatNote {
    float        timeSec          = 0.0f;
    int          lane             = 0;
    int          row              = 0;
    SaberSide    side             = SaberSide::Left;
    CutDirection direction        = CutDirection::Down;
    BlockShape   shape            = BlockShape::Cube;
    float        angleDeg         = 0.0f;
    bool         isDualHandTarget = false; // Purple dual-fist target in Hand Mode (Beta)
    bool         hit              = false;
    bool         missed           = false;
};

struct SongEntry {
    std::string id;
    std::string title;
    std::string artist;
    std::string author;
    std::string genre;
    std::string sngPath;
    float       bpm               = 128.0f;
    float       durationSec       = 90.0f;
    int         builtinIdx        = -1;
    uint8_t     availableDiffMask = kDiffAll;
    bool        isDownloaded      = false;
};

struct EnchorSongInfo {
    std::string name;
    std::string artist;
    std::string author;
    std::string genre;
    std::string md5;
    int         lengthMs          = 0;
    int         previewStartMs    = 0;
    uint8_t     availableDiffMask = kDiffAll;
    bool        downloaded        = false;
};

struct GameplaySettings {
    Language        language          = Language::English;
    StageTheme      theme             = StageTheme::CyberpunkCity;
    PlayStyle       playStyle         = PlayStyle::SaberMode;
    VisualizerStyle visualizer        = VisualizerStyle::Off; // Default OFF
    bool            sideFlashLights   = false;                // Default OFF
    bool            sliceSfxEnabled   = true;
    bool            failMode          = false;                // Default OFF
    float           motionSensitivity = 1.15f;
    float           analogSensitivity = 1.00f;
    float           audioOffsetMs     = 0.0f;
    float           noteSpeed         = 16.0f;
    bool            hapticFeedback    = true;
    bool            showFps           = true;
};

struct ScoreState {
    int   score        = 0;
    int   combo        = 0;
    int   maxCombo     = 0;
    int   multiplier   = 1;
    int   perfectHits  = 0;
    int   goodHits     = 0;
    int   badAngleHits = 0;
    int   misses       = 0;
    int   totalNotes   = 0;
    float health       = 0.5f;
    float joltEnergy   = 0.0f; // 0..1 Jolt Surge energy in Hand Mode (Beta)
    bool  joltActive   = false;
    float accuracySum  = 0.0f;

    float getAccuracyPct() const {
        int judged = perfectHits + goodHits + badAngleHits + misses;
        if (judged == 0) return 100.0f;
        return (accuracySum / static_cast<float>(judged)) * 100.0f;
    }

    const char* getRank() const {
        float acc = getAccuracyPct();
        if (acc >= 92.0f && misses == 0) return "SS";
        if (acc >= 85.0f) return "S";
        if (acc >= 75.0f) return "A";
        if (acc >= 60.0f) return "B";
        return "C";
    }
};

namespace palette {
    constexpr glm::vec3 Cyan        = {0.00f, 0.94f, 1.00f};
    constexpr glm::vec3 Magenta     = {1.00f, 0.12f, 0.45f};
    constexpr glm::vec3 Purple      = {0.58f, 0.14f, 1.00f};
    constexpr glm::vec3 FluxViolet  = {0.72f, 0.34f, 1.00f};
    constexpr glm::vec3 ElectricYel = {1.00f, 0.88f, 0.15f};
    constexpr glm::vec3 NeonGreen   = {0.10f, 1.00f, 0.55f};
    constexpr glm::vec3 DeepBg      = {0.03f, 0.035f, 0.075f};
    constexpr glm::vec3 White       = {1.00f, 1.00f, 1.00f};
}

inline glm::vec2 cutDirectionVector(CutDirection dir) {
    switch (dir) {
        case CutDirection::Up:        return glm::vec2( 0.0f,  1.0f);
        case CutDirection::Down:      return glm::vec2( 0.0f, -1.0f);
        case CutDirection::Left:      return glm::vec2(-1.0f,  0.0f);
        case CutDirection::Right:     return glm::vec2( 1.0f,  0.0f);
        case CutDirection::UpLeft:    return glm::normalize(glm::vec2(-1.0f,  1.0f));
        case CutDirection::UpRight:   return glm::normalize(glm::vec2( 1.0f,  1.0f));
        case CutDirection::DownLeft:  return glm::normalize(glm::vec2(-1.0f, -1.0f));
        case CutDirection::DownRight: return glm::normalize(glm::vec2( 1.0f, -1.0f));
        case CutDirection::Any:       return glm::vec2( 0.0f,  0.0f);
    }
    return glm::vec2(0.0f, -1.0f);
}

inline float cutDirectionAngleDeg(CutDirection dir) {
    switch (dir) {
        case CutDirection::Up:        return   0.0f;
        case CutDirection::UpLeft:    return  45.0f;
        case CutDirection::Left:      return  90.0f;
        case CutDirection::DownLeft:  return 135.0f;
        case CutDirection::Down:      return 180.0f;
        case CutDirection::DownRight: return 225.0f;
        case CutDirection::Right:     return 270.0f;
        case CutDirection::UpRight:   return 315.0f;
        case CutDirection::Any:       return   0.0f;
    }
    return 0.0f;
}

} // namespace ss
