#pragma once

// The in-game online panel (runtime/src/netplay_panel.cpp, docs/mkw100/netplay.md "Playing from the
// menus"): host or join a netplay room from the menus. The menus' online buttons open it; the race
// starts from the main menu for everyone in the room, and the panel comes back after each race.
namespace NetplayPanel {
// settings_overlay::Draw, every presented frame (ImGui's thread).
void Draw();
// The panel is on screen: the game's controls are off, as with the settings bar.
bool Visible();
void Open();
} // namespace NetplayPanel
