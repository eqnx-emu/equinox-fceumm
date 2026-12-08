#pragma once

enum class MenuItem { Continue, SaveState, LoadState, Speed, Restart, Video, Exit };
enum class MenuAction { None, Close, SaveState, LoadState, ChangeSlot, ChangeSpeed, Restart, OpenVideo, Exit };

// In-game menu state. Left and right change the slot of the two state items, and the speed.
class Menu {
public:
    bool isOpen() const { return open_; }
    void open();
    void close() { open_ = false; }
    // Of the current slot, 1 to kStateSlots.
    void setHasState(bool has) { hasState_ = has; }
    bool hasState() const { return hasState_; }
    void setSlot(int slot) { slot_ = slot; }
    int speed() const { return speed_; }  // 1 to kMaxSpeed
    int slot() const { return slot_; }
    // The selected item loses something: it acts on the second press.
    void ask() { asking_ = true; }
    bool asking() const { return asking_; }
    MenuItem selected() const { return sel_; }

    MenuAction up();
    MenuAction down();
    MenuAction change(int dir);  // left -1, right 1
    MenuAction confirm();
    MenuAction back();  // same as Close

private:
    void move(int dir);
    bool open_ = false;
    bool hasState_ = false;
    bool asking_ = false;
    int slot_ = 1;
    int speed_ = 1;
    MenuItem sel_ = MenuItem::Continue;
};
