#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace ss {

enum class SfxType : uint8_t {
    MenuMove = 0,
    MenuConfirm,
    SaberSlice,
    SaberMiss,
    CalibrateTick,
    CalibrateDone
};

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    bool init();
    void shutdown();

    void startBuiltinTrack(int trackIndex, float bpm, float durationSec);
    bool startExternalAudio(const std::vector<uint8_t>& encodedBytes, const std::string& ext);

    void stopTrack();
    void setPaused(bool paused);
    bool isPaused() const { return m_paused.load(); }
    bool isPlaying() const { return m_playing.load(); }

    float getSongTimeSec() const;
    float getBeatEnergy() const { return m_beatEnergy.load(); }
    float getDrumEnergy() const { return m_drumEnergy.load(); }

    void getSpectrum(std::array<float, 16>& outBands) const;
    void getWaveform(std::array<float, 32>& outWave) const;

    void playSfx(SfxType sfx);

private:
    static void sdlCallback(void* userdata, uint8_t* stream, int len);
    void mixAudio(int16_t* outStereo, int numFrames);
    void synthSample(double t, float& outL, float& outR);
    void analyzeAudioBlock(const float* monoSamples, int count);

    bool decodeOgg(const std::vector<uint8_t>& data);
    bool decodeOpus(const std::vector<uint8_t>& data);
    bool decodeMp3(const std::vector<uint8_t>& data);
    bool decodeWav(const std::vector<uint8_t>& data);
    void resampleTo48k(const std::vector<int16_t>& src, int srcRate, int srcChannels);

    struct ActiveSfx {
        SfxType type   = SfxType::MenuMove;
        int     frame  = 0;
        int     length = 0;
        bool    active = false;
    };

    uint32_t m_deviceId    = 0;
    bool     m_initialized = false;

    std::atomic<bool>     m_playing{false};
    std::atomic<bool>     m_paused{false};
    std::atomic<bool>     m_useSynth{true};
    std::atomic<int>      m_synthTrack{0};
    std::atomic<float>    m_synthBpm{128.0f};
    std::atomic<float>    m_synthDuration{80.0f};
    std::atomic<uint64_t> m_playedFrames{0};
    std::atomic<float>    m_beatEnergy{0.0f};
    std::atomic<float>    m_drumEnergy{0.0f};

    // Real-time drum LPF & spectrum state
    float                 m_bassLpf = 0.0f;
    float                 m_bassAvg = 0.05f;
    float                 m_drumEnv = 0.0f;
    mutable std::mutex    m_analysisMutex;
    std::array<float, 16> m_spectrum{};
    std::array<float, 32> m_waveform{};

    std::mutex           m_pcmMutex;
    std::vector<int16_t> m_pcmBuffer;

    std::mutex m_sfxMutex;
    ActiveSfx  m_sfxSlots[8]{};
};

} // namespace ss
