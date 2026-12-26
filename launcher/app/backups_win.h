// The window that lists the save backups: make a new one, load one, delete one.
#pragma once
#include "rewards_win.h"   // WindowLook
#include "saves.h"

struct BackupActions {
    bool (*saves_free)(HWND owner);   // false, after saying so, while the game is running
    void (*export_to)(HWND owner);    // the current saves to a file of the player's choosing
    void (*import_from)(HWND owner);  // a backup file from anywhere, over the current saves
};
// Waits until the window is closed.
void show_backups(const WindowLook& look, const gru_launcher::Layout& layout, const BackupActions& actions);
