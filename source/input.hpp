#pragma once

#include "types.hpp"
#include <deque>
#include <string>
#include <switch.h>

namespace ss {

struct SaberPose {
    glm::vec3 hiltPos{0.0f};
    glm::vec3 tipPos{0.0f, 0.0f, -1.0f};
    glm::vec3 prevTipPos{0.0f, 0.0f, -1.0f};
    glm::vec3 tipVelocity{0.0f};
    glm::vec3 bladeDir{0.0f, 0.0f, -1.0f};
    float     swingSpeed = 0.0f;

    // Recent blade segments for glowing 3D motion trail ribbon
    struct TrailSample {
        glm::vec3 hilt;
        glm::vec3 tip;
    };
    std::deque<TrailSample> trail;
};

class InputManager {
public:
    InputManager();
    ~InputManager();

    void init();
    void shutdown();

    // Poll Switch pad & six-axis sensors once per frame
    void update(float dt, const GameplaySettings& settings);

    ControlMode getControlMode() const { return m_mode; }
    bool isMotionCalibrated() const { return m_calibrated; }

    // Calibration workflow for detached Joy-Cons
    void beginCalibration();
    bool updateCalibration(float dt); // Returns true when calibration finishes
    float getCalibrationProgress() const { return m_calProgress; }
    void recenterNow();

    // Button queries
    u64 buttonsDown() const { return m_kDown; }
    u64 buttonsHeld() const { return m_kHeld; }
    bool pressed(u64 btn) const { return (m_kDown & btn) != 0; }
    bool held(u64 btn) const { return (m_kHeld & btn) != 0; }

    // Saber state for 3D rendering & hit detection
    const SaberPose& getLeftSaber() const { return m_leftSaber; }
    const SaberPose& getRightSaber() const { return m_rightSaber; }

    // Trigger short Joy-Con HD rumble pulse on block slice
    void pulseRumble(SaberSide side, float strength, bool enabled);

    // Open Switch native on-screen keyboard for Enchor.us search
    bool showKeyboard(const std::string& header, const std::string& initial, std::string& outText);

private:
    void updateDualAnalog(float dt, const GameplaySettings& settings);
    void updateJoyConMotion(float dt, const GameplaySettings& settings);
    void updateRumble(float dt);
    void pushTrail(SaberPose& saber);

    PadState               m_pad{};
    HidSixAxisSensorHandle m_sixAxisHandles[4]{};
    HidVibrationDeviceHandle m_vibHandles[2]{};
    bool                   m_initialized = false;

    u64 m_kDown = 0;
    u64 m_kHeld = 0;

    ControlMode m_mode = ControlMode::DualAnalog;
    bool        m_calibrated = false;
    bool        m_calibrating = false;
    float       m_calProgress = 0.0f;
    int         m_calSamples  = 0;

    glm::mat3 m_calLeft{1.0f};
    glm::mat3 m_calRight{1.0f};
    glm::mat3 m_accumLeft{0.0f};
    glm::mat3 m_accumRight{0.0f};
    glm::vec3 m_gyroBiasLeft{0.0f};
    glm::vec3 m_gyroBiasRight{0.0f};
    glm::vec3 m_accumGyroL{0.0f};
    glm::vec3 m_accumGyroR{0.0f};

    // Smooth analog stick state
    glm::vec2 m_smoothStickL{0.0f};
    glm::vec2 m_smoothStickR{0.0f};

    SaberPose m_leftSaber{};
    SaberPose m_rightSaber{};

    float m_rumbleTimerL = 0.0f;
    float m_rumbleTimerR = 0.0f;
    float m_rumbleAmpL   = 0.0f;
    float m_rumbleAmpR   = 0.0f;
};

} // namespace ss
