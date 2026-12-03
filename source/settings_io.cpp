#include "settings_io.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

namespace ss {

namespace {

void ensureParentDir(const std::string& filePath) {
    std::string cur;
    for (size_t i = 0; i < filePath.size(); ++i) {
        if (filePath[i] == '/' && !cur.empty()) {
            mkdir(cur.c_str(), 0777);
        }
        cur.push_back(filePath[i]);
    }
}

} // namespace

std::string getSettingsFilePath() {
#ifdef __SWITCH__
    return "sdmc:/switch/SwitchSaber/settings.cfg";
#else
    return "settings.cfg";
#endif
}

bool loadSettings(GameplaySettings& settings) {
    std::string path = getSettingsFilePath();
    FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return false;

    char line[256];
    while (std::fgets(line, sizeof(line), f)) {
        char* eq = std::strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char* key = line;
        char* val = eq + 1;
        size_t vlen = std::strlen(val);
        while (vlen > 0 && (val[vlen - 1] == '\n' || val[vlen - 1] == '\r' || val[vlen - 1] == ' ')) {
            val[--vlen] = '\0';
        }

        if (std::strcmp(key, "language") == 0) {
            int v = std::clamp(std::atoi(val), 0, 1);
            settings.language = static_cast<Language>(v);
        } else if (std::strcmp(key, "theme") == 0) {
            int v = std::clamp(std::atoi(val), 0, static_cast<int>(StageTheme::Count) - 1);
            settings.theme = static_cast<StageTheme>(v);
        } else if (std::strcmp(key, "playStyle") == 0) {
            int v = std::clamp(std::atoi(val), 0, 1);
            settings.playStyle = static_cast<PlayStyle>(v);
        } else if (std::strcmp(key, "visualizer") == 0) {
            int v = std::clamp(std::atoi(val), 0, static_cast<int>(VisualizerStyle::Count) - 1);
            settings.visualizer = static_cast<VisualizerStyle>(v);
        } else if (std::strcmp(key, "sideFlashLights") == 0) {
            settings.sideFlashLights = (std::atoi(val) != 0);
        } else if (std::strcmp(key, "sliceSfxEnabled") == 0) {
            settings.sliceSfxEnabled = (std::atoi(val) != 0);
        } else if (std::strcmp(key, "failMode") == 0) {
            settings.failMode = (std::atoi(val) != 0);
        } else if (std::strcmp(key, "motionSensitivity") == 0) {
            settings.motionSensitivity = std::clamp(static_cast<float>(std::atof(val)), 0.5f, 2.2f);
        } else if (std::strcmp(key, "analogSensitivity") == 0) {
            settings.analogSensitivity = std::clamp(static_cast<float>(std::atof(val)), 0.5f, 1.8f);
        } else if (std::strcmp(key, "audioOffsetMs") == 0) {
            settings.audioOffsetMs = std::clamp(static_cast<float>(std::atof(val)), -150.0f, 150.0f);
        } else if (std::strcmp(key, "noteSpeed") == 0) {
            settings.noteSpeed = std::clamp(static_cast<float>(std::atof(val)), 10.0f, 26.0f);
        } else if (std::strcmp(key, "hapticFeedback") == 0) {
            settings.hapticFeedback = (std::atoi(val) != 0);
        } else if (std::strcmp(key, "showFps") == 0) {
            settings.showFps = (std::atoi(val) != 0);
        }
    }

    std::fclose(f);
    return true;
}

bool saveSettings(const GameplaySettings& settings) {
    std::string path = getSettingsFilePath();
    std::string tmpPath = path + ".tmp";
    ensureParentDir(path);
    FILE* f = std::fopen(tmpPath.c_str(), "w");
    if (!f) return false;

    std::fprintf(f, "language=%d\n", static_cast<int>(settings.language));
    std::fprintf(f, "theme=%d\n", static_cast<int>(settings.theme));
    std::fprintf(f, "playStyle=%d\n", static_cast<int>(settings.playStyle));
    std::fprintf(f, "visualizer=%d\n", static_cast<int>(settings.visualizer));
    std::fprintf(f, "sideFlashLights=%d\n", settings.sideFlashLights ? 1 : 0);
    std::fprintf(f, "sliceSfxEnabled=%d\n", settings.sliceSfxEnabled ? 1 : 0);
    std::fprintf(f, "failMode=%d\n", settings.failMode ? 1 : 0);
    std::fprintf(f, "motionSensitivity=%.2f\n", settings.motionSensitivity);
    std::fprintf(f, "analogSensitivity=%.2f\n", settings.analogSensitivity);
    std::fprintf(f, "audioOffsetMs=%.1f\n", settings.audioOffsetMs);
    std::fprintf(f, "noteSpeed=%.1f\n", settings.noteSpeed);
    std::fprintf(f, "hapticFeedback=%d\n", settings.hapticFeedback ? 1 : 0);
    std::fprintf(f, "showFps=%d\n", settings.showFps ? 1 : 0);

    bool ok = (std::ferror(f) == 0);
    if (std::fclose(f) != 0) ok = false;
    if (!ok) {
        std::remove(tmpPath.c_str());
        return false;
    }

    std::remove(path.c_str());
    if (std::rename(tmpPath.c_str(), path.c_str()) != 0) {
        std::remove(tmpPath.c_str());
        return false;
    }
    return true;
}

} // namespace ss
