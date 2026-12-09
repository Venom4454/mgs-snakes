// The game's button prompts as the MGS2 button layout works (input.cpp):
// - the pause screen (the map) says "PRESS START + B BUTTON TO EXIT" and the codec "PRESS START + A
//   BUTTON TO EXIT"; Menu alone closes both (it sends the game's Start + B on the pause screen and
//   Start + A in the codec), so they read "PRESS START BUTTON TO EXIT";
// - an incoming call says "PUSH START + A BUTTON"; View answers it (the codec), so it reads
//   "PUSH [View] BUTTON" with the View button drawn in the font's style: Xbox's View (two
//   overlapping windows) or PlayStation's Create (three rays), as the button prompts setting and
//   port 1's controller pick (button_icons.cpp); the game's own text with GameCube prompts.
//
// Each prompt is one small texture the game loads with its fonts (C8 224x12 for the pause screen,
// C4 222x14 for the codec, CMPR 330x14 for the call; found with R2_2D_LOG, R2_TEX_LOG, R2_TEX_DUMP).
// The new one is the game's own picture with its columns rearranged - "+ B " / "+ A " / "START + A"
// taken out, the rest closed up, the icon put in - registered through Aurora's texture replacement
// registry above any pack. With a texture pack that has an HD redraw of the prompt (a .dds 4, 8, ...
// times the size, block-compressed), the same columns are moved in the pack's picture block by block
// (4x4 blocks: no decoding), and the icon's blocks are encoded (BC7 packs), so the text stays sharp.
// - Ocelot's torture box says "REGAIN STRENGTH --- (A)" over "SURRENDER --- START (●) + (A)" in the
//   game's colored GameCube buttons (CMPR 170x42). In play the layout's West is the game's A (Xbox X,
//   PlayStation Square) and View (Create) sends Start + A: the first line's A becomes West's button -
//   a blue X / pink Square in a circle as the game draws its A - and the second line's "START (●) +
//   (A)" becomes View / Create in the START circle's grey (boxIcons). With a texture pack's BC7 redraw
//   every other block stays the pack's.
// Only while the layout is in use (MGS2 chosen and port 1 has a controller).
// With the keyboard or mouse used last and a Master Collection keyboard layout (input.cpp kbm), the
// same prompts show its keys as key caps drawn in the font's style (and the mouse's left button):
// the pause screen "PRESS [pause key] TO EXIT", the codec "PRESS [codec key] TO EXIT", the call "PUSH
// [codec key]", the torture "REGAIN STRENGTH --- [weapon]" / "SURRENDER --- [codec key]" - layout A:
// Tab, Esc, U; layout B: 2, Tab, the left click.
// - The menus' legend (the load and save screens, the options, ...): "A Button =" before OK and "B
//   Button =" before EXIT (C8 72x14 each; OK and EXIT are pictures of their own). In the menus the
//   MGS2 layout confirms with the bottom face button and goes back with the right one; the GameCube
//   layout with the buttons the game's A and B are bound to (B: the left face button by default). The
//   letter becomes that button - a PlayStation symbol, or Xbox's letter where it is not the game's
//   own - and with the keyboard "[ENTER] =" / "[BKSP] =" (the menus' keys). With every controller
//   style and layout, not only the MGS2 layout's (legendSpec).
#include "../ctx.h"
#include "../runtime.h"
#include "../settings.h"
#include "../mods.h"
#include "tex_dump.h"

#include <xxhash.h>

#include <SDL3/SDL_gamepad.h>
#include <aurora/pad.hpp>
#include <dolphin/gx/GXEnum.h>
#include <dolphin/gx/GXStruct.h>
#include <aurora/texture.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace rt::gfx {
namespace {

// a run of the prompt's own texture columns [from, to), or the icon (from = kIcon, `to` columns)
struct Seg {
    int from, to;
};
constexpr int kIcon = -1;

// the keys a prompt names (keyboard styles): the pause key, the codec key, the weapon key
enum KeyRole { kRolePause, kRoleCodec, kRoleWeapon };
constexpr int kStyleKbA = 2, kStyleKbB = 3;  // s_style: -1 GameCube, 0 Xbox, 1 PlayStation, 2 / 3 keyboard A / B

struct Prompt {
    u64 hash;  // XXH64 of the texture's pixels (its Dolphin name)
    u32 w, h, fmt;
    Seg segs[3];
    int segCount;
    bool right;  // the text's right end stays where it was (else its middle)
    const char* what;
    bool box = false;  // the torture box: its icons redrawn in place (boxIcons), no columns moved
    // keyboard styles: the columns with a key cap (kIcon; its width from the key's name), the key, and
    // the rows the font's capitals take (the cap's height)
    Seg kbSegs[3] = {};
    int kbCount = 0;
    KeyRole kbRole = kRolePause;
    float glyphTop = 0.f, glyphH = 0.f;
    char menuButton = 0;  // the menus' legend: the game's button it names ('A' / 'B'; legendSpec)
};
// word columns measured on the texture pack's 4x redraws (pause: PRESS 4-44, START 49-88, BUTTON
// 119-168, TO EXIT 174-221; codec: 2-42, 47-87, 117-167, 172-220; call: PUSH 2-71, BUTTON 221-327)
constexpr Prompt kPrompts[] = {
    // "PRESS START + B BUTTON TO EXIT": "+ B " out; right-aligned under the frame's corner. Keyboard:
    // "PRESS [pause key] TO EXIT"
    {0x4b8d940e97a841a0ull, 224, 12, 9, {{0, 89}, {113, 224}}, 2, true, "pause screen", false,
     {{0, 46}, {kIcon, 0}, {171, 224}}, 3, kRolePause, 1.5f, 9.75f},
    // "PRESS START + A BUTTON TO EXIT": "+ A " out; centered. Keyboard: "PRESS [codec key] TO EXIT"
    {0x78302bed346c8a6aull, 222, 14, 8, {{0, 87}, {112, 222}}, 2, false, "codec", false,
     {{0, 44}, {kIcon, 0}, {169, 222}}, 3, kRoleCodec, 2.25f, 9.75f},
    // "PUSH START + A BUTTON": "START + A" out, the icon in; centered (letters 15 columns wide, 3
    // apart, words 9 apart; the icon 18 wide). Keyboard: "PUSH [codec key]"
    {0x2503b2a6989bb963ull, 330, 14, 14, {{0, 80}, {kIcon, 18}, {212, 330}}, 3, false, "incoming call", false,
     {{0, 80}, {kIcon, 0}}, 2, kRoleCodec, 1.75f, 10.5f},
    // Ocelot's torture: the icons redrawn in place
    {0xb7b7856369c1f517ull, 170, 42, 14, {}, 0, false, "torture", true},
    // the menus' legend: "A Button =" (A at columns 5-11, Button 17-56, = 60-68) and "B Button =" (B at
    // 6-12): the letter's columns 0-13 become the button; keyboard: "[key] =" (right-aligned: the = stays
    // before OK / EXIT)
    {0x7c78ac9729b3e3f6ull, 72, 14, 9, {{kIcon, 14}, {14, 72}}, 2, true, "menu legend (A)", false,
     {{kIcon, 0}, {56, 72}}, 2, kRolePause, 2.25f, 9.5f, 'A'},
    {0x071fb435fa6699ffull, 72, 14, 9, {{kIcon, 14}, {14, 72}}, 2, true, "menu legend (B)", false,
     {{kIcon, 0}, {56, 72}}, 2, kRolePause, 2.25f, 9.5f, 'B'},
};

// What replaces a legend's letter: -1 nothing (the game's own), 10 + face a PlayStation symbol, 20 +
// face an Xbox letter (faces as SDL numbers them: 0 bottom, 1 right, 2 left, 3 top), 30 the keyboard's
// key cap. The menus' buttons: as game_text.cpp names them (controlName with menu).
int legendSpec(char game) {
    if (input::kbmPromptsInUse()) return 30;
    const int style = buttonPromptStyle();
    if (style < 0) return -1;
    int face;
    if (input::mgs2LayoutInUse())
        face = game == 'A' ? SDL_GAMEPAD_BUTTON_SOUTH : SDL_GAMEPAD_BUTTON_EAST;
    else if (aurora::pad::port_controller(0))
        face = gameButtonFace(game == 'A' ? 0 : 1);
    else
        return -1;
    if (face < 0 || face > 3) return -1;
    if (style == 1) return 10 + face;
    static constexpr char kXbox[4] = {'A', 'B', 'X', 'Y'};
    return kXbox[face] == game ? -1 : 20 + face;
}

// whether the prompt shows an icon in this style (keyboard: every prompt, a key cap)
bool hasIcon(const Prompt& p, int style) {
    if (p.box || p.menuButton || style >= kStyleKbA) return true;
    for (int i = 0; i < p.segCount; i++)
        if (p.segs[i].from == kIcon) return true;
    return false;
}

// what column x of the new picture shows: kind 0 blank (the original's column 0, which is), 1 the
// original's column `at`, 2 the icon's column `at`
struct Col {
    int kind, at;
};
// a prompt's segments laid out across its width (the icon `to` columns wide)
struct Layout {
    Seg segs[3];
    int count;
    bool right;
    int w;
};
Col column(const Layout& l, int x) {
    auto width = [](const Seg& s) { return s.from == kIcon ? s.to : s.to - s.from; };
    int total = 0;
    for (int i = 0; i < l.count; i++) total += width(l.segs[i]);
    const int spare = l.w - total;
    x -= l.right ? spare : spare / 2;
    if (x < 0) return {0, 0};
    for (int i = 0; i < l.count; i++) {
        const Seg& s = l.segs[i];
        if (x < width(s)) return s.from == kIcon ? Col{2, x} : Col{1, s.from + x};
        x -= width(s);
    }
    return {0, 0};
}

float segDist(float px, float py, float x0, float y0, float x1, float y1) {
    const float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    const float t = len2 > 0.f ? std::clamp(((px - x0) * dx + (py - y0) * dy) / len2, 0.f, 1.f) : 0.f;
    const float ex = x0 + t * dx - px, ey = y0 + t * dy - py;
    return std::sqrt(ex * ex + ey * ey);
}

// The View button in the font's style: strokes two texture pixels wide, glyphs on rows 2-11 of 14.
// White with the coverage as alpha (the game tints the prompt like its text), s pixels per texture
// pixel. Xbox: View, two overlapping windows; PlayStation: Create, three rays.
std::vector<u8> drawIcon(int style, u32 w, u32 h, u32 s) {
    auto inside = [style](float x, float y) {
        auto in = [&](float x0, float y0, float x1, float y1) { return x >= x0 && x < x1 && y >= y0 && y < y1; };
        if (style == 1)
            return in(8, 2, 10, 8) || segDist(x, y, 3.5f, 3.f, 6.5f, 8.f) <= 1.f || segDist(x, y, 14.5f, 3.f, 11.5f, 8.f) <= 1.f;
        const bool frontOuter = in(6, 5, 18, 12);
        return (frontOuter && !in(8, 7, 16, 10)) || (in(0, 2, 12, 9) && !in(2, 4, 10, 7) && !frontOuter);
    };
    constexpr int ss = 4;  // samples per pixel and axis
    std::vector<u8> out(size_t(w) * s * h * s * 4);
    for (u32 py = 0; py < h * s; py++)
        for (u32 px = 0; px < w * s; px++) {
            int n = 0;
            for (int j = 0; j < ss; j++)
                for (int i = 0; i < ss; i++)
                    n += inside((float(px) + (float(i) + 0.5f) / ss) / float(s), (float(py) + (float(j) + 0.5f) / ss) / float(s));
            u8* o = &out[(size_t(py) * w * s + px) * 4];
            o[0] = o[1] = o[2] = 255;
            o[3] = u8(n * 255 / (ss * ss));
        }
    return out;
}

// --- key caps (keyboard styles) ---------------------------------------------------------------
// A key's name in capitals of strokes on a 5 x 6 grid (y down), in a rounded cap; or the mouse with
// its left button lit. Drawn two ways: as ink alone (white with alpha: the prompts the game tints like
// its text - the cap's outline and the letters) or filled (the torture box's colored buttons: a light
// grey cap with black letters, the mouse grey with its left button white).
struct KeyIcon {
    std::string label;  // empty: the mouse, with one button lit
    int mouseButton = 0;  // (the mouse) 0 left, 1 right, 2 middle
};
// a key's name as its cap shows it (the player's own keys: input.cpp)
std::string capLabel(int code) {
    std::string n = input::kbmInputLabel(code);
    static const std::pair<const char*, const char*> kShort[] = {
        {"ESCAPE", "ESC"},  {"RETURN", "ENTER"},    {"BACKSPACE", "BKSP"}, {"LEFT SHIFT", "SHIFT"}, {"RIGHT SHIFT", "SHIFT"},
        {"LEFT CTRL", "CTRL"}, {"RIGHT CTRL", "CTRL"}, {"LEFT ALT", "ALT"}, {"RIGHT ALT", "ALT"},   {"CAPSLOCK", "CAPS"},
        {"DELETE", "DEL"}, {"INSERT", "INS"},     {"PAGEUP", "PGUP"},   {"PAGEDOWN", "PGDN"},    {"MOUSE 4", "M4"},
        {"MOUSE 5", "M5"}};
    for (const auto& [from, to] : kShort)
        if (n == from) return to;
    if (n.rfind("KEYPAD ", 0) == 0) n = n.substr(7);
    return n;
}
// The controller's own buttons for the MGS2 layout's pause, codec and weapon (issue #46): when one is
// not the layout's (Menu, View, X), the prompts show caps with the buttons' names, as for the keyboard
bool s_padCaps = false;
int padRoleAction(KeyRole role) {
    return role == kRolePause ? settings::PadPause : role == kRoleCodec ? settings::PadCodec : settings::PadWeapon;
}
bool padButtonsMoved() {
    const auto one = [](int action, int button) {
        const auto v = input::padButtons(action);
        return v.size() == 1 && v[0] == button;
    };
    return !one(settings::PadPause, 6 /*start*/) || !one(settings::PadCodec, 4 /*back*/) || !one(settings::PadWeapon, 2 /*west*/);
}
std::string padCapLabel(int b) {
    const bool ps = input::port1PlayStation();
    static const char* const kXbox[] = {"A",  "B",  "X",  "Y",    "VIEW", "GUIDE", "MENU", "L3",   "R3",   "LB", "RB",
                                        "UP", "DOWN", "LEFT", "RIGHT", "SHARE", "P1", "P3", "P2", "P4", "PAD"};
    static const char* const kPs[] = {"CROSS", "CIRCLE", "SQUARE", "TRIANGLE", "CREATE", "PS",    "OPTIONS",
                                      "L3",    "R3",     "L1",     "R1",       "UP",     "DOWN",  "LEFT",
                                      "RIGHT", "MIC",    "P1",     "P3",       "P2",     "P4",    "PAD"};
    if (b < 0 || b >= int(std::size(kXbox))) return "?";
    return ps ? kPs[b] : kXbox[b];
}

// the key a prompt shows for its role: the first one bound (the weapon: the right mouse button when it aims)
KeyIcon keyFor(KeyRole role, int /*style*/) {
    if (s_padCaps) {
        const auto v = input::padButtons(padRoleAction(role));
        return {v.empty() ? std::string("?") : padCapLabel(v[0])};
    }
    int code = 0;
    if (role == kRoleWeapon && settings::get().aimMouse) {
        code = -2;
    } else {
        const auto v = input::kbmInputs(role == kRolePause   ? settings::KbmPause
                                        : role == kRoleCodec ? settings::KbmCodec
                                                             : settings::KbmWeapon);
        if (!v.empty()) code = v[0];
    }
    if (code == -1) return {"", 0};
    if (code == -2) return {"", 1};
    if (code == -3) return {"", 2};
    return {code ? capLabel(code) : std::string("?")};
}

const std::vector<std::vector<float>>& glyphLines(char ch) {
    static const std::map<char, std::vector<std::vector<float>>> kGlyphs = {
        {'U', {{0, 0, 0, 4.8f, 1.2f, 6, 3.8f, 6, 5, 4.8f, 5, 0}}},
        {'E', {{5, 0, 0, 0, 0, 6, 5, 6}, {0, 3, 4, 3}}},
        {'S', {{5, 0.8f, 4.2f, 0, 0.8f, 0, 0, 0.8f, 0, 2.2f, 0.8f, 3, 4.2f, 3, 5, 3.8f, 5, 5.2f, 4.2f, 6, 0.8f, 6, 0, 5.2f}}},
        {'C', {{5, 0.8f, 4.2f, 0, 0.8f, 0, 0, 0.8f, 0, 5.2f, 0.8f, 6, 4.2f, 6, 5, 5.2f}}},
        {'T', {{0, 0, 5, 0}, {2.5f, 0, 2.5f, 6}}},
        {'A', {{0, 6, 0, 1.5f, 1.5f, 0, 3.5f, 0, 5, 1.5f, 5, 6}, {0, 3.4f, 5, 3.4f}}},
        {'B', {{0, 0, 0, 6, 4, 6, 5, 5, 5, 4, 4, 3, 0, 3}, {0, 0, 4, 0, 5, 1, 5, 2, 4, 3}}},
        {'2', {{0, 1, 1, 0, 4, 0, 5, 1, 5, 2.2f, 0, 6, 5, 6}}},
        {'D', {{0, 0, 0, 6, 3.5f, 6, 5, 4.5f, 5, 1.5f, 3.5f, 0, 0, 0}}},
        {'F', {{5, 0, 0, 0, 0, 6}, {0, 3, 4, 3}}},
        {'G', {{5, 0.8f, 4.2f, 0, 0.8f, 0, 0, 0.8f, 0, 5.2f, 0.8f, 6, 4.2f, 6, 5, 5.2f, 5, 3.2f, 2.8f, 3.2f}}},
        {'H', {{0, 0, 0, 6}, {5, 0, 5, 6}, {0, 3, 5, 3}}},
        {'I', {{1, 0, 4, 0}, {2.5f, 0, 2.5f, 6}, {1, 6, 4, 6}}},
        {'J', {{1, 0, 5, 0}, {4, 0, 4, 5.2f, 3.2f, 6, 0.8f, 6, 0, 5.2f}}},
        {'K', {{0, 0, 0, 6}, {5, 0, 0, 3.5f}, {1.6f, 2.6f, 5, 6}}},
        {'L', {{0, 0, 0, 6, 5, 6}}},
        {'M', {{0, 6, 0, 0, 2.5f, 3, 5, 0, 5, 6}}},
        {'N', {{0, 6, 0, 0, 5, 6, 5, 0}}},
        {'O', {{0.8f, 0, 4.2f, 0, 5, 0.8f, 5, 5.2f, 4.2f, 6, 0.8f, 6, 0, 5.2f, 0, 0.8f, 0.8f, 0}}},
        {'P', {{0, 6, 0, 0, 4, 0, 5, 1, 5, 2, 4, 3, 0, 3}}},
        {'Q', {{0.8f, 0, 4.2f, 0, 5, 0.8f, 5, 5.2f, 4.2f, 6, 0.8f, 6, 0, 5.2f, 0, 0.8f, 0.8f, 0}, {3, 4.5f, 5, 6.3f}}},
        {'R', {{0, 6, 0, 0, 4, 0, 5, 1, 5, 2, 4, 3, 0, 3}, {2.5f, 3, 5, 6}}},
        {'V', {{0, 0, 2.5f, 6, 5, 0}}},
        {'W', {{0, 0, 1.2f, 6, 2.5f, 2.5f, 3.8f, 6, 5, 0}}},
        {'X', {{0, 0, 5, 6}, {5, 0, 0, 6}}},
        {'Y', {{0, 0, 2.5f, 3, 5, 0}, {2.5f, 3, 2.5f, 6}}},
        {'Z', {{0, 0, 5, 0, 0, 6, 5, 6}}},
        {'0', {{0.8f, 0, 4.2f, 0, 5, 0.8f, 5, 5.2f, 4.2f, 6, 0.8f, 6, 0, 5.2f, 0, 0.8f, 0.8f, 0}, {4.4f, 0.9f, 0.6f, 5.1f}}},
        {'1', {{1, 1.2f, 2.5f, 0, 2.5f, 6}, {1, 6, 4, 6}}},
        {'3', {{0, 0.8f, 0.8f, 0, 4.2f, 0, 5, 0.8f, 5, 2.2f, 4.2f, 3, 1.5f, 3}, {4.2f, 3, 5, 3.8f, 5, 5.2f, 4.2f, 6, 0.8f, 6, 0, 5.2f}}},
        {'4', {{3.8f, 6, 3.8f, 0, 0, 4.2f, 5, 4.2f}}},
        {'5', {{5, 0, 0, 0, 0, 2.8f, 4.2f, 2.8f, 5, 3.6f, 5, 5.2f, 4.2f, 6, 0.8f, 6, 0, 5.2f}}},
        {'6', {{4.6f, 0.4f, 3.8f, 0, 0.8f, 0, 0, 0.8f, 0, 5.2f, 0.8f, 6, 4.2f, 6, 5, 5.2f, 5, 3.6f, 4.2f, 2.8f, 0, 2.8f}}},
        {'7', {{0, 0, 5, 0, 1.8f, 6}}},
        {'8', {{0.8f, 3, 0, 2.2f, 0, 0.8f, 0.8f, 0, 4.2f, 0, 5, 0.8f, 5, 2.2f, 4.2f, 3, 0.8f, 3, 0, 3.8f, 0, 5.2f, 0.8f, 6, 4.2f, 6,
                5, 5.2f, 5, 3.8f, 4.2f, 3}}},
        {'9', {{0.4f, 5.6f, 1.2f, 6, 4.2f, 6, 5, 5.2f, 5, 0.8f, 4.2f, 0, 0.8f, 0, 0, 0.8f, 0, 2.4f, 0.8f, 3.2f, 5, 3.2f}}},
    };
    static const std::vector<std::vector<float>> kNone;
    const auto it = kGlyphs.find(ch);
    return it == kGlyphs.end() ? kNone : it->second;
}

// a cap with these letters can be drawn (A-Z, 0-9)
bool drawable(const KeyIcon& k) {
    for (char c : k.label)
        if (glyphLines(c).empty()) return false;
    return true;
}

float labelWidth(const std::string& label, float gh) {  // gh: the letters' height
    const float u = gh / 6.f;
    const size_t n = label.size();
    return n ? float(n) * 5.f * u + float(n - 1) * 2.2f * u : 0.f;
}

// the cap's width for a cap h tall (texture pixels)
float keyIconWidth(const KeyIcon& k, float h, bool filled) {
    if (k.label.empty()) return 0.72f * h;
    return std::max(h, labelWidth(k.label, h * (filled ? 0.5f : 0.46f)) + h * 0.55f);
}

float roundRectDist(float x, float y, float cx, float cy, float hw, float hh, float r) {
    const float qx = std::fabs(x - cx) - (hw - r), qy = std::fabs(y - cy) - (hh - r);
    const float ox = std::max(qx, 0.f), oy = std::max(qy, 0.f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.f) - r;
}

// what (x, y) shows in an icon w x h (texture pixels from its top left): 0 nothing, 1 the cap (or
// the mouse), 2 ink (letters, the outline, the mouse's lines), 3 the mouse's lit left button
int keyIconPart(const KeyIcon& k, float x, float y, float w, float h, bool filled) {
    const float cx = w * 0.5f, cy = h * 0.5f;
    const float hw = w * 0.5f - 0.3f, hh = h * 0.5f - 0.3f;
    const float r = !k.label.empty() ? h * 0.22f : hw * 0.95f;
    const float d = roundRectDist(x, y, cx, cy, hw, hh, r);
    if (d > 0.f) return 0;
    const float t = h * 0.09f;  // line width
    if (k.label.empty()) {  // the mouse: two buttons above, split down the middle; the button lit
        const float split = cy - hh + h * 0.42f;
        const bool line = std::fabs(y - split) <= t * 0.5f || (y < split && std::fabs(x - cx) <= t * 0.5f);
        if (!filled && d > -t) return 2;
        if (k.mouseButton == 2 && y < split && std::fabs(x - cx) <= w * 0.13f && y > cy - hh + h * 0.1f) return 3;  // the wheel
        if (line) return 2;
        if (y < split && (k.mouseButton == 0 ? x < cx : k.mouseButton == 1 && x >= cx)) return 3;
        return 1;
    }
    if (!filled && d > -t) return 2;  // the outline
    const float gh = h * (filled ? 0.5f : 0.46f), u = gh / 6.f;
    const float x0 = cx - labelWidth(k.label, gh) * 0.5f, y0 = cy - gh * 0.5f;
    const float half = (filled ? 0.6f : 0.56f) * u;
    for (size_t i = 0; k.label[i]; i++) {
        const float gx = x0 + float(i) * 7.2f * u;
        for (const auto& line : glyphLines(k.label[i]))
            for (size_t j = 2; j + 1 < line.size(); j += 2)
                if (segDist(x, y, gx + line[j - 2] * u, y0 + line[j - 1] * u, gx + line[j] * u, y0 + line[j + 1] * u) <= half)
                    return 2;
    }
    return 1;
}

// a key cap as ink for the tinted prompts: w x h texture pixels (the cap centered across, over the
// font's capital rows), s pixels per texture pixel; white with the coverage as alpha
std::vector<u8> drawKeyIcon(const KeyIcon& k, u32 w, u32 h, u32 s, float top, float capH) {
    const float cw = keyIconWidth(k, capH, false), left = (float(w) - cw) * 0.5f;
    constexpr int ss = 4;
    std::vector<u8> out(size_t(w) * s * h * s * 4);
    for (u32 py = 0; py < h * s; py++)
        for (u32 px = 0; px < w * s; px++) {
            int n = 0;
            for (int j = 0; j < ss; j++)
                for (int i = 0; i < ss; i++) {
                    const float x = (float(px) + (float(i) + 0.5f) / ss) / float(s) - left;
                    const float y = (float(py) + (float(j) + 0.5f) / ss) / float(s) - top;
                    n += keyIconPart(k, x, y, cw, capH, false) >= 2;
                }
            u8* o = &out[(size_t(py) * w * s + px) * 4];
            o[0] = o[1] = o[2] = 255;
            o[3] = u8(n * 255 / (ss * ss));
        }
    return out;
}

// A legend's face button (legendSpec 10-23) as ink for the tinted pictures: w x h texture pixels, s
// pixels per texture pixel, centered at column cx over the capitals' rows (top, capH tall), strokes as
// thick as the font's; white with the coverage as alpha.
std::vector<u8> drawFaceIcon(int spec, u32 w, u32 h, u32 s, float cx, float top, float capH) {
    const float cy = top + capH * 0.5f, t = capH * 0.1f;  // (half the stroke)
    const int face = spec % 10;
    auto inside = [&](float x, float y) {
        if (spec >= 20) {  // Xbox's letter on the key caps' grid, the capitals' height
            static constexpr char kLetters[4] = {'A', 'B', 'X', 'Y'};
            const float u = (capH - 2.f * t) / 6.f, x0 = cx - 2.5f * u, y0 = top + t;
            for (const auto& line : glyphLines(kLetters[face]))
                for (size_t j = 2; j + 1 < line.size(); j += 2)
                    if (segDist(x, y, x0 + line[j - 2] * u, y0 + line[j - 1] * u, x0 + line[j] * u, y0 + line[j + 1] * u) <= t) return true;
            return false;
        }
        const float r = capH * 0.5f - t;  // (the outline's middle)
        switch (face) {
        case 0:  // cross
            return segDist(x, y, cx - r * 0.85f, cy - r * 0.85f, cx + r * 0.85f, cy + r * 0.85f) <= t ||
                   segDist(x, y, cx + r * 0.85f, cy - r * 0.85f, cx - r * 0.85f, cy + r * 0.85f) <= t;
        case 1:  // circle
            return std::fabs(std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy)) - r) <= t;
        case 2: {  // square
            const float m = std::max(std::fabs(x - cx), std::fabs(y - cy));
            return std::fabs(m - r * 0.9f) <= t;
        }
        default: {  // triangle, its point up
            const float ax = cx, ay = cy - r, bx = cx - r * 1.1f, by = cy + r * 0.85f, qx = cx + r * 1.1f;
            return segDist(x, y, ax, ay, bx, by) <= t || segDist(x, y, ax, ay, qx, by) <= t || segDist(x, y, bx, by, qx, by) <= t;
        }
        }
    };
    constexpr int ss = 4;
    std::vector<u8> out(size_t(w) * s * h * s * 4);
    for (u32 py = 0; py < h * s; py++)
        for (u32 px = 0; px < w * s; px++) {
            int n = 0;
            for (int j = 0; j < ss; j++)
                for (int i = 0; i < ss; i++)
                    n += inside((float(px) + (float(i) + 0.5f) / ss) / float(s), (float(py) + (float(j) + 0.5f) / ss) / float(s));
            u8* o = &out[(size_t(py) * w * s + px) * 4];
            o[0] = o[1] = o[2] = 255;
            o[3] = u8(n * 255 / (ss * ss));
        }
    return out;
}

// --- the torture box ---------------------------------------------------------------------------
// Texture pixels of 170x42 (measured on the texture pack's 4x redraw): the A circles x 145-158, y 3-16
// and 25-38; line 1's dashes end at 142.5, line 2's at 101.5 (then START 105-131 above the dot, "+"
// 133-138). Cleared to the box's black first: line 1's A, and line 2's "START (●) + (A)"; then West's
// button where line 1's A was, and View 2.5 pixels after line 2's dashes, as line 1's A follows its own.
struct BoxRect {
    u32 x0, y0, x1, y1;
};
constexpr BoxRect kBoxClear[] = {{144, 2, 160, 18}, {103, 19, 160, 41}};
constexpr float kBoxIconX[2] = {151.4f, 110.4f}, kBoxIconY[2] = {9.4f, 31.4f}, kBoxIconR = 6.4f;

// the icon's color at (x, y) in texture pixels: inside its circle and outside its black glyph, or none
// (the box's black). Icon 0 is West (style 1 PlayStation: a Square in pink, else an X in blue), icon 1
// View (two overlapping windows) or PlayStation's Create (three rays) in grey.
bool boxColor(int icon, int style, float x, float y, float rgb[3]) {
    if (style >= kStyleKbA) {  // keys: line 1 the weapon key, line 2 the codec key, each starting where
                               // line 1's A started (145) / 2.5 pixels after line 2's dashes (104)
        const KeyIcon k = keyFor(icon == 0 ? kRoleWeapon : kRoleCodec, style);
        const float h = 2.f * kBoxIconR, w = keyIconWidth(k, h, true);
        const int part = keyIconPart(k, x - (icon == 0 ? 145.f : 104.f), y - (kBoxIconY[icon] - kBoxIconR), w, h, true);
        if (part == 0 || part == 2) return false;
        const float c = part == 3 ? 255.f : !k.label.empty() ? 205.f : 165.f;
        rgb[0] = rgb[1] = rgb[2] = c;
        return true;
    }
    const float u = (x - kBoxIconX[icon]) / kBoxIconR, v = (y - kBoxIconY[icon]) / kBoxIconR;
    if (u * u + v * v > 1.f) return false;
    auto box = [&](float x0, float y0, float x1, float y1) { return u >= x0 && u <= x1 && v >= y0 && v <= y1; };
    bool glyph;
    if (icon == 0 && style == 1) {
        const float m = std::max(std::abs(u), std::abs(v));
        glyph = m <= 0.46f && m >= 0.28f;
    } else if (icon == 0) {
        glyph = segDist(u, v, -0.42f, -0.42f, 0.42f, 0.42f) <= 0.14f || segDist(u, v, -0.42f, 0.42f, 0.42f, -0.42f) <= 0.14f;
    } else if (style == 1) {
        glyph = segDist(u, v, 0.f, -0.55f, 0.f, 0.1f) <= 0.11f || segDist(u, v, -0.55f, -0.4f, -0.2f, 0.2f) <= 0.11f ||
                segDist(u, v, 0.55f, -0.4f, 0.2f, 0.2f) <= 0.11f;
    } else {
        constexpr float t = 0.13f;
        const bool front = box(-0.2f, -0.15f, 0.55f, 0.45f);
        glyph = (front && !box(-0.2f + t, -0.15f + t, 0.55f - t, 0.45f - t)) ||
                (!front && box(-0.55f, -0.45f, 0.2f, 0.15f) && !box(-0.55f + t, -0.45f + t, 0.2f - t, 0.15f - t));
    }
    if (glyph) return false;
    static constexpr float kColors[3][3] = {{30, 110, 217}, {224, 120, 190}, {165, 165, 165}};
    const float* c = kColors[icon == 1 ? 2 : style == 1 ? 1 : 0];
    std::copy(c, c + 3, rgb);
    return true;
}

// the cleared rectangles of a w*s x h*s RGBA picture of the box: black, with the icons drawn in
void boxIcons(std::vector<u8>& img, const Prompt& p, u32 s, int style) {
    constexpr int ss = 4;  // samples per pixel and axis
    for (const BoxRect& r : kBoxClear)
        for (u32 py = r.y0 * s; py < r.y1 * s; py++)
            for (u32 px = r.x0 * s; px < r.x1 * s; px++) {
                float acc[3] = {};
                for (int j = 0; j < ss; j++)
                    for (int i = 0; i < ss; i++) {
                        const float x = (float(px) + (float(i) + 0.5f) / ss) / float(s);
                        const float y = (float(py) + (float(j) + 0.5f) / ss) / float(s);
                        float rgb[3];
                        for (int icon = 0; icon < 2; icon++)
                            if (boxColor(icon, style, x, y, rgb))
                                for (int k = 0; k < 3; k++) acc[k] += rgb[k];
                    }
                u8* o = &img[(size_t(py) * p.w * s + px) * 4];
                for (int k = 0; k < 3; k++) o[k] = u8(std::lround(acc[k] / (ss * ss)));
                o[3] = 255;
            }
}

bool boxBlockCleared(const Prompt& p, u32 s, u32 bx, u32 by) {
    for (const BoxRect& r : kBoxClear)
        if (bx * 4 < r.x1 * s && bx * 4 + 4 > r.x0 * s && by * 4 < r.y1 * s && by * 4 + 4 > r.y0 * s) return true;
    return false;
}

// bilinear upscale by an integer factor
std::vector<u8> upscale(const std::vector<u8>& src, u32 w, u32 h, u32 f) {
    std::vector<u8> out(size_t(w) * f * h * f * 4);
    for (u32 y = 0; y < h * f; y++)
        for (u32 x = 0; x < w * f; x++) {
            const float sx = std::clamp((float(x) + 0.5f) / float(f) - 0.5f, 0.f, float(w - 1));
            const float sy = std::clamp((float(y) + 0.5f) / float(f) - 0.5f, 0.f, float(h - 1));
            const u32 x0 = u32(sx), y0 = u32(sy), x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
            const float fx = sx - float(x0), fy = sy - float(y0);
            for (int k = 0; k < 4; k++) {
                auto at = [&](u32 xx, u32 yy) { return float(src[(size_t(yy) * w + xx) * 4 + k]); };
                const float v = (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
                out[(size_t(y) * w * f + x) * 4 + k] = u8(std::lround(v));
            }
        }
    return out;
}

// One BC7 block of white with these alphas (16, row by row): mode 6 (one subset, RGBA endpoints with
// a p-bit each), endpoints (254,254,254,0) and (255,255,255,255), the nearest of 16 steps per pixel.
void bc7WhiteAlpha(const u8 alpha[16], u8 out[16]) {
    static constexpr int kWeights[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
    int idx[16];
    for (int i = 0; i < 16; i++) {
        int best = 0, bestErr = 1 << 30;
        for (int k = 0; k < 16; k++) {
            const int e = std::abs(((kWeights[k] * 255 + 32) >> 6) - int(alpha[i]));
            if (e < bestErr) bestErr = e, best = k;
        }
        idx[i] = best;
    }
    // the first pixel's index has 3 bits (its top bit is 0): else the endpoints swap
    u32 a0 = 0, a1 = 127, p0 = 0, p1 = 1;
    if (idx[0] >= 8) {
        std::swap(a0, a1);
        std::swap(p0, p1);
        for (int& v : idx) v = 15 - v;
    }
    memset(out, 0, 16);
    int bit = 0;
    auto put = [&](u32 v, int n) {
        for (int i = 0; i < n; i++, bit++)
            if ((v >> i) & 1) out[bit >> 3] |= u8(1u << (bit & 7));
    };
    put(1u << 6, 7);  // mode 6
    for (int c = 0; c < 3; c++) put(127, 7), put(127, 7);  // R, G, B: 127 << 1 | p = 254 / 255
    put(a0, 7);
    put(a1, 7);
    put(p0, 1);
    put(p1, 1);
    put(u32(idx[0]), 3);
    for (int i = 1; i < 16; i++) put(u32(idx[i]), 4);
}

// One BC7 block of any 16 RGBA pixels (row by row): mode 6, the two pixels farthest apart as the
// endpoints (7 bits and a p-bit each), the nearest of 16 steps between them per pixel - exact where a
// block holds two colors and the steps between them (an icon's edge on black).
void bc7Rgba(const u8 px[64], u8 out[16]) {
    static constexpr int kWeights[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
    int a = 0, b = 0, far = -1;
    for (int i = 0; i < 16; i++)
        for (int j = i + 1; j < 16; j++) {
            int d = 0;
            for (int k = 0; k < 4; k++) d += (int(px[i * 4 + k]) - int(px[j * 4 + k])) * (int(px[i * 4 + k]) - int(px[j * 4 + k]));
            if (d > far) far = d, a = i, b = j;
        }
    u32 e[2][4], pb[2] = {0, 1};
    int end[2][4];
    for (int k = 0; k < 4; k++) {
        e[0][k] = px[a * 4 + k] >> 1;
        e[1][k] = px[b * 4 + k] >> 1;
        end[0][k] = int(e[0][k] << 1 | pb[0]);
        end[1][k] = int(e[1][k] << 1 | pb[1]);
    }
    int idx[16];
    for (int i = 0; i < 16; i++) {
        int best = 0, bestErr = 1 << 30;
        for (int w = 0; w < 16; w++) {
            int err = 0;
            for (int k = 0; k < 4; k++) {
                const int c = ((64 - kWeights[w]) * end[0][k] + kWeights[w] * end[1][k] + 32) >> 6;
                err += (c - int(px[i * 4 + k])) * (c - int(px[i * 4 + k]));
            }
            if (err < bestErr) bestErr = err, best = w;
        }
        idx[i] = best;
    }
    if (idx[0] >= 8) {  // the first pixel's index has 3 bits: else the endpoints swap
        for (int k = 0; k < 4; k++) std::swap(e[0][k], e[1][k]);
        std::swap(pb[0], pb[1]);
        for (int& v : idx) v = 15 - v;
    }
    memset(out, 0, 16);
    int bit = 0;
    auto put = [&](u32 v, int n) {
        for (int i = 0; i < n; i++, bit++)
            if ((v >> i) & 1) out[bit >> 3] |= u8(1u << (bit & 7));
    };
    put(1u << 6, 7);  // mode 6
    for (int k = 0; k < 4; k++) put(e[0][k], 7), put(e[1][k], 7);
    put(pb[0], 1);
    put(pb[1], 1);
    put(u32(idx[0]), 3);
    for (int i = 1; i < 16; i++) put(u32(idx[i]), 4);
}

// one palette of one prompt: its pictures, kept for Aurora (it holds views of them)
struct Variant {
    const Prompt* prompt = nullptr;
    std::string name;       // tex1_<w>x<h>_<hash>[_<palette hash>]_<fmt>.dds
    std::vector<u8> own;    // the game's picture (w x h RGBA)
    std::vector<u8> pack;   // a pack's .dds of it (empty: none)
    std::vector<u8> rgba;   // the new picture from the game's (ownScale times the size)
    u32 ownScale = 1;
    std::vector<u8> dds;    // the new picture from the pack's (empty: not movable by blocks)
    int style = -2;         // the icon drawn in them
    aurora::texture::ReplacementRegistration reg;
};
std::map<std::string, std::unique_ptr<Variant>> s_variants;
bool s_want = false;
int s_style = -1;

bool ddsRead(void* user, const char* path, std::vector<uint8_t>& out) {
    const auto* v = static_cast<const Variant*>(user);
    const char* slash = strrchr(path, '/');
    if (strcmp(slash ? slash + 1 : path, v->name.c_str()) != 0) return false;  // (mip sidecars: none)
    out.assign(v->dds.begin(), v->dds.end());
    return true;
}

// The pack's .dds with the columns moved block by block and the icon's blocks encoded: level 0 of a
// block-compressed texture (BC1-BC7; BC7 for an icon) an integer multiple of the original's size,
// 4 or more pixels per original column. Empty if it is not one.
// the prompt's columns in this style, and its icon drawn s pixels per texture pixel (white with alpha;
// empty: none)
Layout layoutFor(const Prompt& p, int style, u32 s, std::vector<u8>& icon, u32& iconW) {
    iconW = 0;
    icon.clear();
    Layout l{};
    l.right = p.right;
    l.w = int(p.w);
    if (p.menuButton) {  // the legend: its button (style = legendSpec)
        const bool cap = style == 30;
        const Seg* segs = cap ? p.kbSegs : p.segs;
        l.count = cap ? p.kbCount : p.segCount;
        for (int i = 0; i < l.count; i++) {
            l.segs[i] = segs[i];
            if (segs[i].from != kIcon) continue;
            if (cap) {
                const KeyIcon k{p.menuButton == 'A' ? "ENTER" : "BKSP"};
                iconW = u32(std::ceil(keyIconWidth(k, p.glyphH, false))) + 4;
                icon = drawKeyIcon(k, iconW, p.h, s, p.glyphTop, p.glyphH);
            } else {
                iconW = u32(segs[i].to);
                icon = drawFaceIcon(style, iconW, p.h, s, 8.5f, p.glyphTop, p.glyphH);
            }
            l.segs[i].to = int(iconW);
        }
        return l;
    }
    const bool kb = style >= kStyleKbA && p.kbCount;
    const Seg* segs = kb ? p.kbSegs : p.segs;
    l.count = kb ? p.kbCount : p.segCount;
    for (int i = 0; i < l.count; i++) {
        l.segs[i] = segs[i];
        if (segs[i].from != kIcon) continue;
        if (kb) {
            const KeyIcon k = keyFor(p.kbRole, style);
            iconW = u32(std::ceil(keyIconWidth(k, p.glyphH, false))) + 4;  // (2 columns each side)
            icon = drawKeyIcon(k, iconW, p.h, s, p.glyphTop, p.glyphH);
        } else {
            iconW = u32(segs[i].to);
            icon = drawIcon(style, iconW, p.h, s);
        }
        l.segs[i].to = int(iconW);
    }
    return l;
}

std::vector<u8> composePack(const Prompt& p, const std::vector<u8>& d, int style) {
    if (d.size() < 128 || memcmp(d.data(), "DDS ", 4) != 0) return {};
    auto le32 = [&](size_t o) { return u32(d[o]) | u32(d[o + 1]) << 8 | u32(d[o + 2]) << 16 | u32(d[o + 3]) << 24; };
    const u32 bh = le32(12), bw = le32(16);
    size_t data = 128;
    u32 block = 0;
    bool bc7 = false;
    if (memcmp(&d[84], "DXT1", 4) == 0) {
        block = 8;
    } else if (memcmp(&d[84], "DXT3", 4) == 0 || memcmp(&d[84], "DXT5", 4) == 0) {
        block = 16;
    } else if (memcmp(&d[84], "DX10", 4) == 0 && d.size() >= 148) {
        data = 148;
        const u32 dxgi = le32(128);
        if (dxgi >= 70 && dxgi <= 72) block = 8;                                    // BC1
        else if (dxgi >= 73 && dxgi <= 78) block = 16;                              // BC2, BC3
        else if (dxgi >= 79 && dxgi <= 81) block = 8;                               // BC4
        else if ((dxgi >= 82 && dxgi <= 84) || (dxgi >= 94 && dxgi <= 96)) block = 16;  // BC5, BC6H
        else if (dxgi >= 97 && dxgi <= 99) block = 16, bc7 = true;                  // BC7
    }
    if (!block || !bw || !bh || bw % p.w || bh % p.h || (bw / p.w) % 4 || bh % 4 || (hasIcon(p, style) && !bc7)) return {};
    const u32 s = bw / p.w, per = s / 4;  // pixels and block columns per original column
    const u32 cols = bw / 4, rows = bh / 4;
    const size_t level0 = size_t(cols) * rows * block;
    if (d.size() < data + level0) return {};
    if (p.box) {  // the torture box: every block the pack's but those of the icons
        if (bh / p.h != s) return {};
        std::vector<u8> img(size_t(bw) * bh * 4, 0);
        boxIcons(img, p, s, style);
        std::vector<u8> out(d.begin(), d.begin() + ptrdiff_t(data + level0));
        out[28] = 1, out[29] = out[30] = out[31] = 0;  // one level
        for (u32 by = 0; by < rows; by++)
            for (u32 bx = 0; bx < cols; bx++) {
                if (!boxBlockCleared(p, s, bx, by)) continue;
                u8 px[64];
                for (u32 y = 0; y < 4; y++) memcpy(&px[y * 16], &img[((size_t(by) * 4 + y) * bw + bx * 4) * 4], 16);
                bc7Rgba(px, &out[data + (size_t(by) * cols + bx) * block]);
            }
        return out;
    }
    u32 iconW = 0;
    std::vector<u8> icon;
    const Layout l = layoutFor(p, style, s, icon, iconW);
    std::vector<u8> out(d.begin(), d.begin() + ptrdiff_t(data + level0));
    out[28] = 1, out[29] = out[30] = out[31] = 0;  // one level
    for (u32 r = 0; r < rows; r++)
        for (u32 x = 0; x < p.w; x++) {
            const Col c = column(l, int(x));
            for (u32 b = 0; b < per; b++) {
                u8* to = &out[data + (size_t(r) * cols + x * per + b) * block];
                if (c.kind == 2) {
                    u8 alpha[16];
                    for (u32 py = 0; py < 4; py++)
                        for (u32 px = 0; px < 4; px++)
                            alpha[py * 4 + px] = icon[((size_t(r) * 4 + py) * iconW * s + u32(c.at) * s + b * 4 + px) * 4 + 3];
                    bc7WhiteAlpha(alpha, to);
                } else {
                    memcpy(to, &d[data + (size_t(r) * cols + u32(c.kind == 1 ? c.at : 0) * per + b) * block], block);
                }
            }
        }
    return out;
}

// v.rgba (and v.dds) for the current style
void compose(Variant& v) {
    const Prompt& p = *v.prompt;
    v.style = p.menuButton ? legendSpec(p.menuButton) : s_style;
    if (p.menuButton && v.style < 0) return;  // (the game's own: nothing to make)
    const int style = v.style;
    const u32 s = v.ownScale;
    const std::vector<u8> base = s > 1 ? upscale(v.own, p.w, p.h, s) : v.own;
    u32 iconW = 0;
    std::vector<u8> icon;
    const Layout l = p.box ? Layout{} : layoutFor(p, style, s, icon, iconW);
    v.rgba.assign(base.size(), 0);
    if (p.box) {
        v.rgba = base;
        boxIcons(v.rgba, p, s, style);
    }
    for (u32 y = 0; y < p.h * s && !p.box; y++)
        for (u32 x = 0; x < p.w; x++) {
            const Col c = column(l, int(x));
            for (u32 b = 0; b < s; b++) {
                u8* o = &v.rgba[(size_t(y) * p.w * s + x * s + b) * 4];
                if (c.kind == 2) memcpy(o, &icon[(size_t(y) * iconW * s + u32(c.at) * s + b) * 4], 4);
                else memcpy(o, &base[(size_t(y) * p.w * s + u32(c.kind == 1 ? c.at : 0) * s + b) * 4], 4);
            }
        }
    v.dds = v.pack.empty() ? std::vector<u8>{} : composePack(p, v.pack, style);
    if (const char* dir = texdump::directory()) {  // R2_TEX_DUMP: the new pictures too
        const std::string base = std::string(dir) + "/prompt_" + v.name.substr(0, v.name.size() - 4);
        texdump::writePng(base + ".png", p.w * s, p.h * s, v.rgba.data());
        if (!v.dds.empty())
            if (FILE* f = fopen((base + ".dds").c_str(), "wb")) {
                fwrite(v.dds.data(), 1, v.dds.size(), f);
                fclose(f);
            }
    }
}

void unreg(Variant& v) {
    if (v.reg.id) aurora::texture::unregister_replacement(v.reg);
    v.reg = {};
}

// registered while the layout is in use (and, for the icon, prompts are not the GameCube's)
void apply(Variant& v) {
    const Prompt& p = *v.prompt;
    const int want = p.menuButton ? legendSpec(p.menuButton) : s_style;
    if (p.menuButton ? want < 0 : !s_want || (hasIcon(p, s_style) && s_style < 0)) {
        unreg(v);
        return;
    }
    if (v.reg.id && v.style == want) return;
    unreg(v);
    if (v.style != want) compose(v);
    if (!v.dds.empty())
        v.reg = aurora::texture::register_virtual_replacement("prompt_text/" + v.name, {.read = ddsRead, .userData = &v},
                                                             {.priority = 1000});
    if (!v.reg.id) {
        const auto key = aurora::texture::parse_replacement_filename(v.name);
        if (!key) return;
        aurora::texture::RawTextureReplacement r{.bytes = {v.rgba.data(), v.rgba.size()},
                                                 .width = p.w * v.ownScale,
                                                 .height = p.h * v.ownScale,
                                                 .mipCount = 1,
                                                 .gxFormat = GX_TF_RGBA8_PC,
                                                 .label = p.menuButton ? "menu legend" : "MGS2 layout prompt"};
        v.reg = aurora::texture::register_replacement(*key, r, {.priority = 1000});
    }
}

}  // namespace

void promptTextNoteTexture(u32 fmt, u32 w, u32 h, const u8* data, u32 bytes, u32 tlutFmt, const u8* tlut,
                           u32 tlutEntries) {
    if (!data) return;
    for (const Prompt& p : kPrompts) {
        if (p.w != w || p.h != h || p.fmt != fmt || XXH64(data, bytes, 0) != p.hash) continue;
        std::string name = texdump::name(fmt, w, h, false, data, tlut, tlutEntries) + ".dds";
        if (s_variants.count(name) || s_variants.size() >= 16) return;  // (palettes: a few at most)
        auto& v = s_variants[name];
        v = std::make_unique<Variant>();
        v->prompt = &p;
        v->name = std::move(name);
        if (!texdump::decodeRgba(fmt, w, h, data, tlutFmt, tlut, tlutEntries, v->own) || v->own.size() < size_t(w) * h * 4)
            return;
        v->ownScale = 4;  // (icons and key caps are drawn finer than the game's 12-14 lines)
        if (mods::loadedTextureCount()) {
            const std::string pack = mods::findPackFile(v->name);
            if (FILE* f = pack.empty() ? nullptr : fopen(pack.c_str(), "rb")) {
                u8 buf[65536];
                for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) v->pack.insert(v->pack.end(), buf, buf + n);
                fclose(f);
            }
        }
        compose(*v);
        logf("gfx", "%s prompt %s seen%s", p.what, v->name.c_str(),
             v->pack.empty()                     ? ""
             : p.menuButton && v->style < 0      ? " (the texture pack has it)"
             : v->dds.empty() ? " (the texture pack's is not block-compressed at a multiple of the size: the game's own is used)"
                              : " (from the texture pack)");
        apply(*v);
        return;
    }
}

void promptTextUpdate() {
    // the keyboard and mouse used last: their keys (the player's own: a cap each, if it can be drawn -
    // else the game's own text); else the controller's buttons in the MGS2 layout
    bool kb = input::kbmPromptsInUse();
    // the controller in the MGS2 layout with its pause, codec or weapon on other buttons: their caps
    s_padCaps = !kb && input::mgs2LayoutInUse() && padButtonsMoved();
    if (s_padCaps) kb = true;
    std::string keys;
    if (kb) {
        for (KeyRole r : {kRolePause, kRoleCodec, kRoleWeapon}) {
            const KeyIcon k = keyFor(r, kStyleKbB);
            if (!drawable(k)) kb = false;
            keys += (k.label.empty() ? "mouse" + std::to_string(k.mouseButton) : k.label) + " ";
        }
        if (!kb) s_padCaps = false;  // (a name the caps cannot draw: the layout's own prompts)
    }
    static std::string s_keys;
    const bool keysChanged = kb && keys != s_keys;
    if (kb) s_keys = keys;
    const bool want = kb || input::mgs2LayoutInUse();
    const int style = kb ? (s_padCaps ? kStyleKbB : input::kbmLayout() == 1 ? kStyleKbA : kStyleKbB) : buttonPromptStyle();
    const int legend = (legendSpec('A') + 1) * 64 + legendSpec('B') + 1;
    static int s_legend = -1;
    if (want == s_want && style == s_style && !keysChanged && legend == s_legend) return;
    s_legend = legend;
    s_want = want;
    s_style = style;
    for (auto& [name, v] : s_variants)
        if (!v->own.empty()) apply(*v);
    static int lines = 0;
    if (lines++ < 60)
        logf("gfx", "prompts: %s", !want                ? "the game's own"
                                   : style >= kStyleKbA ? ((s_padCaps ? "the controller's own buttons: " : "the keyboard's keys: ") + keys).c_str()
                                   : style < 0          ? "Start alone; the call's as the game's"
                                   : style == 1         ? "Start alone; the call's and the torture's with PlayStation's buttons"
                                                        : "Start alone; the call's and the torture's with Xbox's buttons");
}

}  // namespace rt::gfx
