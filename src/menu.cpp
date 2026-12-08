#include "menu.hpp"

#include <algorithm>

#include "paths.hpp"
#include "speed.hpp"

namespace {
constexpr int kCount = 7;
}

void Menu::open() {
    open_ = true;
    asking_ = false;
    sel_ = MenuItem::Continue;
}

void Menu::move(int dir) {
    sel_ = static_cast<MenuItem>((static_cast<int>(sel_) + dir + kCount) % kCount);
    asking_ = false;
}

MenuAction Menu::up() {
    if (open_) move(-1);
    return MenuAction::None;
}

MenuAction Menu::down() {
    if (open_) move(1);
    return MenuAction::None;
}

MenuAction Menu::change(int dir) {
    if (open_ && sel_ == MenuItem::Speed) {
        const int next = std::clamp(speed_ + dir, 1, kMaxSpeed);
        if (next == speed_) return MenuAction::None;
        speed_ = next;
        return MenuAction::ChangeSpeed;
    }
    if (!open_ || (sel_ != MenuItem::SaveState && sel_ != MenuItem::LoadState)) return MenuAction::None;
    slot_ = (slot_ - 1 + dir + kStateSlots) % kStateSlots + 1;
    return MenuAction::ChangeSlot;
}

MenuAction Menu::confirm() {
    if (!open_) return MenuAction::None;
    switch (sel_) {
        case MenuItem::Continue: open_ = false; return MenuAction::Close;
        case MenuItem::SaveState: return MenuAction::SaveState;
        case MenuItem::LoadState: return hasState_ ? MenuAction::LoadState : MenuAction::None;
        case MenuItem::Speed:
            speed_ = speed_ % kMaxSpeed + 1;
            return MenuAction::ChangeSpeed;
        case MenuItem::Restart:
            if (asking_) return MenuAction::Restart;
            asking_ = true;
            return MenuAction::None;
        case MenuItem::Video: return MenuAction::OpenVideo;
        case MenuItem::Exit: return MenuAction::Exit;
    }
    return MenuAction::None;
}

MenuAction Menu::back() {
    if (!open_) return MenuAction::None;
    open_ = false;
    return MenuAction::Close;
}
