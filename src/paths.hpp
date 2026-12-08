#pragma once

#include <string>

// ROM file name without folder and without the last extension (the .zip, not the
// entry inside it). Accepts '/' and '\' separators.
std::string romStem(const std::string& romPath);
std::string srmPath(const std::string& savesDir, const std::string& romPath);    // <saves>/<stem>.srm
// The state the player saves in a slot: <states>/<stem>.state, then .state2 and so on.
constexpr int kStateSlots = 4;
std::string statePath(const std::string& statesDir, const std::string& romPath, int slot = 1);
std::string stateThumbPath(const std::string& statesDir, const std::string& romPath, int slot = 1);  // + .png
std::string autoStatePath(const std::string& statesDir, const std::string& romPath);  // <states>/<stem>.state.auto
std::string videoPrefsPath(const std::string& savesDir, const std::string& romPath);  // <saves>/<stem>.video.json
