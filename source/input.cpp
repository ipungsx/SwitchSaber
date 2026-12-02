#include "input.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ss {

namespace {

constexpr float  kBladeLength = 1.38f;
constexpr size_t kMaxTrail    = 18;

glm::mat3 toGlmMat3(const HidDirectionState& d) {
    glm::mat3 m(1.0f);
    for (int col = 0; col < 3; ++col) {
        for (int row = 0; row < 3; ++row) {
            m[col][row] = d.direction[col][row];
        }
    }
    return m;
}

glm::mat3 orthonormalize(const glm::mat3& m) {
    glm::vec3 c0 = glm::normalize(m[0]);
    glm::vec3 c1 = glm::normalize(m[1] - glm::dot(m[1], c0) * c0);
    glm::vec3 c2 = glm::cross(c0, c1);
    glm::mat3 out(1.0f);
    out[0] = c0;
    out[1] = c1;
    out[2] = c2;
    return out;
}

} // namespace

InputManager::InputManager() = default;

InputManager::~InputManager() {
    shutdown();
}

void InputManager::init() {
    if (m_initialized) return;

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&m_pad);

    hidGetSixAxisSensorHandles(&m_sixAxisHandles[0], 1, HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld);
    hidGetSixAxisSensorHandles(&m_sixAxisHandles[1], 1, HidNpadIdType_No1,      HidNpadStyleTag_NpadFullKey);
    hidGetSixAxisSensorHandles(&m_sixAxisHandles[2], 2, HidNpadIdType_No1,      HidNpadStyleTag_NpadJoyDual);

    for (int i = 0; i < 4; ++i) {
        hidStartSixAxisSensor(m_sixAxisHandles[i]);
    }

    hidInitializeVibrationDevices(m_vibHandles, 2, HidNpadIdType_No1, HidNpadStyleTag_NpadJoyDual);

    auto initPose = [](SaberPose& s, float sideSign) {
        s.hiltPos       = glm::vec3(sideSign * 0.75f, 0.95f, 0.45f);
        s.bladeDir      = glm::normalize(glm::vec3(0.0f, 0.18f, -1.0f));
        s.tipPos        = s.hiltPos + s.bladeDir * kBladeLength;
        s.prevTipPos    = s.tipPos;
        s.flexTipPos    = s.tipPos;
        s.flexTipVel    = glm::vec3(0.0f);
        s.midControlPos = s.hiltPos + s.bladeDir * (kBladeLength * 0.52f);
    };
    initPose(m_leftSaber,  -1.0f);
    initPose(m_rightSaber,  1.0f);

    m_initialized = true;
}

void InputManager::shutdown() {
    if (!m_initialized) return;
    for (int i = 0; i < 4; ++i) {
        hidStopSixAxisSensor(m_sixAxisHandles[i]);
    }
    m_initialized = false;
}

void InputManager::beginCalibration() {
    m_calibrating = true;
    m_calProgress = 0.0f;
    m_calSamples  = 0;
    m_accumLeft   = glm::mat3(0.0f);
    m_accumRight  = glm::mat3(0.0f);
    m_accumGyroL  = glm::vec3(0.0f);
    m_accumGyroR  = glm::vec3(0.0f);
}

bool InputManager::updateCalibration(float dt) {
    (void)dt;
    if (!m_calibrating) return m_calibrated;

    HidSixAxisSensorState stateL{};
    HidSixAxisSensorState stateR{};
    hidGetSixAxisSensorStates(m_sixAxisHandles[2], &stateL, 1);
    hidGetSixAxisSensorStates(m_sixAxisHandles[3], &stateR, 1);

    m_accumLeft  += toGlmMat3(stateL.direction);
    m_accumRight += toGlmMat3(stateR.direction);
    m_accumGyroL += glm::vec3(stateL.angular_velocity.x, stateL.angular_velocity.y, stateL.angular_velocity.z);
    m_accumGyroR += glm::vec3(stateR.angular_velocity.x, stateR.angular_velocity.y, stateR.angular_velocity.z);
    m_calSamples++;

    constexpr int kTargetSamples = 45;
    m_calProgress = std::min(1.0f, static_cast<float>(m_calSamples) / static_cast<float>(kTargetSamples));

    if (m_calSamples >= kTargetSamples) {
        float inv = 1.0f / static_cast<float>(m_calSamples);
        glm::mat3 avgL = m_accumLeft * inv;
        glm::mat3 avgR = m_accumRight * inv;

        m_calLeft  = (glm::length(avgL[0]) > 0.1f && glm::length(avgL[1]) > 0.1f) ? orthonormalize(avgL) : glm::mat3(1.0f);
        m_calRight = (glm::length(avgR[0]) > 0.1f && glm::length(avgR[1]) > 0.1f) ? orthonormalize(avgR) : glm::mat3(1.0f);

        m_gyroBiasLeft  = m_accumGyroL * inv;
        m_gyroBiasRight = m_accumGyroR * inv;
        m_calibrating   = false;
        m_calibrated    = true;
        return true;
    }
    return false;
}

void InputManager::recenterNow() {
    HidSixAxisSensorState stateL{};
    HidSixAxisSensorState stateR{};
    hidGetSixAxisSensorStates(m_sixAxisHandles[2], &stateL, 1);
    hidGetSixAxisSensorStates(m_sixAxisHandles[3], &stateR, 1);

    glm::mat3 mL = toGlmMat3(stateL.direction);
    glm::mat3 mR = toGlmMat3(stateR.direction);
    if (glm::length(mL[0]) > 0.1f) m_calLeft  = orthonormalize(mL);
    if (glm::length(mR[0]) > 0.1f) m_calRight = orthonormalize(mR);
    m_calibrated = true;
}

void InputManager::update(float dt, const GameplaySettings& settings) {
    padUpdate(&m_pad);
    m_kDown = padGetButtonsDown(&m_pad);
    m_kHeld = padGetButtons(&m_pad);

    u64 styleSet = padGetStyleSet(&m_pad);
    if (styleSet & HidNpadStyleTag_NpadJoyDual) {
        u64 attrib = padGetAttributes(&m_pad);
        bool bothDetached = (attrib & HidNpadAttribute_IsLeftConnected) &&
                            (attrib & HidNpadAttribute_IsRightConnected);
        m_mode = bothDetached ? ControlMode::JoyConMotion : ControlMode::DualAnalog;
    } else {
        m_mode = ControlMode::DualAnalog;
    }

    if (m_mode == ControlMode::JoyConMotion) {
        if (pressed(HidNpadButton_Minus) ||
            (held(HidNpadButton_StickL) && held(HidNpadButton_StickR))) {
            recenterNow();
        }
        updateJoyConMotion(dt, settings);
    } else {
        updateDualAnalog(dt, settings);
    }

    updateRumble(dt);
}

void InputManager::updateSaberElasticity(SaberPose& saber, float dt) {
    // Spring-damper tip flexibility: hilt & lower blade stay crisp while the tip
    // bends subtly during fast swings with natural elastic rebound.
    constexpr float kStiffness = 260.0f;
    constexpr float kDamping   = 22.0f;

    glm::vec3 displacement = saber.tipPos - saber.flexTipPos;
    glm::vec3 accel = displacement * kStiffness - saber.flexTipVel * kDamping;
    saber.flexTipVel += accel * dt;
    saber.flexTipPos += saber.flexTipVel * dt;

    // Limit maximum bend so the blade stays sleek and physically believable (slight whip, never floppy)
    glm::vec3 bend = saber.flexTipPos - saber.tipPos;
    float bendLen = glm::length(bend);
    constexpr float kMaxBend = 0.24f;
    if (bendLen > kMaxBend) {
        saber.flexTipPos = saber.tipPos + (bend / bendLen) * kMaxBend;
    }

    // Preserve blade length from hilt to flexible tip
    glm::vec3 toFlex = saber.flexTipPos - saber.hiltPos;
    float curLen = glm::length(toFlex);
    if (curLen > 0.05f) {
        saber.flexTipPos = saber.hiltPos + (toFlex / curLen) * kBladeLength;
    }

    // Quadratic Bezier control point stays aligned closer to rigid base -> curves mostly near the tip!
    glm::vec3 rigidMid = saber.hiltPos + saber.bladeDir * (kBladeLength * 0.54f);
    saber.midControlPos = glm::mix(rigidMid, 0.5f * (saber.hiltPos + saber.flexTipPos), 0.28f);
}

void InputManager::pushTrail(SaberPose& saber) {
    saber.trail.push_front({saber.hiltPos, saber.midControlPos, saber.flexTipPos});
    while (saber.trail.size() > kMaxTrail) {
        saber.trail.pop_back();
    }
}

void InputManager::updateDualAnalog(float dt, const GameplaySettings& settings) {
    HidAnalogStickState stickL = padGetStickPos(&m_pad, 0);
    HidAnalogStickState stickR = padGetStickPos(&m_pad, 1);

    auto normStick = [](const HidAnalogStickState& st) -> glm::vec2 {
        glm::vec2 v(static_cast<float>(st.x) / 32767.0f, static_cast<float>(st.y) / 32767.0f);
        float len = glm::length(v);
        if (len < 0.09f) return glm::vec2(0.0f);
        if (len > 1.0f) v /= len;
        return v;
    };

    glm::vec2 rawL = normStick(stickL) * settings.analogSensitivity;
    glm::vec2 rawR = normStick(stickR) * settings.analogSensitivity;

    float alpha = 1.0f - std::exp(-28.0f * dt);
    m_smoothStickL = glm::mix(m_smoothStickL, rawL, alpha);
    m_smoothStickR = glm::mix(m_smoothStickR, rawR, alpha);

    auto applyAnalogToSaber = [&](SaberPose& saber, const glm::vec2& stick, float sideSign) {
        saber.prevTipPos = saber.tipPos;

        float baseX = sideSign * 0.72f;
        float baseY = 1.05f;
        saber.hiltPos = glm::vec3(
            baseX + stick.x * 0.88f,
            baseY + stick.y * 0.56f,
            0.55f
        );

        glm::vec3 aim = glm::normalize(glm::vec3(
            stick.x * 1.18f,
            stick.y * 1.18f + 0.12f,
            -1.0f
        ));
        saber.bladeDir = aim;
        saber.tipPos   = saber.hiltPos + aim * kBladeLength;

        float safeDt = std::max(dt, 0.001f);
        saber.tipVelocity = (saber.tipPos - saber.prevTipPos) / safeDt;
        saber.swingSpeed  = glm::length(glm::vec2(saber.tipVelocity.x, saber.tipVelocity.y));

        updateSaberElasticity(saber, safeDt);
        pushTrail(saber);
    };

    applyAnalogToSaber(m_leftSaber,  m_smoothStickL, -1.0f);
    applyAnalogToSaber(m_rightSaber, m_smoothStickR,  1.0f);
}

void InputManager::updateJoyConMotion(float dt, const GameplaySettings& settings) {
    HidSixAxisSensorState stateL{};
    HidSixAxisSensorState stateR{};
    hidGetSixAxisSensorStates(m_sixAxisHandles[2], &stateL, 1);
    hidGetSixAxisSensorStates(m_sixAxisHandles[3], &stateR, 1);

    float sens   = settings.motionSensitivity;
    float safeDt = std::max(dt, 0.001f);

    auto applySensorToSaber = [&](SaberPose& saber, const HidSixAxisSensorState& st,
                                  const glm::mat3& calMat, const glm::vec3& gyroBias, float sideSign) {
        saber.prevTipPos = saber.tipPos;

        glm::mat3 cur = toGlmMat3(st.direction);
        glm::mat3 rel = glm::transpose(calMat) * cur;
        glm::vec3 fwd = rel * glm::vec3(0.0f, 1.0f, 0.0f);

        float aimX = std::clamp(fwd.x * 1.65f * sens, -1.5f, 1.5f);
        float aimY = std::clamp(fwd.z * 1.55f * sens, -1.25f, 1.35f);

        saber.hiltPos = glm::vec3(
            sideSign * 0.72f + aimX * 0.55f,
            1.02f + aimY * 0.42f,
            0.55f
        );

        saber.bladeDir = glm::normalize(glm::vec3(aimX, aimY + 0.1f, -1.0f));
        saber.tipPos   = saber.hiltPos + saber.bladeDir * kBladeLength;

        glm::vec3 posVel = (saber.tipPos - saber.prevTipPos) / safeDt;
        glm::vec3 gyro(
            st.angular_velocity.x - gyroBias.x,
            st.angular_velocity.y - gyroBias.y,
            st.angular_velocity.z - gyroBias.z
        );
        glm::vec3 gyroBoost(-gyro.z * 1.4f, gyro.x * 1.4f, 0.0f);

        saber.tipVelocity = posVel * 0.75f + gyroBoost * 0.25f;
        saber.swingSpeed  = glm::length(glm::vec2(saber.tipVelocity.x, saber.tipVelocity.y));

        updateSaberElasticity(saber, safeDt);
        pushTrail(saber);
    };

    applySensorToSaber(m_leftSaber,  stateL, m_calLeft,  m_gyroBiasLeft,  -1.0f);
    applySensorToSaber(m_rightSaber, stateR, m_calRight, m_gyroBiasRight,  1.0f);
}

void InputManager::pulseRumble(SaberSide side, float strength, bool enabled) {
    if (!enabled) return;
    if (side == SaberSide::Left) {
        m_rumbleTimerL = 0.075f;
        m_rumbleAmpL   = std::clamp(strength, 0.1f, 0.85f);
    } else {
        m_rumbleTimerR = 0.075f;
        m_rumbleAmpR   = std::clamp(strength, 0.1f, 0.85f);
    }
}

void InputManager::updateRumble(float dt) {
    HidVibrationValue vals[2]{};
    bool dirty = false;

    if (m_rumbleTimerL > 0.0f) {
        m_rumbleTimerL -= dt;
        vals[0].amp_low   = (m_rumbleTimerL > 0.0f) ? m_rumbleAmpL * 0.6f : 0.0f;
        vals[0].freq_low  = 160.0f;
        vals[0].amp_high  = (m_rumbleTimerL > 0.0f) ? m_rumbleAmpL : 0.0f;
        vals[0].freq_high = 320.0f;
        dirty = true;
    }
    if (m_rumbleTimerR > 0.0f) {
        m_rumbleTimerR -= dt;
        vals[1].amp_low   = (m_rumbleTimerR > 0.0f) ? m_rumbleAmpR * 0.6f : 0.0f;
        vals[1].freq_low  = 160.0f;
        vals[1].amp_high  = (m_rumbleTimerR > 0.0f) ? m_rumbleAmpR : 0.0f;
        vals[1].freq_high = 320.0f;
        dirty = true;
    }

    if (dirty && m_mode == ControlMode::JoyConMotion) {
        hidSendVibrationValues(m_vibHandles, vals, 2);
    }
}

bool InputManager::showKeyboard(const std::string& header, const std::string& initial, std::string& outText) {
    SwkbdConfig kbd{};
    if (R_FAILED(swkbdCreate(&kbd, 0))) return false;

    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetHeaderText(&kbd, header.c_str());
    swkbdConfigSetInitialText(&kbd, initial.c_str());
    swkbdConfigSetStringLenMax(&kbd, 64);

    char buf[128]{};
    Result rc = swkbdShow(&kbd, buf, sizeof(buf));
    swkbdClose(&kbd);

    if (R_SUCCEEDED(rc)) {
        outText = buf;
        return true;
    }
    return false;
}

} // namespace ss
