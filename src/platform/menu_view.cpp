#include "platform/menu_view.hpp"

#include "menu_text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace {
constexpr int kScreenW = 1280, kScreenH = 720;
constexpr int kFloorY = 598;
constexpr int kPauseW = 480, kVideoW = 560, kPad = 40;
constexpr int kShadow = 8;
constexpr int kKey = 34;
constexpr Uint32 kSlideMs = 180;

SDL_Color fade(SDL_Color c, float alpha) {
    c.a = static_cast<Uint8>(std::lround(255 * alpha));
    return c;
}

// The next letter of a UTF-8 text; moves i past it.
Uint32 letterAt(const std::string& s, size_t& i) {
    const auto lead = static_cast<unsigned char>(s[i++]);
    Uint32 c = lead < 0x80 ? lead : lead < 0xE0 ? lead & 0x1F : lead < 0xF0 ? lead & 0x0F : lead & 0x07;
    while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80)
        c = c << 6 | (static_cast<unsigned char>(s[i++]) & 0x3F);
    return c;
}

// "2x"
std::string timesText(int speed) { return std::to_string(speed) + "x"; }

// "Espaço %d" with its number.
std::string numbered(const char* format, int n) {
    char buf[64];
    std::snprintf(buf, sizeof buf, format, n);
    return buf;
}
}  // namespace

Lang systemLang() {
#ifdef __SWITCH__
    Lang lang = Lang::EnUS;
    if (R_SUCCEEDED(setInitialize())) {
        u64 code = 0;
        SetLanguage sl;
        if (R_SUCCEEDED(setGetSystemLanguage(&code)) && R_SUCCEEDED(setMakeLanguage(code, &sl))) {
            if (sl == SetLanguage_PTBR || sl == SetLanguage_PT) lang = Lang::PtBR;
        }
        setExit();
    }
    return lang;
#else
    return Lang::EnUS;
#endif
}

MenuView::~MenuView() { shutdown(); }

bool MenuView::init(SDL_Renderer* renderer, const Room& room) {
    r_ = renderer;
    room_ = room;
    if (TTF_Init() != 0) {
        std::fprintf(stderr, "TTF_Init failed: %s\n", TTF_GetError());
        return false;
    }
    ttf_ = true;
#ifdef __SWITCH__
    PlFontData pf{};
    if (R_SUCCEEDED(plInitialize(PlServiceType_User)) &&
        R_SUCCEEDED(plGetSharedFontByType(&pf, PlSharedFontType_Standard)) && pf.address) {
        systemFont_.assign(static_cast<const char*>(pf.address), pf.size);
    } else {
        std::fprintf(stderr, "shared system font unavailable\n");
    }
#endif
    return font(Face::Text, 20) || !systemFont_.empty();
}

void MenuView::shutdown() {
    if (thumbTex_) SDL_DestroyTexture(thumbTex_);
    thumbTex_ = nullptr;
    thumbVersion_ = -1;
    for (auto& [k, c] : cache_)
        if (c.tex) SDL_DestroyTexture(c.tex);
    cache_.clear();
    for (auto& [k, f] : fonts_)
        if (f) TTF_CloseFont(f);
    fonts_.clear();
    if (ttf_) {
        TTF_Quit();
        ttf_ = false;
#ifdef __SWITCH__
        plExit();
#endif
    }
    systemFont_.clear();
}

void MenuView::setScreenHeight(int h) {
    const float s = h > 0 ? h / float(kScreenH) : 1.0f;
    if (s == scale_) return;
    scale_ = s;
    // Text textures were rendered for the old size.
    for (auto& [k, c] : cache_)
        if (c.tex) SDL_DestroyTexture(c.tex);
    cache_.clear();
}

MenuView::Scaled::Scaled(const MenuView& v) : r_(v.r_) { SDL_RenderSetScale(r_, v.scale_, v.scale_); }
MenuView::Scaled::~Scaled() { SDL_RenderSetScale(r_, 1.0f, 1.0f); }

int MenuView::screenPx(int px) const { return static_cast<int>(std::lround(px * scale_)); }

// Fonts open at the screen's pixel size, so docked text is rendered at 1080p, not enlarged.
TTF_Font* MenuView::font(Face face, int px) {
    const int sp = screenPx(px);
    const auto it = fonts_.find({face, sp});
    if (it != fonts_.end()) return it->second;
    TTF_Font* f = nullptr;
    switch (face) {
        case Face::Title: f = TTF_OpenFont("romfs:/fonts/big_shoulders_900.ttf", sp); break;
        case Face::Thin: f = TTF_OpenFont("romfs:/fonts/big_shoulders_700.ttf", sp); break;
        case Face::Text: f = TTF_OpenFont("romfs:/fonts/hanken_grotesk_600.ttf", sp); break;
        case Face::System:
            if (!systemFont_.empty())
                f = TTF_OpenFontRW(SDL_RWFromConstMem(systemFont_.data(), static_cast<int>(systemFont_.size())), 1, sp);
            break;
    }
    if (!f) std::fprintf(stderr, "menu font %d at %d px: %s\n", static_cast<int>(face), sp, TTF_GetError());
    return fonts_[{face, sp}] = f;
}

TTF_Font* MenuView::fontFor(const std::string& s, Face face, int px) {
    TTF_Font* f = font(face, px);
    for (size_t i = 0; f && i < s.size();)
        if (!TTF_GlyphIsProvided32(f, letterAt(s, i))) f = nullptr;
    if (f) return f;
    TTF_Font* system = font(Face::System, px);
    return system ? system : font(face, px);
}

const MenuView::Cached* MenuView::text(const std::string& s, Face face, int px, SDL_Color c) {
    if (s.empty()) return nullptr;
    char key[32];
    std::snprintf(key, sizeof key, "%d|%d|%02x%02x%02x|", static_cast<int>(face), px, c.r, c.g, c.b);
    const std::string k = std::string(key) + s;
    auto it = cache_.find(k);
    if (it != cache_.end()) return it->second.tex ? &it->second : nullptr;
    // Messages are few and fixed; the bound only guards against an odd game title churn.
    if (cache_.size() > 64) {
        for (auto& [kk, cc] : cache_)
            if (cc.tex) SDL_DestroyTexture(cc.tex);
        cache_.clear();
    }
    Cached out;
    if (TTF_Font* f = fontFor(s, face, px)) {
        c.a = 255;
        if (SDL_Surface* surf = TTF_RenderUTF8_Blended(f, s.c_str(), c)) {
            out.tex = SDL_CreateTextureFromSurface(r_, surf);
            out.w = surf->w;
            out.h = surf->h;
            SDL_FreeSurface(surf);
        }
    }
    auto& slot = cache_[k] = out;
    return slot.tex ? &slot : nullptr;
}

int MenuView::textWidth(const std::string& s, Face face, int px) {
    int w = 0, h = 0;
    if (TTF_Font* f = fontFor(s, face, px)) TTF_SizeUTF8(f, s.c_str(), &w, &h);
    return static_cast<int>(std::ceil(w / scale_));
}

std::string MenuView::fit(const std::string& s, Face face, int px, int maxW) {
    if (textWidth(s, face, px) <= maxW) return s;
    std::string t = s;
    while (!t.empty()) {
        size_t n = t.size() - 1;  // drop one whole UTF-8 character
        while (n > 0 && (static_cast<unsigned char>(t[n]) & 0xC0) == 0x80) --n;
        t.resize(n);
        if (textWidth(t + "...", face, px) <= maxW) break;
    }
    return t + "...";
}

int MenuView::shrink(const std::string& s, Face face, int px, int maxW) {
    const int w = textWidth(s, face, px);
    return w > maxW ? px * maxW / w : px;
}

void MenuView::drawText(const std::string& s, Face face, int px, SDL_Color c, int x, int cy, int align) {
    const Cached* t = text(s, face, px, c);
    if (!t) return;
    // The texture is in screen pixels: place it on whole screen pixels so it copies 1:1.
    const float w = t->w / scale_, h = t->h / scale_;
    const auto snap = [&](float v) { return std::round(v * scale_) / scale_; };
    const SDL_FRect dst{snap(align == 1 ? x - w / 2 : x), snap(cy - h / 2), w, h};
    SDL_SetTextureAlphaMod(t->tex, c.a);
    SDL_RenderCopyF(r_, t->tex, nullptr, &dst);
}

void MenuView::fill(int x, int y, int w, int h, SDL_Color c) {
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r_, c.r, c.g, c.b, c.a);
    const SDL_Rect rect{x, y, w, h};
    SDL_RenderFillRect(r_, &rect);
}

void MenuView::triangle(float x0, float y0, float x1, float y1, float x2, float y2, SDL_Color c) {
    const SDL_Vertex v[3] = {{{x0, y0}, c, {0, 0}}, {{x1, y1}, c, {0, 0}}, {{x2, y2}, c, {0, 0}}};
    SDL_RenderGeometry(r_, nullptr, v, 3, nullptr, 0);
}

void MenuView::drawRoom(int x, int w, int pad, Hints hints) {
    fill(x, 0, w, kFloorY, room_.wall);
    const int px = std::min(820, w * 90 / std::max(1, textWidth(room_.name, Face::Title, 100)));
    drawText(room_.name, Face::Title, px, room_.letters, x + w / 2, 330, 1);
    fill(x, kFloorY, w, kScreenH - kFloorY, room_.floor);

    constexpr int kPx = 22, kGap = 12, kBetween = 28, kCy = 650;
    int hx = x + pad;
    for (const auto& [key, label] : hints) {
        const int keyW = std::max(kKey, textWidth(key, Face::Text, kPx) + 14);
        fill(hx, kCy - kKey / 2, keyW, kKey, room_.ink);
        drawText(key, Face::Text, kPx, room_.floor, hx + keyW / 2, kCy, 1);
        hx += keyW + kGap;
        drawText(label, Face::Text, kPx, room_.ink, hx, kCy);
        hx += textWidth(label, Face::Text, kPx) + kBetween;
    }
}

void MenuView::drawStateCard(const StateCard& card, int slot, int x, int y, int w, Lang lang) {
    constexpr int kThumbW = 112, kThumbH = 84;
    const Image* img = card.thumb;
    if (card.thumbVersion != thumbVersion_) {
        if (thumbTex_) SDL_DestroyTexture(thumbTex_);
        thumbTex_ = nullptr;
        thumbVersion_ = card.thumbVersion;
        if (img && img->w > 0 && img->h > 0) {
            thumbTex_ = SDL_CreateTexture(r_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, img->w, img->h);
            if (thumbTex_) {
                SDL_UpdateTexture(thumbTex_, nullptr, img->px.data(), img->w * 4);
                SDL_SetTextureScaleMode(thumbTex_, SDL_ScaleModeLinear);
            }
        }
    }
    int tx = x;
    if (thumbTex_ && img && img->w > 0 && img->h > 0) {
        const float k = std::min(kThumbW / float(img->w), kThumbH / float(img->h));
        const int tw = static_cast<int>(std::lround(img->w * k)), th = static_cast<int>(std::lround(img->h * k));
        const SDL_Rect dst{x, y + (kThumbH - th) / 2, tw, th};
        fill(dst.x + kShadow, dst.y + kShadow, tw, th, room_.floor);
        SDL_RenderCopy(r_, thumbTex_, nullptr, &dst);
        tx += tw + kShadow + 16;
    }
    const int cy = y + kThumbH / 2;
    const std::string name = numbered(tr(lang, Str::SlotOf), slot);
    drawText(fit(name, Face::Text, 21, x + w - tx), Face::Text, 21, room_.ink, tx, cy - 14);
    drawText(card.when.empty() ? tr(lang, Str::SlotEmpty) : card.when, Face::Text, 20, fade(room_.ink, 0.78f), tx, cy + 14);
}

void MenuView::drawMenu(const Menu& menu, const PauseInfo& info, Lang lang) {
    const Scaled scaled(*this);
    fill(0, 0, kScreenW, kScreenH, SDL_Color{0, 0, 0, 120});

    const int px = sheetLeft(kPauseW);
    drawRoom(px, kPauseW, kPad, {{"A", tr(lang, Str::HintChoose)}, {"B", tr(lang, Str::HintBackToGame)}});
    const int left = px + kPad, width = kPauseW - 2 * kPad;

    const SDL_Color muted = fade(room_.ink, 0.78f);
    int y = 46;
    drawText(info.console, Face::Text, 20, muted, left, y);
    y += 36;
    const auto measure = [&](const std::string& t) { return textWidth(t, Face::Title, 38); };
    for (const std::string& line : wrapLines(info.title, width, measure, 2)) {
        drawText(line, Face::Title, 38, room_.ink, left, y);
        y += 40;
    }
    drawText(info.played, Face::Text, 20, muted, left, y - 4);

    constexpr int kRowH = 38, kBigH = 60, kThinPx = 32;
    const Str labels[7] = {Str::Continue, Str::SaveState, Str::LoadState, Str::Speed, Str::Restart, Str::Video, Str::Exit};
    y = 196;
    for (int i = 0; i < 7; ++i) {
        const MenuItem item = static_cast<MenuItem>(i);
        const bool disabled = item == MenuItem::LoadState && !menu.hasState();
        std::string label = tr(lang, labels[i]);
        if (menu.selected() == item) {
            if (menu.asking()) label = tr(lang, item == MenuItem::Restart ? Str::RestartSure : Str::ExitUnsaved);
            const bool slots = item == MenuItem::SaveState || item == MenuItem::LoadState;
            const bool choice = slots || item == MenuItem::Speed;
            const int size = shrink(label, Face::Title, 56, choice ? width - 100 : width);
            drawText(label, Face::Title, size, disabled ? fade(room_.ink, 0.45f) : room_.ink, left, y + kBigH / 2);
            if (choice)
                drawChoice(slots ? std::to_string(menu.slot()) : timesText(menu.speed()),
                           left + textWidth(label, Face::Title, size) + 22, y + kBigH / 2);
            y += kBigH;
            continue;
        }
        const SDL_Color c = fade(room_.ink, disabled ? 0.45f : 0.8f);
        drawText(label, Face::Thin, kThinPx, c, left, y + kRowH / 2);
        if (item == MenuItem::Speed)
            drawText(timesText(menu.speed()), Face::Text, 21, c, left + textWidth(label, Face::Thin, kThinPx) + 14,
                     y + kRowH / 2 + 3);
        y += kRowH;
    }
    drawStateCard(info.state, menu.slot(), left, 490, width, lang);
}

int MenuView::sheetLeft(int width) {
    const Uint32 now = SDL_GetTicks();
    if (now - sheetDrawnAt_ > 100) sheetOpenedAt_ = now;
    sheetDrawnAt_ = now;
    const float t = std::min(1.0f, (now - sheetOpenedAt_) / float(kSlideMs));
    const float eased = 1 - (1 - t) * (1 - t) * (1 - t);
    return kScreenW - static_cast<int>(std::lround(width * eased));
}

void MenuView::drawChoice(const std::string& value, int x, int cy) {
    const float fy = static_cast<float>(cy), fx = static_cast<float>(x);
    triangle(fx, fy, fx + 13, fy - 9, fx + 13, fy + 9, room_.ink);
    drawText(value, Face::Text, 25, room_.ink, x + 26, cy);
    const int end = x + 26 + textWidth(value, Face::Text, 25) + 13;
    triangle(end + 13.0f, fy, float(end), fy - 9, float(end), fy + 9, room_.ink);
}

void MenuView::drawVideoMenu(const VideoMenu& menu, Lang lang) {
    const Scaled scaled(*this);
    const int px = sheetLeft(kVideoW);
    drawRoom(px, kVideoW, kPad, {{"< >", tr(lang, Str::HintChange)}, {"B", tr(lang, Str::Back)}});
    const int left = px + kPad, width = kVideoW - 2 * kPad;
    const SDL_Color muted = fade(room_.ink, 0.78f);

    drawText(tr(lang, Str::VideoTitle), Face::Title, 38, room_.ink, left, 52);
    const std::string hint = tr(lang, Str::VideoHint);
    drawText(hint, Face::Text, shrink(hint, Face::Text, 20, width), muted, left, 90);

    const VideoSettings& s = menu.settings();
    struct Row {
        VideoRow id;
        Str name;
        std::string value;
    };
    const bool smoothOn = menu.rowEnabled(VideoRow::Smooth);
    const Row rows[] = {
        {VideoRow::Size, Str::Size, tr(lang, label(s.size))},
        {VideoRow::Smooth, Str::Smoothing, tr(lang, smoothOn ? label(s.smooth) : Str::SmoothOffWithFilter)},
        {VideoRow::Filter, Str::Filter, tr(lang, label(s.filter))},
        {VideoRow::Intensity, Str::Intensity, menu.rowEnabled(VideoRow::Intensity) ? tr(lang, label(s.intensity)) : "—"},
        {VideoRow::Border, Str::Border, menu.rowEnabled(VideoRow::Border) ? tr(lang, label(s.border)) : "—"},
    };
    constexpr int kRowH = 46, kBigH = 62, kValueH = 40;
    int y = 126;
    for (const Row& row : rows) {
        const std::string name = tr(lang, row.name);
        if (menu.cursor() != row.id) {
            const SDL_Color c = fade(room_.ink, menu.rowEnabled(row.id) ? 0.8f : 0.45f);
            const int cy = y + kRowH / 2;
            drawText(name, Face::Thin, 32, c, left, cy);
            drawText(row.value, Face::Text, 21, c, left + textWidth(name, Face::Thin, 32) + 14, cy + 3);
            y += kRowH;
            continue;
        }
        drawText(name, Face::Title, 56, room_.ink, left, y + kBigH / 2);
        y += kBigH;
        const int cy = y + kValueH / 2 - 4;
        if (row.id == VideoRow::Intensity) {
            int x = left;
            for (const Intensity level : {Intensity::Light, Intensity::Medium, Intensity::Strong}) {
                const std::string value = tr(lang, label(level));
                const int w = textWidth(value, Face::Text, 25);
                const bool on = s.intensity == level;
                drawText(value, Face::Text, 25, on ? room_.ink : muted, x, cy);
                if (on) fill(x, cy + 17, w, 4, room_.ink);
                x += w + 28;
            }
        } else {
            drawChoice(row.value, left, cy);
        }
        y += kValueH;
        if (row.id == VideoRow::Filter) {
            // What the filter looks like, and where it sits in the list.
            drawText(fit(tr(lang, description(s.filter)), Face::Text, 20, width), Face::Text, 20, muted, left, y + 8);
            for (int i = 0, x = left + width - kFilterCount * 16 + 6; i < kFilterCount; ++i, x += 16)
                fill(x, cy - 5, 10, 10, fade(room_.ink, i == static_cast<int>(s.filter) ? 1 : 0.35f));
            y += 28;
        }
    }

    const int bw = (width - 12) / 2;
    const std::pair<VideoRow, Str> buttons[2] = {{VideoRow::UseDefault, Str::UseDefault}, {VideoRow::Back, Str::Back}};
    for (int i = 0; i < 2; ++i) {
        const bool here = menu.cursor() == buttons[i].first;
        const int bx = left + i * (bw + 12);
        fill(bx, 520, bw, 52, here ? room_.ink : room_.floor);
        drawText(tr(lang, buttons[i].second), Face::Text, 22, here ? room_.floor : room_.ink, bx + bw / 2, 546, 1);
    }
}

void MenuView::drawSpeed(int speed) {
    const Scaled scaled(*this);
    constexpr int kX = 24, kY = 24, kH = 40;
    const std::string text = timesText(speed);
    const int w = 46 + textWidth(text, Face::Text, 22) + 14;
    fill(kX, kY, w, kH, SDL_Color{0, 0, 0, 150});
    const SDL_Color white{255, 255, 255, 230};
    for (const float x : {kX + 12.0f, kX + 25.0f})
        triangle(x, kY + 12.0f, x + 12, kY + 20.0f, x, kY + 28.0f, white);
    drawText(text, Face::Text, 22, white, kX + 46, kY + kH / 2);
}

void MenuView::drawToast(const std::string& msg) {
    const Scaled scaled(*this);
    constexpr int kX = 64, kY = 624, kH = 56;
    const int w = textWidth(msg, Face::Text, 26) + 48;
    fill(kX + kShadow, kY + kShadow, w, kH, room_.floor);
    fill(kX, kY, w, kH, room_.wall);
    drawText(msg, Face::Text, 26, room_.ink, kX + 24, kY + kH / 2);
}

void MenuView::drawError(const std::string& message, bool withBack, Lang lang) {
    const Scaled scaled(*this);
    constexpr int kLeft = 64, kPx = 74;
    if (withBack) drawRoom(0, kScreenW, kLeft, {{"A", tr(lang, Str::BackToEquinox)}});
    else drawRoom(0, kScreenW, kLeft, {});
    const auto measure = [&](const std::string& t) { return textWidth(t, Face::Title, kPx); };
    const auto lines = wrapLines(message, kScreenW - 2 * kLeft, measure, 3);
    int y = 330 - static_cast<int>(lines.size() - 1) * 39;
    for (const std::string& line : lines) {
        drawText(line, Face::Title, kPx, room_.ink, kLeft, y);
        y += 78;
    }
}
