#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "rom.hpp"

// Thin wrapper over the statically linked libretro FCEUmm core. Only one instance
// can be loaded at a time (libretro callbacks are plain C functions).
class Core {
public:
    ~Core();

    // retro_init + retro_load_game, handing the ROM over as data. systemDir is the
    // saves folder (no BIOS is needed). romPath names the game to the core, which reads
    // the region of an iNES 1.0 ROM from the name.
    bool load(const Rom& rom, const std::string& systemDir, const std::string& romPath = {});
    void reset();     // retro_reset: the console's button; the save stays
    void runFrame();  // retro_run
    void unload();

    double fps() const { return fps_; }                // ~60.0988 (NTSC), 50.0070 (PAL)
    double sampleRate() const { return sampleRate_; }  // 48000
    std::span<uint8_t> saveRam();                      // empty when the game has none
    std::vector<uint8_t> serialize();
    bool unserialize(std::span<const uint8_t> state);

    // Wired by the platform layer.
    std::function<void(const void* px, unsigned w, unsigned h, size_t pitch)> onVideo;
    std::function<void(const int16_t* lr, size_t frames)> onAudio;
    std::function<int16_t(unsigned port, unsigned id)> onInput;  // id: RETRO_DEVICE_ID_JOYPAD_*

private:
    bool loaded_ = false;
    double fps_ = 60.0988;
    double sampleRate_ = 48000.0;
};
