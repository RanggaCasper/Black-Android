#pragma once
// The weapons page of the F10 panel: any of the game's player weapons in any level (weapons.cpp)
#include <string>
#include <vector>

namespace weapons {

struct Choice {
    std::string label;  // display name and the game's code, "AK-47 (AK1)"
    int type;           // index in the level's weapon table
    bool held;          // in one of the player's two slots now
    int group = 0;      // 0 the plain guns, 1 a permanent suppressor on a gun the game has none for (type | 0x100)
    bool sound_only = false;  // the suppressor only changes the sound here (the muzzle flash stays)
};

struct View {
    bool in_level = false;  // a level is being played: the choices can be given
    std::vector<Choice> choices;
    std::string status;  // the last thing done, or why it could not be
};

View Current();      // any thread
void Give(int type);  // any thread: done on the game thread's next tick
void FillAmmo();      // any thread: both slots' ammunition to full
void FillMedkits();    // any thread: the medkits to the game's maximum
void AddSuppressor();  // any thread: the weapon in hand's suppressor on or off with the game's animation
void SuppressorButton(bool down);  // input thread: the game's suppressor button (the pad's Y) as the game reads it

}  // namespace weapons
