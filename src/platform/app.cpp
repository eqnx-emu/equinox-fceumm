// Switch entry point: SDL window, error screens, the main loop and the in-game menu.
#include <SDL2/SDL.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <exception>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>

#include "args.hpp"
#include "async_writer.hpp"
#include "auto_state.hpp"
#include "benchmark.hpp"
#include "core.hpp"
#include "debug_log.hpp"
#include "file_io.hpp"
#include "menu.hpp"
#include "menu_text.hpp"
#include "paths.hpp"
#include "platform/audio.hpp"
#include "platform/input.hpp"
#include "platform/menu_view.hpp"
#include "platform/png_load.hpp"
#include "platform/relaunch.hpp"
#include "platform/video.hpp"
#include "rom.hpp"
#include "speed.hpp"
#include "pacing.hpp"
#include "strings.hpp"
#include "thumbnail.hpp"
#include "video_art.hpp"
#include "video_menu.hpp"
#include "video_prefs.hpp"

#ifdef __SWITCH__
#include <switch.h>
#include <arpa/inet.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

// Bottom-of-screen message. Save failures are debounced: the SRAM saver retries every
// 5 s, so the toast appears at most once per 10 s while failures continue.
class Toasts {
public:
    void show(std::string text) {
        text_ = std::move(text);
        until_ = SDL_GetTicks() + 2000;
    }
    void saveFailed(Lang lang) {
        const Uint32 now = SDL_GetTicks();
        if (failShown_ && now - lastFail_ < 10000) return;
        failShown_ = true;
        lastFail_ = now;
        show(tr(lang, Str::SaveFailed));
    }
    bool active() const { return SDL_GetTicks() < until_; }
    const std::string& text() const { return text_; }

private:
    std::string text_;
    Uint32 until_ = 0, lastFail_ = 0;
    bool failShown_ = false;
};

static Toasts g_toasts;
// Faster than normal: the sound is off, as it would come out cut.
static bool g_fast = false;
static Lang g_lang = Lang::EnUS;

// Battery save (SRAM) persistence. Writes go through writeFileAtomic so a power cut
// never leaves a half-written .srm. A write happens only when the content hash changed:
// polled every 60 frames with at least 5 s between writes, and immediately on menu exit,
// losing focus (HOME), an exit request, and before returning to Equinox.
//
// Autosaves run on a worker thread (AsyncWriter) from a copy of the SRAM, so the frame
// loop only hashes and copies. That matters for Super FX carts, whose SRAM doubles as GSU
// work RAM and changes every frame. flush() is synchronous: it returns once the latest
// contents are on storage (or the write failed).
class SramSaver {
public:
    void attach(Core* core, std::string path) {
        core_ = core;
        path_ = std::move(path);
        auto ram = core_->saveRam();
        // A candidate of exactly ram.size() bytes wins, so a short file left by a power
        // cut never beats a complete .bak.
        if (!ram.empty())
            if (auto saved = readFileWithRecovery(path_, ram.size())) {
                const size_t n = std::min(ram.size(), saved->size());
                std::memcpy(ram.data(), saved->data(), n);
            }
        lastHash_ = hash(core_->saveRam());
        lastWrite_ = SDL_GetTicks();
        writer_ = std::make_unique<AsyncWriter>(path_, [](const std::string& p, std::span<const uint8_t> d) {
            return writeFileAtomic(p, d);
        });
    }
    // Waits for the last write, then stops the worker.
    void detach() {
        writer_.reset();
        core_ = nullptr;
    }

    // Called once per frame.
    void tick() {
        if (!core_ || ++frames_ < 60) return;
        frames_ = 0;
        checkFailure();
        if (SDL_GetTicks() - lastWrite_ < 5000) return;
        submitIfChanged();
    }
    // Writes now if the content changed, and waits until it is done.
    // False when the write failed.
    bool flush() {
        if (!core_) return true;
        submitIfChanged();
        writer_->waitIdle();
        return !checkFailure();
    }

private:
    static uint64_t hash(std::span<const uint8_t> d) {
        uint64_t h = 1469598103934665603ull;  // FNV-1a
        for (uint8_t b : d) h = (h ^ b) * 1099511628211ull;
        return h;
    }
    void submitIfChanged() {
        auto ram = core_->saveRam();
        if (ram.empty()) return;
        const uint64_t h = hash(ram);
        if (h == lastHash_) return;
        lastWrite_ = SDL_GetTicks();
        lastHash_ = h;
        writer_->submit(std::vector<uint8_t>(ram.begin(), ram.end()));
    }
    bool checkFailure() {
        if (!writer_->takeFailure()) return false;
        std::fprintf(stderr, "could not save %s\n", path_.c_str());
        lastHash_ = ~hash(core_->saveRam());  // force a retry on the next trigger
        g_toasts.saveFailed(g_lang);
        return true;
    }
    Core* core_ = nullptr;
    std::string path_;
    std::unique_ptr<AsyncWriter> writer_;
    uint64_t lastHash_ = 0;
    Uint32 lastWrite_ = 0;
    int frames_ = 0;
};

static SramSaver g_sram;

#ifdef __SWITCH__
// HOME / focus loss / exit request. The hook runs on the main thread inside
// appletMainLoop (called by SDL_PollEvent), so the core is idle and flushing is safe.
// The autostate is written by the game loop, on its next pass, from these flags.
static AppletHookCookie g_hookCookie;
static std::atomic<bool> g_appletSave{false};  // focus left the game: keep the place
static std::atomic<bool> g_appletExit{false};  // the system asked to close the software
static void appletHookFn(AppletHookType type, void*) {
    if (type == AppletHookType_OnFocusState) {
        if (appletGetFocusState() != AppletFocusState_InFocus) {
            g_sram.flush();
            g_appletSave = true;
        }
    } else if (type == AppletHookType_OnExitRequest) {
        g_sram.flush();
        g_appletExit = true;
    }
}

// Holds the system's exit request while the runner saves (libnx allows 15 s). Released on
// every way out of main, so a close is never held up longer than the save takes.
struct ExitHold {
    ExitHold() { appletLockExit(); }
    ~ExitHold() { appletUnlockExit(); }
    ExitHold(const ExitHold&) = delete;
    ExitHold& operator=(const ExitHold&) = delete;
};
#endif


static double msSince(Uint64 start) {
    return (SDL_GetPerformanceCounter() - start) * 1000.0 / SDL_GetPerformanceFrequency();
}

// Docked, the runner renders 1920x1080; handheld, 1280x720.
static bool isDocked() {
#ifdef __SWITCH__
    return appletGetOperationMode() == AppletOperationMode_Console;
#else
    return false;
#endif
}

static void screenSize(bool docked, int& w, int& h) {
    w = docked ? 1920 : 1280;
    h = docked ? 1080 : 720;
}

// Called once per frame: follows the console into and out of the dock. The screen
// tracks the size SDL actually renders at, which may settle a few frames after the
// window is resized (or not follow it at all).
static void followDock(SDL_Window* window, Video& video, bool& docked) {
    const bool now = isDocked();
    if (now != docked) {
        docked = now;
        int w = 0, h = 0;
        screenSize(docked, w, h);
        SDL_SetWindowSize(window, w, h);
        std::fprintf(stderr, "%s: asked %dx%d\n", docked ? "docked" : "handheld", w, h);
    }
    int ow = 0, oh = 0;
    if (SDL_GetRendererOutputSize(video.renderer(), &ow, &oh) != 0 || ow <= 0 || oh <= 0) return;
    if (ow == video.screenW() && oh == video.screenH()) return;
    video.setScreen(ow, oh);
    std::fprintf(stderr, "renderer output %dx%d\n", ow, oh);
}

// The console's local time. libnx's time() is UTC; the time zone rule turns it local.
static std::tm localTm(std::time_t t) {
    std::tm out{};
#ifdef __SWITCH__
    TimeCalendarTime cal{};
    TimeCalendarAdditionalInfo info{};
    if (R_SUCCEEDED(timeToCalendarTimeWithMyRule(static_cast<u64>(t), &cal, &info))) {
        out.tm_year = cal.year - 1900;
        out.tm_mon = cal.month - 1;
        out.tm_mday = cal.day;
        out.tm_hour = cal.hour;
        out.tm_min = cal.minute;
        out.tm_sec = cal.second;
        out.tm_yday = static_cast<int>(info.yday);
        out.tm_wday = static_cast<int>(info.wday);
        return out;
    }
#endif
    if (const std::tm* l = std::localtime(&t)) out = *l;
    return out;
}

// Full-screen error. With a back button, A ends it and main returns, which opens
// Equinox. Without one (nothing to return to) it closes by itself after 8 s or on A/B.
static void showError(Video& video, Input& input, MenuView& view, Str msg, bool withBack) {
    const Uint32 start = SDL_GetTicks();
    for (;;) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) return;
            input.handleEvent(e);
        }
        const auto edges = input.poll();
        if (edges.confirm || (!withBack && edges.back)) return;
        if (!withBack && SDL_GetTicks() - start > 8000) return;
        view.setScreenHeight(video.screenH());
        view.drawError(tr(g_lang, msg), withBack, g_lang);
        video.flip();
    }
}

static Str romErrorText(RomError e) {
    switch (e) {
        case RomError::NotFound: return Str::RomNotFound;
        case RomError::Unreadable: return Str::RomUnreadable;
        case RomError::NoRomInZip: return Str::NoRomInZip;
        case RomError::Unsupported: return Str::RomUnsupported;
        case RomError::TooBig: return Str::RomTooBig;
        default: return Str::RomUnreadable;
    }
}

// The menu, savestates and the frame loop.
static void gameLoop(const LaunchArgs& args, const char* console, SDL_Window* window, bool docked,
                     Video& video, Input& input, Audio& audio, Core& core, MenuView& view) {
    const std::string saveFile = srmPath(args.saves, args.rom);
    const std::string autoFile = autoStatePath(args.states, args.rom);
    const std::string title = args.title.empty() ? romStem(args.rom) : args.title;
    const Uint32 startedAt = SDL_GetTicks();
    DebugLog debug;
    debug.open(kDebugMarker, kDebugDir, localTm(std::time(nullptr)), "fceumm", EQX_APP_VERSION, title);
    // The pause sheet's card of the current slot: when it was saved and its picture.
    Image stateThumb;
    int thumbVersion = 0;
    std::optional<std::time_t> stateSavedAt;
    Menu menu;
    bool running = true;
    const double framesPerRefresh = framesPerRefreshFor(core.fps());
    double frameDebt = 0.0;

    // The game file keeps the options changed in this game (see updateOverrides).
    const VideoPrefs globalPrefs = loadPrefs(args.video);  // empty without --video
    const VideoSettings globalSettings = resolve(globalPrefs, {});
    const std::string videoFile = videoPrefsPath(args.saves, args.rom);
    VideoSettings videoSettings;
    // The NTSC filter is drawn by the core, so a paused picture only changes with a new
    // frame. That frame gets no input and no audio, and the state is put back afterwards:
    // the game does not move on, nothing it does reaches SRAM, nothing plays on resume.
    auto refreshPausedFrame = [&] {
        const auto st = core.serialize();
        if (st.empty()) return;  // the new filter shows on resume
        auto onAudio = std::exchange(core.onAudio, nullptr);
        auto onInput = std::exchange(core.onInput, nullptr);
        core.runFrame();
        core.onAudio = std::move(onAudio);
        core.onInput = std::move(onInput);
        if (!core.unserialize(st)) std::fprintf(stderr, "could not restore the paused state\n");
    };
    auto applyVideo = [&](const VideoSettings& s) {
        videoSettings = s;
        video.setSettings(s);
    };
    VideoPrefs gamePrefs = loadPrefs(videoFile);
    applyVideo(resolve(globalPrefs, gamePrefs));
    std::optional<VideoMenu> videoMenu;  // open over the paused game, from the pause menu

    auto savedTime = [&](int slot) -> std::optional<std::time_t> {
        struct stat st{};
        if (stat(statePath(args.states, args.rom, slot).c_str(), &st) != 0) return std::nullopt;
        return st.st_mtime;
    };
    auto showSlot = [&] {
        stateSavedAt = savedTime(menu.slot());
        menu.setHasState(stateSavedAt.has_value());
        stateThumb = {};
        if (stateSavedAt) {
            try {
                stateThumb = loadPng(stateThumbPath(args.states, args.rom, menu.slot()), 640);
            } catch (const std::bad_alloc&) {
            }
        }
        ++thumbVersion;
    };
    for (int slot = 1; slot <= kStateSlots; ++slot)  // the last one saved
        if (savedTime(slot) > savedTime(menu.slot())) menu.setSlot(slot);

    auto openMenu = [&] {
        showSlot();
        menu.open();
        audio.pause(true);
        debug.event("menu_open");
    };
    auto closeMenu = [&] {
        menu.close();
        audio.pause(false);
        input.suppressHeld();  // the closing A/B must not reach the game
        g_sram.flush();  // menu exit is one of the SRAM flush triggers
        debug.event("menu_close");
    };
    auto saveState = [&] {
        const std::string stateFile = statePath(args.states, args.rom, menu.slot());
        const std::string thumbFile = stateThumbPath(args.states, args.rom, menu.slot());
        const auto st = core.serialize();
        if (!st.empty() && writeFileAtomic(stateFile, st)) {
            menu.setHasState(true);
            stateSavedAt = std::time(nullptr);
            // The card's picture; a state without one still loads.
            const auto& frame = video.lastFrame();
            constexpr unsigned kThumbW = 160, kThumbH = 150;
            const auto rgb = frame.empty() ? std::vector<uint8_t>{}
                                           : thumbnailRgb(frame.data(), video.frameW(), video.frameH(), kThumbW, kThumbH);
            const auto png = encodePng(rgb, kThumbW, kThumbH);
            if (png.empty() || !writeFileAtomic(thumbFile, png))
                std::fprintf(stderr, "could not write state picture %s\n", thumbFile.c_str());
            stateThumb = {};
            if (!rgb.empty()) {
                stateThumb.w = kThumbW;
                stateThumb.h = kThumbH;
                stateThumb.px.resize(static_cast<size_t>(kThumbW) * kThumbH);
                for (size_t i = 0; i < stateThumb.px.size(); ++i)
                    stateThumb.px[i] = 0xFF000000u | (uint32_t{rgb[i * 3]} << 16) | (uint32_t{rgb[i * 3 + 1]} << 8) |
                                       rgb[i * 3 + 2];
            }
            ++thumbVersion;
            g_toasts.show(tr(g_lang, Str::StateSaved));
            debug.event("save_state", "slot " + std::to_string(menu.slot()));
        } else {
            std::fprintf(stderr, "could not write state %s\n", stateFile.c_str());
            debug.event("save_state", "failed");
            g_toasts.show(tr(g_lang, Str::SaveFailed));  // user action: always report
        }
    };
    auto loadState = [&] {
        const std::string stateFile = statePath(args.states, args.rom, menu.slot());
        const auto st = readFile(stateFile);
        if (st && core.unserialize(*st)) {
            g_toasts.show(tr(g_lang, Str::StateLoaded));
            debug.event("load_state", "slot " + std::to_string(menu.slot()));
            closeMenu();
        } else {
            std::fprintf(stderr, "could not load state %s\n", stateFile.c_str());
            g_toasts.show(tr(g_lang, Str::NoState));
            debug.event("load_state", "failed");
        }
    };

    // Exit keeps the place the game was at, and the next start goes back to it.
    auto saveId = [&] { return saveFileId(saveFile, core.saveRam().size()); };
    auto saveAuto = [&] {
        const auto st = core.serialize();
        if (!st.empty() && writeFileAtomic(autoFile, packAutoState(st, saveId()))) return true;
        std::fprintf(stderr, "could not write state %s\n", autoFile.c_str());
        return false;
    };
    if (const auto file = readFileWithRecovery(autoFile))
        if (const auto st = unpackAutoState(*file, saveId())) {
            const auto fresh = core.serialize();
            if (core.unserialize(*st)) {
                g_toasts.show(tr(g_lang, Str::Resumed));
                debug.event("resume");
            } else {
                std::fprintf(stderr, "could not load state %s\n", autoFile.c_str());
                core.unserialize(fresh);
            }
        }

    // The game file is written when the video menu closes, or on the way out while it is open.
    auto saveVideoPrefs = [&] {
        const VideoPrefs next = updateOverrides(gamePrefs, globalSettings, videoMenu->settings());
        if (savePrefs(videoFile, next)) {
            gamePrefs = next;
            return true;
        }
        std::fprintf(stderr, "could not save %s\n", videoFile.c_str());
        return false;
    };

    auto videoMenuInput = [&](const Input::Edges& edges) {
        VideoMenu& vm = *videoMenu;
        if (edges.up) vm.moveCursor(-1);
        if (edges.down) vm.moveCursor(1);
        VideoAction act = VideoAction::None;
        if (edges.confirm) act = vm.confirm();
        else if (edges.back) act = vm.back();
        else if (edges.up || edges.down) {}  // a diagonal push only moves the cursor
        else if (edges.left) act = vm.change(-1);
        else if (edges.right) act = vm.change(1);
        switch (act) {
            case VideoAction::Changed: applyVideo(vm.settings()); break;
            case VideoAction::UseDefault:
                gamePrefs = {};  // the game follows the global default again
                vm.reset(globalSettings);
                applyVideo(vm.settings());
                break;
            case VideoAction::Close:
                if (!saveVideoPrefs()) g_toasts.show(tr(g_lang, Str::VideoSaveFailed));
                videoMenu.reset();  // back to the pause menu
                break;
            case VideoAction::None: break;
        }
    };

    Uint64 lastFlip = SDL_GetPerformanceCounter();
    while (running) {
        followDock(window, video, docked);
        view.setScreenHeight(video.screenH());
        bool touched = false;
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) running = false;
            if (e.type == SDL_APP_WILLENTERBACKGROUND || e.type == SDL_APP_TERMINATING) g_sram.flush();
            if (e.type == SDL_APP_TERMINATING && videoMenu) {
                saveVideoPrefs();
                videoMenu.reset();  // saved once; the exit path must not write it again
            }
            if (e.type == SDL_FINGERDOWN) touched = true;
            input.handleEvent(e);
        }
#ifdef __SWITCH__
        // HOME, or the system closing the software (see appletHookFn). The core is idle
        // here, so the autostate is written from this thread. On an exit request the
        // loop ends, and the exit path below writes the SRAM before the lock is released.
        const bool exiting = g_appletExit.load();
        if (g_appletSave.exchange(false) || exiting) saveAuto();
        if (exiting) break;
#endif
        const auto edges = input.poll();
        const bool padLost = input.takePadLost();

        if (!menu.isOpen()) {
            if (edges.menuCombo || touched || padLost) openMenu();
        } else if (videoMenu) {
            videoMenuInput(edges);
        } else {
            MenuAction act = MenuAction::None;
            if (edges.up) menu.up();
            if (edges.down) menu.down();
            if (edges.confirm) act = menu.confirm();
            else if (edges.back) act = menu.back();
            else if (edges.up || edges.down) {}  // a diagonal push only moves the cursor
            else if (edges.left) act = menu.change(-1);
            else if (edges.right) act = menu.change(1);
            switch (act) {
                case MenuAction::Close: closeMenu(); break;
                case MenuAction::SaveState: saveState(); break;
                case MenuAction::LoadState: loadState(); break;
                case MenuAction::ChangeSlot: showSlot(); break;
                case MenuAction::ChangeSpeed: break;
                case MenuAction::Restart:
                    core.reset();
                    debug.event("reset");
                    std::remove(autoFile.c_str());  // a later start must not undo it
                    closeMenu();
                    break;
                case MenuAction::OpenVideo: videoMenu.emplace(videoSettings); break;
                case MenuAction::Exit:
                    if (const bool saved = g_sram.flush(); !menu.asking() && !(saveAuto() && saved)) {
                        menu.ask();
                        g_toasts.show(tr(g_lang, Str::SaveFailed));
                        break;
                    }
                    if (!scheduleReturn(args))
                        std::fprintf(stderr, "scheduleReturn failed: loader cannot chain-load\n");
                    running = false;
                    break;
                case MenuAction::None: break;
            }
        }

        int speed = menu.speed(), done = 0;
        if (videoMenu) {
            video.drawGame();
            view.drawVideoMenu(*videoMenu, g_lang);
        } else if (menu.isOpen()) {
            video.drawGame();
            PauseInfo info;
            info.console = console;
            info.title = title;
            info.played = playedFor(g_lang, (SDL_GetTicks() - startedAt) / 1000);
            info.state = StateCard{
                stateSavedAt ? savedAt(g_lang, localTm(*stateSavedAt), localTm(std::time(nullptr))) : "", &stateThumb,
                thumbVersion};
            view.drawMenu(menu, info, g_lang);
        } else {
            if (input.fastHeld()) speed = kMaxSpeed;
            audio.mute(g_fast = speed > 1);
            const Uint64 start = SDL_GetPerformanceCounter();
            // One core frame per refresh, except for 50 Hz (PAL) games: those skip a
            // refresh now and then so they keep their own speed; fast-forward scales that.
            const int wanted = framesToRun(frameDebt, framesPerRefresh * speed);
            for (; moreFrames(done, wanted, msSince(start)); ++done) {
                core.runFrame();
                g_sram.tick();
            }
            video.drawGame();
            if (g_fast) view.drawSpeed(speed);
        }
        if (g_toasts.active()) view.drawToast(g_toasts.text());
        video.flip();  // vsync paces one frame per refresh
        if (debug.on()) {
            debug.frame(msSince(lastFlip), done, speed, audio.underruns(), audio.overruns());
            lastFlip = SDL_GetPerformanceCounter();
        }
    }
    if (videoMenu) saveVideoPrefs();  // no toast: nothing is drawn any more
    g_sram.flush();  // exit: before the scheduled return to Equinox fires
}

// The benchmark log, open for appending, when the marker was there; the marker is then
// already gone, so a crash mid-run does not benchmark every launch. Without a log, or
// when the marker cannot be deleted, the game plays as usual and the marker stays.
static std::FILE* takeBenchMarker() {
    struct stat st{};
    if (stat(kBenchMarker, &st) != 0) return nullptr;
    std::FILE* log = std::fopen(kBenchLog, "a");
    if (!log) {
        std::fprintf(stderr, "benchmark: could not open %s\n", kBenchLog);
        return nullptr;
    }
    if (std::remove(kBenchMarker) != 0) {
        std::fprintf(stderr, "benchmark: could not delete %s\n", kBenchMarker);
        std::fclose(log);
        return nullptr;
    }
    return log;
}

// Benchmark mode (benchmark.hpp): the game, from its savestate when there is one, through
// every filter and intensity with vsync off, no input and no sound. A frame is timed from
// before the core runs to after the drawing has finished on the GPU; the flip is left out.
// Ends by returning to Equinox, like Exit in the menu. Each run is appended to the log.
static void runBenchmark(const LaunchArgs& args, SDL_Window* window, bool docked, Video& video, Audio& audio,
                         Core& core, std::FILE* log) {
    const std::string title = args.title.empty() ? romStem(args.rom) : args.title;
    std::fputs(reportHeader(EQX_APP_VERSION, title).c_str(), log);
    const auto st = readFile(statePath(args.states, args.rom));
    const char* state = !st ? "missing" : core.unserialize(*st) ? "loaded" : "failed";
    std::fprintf(log, "# state: %s\n", state);
    std::fflush(log);
    core.onInput = nullptr;
    audio.pause(true);
    video.setVsync(false);
    VideoSettings settings = resolve(loadPrefs(args.video), loadPrefs(videoPrefsPath(args.saves, args.rom)));
    const double freq = static_cast<double>(SDL_GetPerformanceFrequency());
    bool running = true;
    for (const BenchStep& step : benchSteps()) {
        settings.filter = step.filter;
        settings.intensity = step.intensity;
        video.setSettings(settings);
        if (!video.filterActive()) {
            std::fputs(unavailableLine(step).c_str(), log);
            std::fflush(log);
            continue;
        }
        FrameStats stats;
        const Uint64 start = SDL_GetPerformanceCounter();
        for (;;) {
            SDL_Event e;
            while (SDL_PollEvent(&e))
                if (e.type == SDL_QUIT) running = false;
            followDock(window, video, docked);
            const Uint64 t0 = SDL_GetPerformanceCounter();
            const double elapsed = (t0 - start) / freq;
            if (!running || elapsed >= kBenchStepSec) break;
            core.runFrame();
            video.drawGame();
            video.finishGl();
            if (elapsed >= kBenchWarmupSec) stats.add((SDL_GetPerformanceCounter() - t0) * 1000.0 / freq);
            video.flip();
        }
        if (!running) {
            std::fprintf(log, "# aborted at %s %s\n", toId(step.filter), toId(step.intensity));
            break;
        }
        std::fputs(reportLine(step, stats).c_str(), log);
        std::fflush(log);
    }
    if (running) std::fputs("# done\n", log);
    std::fclose(log);
    video.setVsync(true);
    if (!scheduleReturn(args)) std::fprintf(stderr, "scheduleReturn failed: loader cannot chain-load\n");
}

// While the core is attached to the SRAM saver: on every way out of the session,
// exceptions included, unhook the applet callback, write the SRAM and detach.
class SramSession {
public:
    SramSession(Core& core, const std::string& path) {
        g_sram.attach(&core, path);
#ifdef __SWITCH__
        appletHook(&g_hookCookie, appletHookFn, nullptr);
#endif
    }
    ~SramSession() {
#ifdef __SWITCH__
        appletUnhook(&g_hookCookie);
#endif
        try {
            g_sram.flush();
        } catch (...) {
        }
        g_sram.detach();
    }
    SramSession(const SramSession&) = delete;
    SramSession& operator=(const SramSession&) = delete;
};

static void run(const std::optional<LaunchArgs>& args, bool showFps, SDL_Window*& window) {
    const bool docked = isDocked();
    int screenW = 0, screenH = 0;
    screenSize(docked, screenW, screenH);
    window = SDL_CreateWindow("Equinox NES", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, screenW,
                              screenH, SDL_WINDOW_SHOWN);
    Video video;
    Input input;
    Audio audio;
    Core core;
    MenuView view;
    if (!window || !video.init(window, showFps)) {
        std::fprintf(stderr, "video init failed\n");
        return;
    }
    input.init();
    constexpr Room kRoom{"NES", {0xb8, 0xb6, 0xb0, 255}, {0xc6, 0xc4, 0xbe, 255}, {0x9e, 0x9c, 0x96, 255},
                         {0x1c, 0x1b, 0x19, 255}};
    if (!view.init(video.renderer(), kRoom)) std::fprintf(stderr, "menu text unavailable\n");

    if (!args) {
        showError(video, input, view, Str::OpenFromEquinox, false);
    } else {
        auto loaded = loadRom(args->rom);
        if (auto* err = std::get_if<RomError>(&loaded)) {
            std::fprintf(stderr, "rom error %d: %s\n", static_cast<int>(*err), args->rom.c_str());
            showError(video, input, view, romErrorText(*err), true);
        } else {
            const Rom& rom = std::get<Rom>(loaded);
            core.onVideo = [&](const void* px, unsigned w, unsigned h, size_t pitch) {
                video.upload(px, w, h, pitch);
            };
            core.onInput = [&](unsigned port, unsigned id) { return input.state(port, id); };
            if (!core.load(rom, args->saves, args->rom)) {
                std::fprintf(stderr, "core failed to load the ROM\n");
                showError(video, input, view, Str::RomUnsupported, true);
            } else {
                if (audio.init(core.sampleRate(), audioFpsFor(core.fps())))
                    core.onAudio = [&](const int16_t* lr, size_t frames) {
                        if (!g_fast) audio.push(lr, frames);
                    };
                else
                    std::fprintf(stderr, "audio init failed; running silent\n");
                // Decoded and blurred once, before the first frame. Out of memory means no
                // cover, which falls back to the Equinox border.
                if (!args->cover.empty()) {
                    try {
                        video.setCover(blurCover(loadPng(args->cover), screenW / 8, screenH / 8));
                    } catch (const std::bad_alloc&) {
                        std::fprintf(stderr, "cover too large for memory: %s\n", args->cover.c_str());
                    }
                }
                // Without the SRAM session the run never writes the battery save.
                if (std::FILE* log = takeBenchMarker()) {
                    runBenchmark(*args, window, docked, video, audio, core, log);
                } else {
                    SramSession session(core, srmPath(args->saves, args->rom));
                    gameLoop(*args, "NES", window, docked, video, input, audio, core, view);
                }
                audio.shutdown();
                core.unload();
            }
        }
    }
    view.shutdown();
    input.shutdown();
}

int main(int argc, char** argv) {
#ifdef __SWITCH__
    const ExitHold exitHold;  // a close request waits for the autostate (see appletHookFn)
#endif
    // Under nxlink (development only), send stdout/stderr to the PC running `nxlink -s`.
    // The socket is left open until the process ends: closing it here crashed the exit
    // when `nxlink -s` was still listening, since stdout/stderr still pointed at it.
    if (__nxlink_host.s_addr != 0 && R_SUCCEEDED(socketInitializeDefault())) {
        if (nxlinkStdio() < 0) socketExit();
    }

    // The shader filters and the menu fonts are read from romfs; the game runs without it.
    const bool romfs = R_SUCCEEDED(romfsInit());
    if (!romfs) std::fprintf(stderr, "romfsInit failed: no shader filters, system font in the menu\n");

    std::optional<LaunchArgs> args;
    try {
        args = parseArgs(argc, argv);
    } catch (...) {
        std::fprintf(stderr, "could not read the launch arguments\n");
    }
    // Once launched by Equinox, any exit (menu, error, HOME, an exception) reopens it.
    // A launch line that does not parse still goes back to Equinox, at its home screen,
    // rather than leaving the player in hbmenu.
    if (args) {
        if (!scheduleReturn(*args)) std::fprintf(stderr, "scheduleReturn failed at start\n");
    } else if (const auto home = fallbackReturnPath(argc, argv, returnFileExists)) {
        if (!scheduleHomeReturn(*home)) std::fprintf(stderr, "scheduleReturn failed at start\n");
    }

    bool showFps = false;
    for (int i = 1; i < argc; ++i)
        if (!std::strcmp(argv[i], "--show-fps")) showFps = true;

    g_lang = systemLang();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_AUDIO) != 0) {
        std::fprintf(stderr, "SDL_Init failed\n");
        return 0;
    }
    SDL_Window* window = nullptr;
    // No exception may reach std::terminate: that would abort without reopening Equinox.
    // Unwinding runs SramSession first, so the battery save is written on the way out.
    try {
        run(args, showFps, window);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "fatal: %s\n", e.what());
    } catch (...) {
        std::fprintf(stderr, "fatal: unknown exception\n");
    }
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    if (romfs) romfsExit();
    return 0;
}
