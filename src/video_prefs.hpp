#pragma once

#include <optional>
#include <string>
#include <string_view>

enum class Size { Original, Aspect87, Aspect43, Full };
enum class Smooth { Pixel, Sharp, Soft };
enum class Filter { None, Scanlines, Ntsc, ZfastCrt, CrtEasymode, CrtLottes, CrtHyllian, CrtGeom };
inline constexpr int kFilterCount = 8;
// How strong a shader filter is; Medium is the shader's own defaults.
enum class Intensity { Light, Medium, Strong };
enum class Border { Equinox, Cover, Tv, Black };

// 8:7 is the shape of a 256x224 picture; the NES gives 256x240, which Original
// already shows with square pixels, so the size menu skips 8:7.
inline constexpr bool kAspect87Enabled = false;

// What a JSON file says. An absent key follows the default beneath it.
struct VideoPrefs {
    std::optional<Size> size;
    std::optional<Smooth> smooth;
    std::optional<Filter> filter;
    std::optional<Border> border;
    std::optional<Intensity> intensity;

    bool empty() const { return !size && !smooth && !filter && !border && !intensity; }
};

// Everything resolved; the initializers are the defaults.
struct VideoSettings {
    Size size = Size::Original;
    Smooth smooth = Smooth::Pixel;
    Filter filter = Filter::None;
    Border border = Border::Equinox;
    Intensity intensity = Intensity::Medium;

    bool operator==(const VideoSettings&) const = default;
};

// A JSON object. Unknown keys and values of any JSON type are ignored, so files
// from newer versions still load; any syntax error yields empty prefs.
VideoPrefs parsePrefs(std::string_view json);
std::string serializePrefs(const VideoPrefs& prefs);

// A missing or unreadable file is empty prefs; a .bak or .tmp left by an interrupted
// save is read when the file itself is gone.
VideoPrefs loadPrefs(const std::string& path);
// Empty prefs delete the file and any .bak/.tmp beside it. Returns false on failure; never throws.
bool savePrefs(const std::string& path, const VideoPrefs& prefs);

// Game over global over the spec defaults.
VideoSettings resolve(const VideoPrefs& global, const VideoPrefs& game);
// The game file after the player picked `effective`. Options the player did not change
// keep their stored value, even when it now equals the global default; a changed option
// is stored only when it differs from `global`.
VideoPrefs updateOverrides(VideoPrefs stored, const VideoSettings& global,
                           const VideoSettings& effective);

// A cover border without a cover falls back to the Equinox frame.
Border effectiveBorder(const VideoSettings& settings, bool hasCover);

const char* toId(Size);
const char* toId(Smooth);
const char* toId(Filter);
const char* toId(Border);
const char* toId(Intensity);
