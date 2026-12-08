#pragma once

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>

#include <map>
#include <string>

#include "menu.hpp"
#include "strings.hpp"
#include "video_art.hpp"
#include "video_menu.hpp"

// The current slot, as the pause menu shows it.
struct StateCard {
    std::string when;             // "Hoje às 14:32"; empty for an empty slot
    const Image* thumb = nullptr;  // null or empty: the card draws without a picture
    int thumbVersion = 0;          // changes whenever *thumb does
};

// What the pause sheet's header and state card show.
struct PauseInfo {
    std::string console;  // "Super Nintendo"
    std::string title;
    std::string played;   // "Jogando há 42 min"
    StateCard state;
};

// The console's room in Equinox (app/src/look.cpp there): its name on the wall and its colors.
struct Room {
    const char* name;
    SDL_Color wall, letters, floor, ink;
};

// Draws the pause menu, the video menu, toasts and the error screen over the game frame,
// in the look of the console's room in Equinox.
// Everything is laid out in 1280x720 and scaled to the screen; text is rendered at the
// screen's size so it stays sharp docked.
class MenuView {
public:
    ~MenuView();
    bool init(SDL_Renderer* renderer, const Room& room);
    void shutdown();
    // The renderer's output height; call before drawing (cheap when unchanged).
    void setScreenHeight(int h);

    // Dims the frame already drawn and draws the sheet on the right.
    void drawMenu(const Menu& menu, const PauseInfo& info, Lang lang);
    // The same sheet without dimming, so the change shows beside it.
    void drawVideoMenu(const VideoMenu& menu, Lang lang);
    // Over the game while it runs faster: "2x".
    void drawSpeed(int speed);
    // Bottom-of-screen message.
    void drawToast(const std::string& text);
    // Full screen: message, plus a "Back to Equinox" hint (with an A badge) when withBack.
    void drawError(const std::string& message, bool withBack, Lang lang);

private:
    struct Cached {
        SDL_Texture* tex = nullptr;
        int w = 0, h = 0;
    };
    // Draws in 1280x720 coordinates for its lifetime.
    class Scaled {
    public:
        explicit Scaled(const MenuView& v);
        ~Scaled();
        Scaled(const Scaled&) = delete;
        Scaled& operator=(const Scaled&) = delete;

    private:
        SDL_Renderer* r_;
    };
    // Title is for the selected row and headings, Thin for the other rows, Text for the rest.
    // System has the alphabets that the others lack.
    enum class Face { Title, Thin, Text, System };
    using Hints = std::initializer_list<std::pair<const char*, const char*>>;

    int screenPx(int px) const;  // a 720p size in screen pixels
    TTF_Font* font(Face face, int px);
    // The face's font, or the system one when the face lacks a letter of s.
    TTF_Font* fontFor(const std::string& s, Face face, int px);
    const Cached* text(const std::string& s, Face face, int px, SDL_Color c);
    // The text's box is centred vertically on cy. align: 0 = x is the left edge, 1 = centred on x.
    void drawText(const std::string& s, Face face, int px, SDL_Color c, int x, int cy, int align = 0);
    int textWidth(const std::string& s, Face face, int px);
    std::string fit(const std::string& s, Face face, int px, int maxW);
    // The size, px or less, at which s is no wider than maxW.
    int shrink(const std::string& s, Face face, int px, int maxW);
    void fill(int x, int y, int w, int h, SDL_Color c);
    void triangle(float x0, float y0, float x1, float y1, float x2, float y2, SDL_Color c);
    // The wall with the console's name, and the floor with the hints ({button, label}).
    void drawRoom(int x, int w, int pad, Hints hints);
    // The sheet's left edge for this frame: it slides in from the right when
    // no sheet was drawn just before.
    int sheetLeft(int width);
    void drawStateCard(const StateCard& card, int slot, int x, int y, int w, Lang lang);
    // "< value >"
    void drawChoice(const std::string& value, int x, int cy);

    Uint32 sheetOpenedAt_ = 0, sheetDrawnAt_ = 0;
    SDL_Renderer* r_ = nullptr;
    float scale_ = 1.0f;
    bool ttf_ = false;
    Room room_{};
    std::string systemFont_;  // the shared font lives in system memory; copied once
    std::map<std::pair<Face, int>, TTF_Font*> fonts_;  // by screen pixel size
    std::map<std::string, Cached> cache_;
    SDL_Texture* thumbTex_ = nullptr;  // the state card's picture
    int thumbVersion_ = -1;
};

// Console language: any pt* is PtBR, everything else EnUS.
Lang systemLang();
