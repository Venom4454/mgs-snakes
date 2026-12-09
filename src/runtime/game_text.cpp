// The game's English texts name the GameCube's buttons: the item and weapon help ("Ration ... Press A
// Button to use."), and any other text laid out the same way. With another controller, or the
// keyboard and mouse, they now name the player's own button or key (issue #60): "Press X Button to
// use." with the MGS2 layout on an Xbox controller, "Press Square Button" on a PlayStation one, "Press
// Left Click to use." with the Master Collection's layout B - as the game's prompt pictures already do
// (gfx/prompt_text.cpp).
//
// TextLayout (7F0218D4; text object r3, string r4) lays a string out into a text object, byte by
// byte, when it is shown (the item window: each time its selection changes; found with R2_READ_TRAP
// on the help texts' page). The help texts are one loaded resource of zero-terminated strings, packed,
// with "\n" between lines and no index to them, so they cannot grow where they are: a text that names
// a GameCube button is given to TextLayout as a rewritten copy in memory the port keeps for it (16 KB
// below arena high, main.cpp), its lines wrapped again where a name made them longer.

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <vector>

#include <aurora/pad.hpp>
#include <SDL3/SDL_gamepad.h>

#include "ctx.h"
#include "runtime.h"
#include "settings.h"

namespace rt {

u32 g_textScratch = 0;  // main.cpp: the port's text copies (kTextScratchSize bytes at this guest address)

namespace {

struct Name {
    std::string first, second;  // "Square" + "Button", "F" + "Key", "Left" + "Click", "LT" + ""
};

// a controller button by its SDL number, in the controller's own words
Name padName(int b, bool ps) {
    static const char* const kXbox[] = {"A", "B", "X", "Y", "View", "Guide", "Menu", "L3", "R3", "LB", "RB",
                                        "D-Pad Up", "D-Pad Down", "D-Pad Left", "D-Pad Right"};
    static const char* const kPs[] = {"Cross", "Circle", "Square", "Triangle", "Create", "PS", "Options", "L3", "R3", "L1", "R1",
                                      "D-Pad Up", "D-Pad Down", "D-Pad Left", "D-Pad Right"};
    if (b < 0 || b >= int(std::size(kXbox))) return {};
    const char* n = ps ? kPs[b] : kXbox[b];
    // face buttons and the two in the middle are "... Button", the rest go by their names alone
    return {n, b <= 6 ? "Button" : ""};
}

// a keyboard key or mouse button (input.cpp codes: scancodes > 0, mouse buttons < 0)
Name keyName(int code) {
    switch (code) {
    case 0: return {};
    case -1: return {"Left", "Click"};
    case -2: return {"Right", "Click"};
    case -3: return {"Wheel", "Click"};
    case -6: return {"Mouse 4", ""};
    case -7: return {"Mouse 5", ""};
    }
    return {input::kbmInputName(code), "Key"};
}

int firstKey(int action) {
    const auto v = input::kbmInputs(action);
    return v.empty() ? 0 : v[0];
}

// four keys as one word when each is one letter ("WASD"), else the first's name
Name keysName(int up, int left, int down, int right) {
    std::string w;
    for (int a : {up, left, down, right}) {
        const std::string n = input::kbmInputName(firstKey(a));
        if (n.size() != 1) return {"Movement", "Keys"};
        w += n;
    }
    return {w, "Keys"};
}

// The name the text should use for a GameCube control: 'A' 'B' 'X' 'Y' 'Z' 'L' 'R' 'S' (START),
// 'c' (Control Stick), 'C' (C Stick). menu: a menu's legend ("A Button =OK"), where the MGS2 layout
// confirms with the bottom face button and the keyboard with Enter (input.cpp: outside play) - help
// and codec texts are about play. Empty: the GameCube's own name stays.
Name controlName(char gc, bool menu) {
    using namespace settings;
    if (input::kbmPromptsInUse()) {
        if (menu) {
            switch (gc) {
            case 'A': return {"Enter", "Key"};
            case 'B': return {"Backspace", "Key"};
            case 'S': return keyName(firstKey(KbmPause));
            }
            return {};
        }
        switch (gc) {
        case 'A': return keyName(get().aimMouse ? -2 : firstKey(KbmWeapon));
        case 'B': return keyName(firstKey(KbmPunch));
        case 'X': return keyName(firstKey(KbmCrawl));
        case 'Y': return keyName(firstKey(KbmUse));
        case 'Z': return keyName(firstKey(KbmFirst));
        case 'L': return keyName(firstKey(KbmItems));
        case 'R': return keyName(firstKey(KbmWeapons));
        case 'S': return keyName(firstKey(KbmPause));
        case 'c': return keysName(KbmUp, KbmLeft, KbmDown, KbmRight);
        case 'C': return keysName(KbmCamUp, KbmCamLeft, KbmCamDown, KbmCamRight);
        }
        return {};
    }
    // a controller: the MGS2 layout's (it reads port 1's buttons itself) or, in the GameCube layout, Aurora's
    // port 1 - not with the GameCube's own prompts (the setting, or a GameCube controller)
    if ((!input::mgs2LayoutInUse() && !aurora::pad::port_controller(0)) || gfx::buttonPromptStyle() < 0) return {};
    const bool ps = gfx::buttonPromptStyle() == 1;
    switch (gc) {
    case 'L': return {ps ? "L2" : "LT", ""};
    case 'R': return {ps ? "R2" : "RT", ""};
    case 'c': return {"Left", "Stick"};
    case 'C': return {"Right", "Stick"};
    }
    if (input::mgs2LayoutInUse()) {
        if (menu && strchr("ABXY", gc))  // (by position: A the bottom face button, B the right one, ...)
            return padName(gc == 'A' ? SDL_GAMEPAD_BUTTON_SOUTH : gc == 'B' ? SDL_GAMEPAD_BUTTON_EAST
                           : gc == 'X' ? SDL_GAMEPAD_BUTTON_WEST : SDL_GAMEPAD_BUTTON_NORTH, ps);
        const int action = gc == 'A' ? PadWeapon : gc == 'B' ? PadPunch : gc == 'X' ? PadCrawl : gc == 'Y' ? PadAction
                         : gc == 'Z' ? PadFirst : gc == 'S' ? PadPause : -1;
        if (action < 0) return {};
        const auto v = input::padButtons(action);
        return v.empty() ? Name{} : padName(v[0], ps);
    }
    // the GameCube layout: the buttons as bound (A, B, X, Y), Z on RB and START on Menu as Aurora sets them
    if (gc == 'Z') return {ps ? "R1" : "RB", ""};
    if (gc == 'S') return padName(SDL_GAMEPAD_BUTTON_START, ps);
    const int which = gc == 'A' ? 0 : gc == 'B' ? 1 : gc == 'X' ? 2 : gc == 'Y' ? 3 : -1;
    return which < 0 ? Name{} : padName(gfx::gameButtonFace(which), ps);
}

bool isWordChar(char ch) { return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'); }

// The text with its GameCube control names replaced; false when it names none (or none changes).
bool rewrite(const std::string& in, std::string& out) {
    for (unsigned char ch : in)
        if (ch < 0x20 && ch != '\n') return false;  // (another language's escapes, colors: left alone)
    out.clear();
    bool changed = false;
    size_t longest = 0;
    for (size_t at = 0, line = 0; at <= in.size(); at++)
        if (at == in.size() || in[at] == '\n') {
            longest = std::max(longest, at - line);
            line = at + 1;
        }
    for (size_t i = 0; i < in.size();) {
        // "<A|B|X|Y|Z|L|R|START> Button", "Control Stick", "C Stick" (a line break may stand for the space)
        char gc = 0;
        size_t len = 0, ws = 0;
        const bool start = i == 0 || !isWordChar(in[i - 1]);
        const auto followed = [&](size_t at, const char* word) {
            const size_t n = strlen(word);
            return at + 1 + n <= in.size() && (in[at] == ' ' || in[at] == '\n') && in.compare(at + 1, n, word) == 0 &&
                   (at + 1 + n == in.size() || !isWordChar(in[at + 1 + n]));
        };
        if (start && strchr("ABXYZLR", in[i]) && i + 1 < in.size() && followed(i + 1, "Button")) {
            gc = in[i], ws = i + 1, len = 1 + 1 + 6;
        } else if (start && in.compare(i, 5, "START") == 0 && followed(i + 5, "Button")) {
            gc = 'S', ws = i + 5, len = 5 + 1 + 6;
        } else if (start && in.compare(i, 7, "Control") == 0 && followed(i + 7, "Stick")) {
            gc = 'c', ws = i + 7, len = 7 + 1 + 5;
        } else if (start && in[i] == 'C' && followed(i + 1, "Stick")) {
            gc = 'C', ws = i + 1, len = 1 + 1 + 5;
        }
        if (gc) {
            size_t after = i + len;  // (a menu's legend: "A Button =OK")
            while (after < in.size() && in[after] == ' ') after++;
            const Name n = controlName(gc, after < in.size() && in[after] == '=');
            if (!n.first.empty()) {
                out += n.first;
                if (!n.second.empty()) out += in[ws] + n.second;
                else if (in[ws] == '\n') out += '\n';
                changed = true;
                i += len;
                continue;
            }
        }
        out += in[i++];
    }
    if (!changed || out == in) return false;
    // lines made longer than the text's longest (or the panel's ~32 characters) push their last words
    // onto the next line
    const size_t limit = std::max<size_t>(longest, 32);
    std::vector<std::string> lines;
    for (size_t at = 0, from = 0; at <= out.size(); at++)
        if (at == out.size() || out[at] == '\n') {
            lines.push_back(out.substr(from, at - from));
            from = at + 1;
        }
    for (size_t l = 0; l < lines.size(); l++) {
        if (lines[l].size() <= limit) continue;
        size_t cut = lines[l].rfind(' ', limit);
        if (cut == std::string::npos || cut == 0) continue;  // (one long word: left as it is)
        const std::string rest = lines[l].substr(cut + 1);
        lines[l].resize(cut);
        if (l + 1 < lines.size()) lines[l + 1] = rest + " " + lines[l + 1];
        else lines.push_back(rest);
    }
    out.clear();
    for (size_t l = 0; l < lines.size(); l++) out += (l ? "\n" : "") + lines[l];
    return true;
}

// The rewritten copies in guest memory: slots of 512 bytes, one per text (a text shown again with the
// same names gets the same copy back: a typed-out codec line may read it again later)
constexpr u32 kSlot = 512;
struct Slot {
    u32 from = 0;  // the game's string
    std::string original, rewritten;
};
std::array<Slot, kTextScratchSize / kSlot> s_slots;
size_t s_next = 0;

u32 copyFor(u32 from, const std::string& original, const std::string& rewritten) {
    for (size_t i = 0; i < s_slots.size(); i++)
        if (s_slots[i].from == from && s_slots[i].original == original && s_slots[i].rewritten == rewritten)
            return g_textScratch + u32(i) * kSlot;
    if (rewritten.size() + 1 > kSlot) return 0;
    const size_t i = s_next++ % s_slots.size();
    s_slots[i] = {from, original, rewritten};
    const u32 at = g_textScratch + u32(i) * kSlot;
    u8* p = physPtr(at & 0x1FFFFFFF, kSlot);
    if (!p) return 0;
    memcpy(p, rewritten.c_str(), rewritten.size() + 1);
    return at;
}

}  // namespace

void hle_TextLayout(Ctx& c) {
    static const GuestFn orig = lookupOrig(gameSym("TextLayout"));
    if (!orig) fatal("hle_TextLayout: TextLayout is not hooked at its symbols.txt address");
    static const u32 language = gameSym("GameLanguage");
    const u32 str = c.r[4];
    // English only (the language byte: 1); the string in main memory
    if (g_textScratch && language && rd8(language) == 1 && str >= 0x80000000u && str < 0x817FFE00u) {
        const u8* p = physPtr(str & 0x1FFFFFFF, kSlot);
        std::string in;
        for (u32 i = 0; p && i < kSlot && p[i]; i++) in += char(p[i]);
        std::string out;
        if (in.find("Button") != std::string::npos || in.find("Stick") != std::string::npos) {
            if (rewrite(in, out)) {
                if (const u32 copy = copyFor(str, in, out)) {
                    static int lines = 0;
                    if (lines++ < 10) {
                        std::string shown = out;
                        std::replace(shown.begin(), shown.end(), '\n', '/');
                        logf("text", "the game's button names for the player's controls: \"%s\"", shown.c_str());
                    }
                    c.r[4] = copy;
                }
            }
        }
    }
    orig(c);
}

}  // namespace rt
