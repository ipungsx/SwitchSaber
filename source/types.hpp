#pragma once

#include <cstdint>
#include <string>
#include <vector>

#define GLM_FORCE_PURE
#include <glm/glm.hpp>

namespace ss {

enum class AppScreen {
    MainMenu,
    SongSelect,
    EnchorBrowser,
    Calibration,
    Gameplay,
    Pause,
    Results,
    Settings
};

enum class ControlMode {
    DualAnalog,   // Handheld / Attached Joy-Con / Pro Controller
    JoyConMotion  // Detached Dual Joy-Con with 6-axis IMU sensors
};

enum class SaberSide : uint8_t {
    Left  = 0,    // Electric Cyan
    Right = 1     // Neon Magenta
};

// 9 cut directions matching 8 compass angles (45 deg steps) + omni-directional dot
enum class CutDirection : uint8_t {
    Up        = 0, // 0 deg   (slice upward)
    Down      = 1, // 180 deg (slice downward)
    Left      = 2, // 90 deg  (slice left)
    Right     = 3, // 270 deg (slice right)
    UpLeft    = 4, // 45 deg
    UpRight   = 5, // 315 deg
    DownLeft  = 6, // 135 deg
    DownRight = 7, // 225 deg
    Any       = 8  // Omni-directional dot block
};

// Visual block geometry variants matched to musical emphasis
enum class BlockShape : uint8_t {
    Cube    = 0, // Standard neon rhythm cube
    Diamond = 1, // Rotated beveled prism for diagonal/accent notes
    WideBar = 2, // Wide horizontal pulse block for chord/heavy beats
    Mine    = 3  // Spiked hazard orb to avoid
};

enum class Difficulty : uint8_t {
    Normal = 0,
    Hard   = 1,
    Expert = 2
};

struct BeatNote {
    float        timeSec   = 0.0f;
    int          lane      = 0;    // 0..3 (left to right)
    int          row       = 0;    // 0..2 (bottom, mid, top)
    SaberSide    side      = SaberSide::Left;
    CutDirection direction = CutDirection::Down;
    BlockShape   shape     = BlockShape::Cube;
    float        angleDeg  = 0.0f; // Exact cut angle in degrees
    bool         hit       = false;
    bool         missed    = false;
};

struct SongEntry {
    std::string id;          // Built-in ID or Enchor MD5
    std::string title;
    std::string artist;
    std::string charter;
    std::string genre;
    std::string sngPath;     // Path on SD card if downloaded from Enchor.us
    float       bpm         = 128.0f;
    float       durationSec = 90.0f;
    int         builtinIdx  = -1; // >= 0 for built-in synth tracks
    bool        isDownloaded = false;
};

struct EnchorSongInfo {
    std::string name;
    std::string artist;
    std::string charter;
    std::string genre;
    std::string md5;
    int         lengthMs    = 0;
    int         diffGuitar  = -1;
    int         diffDrums   = -1;
    bool        downloaded  = false;
};

struct GameplaySettings {
    float motionSensitivity = 1.15f;
    float analogSensitivity = 1.00f;
    float audioOffsetMs     = 0.0f;
    float noteSpeed         = 16.0f; // Units per second
    bool  hapticFeedback    = true;
    bool  showFps           = true;
    bool  noFailMode        = false;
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
    float health       = 0.5f; // 0.0 to 1.0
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

// Cyberpunk Neon Palette
namespace palette {
    constexpr glm::vec3 Cyan        = {0.00f, 0.94f, 1.00f};
    constexpr glm::vec3 Magenta     = {1.00f, 0.12f, 0.45f};
    constexpr glm::vec3 Purple      = {0.58f, 0.14f, 1.00f};
    constexpr glm::vec3 ElectricYel = {1.00f, 0.88f, 0.15f};
    constexpr glm::vec3 NeonGreen   = {0.10f, 1.00f, 0.55f};
    constexpr glm::vec3 DeepBg      = {0.03f, 0.035f, 0.075f};
    constexpr glm::vec3 PanelBg     = {0.05f, 0.06f, 0.12f};
    constexpr glm::vec3 White       = {1.00f, 1.00f, 1.00f};
}

inline glm::vec2 cutDirectionVector(CutDirection dir) {
    // 2D vector in XY screen plane (+X right, +Y up)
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
    // Rotation around Z axis so default arrow pointing UP rotates to target direction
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
