#include "menu.hpp"

#include "doctest/doctest.h"

TEST_CASE("menu opens on Continue") {
    Menu m;
    CHECK_FALSE(m.isOpen());
    m.open();
    CHECK(m.isOpen());
    CHECK(m.selected() == MenuItem::Continue);
}

TEST_CASE("menu down wraps from Exit to Continue") {
    Menu m;
    m.setHasState(true);
    m.open();
    m.down();
    CHECK(m.selected() == MenuItem::SaveState);
    m.down();
    CHECK(m.selected() == MenuItem::LoadState);
    m.down();
    CHECK(m.selected() == MenuItem::Speed);
    m.down();
    CHECK(m.selected() == MenuItem::Restart);
    m.down();
    CHECK(m.selected() == MenuItem::Video);
    m.down();
    CHECK(m.selected() == MenuItem::Exit);
    m.down();
    CHECK(m.selected() == MenuItem::Continue);
    m.up();
    CHECK(m.selected() == MenuItem::Exit);
}

TEST_CASE("menu loads nothing from an empty slot, which is still reached to change it") {
    Menu m;
    m.setHasState(false);
    m.open();
    m.down();
    m.down();
    CHECK(m.selected() == MenuItem::LoadState);
    CHECK(m.confirm() == MenuAction::None);
    CHECK(m.change(1) == MenuAction::ChangeSlot);
}

TEST_CASE("menu left and right change the slot on the state items only") {
    Menu m;
    CHECK(m.change(1) == MenuAction::None);
    m.open();
    CHECK(m.change(1) == MenuAction::None);
    CHECK(m.slot() == 1);
    m.down();
    CHECK(m.change(-1) == MenuAction::ChangeSlot);
    CHECK(m.slot() == 4);
    m.down();
    CHECK(m.change(1) == MenuAction::ChangeSlot);
    CHECK(m.slot() == 1);
    CHECK(m.change(1) == MenuAction::ChangeSlot);
    CHECK(m.slot() == 2);
}

TEST_CASE("menu speed goes from 1x to 3x and stops at the ends") {
    Menu m;
    m.open();
    for (int i = 0; i < 3; ++i) m.down();
    CHECK(m.selected() == MenuItem::Speed);
    CHECK(m.change(-1) == MenuAction::None);
    CHECK(m.change(1) == MenuAction::ChangeSpeed);
    CHECK(m.change(1) == MenuAction::ChangeSpeed);
    CHECK(m.speed() == 3);
    CHECK(m.change(1) == MenuAction::None);
    CHECK(m.slot() == 1);
    CHECK(m.confirm() == MenuAction::ChangeSpeed);
    CHECK(m.speed() == 1);
    CHECK(m.confirm() == MenuAction::ChangeSpeed);
    CHECK(m.speed() == 2);
}

TEST_CASE("menu restarts on the second press") {
    Menu m;
    m.open();
    for (int i = 0; i < 4; ++i) m.down();
    CHECK(m.selected() == MenuItem::Restart);
    CHECK(m.confirm() == MenuAction::None);
    CHECK(m.asking());
    m.down();
    CHECK_FALSE(m.asking());
    m.up();
    CHECK(m.confirm() == MenuAction::None);
    CHECK(m.confirm() == MenuAction::Restart);
}

TEST_CASE("menu confirm maps items to actions") {
    Menu m;
    m.setHasState(true);
    m.open();
    CHECK(m.confirm() == MenuAction::Close);
    CHECK_FALSE(m.isOpen());
    m.open();
    m.down();
    CHECK(m.confirm() == MenuAction::SaveState);
    m.down();
    CHECK(m.confirm() == MenuAction::LoadState);
}

TEST_CASE("menu confirm on Exit returns Exit") {
    Menu m;
    m.open();
    m.up();
    CHECK(m.selected() == MenuItem::Exit);
    CHECK(m.confirm() == MenuAction::Exit);
}

TEST_CASE("menu back closes") {
    Menu m;
    m.open();
    CHECK(m.back() == MenuAction::Close);
    CHECK_FALSE(m.isOpen());
}

TEST_CASE("menu ignores input while closed") {
    Menu m;
    CHECK(m.confirm() == MenuAction::None);
    CHECK(m.back() == MenuAction::None);
}

TEST_CASE("menu confirm on Video opens the video menu") {
    Menu m;
    m.open();
    for (int i = 0; i < 5; ++i) m.down();
    CHECK(m.selected() == MenuItem::Video);
    CHECK(m.confirm() == MenuAction::OpenVideo);
    CHECK(m.isOpen());
}
