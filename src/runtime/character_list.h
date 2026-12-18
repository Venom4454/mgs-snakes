// Play as another character (setting play_as; character_swap.cpp): the characters, each one of the
// game's own gameplay models (21 bones, as Snake's: his moves fit them) and the stage.dat group it is
// read from. The model's own header names its texture archive, which is read from the same group.
#pragma once
#include <cstdint>

namespace rt::chars {

struct Character {
    const char* key;    // settings.ini (play_as=)
    const char* label;  // the menu
    const char* group;  // stage.dat's group holding the model and its textures
    uint32_t model;     // the model's file id ('k' << 24 | its name's hash), 0: Snake as he is
};

// (Disc 1's groups where there is a choice, as disc 1 is always there; area05a, area07a, area09a and area11a
// are on disc 1 only, read from its image when disc 2 is in the drive. Not offered: the indoor soldier (in_door, 0x0A23E574) breaks the game's drawing
// as the stealth camouflage comes off; the tuxedo (r_tux) has the very ids of Snake's own files.)
inline constexpr Character kList[] = {
    {"snake", "SOLID SNAKE", "", 0},
    {"meryl", "MERYL SILVERBURGH", "mrl_def", 0x0AF13930},
    {"otacon", "OTACON", "area11a", 0x0A6139B4},
    {"liquid", "LIQUID SNAKE", "area26a", 0x0AF39FE5},
    {"ocelot", "REVOLVER OCELOT", "area06b", 0x0A938C32},
    {"wolf", "SNIPER WOLF", "area15a", 0x0A313AA9},
    {"wolf_parka", "SNIPER WOLF (PARKA)", "area20a", 0x0A5292DF},
    {"mantis", "PSYCHO MANTIS", "area13a", 0x0AC139F3},
    {"raven", "VULCAN RAVEN", "area23a", 0x0A418366},
    {"ninja", "NINJA", "nja_def", 0x0A65729F},
    {"baker", "KENNETH BAKER", "area06b", 0x0A313635},
    {"darpa", "DARPA CHIEF", "area05a", 0x0A4136EC},
    {"soldier", "GENOME SOLDIER (ARCTIC)", "area01a", 0x0A26E012},
    {"soldier_parka", "GENOME SOLDIER (PARKA)", "area08a", 0x0ADC0276},
    {"soldier_armor", "GENOME SOLDIER (HEAVY ARMOR)", "area07a", 0x0A914575},
    {"soldier_hazmat", "GENOME SOLDIER (HAZMAT)", "area09a", 0x0A112BEC},
};
inline constexpr int kCount = int(sizeof kList / sizeof kList[0]);

}  // namespace rt::chars
