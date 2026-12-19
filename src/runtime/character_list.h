// Play as another character (setting play_as; character_swap.cpp): the characters, each one of the
// game's own gameplay models (21 bones, as Snake's: his moves fit them) and the stage.dat group it is
// read from. The model's own header names its texture archive, which is read from the same group.
#pragma once
#include <cstdint>

namespace rt::chars {

// Hair, coat tails: models of their own that the game hangs on a body and swings (its hair actor, HairNew).
// The values are the ones the game's own code makes each character's with.
struct Part {
    uint32_t model;      // its file id's 24 bits (a model in the character's group); 0: none
    uint32_t collision;  // the body's shape it swings against, another model of the group
    uint32_t name;       // the actor's name (messages)
    int kind;            // which of the game's tables of strands and bones it moves by
    float f;             // (its sixth argument, f1)
};

struct Character {
    const char* key;    // settings.ini (play_as=)
    const char* label;  // the menu
    const char* group;  // stage.dat's group holding the model and its textures
    uint32_t model;     // the model's file id ('k' << 24 | its name's hash), 0: Snake as he is
    Part parts[3] = {};
    // Pouches, grenades: small models fixed to a bone. The game's function that hangs the character's on a body
    // (config/<ID>/symbols.txt), whether it takes (parent actor, body) and links them itself or (body) and returns
    // an actor to link, and the models it uses (of the same group)
    const char* gear = nullptr;
    bool gearLinks = false;
    uint32_t gearModels[2] = {};
};

// (Disc 1's groups where there is a choice, as disc 1 is always there; area05a, area07a, area09a and area11a
// are on disc 1 only, read from its image when disc 2 is in the drive. Not offered: the indoor soldier (in_door, 0x0A23E574) breaks the game's drawing
// as the stealth camouflage comes off; the tuxedo (r_tux) has the very ids of Snake's own files. Wolf's parka is also there
// bloodstained, 0x0A5292DF: the game's for her after the fight.)
inline constexpr Character kList[] = {
    {"snake", "SOLID SNAKE", "", 0},
    {"meryl", "MERYL SILVERBURGH", "mrl_def", 0x0AF13930, {{0x79F80D, 0xF6172D, 0x03BF8E, 0x0E, 1.5f}}, "MerylGear", false, {0x595CEA}},
    {"otacon", "OTACON", "area11a", 0x0A6139B4, {{0x29275E, 0xD61834, 0xFBF96F, 0x0A, 1.6f}}},
    {"liquid", "LIQUID SNAKE", "area26a", 0x0AF39FE5, {{0x290CBA, 0x5E05F4, 0x4328C8, 0x11, 1.0f}}},
    {"ocelot", "REVOLVER OCELOT", "area06b", 0x0A938C32, {{0xEF0941, 0x3ABD31, 0xC72CB4, 0x04, 1.3f}}},
    {"wolf", "SNIPER WOLF", "area15a", 0x0A313AA9, {{0x2945F8, 0x761A1E, 0xD67916, 0x0F, 1.0f}}, "WolfGear", false, {0xA9B906, 0xA9B907}},
    {"wolf_parka", "SNIPER WOLF (PARKA)", "area20a", 0x0AD38CEA, {{0x738E2C, 0xBABEA1, 0xD67916, 0x0F, 1.0f}}, "WolfParkaGear", false, {0xB12CDD, 0xB130DD}},
    {"mantis", "PSYCHO MANTIS", "area13a", 0x0AC139F3},
    {"raven", "VULCAN RAVEN", "area23a", 0x0A418366},
    {"ninja", "NINJA", "nja_def", 0x0A65729F},
    {"baker", "KENNETH BAKER", "area06b", 0x0A313635,
     {{0xC01FCF, 0x761136, 0xD8C45F, 0x05, 1.2f}, {0x201FD0, 0x761136, 0xD8F45F, 0x06, 1.2f}, {0x59B903, 0x761136, 0xF5F8EA, 0x13, 1.2f}}},
    {"darpa", "DARPA CHIEF", "area05a", 0x0A4136EC, {{0x41776B, 0x9612A4, 0xC6FC73, 0x0D, 1.2f}}},
    {"soldier", "GENOME SOLDIER (ARCTIC)", "area01a", 0x0A26E012, {}, "ArcticGear", true, {0xB12CDD, 0xB130DD}},
    {"soldier_parka", "GENOME SOLDIER (PARKA)", "area08a", 0x0ADC0276},
    {"soldier_armor", "GENOME SOLDIER (HEAVY ARMOR)", "area07a", 0x0A914575, {}, "ArmorGear", true, {0xB12CDE, 0xB130DE}},
    {"soldier_hazmat", "GENOME SOLDIER (HAZMAT)", "area09a", 0x0A112BEC, {}, "HazmatGear", true, {0xB12CDE, 0x845C91}},
};
inline constexpr int kCount = int(sizeof kList / sizeof kList[0]);

}  // namespace rt::chars
