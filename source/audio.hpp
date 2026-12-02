#pragma once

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

    // Start built-in procedural cyberpunk synth song
    void startBuiltinTrack(int trackIndex, float bpm, float durationSec);

    // Decode & start external audio (ogg, opus, mp3, wav) extracted from an Enchor.us .sng archive
    bool startExternalAudio(const std::vector<uint8_t>& encodedBytes, const std::string& ext);

    void stopTrack();
    void setPaused(bool paused);
    bool isPaused() const { return m_paused.load(); }
    bool isPlaying() const { return m_playing.load(); }

    // Sample-accurate playback clock in seconds
    float getSongTimeSec() const;
    float getBeatEnergy() const { return m_beatEnergy.load(); }

    void playSfx(SfxType sfx);

private:
    static void sdlCallback(void* userdata, uint8_t* stream, int len);
    void mixAudio(int16_t* outStereo, int numFrames);
    void synthSample(double t, float& outL, float& outR);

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

    uint32_t m_deviceId = 0;
    bool     m_initialized = false;

    std::atomic<bool>     m_playing{false};
    std::atomic<bool>     m_paused{false};
    std::atomic<bool>     m_useSynth{true};
    std::atomic<int>      m_synthTrack{0};
    std::atomic<float>    m_synthBpm{128.0f};
    std::atomic<float>    m_synthDuration{80.0f};
    std::atomic<uint64_t> m_playedFrames{0};
    std::atomic<float>    m_beatEnergy{0.0f};

    std::mutex           m_pcmMutex;
    std::vector<int16_t> m_pcmBuffer; // Stereo 48kHz interleaved

    std::mutex m_sfxMutex;
    ActiveSfx  m_sfxSlots[8]{};
};

} // namespace ss
