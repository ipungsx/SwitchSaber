#include "audio.hpp"

#include <SDL.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <mpg123.h>
#include <opusfile.h>
#include <vorbis/vorbisfile.h>

namespace ss {

namespace {

constexpr int   kSampleRate = 48000;
constexpr float kTwoPi      = 6.28318530718f;

struct MemReader {
    const uint8_t* data = nullptr;
    size_t         size = 0;
    size_t         pos  = 0;
};

size_t ovReadMem(void* ptr, size_t size, size_t nmemb, void* datasource) {
    auto* r = static_cast<MemReader*>(datasource);
    size_t bytes  = size * nmemb;
    size_t avail  = (r->pos < r->size) ? (r->size - r->pos) : 0;
    size_t toRead = std::min(bytes, avail);
    if (toRead > 0) {
        std::memcpy(ptr, r->data + r->pos, toRead);
        r->pos += toRead;
    }
    return toRead / size;
}

int ovSeekMem(void* datasource, ogg_int64_t offset, int whence) {
    auto* r = static_cast<MemReader*>(datasource);
    int64_t next = 0;
    if (whence == SEEK_SET) next = offset;
    else if (whence == SEEK_CUR) next = static_cast<int64_t>(r->pos) + offset;
    else if (whence == SEEK_END) next = static_cast<int64_t>(r->size) + offset;
    else return -1;
    if (next < 0 || static_cast<size_t>(next) > r->size) return -1;
    r->pos = static_cast<size_t>(next);
    return 0;
}

long ovTellMem(void* datasource) {
    auto* r = static_cast<MemReader*>(datasource);
    return static_cast<long>(r->pos);
}

inline int16_t clampS16(float v) {
    v = std::clamp(v, -1.0f, 1.0f);
    return static_cast<int16_t>(v * 32000.0f);
}

} // namespace

AudioEngine::AudioEngine() = default;

AudioEngine::~AudioEngine() {
    shutdown();
}

bool AudioEngine::init() {
    if (m_initialized) return true;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return false;

    mpg123_init();

    SDL_AudioSpec desired{};
    desired.freq     = kSampleRate;
    desired.format   = AUDIO_S16SYS;
    desired.channels = 2;
    desired.samples  = 1024;
    desired.callback = &AudioEngine::sdlCallback;
    desired.userdata = this;

    m_deviceId = SDL_OpenAudioDevice(nullptr, 0, &desired, nullptr, 0);
    if (m_deviceId == 0) return false;

    SDL_PauseAudioDevice(m_deviceId, 0);
    m_initialized = true;
    return true;
}

void AudioEngine::shutdown() {
    if (!m_initialized) return;
    stopTrack();
    if (m_deviceId != 0) {
        SDL_CloseAudioDevice(m_deviceId);
        m_deviceId = 0;
    }
    mpg123_exit();
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    m_initialized = false;
}

void AudioEngine::startBuiltinTrack(int trackIndex, float bpm, float durationSec) {
    m_playing.store(false);
    m_useSynth.store(true);
    m_synthTrack.store(trackIndex);
    m_synthBpm.store(bpm);
    m_synthDuration.store(durationSec);
    m_playedFrames.store(0);
    m_paused.store(false);
    m_playing.store(true);
}

bool AudioEngine::startExternalAudioStems(const std::vector<AudioStemData>& stems) {
    m_playing.store(false);
    if (stems.empty()) return false;

    // Decode & sum ALL stems (vocals, guitar, bass, drums, keys, backing) into float mix buffer
    // Cap at 7 minutes stereo (48000 * 420 frames) for memory safety even on long albums
    constexpr size_t kMaxSongFrames = 48000ULL * 420ULL;
    std::vector<float> mixFloat;
    int decodedCount = 0;

    for (const auto& stem : stems) {
        std::vector<int16_t> stemPcm;
        if (!decodeStemTo48kStereo(stem, stemPcm, kMaxSongFrames) || stemPcm.empty()) continue;

        if (stemPcm.size() > mixFloat.size()) {
            mixFloat.resize(stemPcm.size(), 0.0f);
        }
        for (size_t i = 0; i < stemPcm.size(); ++i) {
            mixFloat[i] += static_cast<float>(stemPcm[i]) / 32768.0f;
        }
        decodedCount++;
    }

    if (decodedCount == 0 || mixFloat.empty()) return false;

    // Normalize & apply transparent soft-limiter so multi-stem songs sound loud, clear, and punchy
    float peak = 0.001f;
    for (float s : mixFloat) {
        float a = std::fabs(s);
        if (a > peak) peak = a;
    }
    float gain = (peak > 1.0f) ? (0.94f / peak) : 1.0f;
    // Boost quiet mixes slightly while preserving dynamics
    if (decodedCount > 1 && peak > 1.35f) {
        // Gentle headroom balance so loud vocals + drums stay full-bodied
        gain = std::min(1.0f, 1.12f / peak);
    }

    {
        std::lock_guard<std::mutex> lock(m_pcmMutex);
        m_pcmBuffer.resize(mixFloat.size());
        for (size_t i = 0; i < mixFloat.size(); ++i) {
            float v = mixFloat[i] * gain;
            if (std::fabs(v) > 0.90f) {
                v = std::tanh(v * 1.15f) / std::tanh(1.15f);
            }
            m_pcmBuffer[i] = clampS16(v);
        }
    }
    mixFloat.clear();
    mixFloat.shrink_to_fit();

    m_useSynth.store(false);
    m_playedFrames.store(0);
    m_paused.store(false);
    m_playing.store(true);
    return true;
}

bool AudioEngine::startPreviewStems(const std::vector<AudioStemData>& stems) {
    m_playing.store(false);
    if (stems.empty()) return false;

    // Cap preview playback at ~22 seconds for instant decode & snappy browsing
    constexpr size_t kMaxPreviewFrames = 48000ULL * 22ULL;
    std::vector<float> mixFloat;
    int decodedCount = 0;

    for (const auto& stem : stems) {
        std::vector<int16_t> stemPcm;
        if (!decodeStemTo48kStereo(stem, stemPcm, kMaxPreviewFrames) || stemPcm.empty()) continue;

        if (stemPcm.size() > mixFloat.size()) {
            mixFloat.resize(stemPcm.size(), 0.0f);
        }
        for (size_t i = 0; i < stemPcm.size(); ++i) {
            mixFloat[i] += static_cast<float>(stemPcm[i]) / 32768.0f;
        }
        decodedCount++;
    }

    if (decodedCount == 0 || mixFloat.empty()) return false;

    float peak = 0.001f;
    for (float s : mixFloat) peak = std::max(peak, std::fabs(s));
    float gain = (peak > 1.0f) ? (0.92f / peak) : 1.0f;

    // Apply smooth 0.35s fade-in and 1.2s fade-out on preview clip
    size_t totalFrames = mixFloat.size() / 2;
    size_t fadeInF  = std::min<size_t>(totalFrames / 6, 48000 / 3);
    size_t fadeOutF = std::min<size_t>(totalFrames / 4, 48000 + 9600);

    {
        std::lock_guard<std::mutex> lock(m_pcmMutex);
        m_pcmBuffer.resize(mixFloat.size());
        for (size_t f = 0; f < totalFrames; ++f) {
            float env = 1.0f;
            if (f < fadeInF) {
                env = static_cast<float>(f) / static_cast<float>(std::max<size_t>(1, fadeInF));
            } else if (f + fadeOutF > totalFrames) {
                env = static_cast<float>(totalFrames - f) / static_cast<float>(std::max<size_t>(1, fadeOutF));
            }
            m_pcmBuffer[f * 2]     = clampS16(mixFloat[f * 2]     * gain * env);
            m_pcmBuffer[f * 2 + 1] = clampS16(mixFloat[f * 2 + 1] * gain * env);
        }
    }
    mixFloat.clear();
    mixFloat.shrink_to_fit();

    m_useSynth.store(false);
    m_playedFrames.store(0);
    m_paused.store(false);
    m_playing.store(true);
    return true;
}

void AudioEngine::stopTrack() {
    m_playing.store(false);
    m_paused.store(false);
    m_playedFrames.store(0);
    m_beatEnergy.store(0.0f);
    m_drumEnergy.store(0.0f);
    m_drumEnv = 0.0f;
    std::lock_guard<std::mutex> lock(m_analysisMutex);
    m_spectrum.fill(0.0f);
    m_waveform.fill(0.0f);
}

void AudioEngine::setPaused(bool paused) {
    m_paused.store(paused);
}

float AudioEngine::getSongTimeSec() const {
    return static_cast<float>(m_playedFrames.load()) / static_cast<float>(kSampleRate);
}

void AudioEngine::getSpectrum(std::array<float, 16>& outBands) const {
    std::lock_guard<std::mutex> lock(m_analysisMutex);
    outBands = m_spectrum;
}

void AudioEngine::getWaveform(std::array<float, 32>& outWave) const {
    std::lock_guard<std::mutex> lock(m_analysisMutex);
    outWave = m_waveform;
}

void AudioEngine::playSfx(SfxType sfx) {
    std::lock_guard<std::mutex> lock(m_sfxMutex);
    for (auto& slot : m_sfxSlots) {
        if (!slot.active) {
            slot.type  = sfx;
            slot.frame = 0;
            switch (sfx) {
                case SfxType::MenuMove:      slot.length = kSampleRate / 18; break;
                case SfxType::MenuConfirm:   slot.length = kSampleRate / 8;  break;
                case SfxType::SaberSlice:    slot.length = static_cast<int>(kSampleRate * 0.21f); break;
                case SfxType::SaberMiss:     slot.length = kSampleRate / 6;  break;
                case SfxType::CalibrateTick: slot.length = kSampleRate / 14; break;
                case SfxType::CalibrateDone: slot.length = kSampleRate / 3;  break;
                case SfxType::JoltActivate:  slot.length = static_cast<int>(kSampleRate * 0.32f); break;
            }
            slot.active = true;
            return;
        }
    }
}

void AudioEngine::sdlCallback(void* userdata, uint8_t* stream, int len) {
    auto* engine = static_cast<AudioEngine*>(userdata);
    auto* out = reinterpret_cast<int16_t*>(stream);
    int numFrames = len / (2 * static_cast<int>(sizeof(int16_t)));
    engine->mixAudio(out, numFrames);
}

void AudioEngine::analyzeAudioBlock(const float* monoSamples, int count) {
    if (count <= 0) return;

    // 1. Responsive 2-stage Low-Pass Drum Kick detector (~170 Hz cutoff)
    constexpr float kAlpha = 0.024f;
    float bassSq = 0.0f;
    float bassPeak = 0.0f;
    for (int i = 0; i < count; ++i) {
        m_bassLpf1 += kAlpha * (monoSamples[i] - m_bassLpf1);
        m_bassLpf2 += kAlpha * (m_bassLpf1 - m_bassLpf2);
        float b = m_bassLpf2 * 1.85f; // Gain compensation for 2-pole filter
        bassSq += b * b;
        float ab = std::fabs(b);
        if (ab > bassPeak) bassPeak = ab;
    }
    float bassRms = std::sqrt(bassSq / static_cast<float>(count));
    float bassMetric = bassRms * 0.65f + bassPeak * 0.35f;
    m_bassAvg = m_bassAvg * 0.91f + bassMetric * 0.09f;

    float drumHit = 0.0f;
    if (bassMetric > m_bassAvg * 1.06f && bassMetric > 0.03f) {
        float ratio = (bassMetric - m_bassAvg * 0.85f) / std::max(0.06f, m_bassAvg);
        drumHit = std::clamp(ratio * 1.15f + bassMetric * 0.65f, 0.0f, 1.0f);
    } else if (bassMetric > 0.14f) {
        // Sustained strong bass groove keeps gentle glow alive
        drumHit = std::clamp((bassMetric - 0.10f) * 1.8f, 0.0f, 0.55f);
    }

    // Fast punchy attack + visible smooth decay (~180ms tail so 60Hz frames always catch full flash!)
    if (drumHit > m_drumEnv) {
        m_drumEnv = m_drumEnv * 0.20f + drumHit * 0.80f;
    } else {
        m_drumEnv *= 0.90f;
    }
    m_drumEnergy.store(std::clamp(m_drumEnv, 0.0f, 1.0f));

    // 2. Fast 16-band logarithmic Goertzel spectrum analyzer
    static const float kBandFreqs[16] = {
        55.0f, 85.0f, 125.0f, 180.0f,
        250.0f, 350.0f, 490.0f, 680.0f,
        940.0f, 1300.0f, 1800.0f, 2400.0f,
        3200.0f, 4200.0f, 5200.0f, 5800.0f
    };

    const int step = 4;
    const int nSub = std::min(128, count / step);
    const float subRate = static_cast<float>(kSampleRate) / static_cast<float>(step);

    std::array<float, 16> newBands{};
    if (nSub >= 16) {
        for (int b = 0; b < 16; ++b) {
            float omega = kTwoPi * kBandFreqs[b] / subRate;
            float coeff = 2.0f * std::cos(omega);
            float s1 = 0.0f, s2 = 0.0f;
            for (int k = 0; k < nSub; ++k) {
                float s0 = monoSamples[k * step] + coeff * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            float power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
            float mag = std::sqrt(std::max(0.0f, power)) / static_cast<float>(nSub);
            float gain = 3.2f + static_cast<float>(b) * 0.32f;
            newBands[b] = std::clamp(mag * gain, 0.0f, 1.0f);
        }
    }

    // 3. 32-point waveform slice
    std::array<float, 32> newWave{};
    int wStep = std::max(1, count / 32);
    for (int i = 0; i < 32; ++i) {
        int idx = std::min(i * wStep, count - 1);
        newWave[i] = std::clamp(monoSamples[idx] * 1.4f, -1.0f, 1.0f);
    }

    std::lock_guard<std::mutex> lock(m_analysisMutex);
    for (int b = 0; b < 16; ++b) {
        float target = newBands[b];
        m_spectrum[b] = (target > m_spectrum[b])
                            ? (m_spectrum[b] * 0.40f + target * 0.60f)
                            : (m_spectrum[b] * 0.82f + target * 0.18f);
    }
    m_waveform = newWave;
}

void AudioEngine::synthSample(double t, float& outL, float& outR) {
    int track = m_synthTrack.load();
    float bpm = m_synthBpm.load();
    double beatDur = 60.0 / static_cast<double>(bpm);
    double beatPos = t / beatDur;
    int beatIdx    = static_cast<int>(beatPos);
    double beatFrac = beatPos - std::floor(beatPos);

    double kickEnv = std::exp(-beatFrac * 13.0);
    double kickFreq = 46.0 + 120.0 * std::exp(-beatFrac * 26.0);
    float kick = static_cast<float>(std::sin(kTwoPi * kickFreq * beatFrac * beatDur) * kickEnv * 0.52);

    float snare = 0.0f;
    if ((beatIdx % 2) == 1) {
        double snareEnv = std::exp(-beatFrac * 18.0);
        uint32_t noiseHash = static_cast<uint32_t>(t * 96000.0) * 1664525u + 1013904223u;
        float noise = (static_cast<float>(noiseHash & 0xFFFF) / 32768.0f) - 1.0f;
        float body  = static_cast<float>(std::sin(kTwoPi * 190.0 * t));
        snare = (noise * 0.65f + body * 0.35f) * static_cast<float>(snareEnv) * 0.24f;
    }

    static const float kRoots[3][4] = {
        { 55.00f, 43.65f, 49.00f, 65.41f },
        { 61.74f, 49.00f, 55.00f, 73.42f },
        { 65.41f, 51.91f, 58.27f, 77.78f }
    };
    int barIdx = (beatIdx / 4) % 4;
    float bassFreq = kRoots[track % 3][barIdx];
    double sixteenth = std::fmod(beatPos * 4.0, 1.0);
    float bassEnv = static_cast<float>(std::exp(-sixteenth * 4.5));
    double sawPhase = std::fmod(t * bassFreq, 1.0);
    float bass = (static_cast<float>(sawPhase * 2.0 - 1.0) * 0.55f +
                  static_cast<float>(std::sin(kTwoPi * bassFreq * t)) * 0.45f) * bassEnv * 0.22f;

    static const float kArpMult[8] = { 4.0f, 4.757f, 6.0f, 7.127f, 8.0f, 6.0f, 4.757f, 5.339f };
    int arpStep = static_cast<int>(beatPos * 4.0) % 8;
    float leadFreq = bassFreq * kArpMult[(arpStep + track * 2) % 8];
    float leadEnv = static_cast<float>(std::exp(-sixteenth * 6.0));
    float leadL = static_cast<float>(std::sin(kTwoPi * leadFreq * t) + 0.35 * std::sin(kTwoPi * leadFreq * 2.003 * t)) * leadEnv * 0.14f;
    float leadR = static_cast<float>(std::sin(kTwoPi * leadFreq * 0.997 * t) + 0.35 * std::sin(kTwoPi * leadFreq * 2.0 * t)) * leadEnv * 0.14f;

    outL = kick + snare + bass + leadL;
    outR = kick + snare + bass + leadR;
}

void AudioEngine::mixAudio(int16_t* outStereo, int numFrames) {
    bool playing = m_playing.load() && !m_paused.load();
    bool synth   = m_useSynth.load();
    uint64_t framePos = m_playedFrames.load();

    float monoBuf[2048];
    int analyzeN = std::min(numFrames, 2048);
    float energyAccum = 0.0f;

    if (playing && !synth) {
        std::lock_guard<std::mutex> lock(m_pcmMutex);
        size_t totalFrames = m_pcmBuffer.size() / 2;
        for (int i = 0; i < numFrames; ++i) {
            float l = 0.0f, r = 0.0f;
            if (framePos < totalFrames) {
                l = static_cast<float>(m_pcmBuffer[framePos * 2])     / 32768.0f;
                r = static_cast<float>(m_pcmBuffer[framePos * 2 + 1]) / 32768.0f;
                framePos++;
            } else {
                m_playing.store(false);
            }
            if (i < analyzeN) monoBuf[i] = 0.5f * (l + r);
            energyAccum += std::fabs(l) + std::fabs(r);
            outStereo[i * 2]     = clampS16(l * 0.90f);
            outStereo[i * 2 + 1] = clampS16(r * 0.90f);
        }
        m_playedFrames.store(framePos);
    } else if (playing && synth) {
        float dur = m_synthDuration.load();
        for (int i = 0; i < numFrames; ++i) {
            double t = static_cast<double>(framePos) / static_cast<double>(kSampleRate);
            float l = 0.0f, r = 0.0f;
            if (t < dur) {
                synthSample(t, l, r);
                framePos++;
            } else {
                m_playing.store(false);
            }
            if (i < analyzeN) monoBuf[i] = 0.5f * (l + r);
            energyAccum += std::fabs(l) + std::fabs(r);
            outStereo[i * 2]     = clampS16(l);
            outStereo[i * 2 + 1] = clampS16(r);
        }
        m_playedFrames.store(framePos);
    } else {
        std::memset(outStereo, 0, static_cast<size_t>(numFrames) * 2 * sizeof(int16_t));
        std::memset(monoBuf, 0, static_cast<size_t>(analyzeN) * sizeof(float));
    }

    float avgEnergy = std::clamp(energyAccum / static_cast<float>(std::max(1, numFrames) * 1.35f), 0.0f, 1.0f);
    m_beatEnergy.store(avgEnergy);
    if (playing) {
        analyzeAudioBlock(monoBuf, analyzeN);
    } else {
        m_drumEnv *= 0.84f;
        m_drumEnergy.store(m_drumEnv);
    }

    // Mix UI, Watermelon-Cleave Slice & Jolt SFX
    std::lock_guard<std::mutex> lock(m_sfxMutex);
    for (auto& slot : m_sfxSlots) {
        if (!slot.active) continue;
        for (int i = 0; i < numFrames && slot.active; ++i) {
            float p   = static_cast<float>(slot.frame) / static_cast<float>(std::max(1, slot.length));
            float env = (1.0f - p) * (1.0f - p);
            float s   = 0.0f;
            float t   = static_cast<float>(slot.frame) / static_cast<float>(kSampleRate);

            switch (slot.type) {
                case SfxType::MenuMove:
                    s = std::sin(kTwoPi * (620.0f + 220.0f * p) * t) * env * 0.22f;
                    break;
                case SfxType::MenuConfirm:
                    s = (std::sin(kTwoPi * 520.0f * t) + 0.5f * std::sin(kTwoPi * 1040.0f * t)) * env * 0.26f;
                    break;
                case SfxType::SaberSlice: {
                    float snapEnv = std::exp(-p * 18.0f);
                    float snapTone = std::sin(kTwoPi * (2300.0f * std::exp(-p * 9.0f) + 420.0f) * t);
                    float thudEnv = std::exp(-p * 7.5f);
                    float thudFreq = 62.0f + 205.0f * std::exp(-p * 11.0f);
                    float thud = std::sin(kTwoPi * thudFreq * t) * thudEnv * 0.52f;

                    uint32_t h1 = static_cast<uint32_t>(slot.frame) * 747796405u + 2891336453u;
                    uint32_t h2 = static_cast<uint32_t>(slot.frame + 7) * 277803737u + 1013904223u;
                    float n1 = (static_cast<float>(h1 & 0xFFFF) / 32768.0f) - 1.0f;
                    float n2 = (static_cast<float>(h2 & 0xFFFF) / 32768.0f) - 1.0f;
                    float crispNoise = (n1 - n2 * 0.65f);
                    float wetMod = 0.55f + 0.45f * std::sin(kTwoPi * (38.0f + 95.0f * (1.0f - p)) * t);
                    float juicyBurst = crispNoise * wetMod * std::exp(-p * 5.2f) * 0.40f;

                    float popFreq = 310.0f + 680.0f * std::exp(-p * 6.5f);
                    float wetPop = std::sin(kTwoPi * popFreq * t) * std::exp(-p * 9.5f) * 0.24f;
                    s = (snapTone * snapEnv * 0.28f + thud + juicyBurst + wetPop) * 0.85f;
                    break;
                }
                case SfxType::SaberMiss:
                    s = std::sin(kTwoPi * (140.0f - 70.0f * p) * t) * env * 0.35f;
                    break;
                case SfxType::CalibrateTick:
                    s = std::sin(kTwoPi * 880.0f * t) * env * 0.22f;
                    break;
                case SfxType::CalibrateDone:
                    s = (std::sin(kTwoPi * 587.3f * t) + std::sin(kTwoPi * 880.0f * t) + std::sin(kTwoPi * 1174.6f * t)) * env * 0.20f;
                    break;
                case SfxType::JoltActivate: {
                    float fRise = 240.0f + 1350.0f * p * p;
                    s = (std::sin(kTwoPi * fRise * t) * 0.6f + std::sin(kTwoPi * fRise * 1.5f * t) * 0.4f) * (1.0f - p * 0.6f) * 0.36f;
                    break;
                }
            }

            float curL = static_cast<float>(outStereo[i * 2])     / 32768.0f + s;
            float curR = static_cast<float>(outStereo[i * 2 + 1]) / 32768.0f + s;
            outStereo[i * 2]     = clampS16(curL);
            outStereo[i * 2 + 1] = clampS16(curR);

            slot.frame++;
            if (slot.frame >= slot.length) {
                slot.active = false;
            }
        }
    }
}

void AudioEngine::resampleTo48k(const std::vector<int16_t>& src, int srcRate, int srcChannels,
                                std::vector<int16_t>& dstStereo48k) {
    dstStereo48k.clear();
    if (src.empty() || srcRate < 8000 || srcRate > 192000 || srcChannels < 1 || srcChannels > 8) return;

    size_t srcFrames = src.size() / static_cast<size_t>(srcChannels);
    if (srcFrames == 0) return;
    if (srcRate == kSampleRate && srcChannels == 2) {
        dstStereo48k = src;
        return;
    }

    double ratio = static_cast<double>(srcRate) / static_cast<double>(kSampleRate);
    size_t dstFrames = static_cast<size_t>(static_cast<double>(srcFrames) / ratio);
    constexpr size_t kHardMaxDstFrames = 48000ULL * 425ULL;
    dstFrames = std::min(dstFrames, kHardMaxDstFrames);
    dstStereo48k.resize(dstFrames * 2);

    for (size_t i = 0; i < dstFrames; ++i) {
        double srcIdx = static_cast<double>(i) * ratio;
        size_t i0 = std::min(static_cast<size_t>(srcIdx), srcFrames - 1);
        size_t i1 = std::min(i0 + 1, srcFrames - 1);
        float frac = static_cast<float>(srcIdx - static_cast<double>(i0));

        float l0 = src[i0 * srcChannels];
        float l1 = src[i1 * srcChannels];
        float r0 = (srcChannels >= 2) ? src[i0 * srcChannels + 1] : l0;
        float r1 = (srcChannels >= 2) ? src[i1 * srcChannels + 1] : l1;

        dstStereo48k[i * 2]     = static_cast<int16_t>(l0 + (l1 - l0) * frac);
        dstStereo48k[i * 2 + 1] = static_cast<int16_t>(r0 + (r1 - r0) * frac);
    }
}

bool AudioEngine::decodeStemTo48kStereo(const AudioStemData& stem, std::vector<int16_t>& outStereo48k, size_t maxFrames) {
    if (stem.bytes.empty()) return false;
    std::string low = stem.ext;
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    std::vector<int16_t> raw;
    int rate = 48000, ch = 2;
    bool ok = false;
    if (low == "ogg")       ok = decodeOgg(stem.bytes, raw, rate, ch, maxFrames);
    else if (low == "opus") ok = decodeOpus(stem.bytes, raw, rate, ch, maxFrames);
    else if (low == "mp3")  ok = decodeMp3(stem.bytes, raw, rate, ch, maxFrames);
    else if (low == "wav")  ok = decodeWav(stem.bytes, raw, rate, ch, maxFrames);

    if (!ok || raw.empty()) return false;
    resampleTo48k(raw, rate, ch, outStereo48k);
    return !outStereo48k.empty();
}

bool AudioEngine::decodeOgg(const std::vector<uint8_t>& data, std::vector<int16_t>& outRaw,
                            int& outRate, int& outCh, size_t maxFrames) {
    MemReader reader{data.data(), data.size(), 0};
    ov_callbacks cb{};
    cb.read_func  = ovReadMem;
    cb.seek_func  = ovSeekMem;
    cb.close_func = nullptr;
    cb.tell_func  = ovTellMem;

    OggVorbis_File vf{};
    if (ov_open_callbacks(&reader, &vf, nullptr, 0, cb) != 0) return false;

    vorbis_info* info = ov_info(&vf, -1);
    outRate = info ? static_cast<int>(info->rate) : 44100;
    outCh   = info ? info->channels : 2;

    size_t maxSamples = maxFrames * static_cast<size_t>(std::max(1, outCh));
    outRaw.clear();
    char buf[8192];
    int section = 0;
    long n = 0;
    while ((n = ov_read(&vf, buf, sizeof(buf), 0, 2, 1, &section)) > 0) {
        size_t samples = static_cast<size_t>(n) / sizeof(int16_t);
        const auto* s16 = reinterpret_cast<const int16_t*>(buf);
        outRaw.insert(outRaw.end(), s16, s16 + samples);
        if (outRaw.size() >= maxSamples) break;
    }
    ov_clear(&vf);
    return !outRaw.empty();
}

bool AudioEngine::decodeOpus(const std::vector<uint8_t>& data, std::vector<int16_t>& outRaw,
                             int& outRate, int& outCh, size_t maxFrames) {
    int err = 0;
    OggOpusFile* of = op_open_memory(data.data(), data.size(), &err);
    if (!of) return false;

    outRate = 48000;
    outCh   = 2;
    size_t maxSamples = maxFrames * 2;
    outRaw.clear();
    opus_int16 buf[5760 * 2];
    int n = 0;
    while ((n = op_read_stereo(of, buf, 5760 * 2)) > 0) {
        outRaw.insert(outRaw.end(), buf, buf + n * 2);
        if (outRaw.size() >= maxSamples) break;
    }
    op_free(of);
    return !outRaw.empty();
}

bool AudioEngine::decodeMp3(const std::vector<uint8_t>& data, std::vector<int16_t>& outRaw,
                            int& outRate, int& outCh, size_t maxFrames) {
    int err = 0;
    mpg123_handle* mh = mpg123_new(nullptr, &err);
    if (!mh) return false;

    if (mpg123_open_feed(mh) != MPG123_OK) {
        mpg123_delete(mh);
        return false;
    }

    mpg123_feed(mh, data.data(), data.size());

    long rate = 44100;
    int ch = 2, enc = 0;
    outRaw.clear();
    unsigned char buf[16384];
    size_t done = 0;

    while (true) {
        int res = mpg123_read(mh, buf, sizeof(buf), &done);
        if (res == MPG123_NEW_FORMAT) {
            mpg123_getformat(mh, &rate, &ch, &enc);
            continue;
        }
        if (done > 0) {
            const auto* s16 = reinterpret_cast<const int16_t*>(buf);
            outRaw.insert(outRaw.end(), s16, s16 + done / sizeof(int16_t));
            if (outRaw.size() >= maxFrames * static_cast<size_t>(std::max(1, ch))) break;
        }
        if (res == MPG123_DONE || res == MPG123_NEED_MORE || res < 0) break;
    }

    outRate = static_cast<int>(rate);
    outCh   = ch;
    mpg123_close(mh);
    mpg123_delete(mh);
    return !outRaw.empty();
}

bool AudioEngine::decodeWav(const std::vector<uint8_t>& data, std::vector<int16_t>& outRaw,
                            int& outRate, int& outCh, size_t maxFrames) {
    if (data.size() < 44 || std::memcmp(data.data(), "RIFF", 4) != 0 ||
        std::memcmp(data.data() + 8, "WAVE", 4) != 0) {
        return false;
    }
    uint16_t channels = 0, bits = 0;
    uint32_t rate = 0;
    std::memcpy(&channels, data.data() + 22, 2);
    std::memcpy(&rate,     data.data() + 24, 4);
    std::memcpy(&bits,     data.data() + 34, 2);
    if (bits != 16 || channels < 1 || channels > 8 || rate < 8000 || rate > 192000) return false;

    outRate = static_cast<int>(rate);
    outCh   = static_cast<int>(channels);
    size_t pos = 12;
    while (pos + 8 <= data.size()) {
        uint32_t chunkSize = 0;
        std::memcpy(&chunkSize, data.data() + pos + 4, 4);
        size_t cSize = static_cast<size_t>(chunkSize);
        if (std::memcmp(data.data() + pos, "data", 4) == 0) {
            pos += 8;
            size_t avail = std::min(cSize, data.size() - pos);
            size_t maxBytes = maxFrames * static_cast<size_t>(channels) * 2;
            avail = std::min(avail, maxBytes);
            outRaw.resize(avail / 2);
            std::memcpy(outRaw.data(), data.data() + pos, outRaw.size() * 2);
            return !outRaw.empty();
        }
        size_t remaining = data.size() - pos - 8;
        size_t pad = (cSize & 1u);
        if (cSize > remaining || pad > remaining - cSize) break;
        pos += 8 + cSize + pad;
    }
    return false;
}

} // namespace ss
