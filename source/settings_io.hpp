#pragma once

#include "types.hpp"
#include <string>

namespace ss {

std::string getSettingsFilePath();
bool loadSettings(GameplaySettings& settings);
bool saveSettings(const GameplaySettings& settings);

} // namespace ss
