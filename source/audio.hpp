#pragma once

#include "types.hpp"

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
    CalibrateDone,
    JoltActivate
};

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    bool init();
    void shutdown();

    void startBuiltinTrack(int trackIndex, float bpm, float durationSec);

    // Decode & mix ALL multi-track stems (song, vocals, guitar, bass, drums, keys...) into full stereo
    bool startExternalAudioStems(const std::vector<AudioStemData>& stems);

    // Play streamed Enchor.us song preview stems in browser before downloading
    bool startPreviewStems(const std::vector<AudioStemData>& stems);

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

    bool decodeStemTo48kStereo(const AudioStemData& stem, std::vector<int16_t>& outStereo48k, size_t maxFrames);
    bool decodeOgg(const std::vector<uint8_t>& data, std::vector<int16_t>& outRaw, int& outRate, int& outCh, size_t maxFrames);
    bool decodeOpus(const std::vector<uint8_t>& data, std::vector<int16_t>& outRaw, int& outRate, int& outCh, size_t maxFrames);
    bool decodeMp3(const std::vector<uint8_t>& data, std::vector<int16_t>& outRaw, int& outRate, int& outCh, size_t maxFrames);
    bool decodeWav(const std::vector<uint8_t>& data, std::vector<int16_t>& outRaw, int& outRate, int& outCh, size_t maxFrames);
    void resampleTo48k(const std::vector<int16_t>& src, int srcRate, int srcChannels, std::vector<int16_t>& dstStereo48k);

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

    // 2-stage low-pass drum kick detector & spectrum state
    float                 m_bassLpf1 = 0.0f;
    float                 m_bassLpf2 = 0.0f;
    float                 m_bassAvg  = 0.04f;
    float                 m_drumEnv  = 0.0f;
    mutable std::mutex    m_analysisMutex;
    std::array<float, 16> m_spectrum{};
    std::array<float, 32> m_waveform{};

    std::mutex           m_pcmMutex;
    std::vector<int16_t> m_pcmBuffer;

    std::mutex m_sfxMutex;
    ActiveSfx  m_sfxSlots[8]{};
};

} // namespace ss
