#include "core.hpp"

#include <cstdarg>
#include <cctype>
#include <cstdio>

#include "libretro.h"

namespace {

Core* g_core = nullptr;
std::string g_systemDir;
bool g_rgb565 = false;

// What FCEUmm reads through GET_GAME_INFO_EXT while it loads. For a ROM inside a zip or
// 7z the core rebuilds dir/name.ext from these, which is how it tells the region of an
// iNES 1.0 ROM; for a plain file it reads full_path.
struct GameNames {
    std::string full, dir, name, ext;
};
GameNames g_names;
retro_game_info_ext g_gameExt{};
bool g_hasGameExt = false;

GameNames gameNames(const std::string& romPath, const std::string& innerName) {
    GameNames n;
    n.full = romPath;
    const size_t slash = romPath.find_last_of("/\\");
    n.dir = slash == std::string::npos ? std::string(".") : romPath.substr(0, slash);
    const std::string& file = innerName.empty() ? romPath : innerName;
    const size_t base = file.find_last_of("/\\");
    std::string leaf = base == std::string::npos ? file : file.substr(base + 1);
    const size_t dot = leaf.find_last_of('.');
    if (dot != std::string::npos && dot > 0) {
        n.ext = leaf.substr(dot + 1);
        leaf.resize(dot);
    }
    for (char& c : n.ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    n.name = leaf;
    return n;
}

void logCb(enum retro_log_level level, const char* fmt, ...) {
    if (level < RETRO_LOG_WARN) return;
    std::va_list ap;
    va_start(ap, fmt);
    std::fprintf(stderr, "[fceumm] ");
    std::vfprintf(stderr, fmt, ap);
    va_end(ap);
}

bool envCb(unsigned cmd, void* data) {
    switch (cmd) {
        case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
            const auto fmt = *static_cast<const enum retro_pixel_format*>(data);
            g_rgb565 = fmt == RETRO_PIXEL_FORMAT_RGB565;
            return g_rgb565;
        }
        case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
            *static_cast<const char**>(data) = g_systemDir.c_str();
            return true;
        case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
            static_cast<retro_log_callback*>(data)->log = logCb;
            return true;
        case RETRO_ENVIRONMENT_GET_CAN_DUPE:
            *static_cast<bool*>(data) = true;
            return true;
        case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
            return true;
        case RETRO_ENVIRONMENT_GET_GAME_INFO_EXT:
            if (!g_hasGameExt) return false;
            *static_cast<const retro_game_info_ext**>(data) = &g_gameExt;
            return true;
        default:
            return false;  // other core options and the rest: defaults
    }
}

void videoCb(const void* data, unsigned w, unsigned h, size_t pitch) {
    if (g_core && g_core->onVideo && data) g_core->onVideo(data, w, h, pitch);
}

void audioSampleCb(int16_t l, int16_t r) {
    if (g_core && g_core->onAudio) {
        const int16_t s[2] = {l, r};
        g_core->onAudio(s, 1);
    }
}

size_t audioBatchCb(const int16_t* data, size_t frames) {
    if (g_core && g_core->onAudio) g_core->onAudio(data, frames);
    return frames;
}

void inputPollCb() {}

int16_t inputStateCb(unsigned port, unsigned device, unsigned /*index*/, unsigned id) {
    if (device != RETRO_DEVICE_JOYPAD || !g_core || !g_core->onInput) return 0;
    return g_core->onInput(port, id);
}

}  // namespace

Core::~Core() { unload(); }

bool Core::load(const Rom& rom, const std::string& systemDir, const std::string& romPath) {
    if (loaded_ || g_core) return false;
    g_core = this;
    g_systemDir = systemDir;

    retro_set_environment(envCb);
    retro_init();
    retro_set_video_refresh(videoCb);
    retro_set_audio_sample(audioSampleCb);
    retro_set_audio_sample_batch(audioBatchCb);
    retro_set_input_poll(inputPollCb);
    retro_set_input_state(inputStateCb);

    // FCEUmm says need_fullpath, but takes the ROM as data through GET_GAME_INFO_EXT
    // (its content override for .nes turns need_fullpath off), so the ROM is read here
    // once, from a plain file or from inside a zip or 7z.
    g_names = gameNames(romPath, rom.innerName);
    g_gameExt = retro_game_info_ext{};
    g_gameExt.full_path = g_names.full.c_str();
    g_gameExt.dir = g_names.dir.c_str();
    g_gameExt.name = g_names.name.c_str();
    g_gameExt.ext = g_names.ext.c_str();
    g_gameExt.data = rom.data.data();
    g_gameExt.size = rom.data.size();
    g_gameExt.file_in_archive = !rom.innerName.empty();
    g_gameExt.persistent_data = false;  // the core keeps its own copy
    g_hasGameExt = true;

    retro_game_info game{};
    game.path = g_names.full.c_str();
    game.data = rom.data.data();
    game.size = rom.data.size();
    const bool ok = retro_load_game(&game);
    g_hasGameExt = false;
    if (!ok) {
        retro_deinit();
        g_core = nullptr;
        return false;
    }
    retro_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
    retro_set_controller_port_device(1, RETRO_DEVICE_JOYPAD);

    retro_system_av_info av{};
    retro_get_system_av_info(&av);
    if (av.timing.fps > 0) fps_ = av.timing.fps;
    if (av.timing.sample_rate > 0) sampleRate_ = av.timing.sample_rate;
    loaded_ = true;
    return true;
}

void Core::reset() {
    if (loaded_) retro_reset();
}

void Core::runFrame() {
    if (loaded_) retro_run();
}

void Core::unload() {
    if (!loaded_) return;
    retro_unload_game();
    retro_deinit();
    loaded_ = false;
    g_core = nullptr;
}

std::span<uint8_t> Core::saveRam() {
    if (!loaded_) return {};
    const size_t n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
    void* p = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    if (!n || !p) return {};
    return {static_cast<uint8_t*>(p), n};
}

std::vector<uint8_t> Core::serialize() {
    if (!loaded_) return {};
    std::vector<uint8_t> out(retro_serialize_size());
    if (out.empty() || !retro_serialize(out.data(), out.size())) return {};
    return out;
}

bool Core::unserialize(std::span<const uint8_t> state) {
    return loaded_ && !state.empty() && retro_unserialize(state.data(), state.size());
}
