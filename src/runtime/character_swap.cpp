// Play as another character (setting play_as): Snake's body is one of the game's other characters',
// moving with Snake's own moves.
//
// The game has its way of doing this for the tuxedo: stage.dat's group r_tux holds the tuxedo under
// the very file ids of Snake's models in r_sna, the group every area loads for Snake, and Snake's
// actor just asks the resource cache for those ids (snake_def, 0x0AF7A622: his body). Every person in
// the game has a model of the same 21-bone skeleton for play (the cutscene models have 53), and his
// motions (r_sna's motion archives, separate from the models) move them as they move him.
//
// So here, as the game's loader takes Snake's files from r_sna (or r_tux): with his textures (sna_def's
// texture archive, the first of his files) the character's texture archive is loaded too, and in place
// of his body the character's model is given to the loader, under his body's id. Both are read from the
// player's disc (the group the character is in: a character's own group, or an area's) and copied into
// the heap extension (runtime.h: RAM past the console's 24 MiB that the game never sees), where the
// loader works on them as it does on the files of r_sna's page. The game drops every texture archive at
// each stage load (7F3B61A0) and loads r_sna again, so the character comes back with Snake's files at
// every load, and a change of the setting applies from the next one.
//
// LoadFile (data r3, id r4, mode r5) is the game's per-file step (the resource cache, then the loader of
// the file's kind: 'k' models 7F3BE6B4, 't' texture archives 7F3B6300). r_sna's files come through it
// with mode 2 when the stage loader reads the group from the disc (7F0FE2DC; in the page's order,
// textures first): the loaders turn the file's offsets into pointers then (7F3BEBE8, 80049C9C: once per
// copy of a file, never twice). At every stage change the game drops all texture archives (7F01F234)
// and clears the cache, then gives each resident file to LoadFile again with mode 3 (7F3CA640: the
// resident heap from its lowest block, so Snake's body before his textures), which registers them
// without touching their pointers. r_sna is read from the disc only when it is not resident yet (a
// loaded save, after a cutscene stage); a change of the setting takes effect at the next mode-3 pass,
// the next stage change, by filling the slots afresh there.
//
// Tests: R2_PLAY_AS_TEST=<group>:<model id>[@<seconds>] (hex id) plays as any model of any group (from then on).
#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <zlib.h>

#include "../common/disc_image.h"
#include "boot.h"
#include "character_list.h"
#include "runtime.h"
#include "settings.h"

namespace rt {

namespace {
constexpr u32 kSnakeBody = 0x0AF7A622;  // snake_def.kmx
constexpr u32 kSnakeTri = 0x13413AA8;   // sna_def.tri: Snake's textures
// The heap extension (0x81800000-0x81FFFFFF): the character's texture archive, its model, and what is in
// them (in guest memory, so a save state keeps it with the game's own lists that point there)
constexpr u32 kSlotTri = 0x81800000, kSlotTriMax = 0x00380000;
constexpr u32 kSlotModel = 0x81B80000, kSlotModelMax = 0x00100000;
// u32 magic, then: the character's model id in the slots (0: Snake as he is), its texture archive's id, whether
// the model slot's offsets are pointers yet (the first mode-2 LoadFile done), and the copy of Snake's own body
// whose offsets are pointers (0: none; the stage loader's copy when he was not swapped at its mode-2 pass)
constexpr u32 kSlotState = 0x81C80000;
constexpr u32 kStModel = 4, kStTri = 8, kStModelReady = 12, kStSnakeReady = 16;
constexpr u32 kStateMagic = 0x43485253;  // 'CHRS'

u32 be32(const u8* p) { return (u32(p[0]) << 24) | (u32(p[1]) << 16) | (u32(p[2]) << 8) | p[3]; }

// The drive's disc (with file mods) as a disc::Image
class DriveImage final : public disc::Image {
public:
    bool read(uint64_t off, void* dst, uint32_t len) override { return discRead(off, dst, len); }
    uint64_t size() const override { return ~0ull; }
    const char* kind() const override { return "drive"; }
};

struct Source {
    std::string group;
    u32 model = 0;
};

struct Files {
    u32 triId = 0;
    std::vector<u8> tri, model;
    std::string where;  // for the log
};

// One stage.dat group's file of `id`, and the texture archive its model header names, from `img`.
// stage.dat: u16 group count at +8, from +16 12 bytes a group (name[8], its 2 KiB sector). A group:
// u32 entries, then (id, value) pairs: 0x7F0000tt starts a page of kind tt (value: its size unpacked),
// 0x7Exxxxxx its zlib stream (low 24 bits its packed size, value its offset from the group's second
// sector), files (id, offset in the unpacked page), 0x7F000000 ends the page.
bool readFromImage(disc::Image& img, const Source& src, Files& out, std::string& err) {
    u64 datOff = 0;
    u32 datSize = 0;
    if (!disc::findFile(img, "stage.dat", datOff, datSize, err)) return false;
    std::vector<u8> dir(0x1000);
    if (!img.read(datOff, dir.data(), u32(dir.size()))) return (err = "cannot read stage.dat"), false;
    const u32 groups = (u32(dir[8]) << 8) | dir[9];
    if (16 + groups * 12 > dir.size()) return (err = "stage.dat's group list is damaged"), false;
    u64 groupOff = 0;
    for (u32 i = 0; i < groups; i++) {
        const u8* g = &dir[16 + i * 12];
        if (!strncmp(reinterpret_cast<const char*>(g), src.group.c_str(), 8) && src.group.size() <= 8) groupOff = u64(be32(g + 8)) * 0x800;
    }
    if (!groupOff) return (err = "no group " + src.group + " on this disc"), false;
    std::vector<u8> head(0x1000);
    if (groupOff + head.size() > datSize || !img.read(datOff + groupOff, head.data(), u32(head.size())))
        return (err = "cannot read the group " + src.group), false;
    const u32 entries = std::min<u32>(be32(&head[0]), (0x1000 - 4) / 8);
    struct Page {
        u32 kind = 0, size = 0, packedOff = 0, packedSize = 0;
        std::vector<std::pair<u32, u32>> files;  // (id, offset)
    };
    std::vector<Page> pages;
    Page cur;
    bool in = false;
    for (u32 i = 0; i < entries; i++) {
        const u32 id = be32(&head[4 + i * 8]), v = be32(&head[8 + i * 8]);
        if (id == 0x7F000000) {
            if (in) pages.push_back(cur);
            in = false;
        } else if ((id >> 24) == 0x7F) {
            cur = Page{id & 0xFF, v};
            in = true;
        } else if ((id >> 24) == 0x7E) {
            cur.packedSize = id & 0xFFFFFF, cur.packedOff = v;
        } else if (in && (id >> 24) < 26) {
            cur.files.push_back({id, v});
        }
    }
    // The page with the model; the texture archive its header names (+0x0C: the archive's name hash)
    auto unpack = [&](const Page& p, std::vector<u8>& data) {
        std::vector<u8> packed(p.packedSize);
        if (!img.read(datOff + groupOff + 0x800 + p.packedOff, packed.data(), p.packedSize)) return false;
        data.assign(p.size, 0);
        uLongf n = p.size;
        return uncompress(data.data(), &n, packed.data(), p.packedSize) == Z_OK && n == p.size;
    };
    auto fileOf = [](const Page& p, const std::vector<u8>& data, u32 id, std::vector<u8>& f) {
        for (size_t i = 0; i < p.files.size(); i++)
            if (p.files[i].first == id) {
                const u32 from = p.files[i].second, to = i + 1 < p.files.size() ? p.files[i + 1].second : p.size;
                if (from > to || to > data.size()) return false;
                f.assign(data.begin() + from, data.begin() + to);
                return true;
            }
        return false;
    };
    for (const Page& p : pages) {
        if (std::none_of(p.files.begin(), p.files.end(), [&](auto& f) { return f.first == src.model; })) continue;
        std::vector<u8> data;
        if (!unpack(p, data)) return (err = "cannot unpack the group " + src.group), false;
        if (!fileOf(p, data, src.model, out.model) || out.model.size() < 0x20) return (err = "the model is damaged"), false;
        out.triId = 0x13000000 | (be32(&out.model[0x0C]) & 0xFFFFFF);
        if (!fileOf(p, data, out.triId, out.tri)) {
            char b[96];
            snprintf(b, sizeof b, "its textures (%08X) are not in the group %s", out.triId, src.group.c_str());
            return (err = b), false;
        }
        return true;
    }
    char b[96];
    snprintf(b, sizeof b, "no model %08X in the group %s", src.model, src.group.c_str());
    return (err = b), false;
}

// From the disc in the drive, else from the other disc's image (a group of the other disc's areas)
bool readCharacter(const Source& src, Files& out, std::string& err) {
    DriveImage drive;
    std::string e1;
    if (readFromImage(drive, src, out, e1)) {
        out.where = "disc " + std::to_string(discNumber() + 1);
        return true;
    }
    const int other = 1 - discNumber();
    const std::string path = discPath(other);
    if (!path.empty()) {
        std::string e2;
        if (auto img = disc::open(path, e2); img && readFromImage(*img, src, out, e2)) {
            out.where = "disc " + std::to_string(other + 1);
            return true;
        } else if (e2.find("no group") == std::string::npos) {
            err = e2;
            return false;
        }
    }
    err = e1;
    return false;
}

// The character wanted now: the setting, or R2_PLAY_AS_TEST=<group>:<model id>|snake[@<seconds>|@p] (from
// that many seconds into the session, or from the first mode-3 pass: a change while the game runs); name for
// the log
bool s_sawMode3 = false;
Source wanted(std::string& name) {
    static double s_from = 0;
    static bool s_test = false;
    static const Source test = [] {
        Source s;
        if (const char* v = getenv("R2_PLAY_AS_TEST")) {
            const std::string t = v;
            s_test = true;
            if (const size_t colon = t.find(':'); colon != std::string::npos)
                s.group = t.substr(0, colon), s.model = u32(strtoul(t.c_str() + colon + 1, nullptr, 16));
            if (const size_t at = t.find('@'); at != std::string::npos) s_from = t[at + 1] == 'p' ? -1 : atof(t.c_str() + at + 1);
        }
        return s;
    }();
    if (s_test && (s_from < 0 ? s_sawMode3 : double(tbNow() - startTb()) / double(kTbClock) >= s_from)) {
        name = test.model ? "test model" : chars::kList[0].label;
        return test;
    }
    const int i = std::clamp(settings::get().playAs, 0, chars::kCount - 1);
    name = chars::kList[i].label;
    return Source{chars::kList[i].group, chars::kList[i].model};
}

// Read once per character (a page of an area group is several MiB unpacked)
const Files* filesFor(const Source& src, const std::string& name) {
    static std::map<std::pair<std::string, u32>, std::unique_ptr<Files>> s_cache;
    static std::map<std::pair<std::string, u32>, std::string> s_failed;
    const auto key = std::make_pair(src.group, src.model);
    if (auto it = s_cache.find(key); it != s_cache.end()) return it->second.get();
    if (s_failed.count(key)) return nullptr;
    auto f = std::make_unique<Files>();
    std::string err;
    if (!readCharacter(src, *f, err)) {
        logf("game", "play as %s: not possible (%s); Snake as he is", name.c_str(), err.c_str());
        s_failed[key] = err;
        return nullptr;
    }
    if (f->tri.size() > kSlotTriMax || f->model.size() > kSlotModelMax) {
        logf("game", "play as %s: its files are too big (%zu KB, %zu KB); Snake as he is", name.c_str(), f->tri.size() >> 10,
             f->model.size() >> 10);
        s_failed[key] = "too big";
        return nullptr;
    }
    logf("game", "play as %s: model %08X (%zu KB) and textures %08X (%zu KB) from stage.dat's group %s, %s", name.c_str(), src.model,
         f->model.size() >> 10, f->triId, f->tri.size() >> 10, src.group.c_str(), f->where.c_str());
    return s_cache.emplace(key, std::move(f)).first->second.get();
}

void put(u32 guest, const std::vector<u8>& bytes) {
    memcpy(hp(guest), bytes.data(), bytes.size());
    watchHost(guest & 0x3FFFFFFF, u32(bytes.size()), "play as");
}

// LoadFile on a file of the port's, before or after the game's own call: its arguments (r3-r5), or its
// result, kept as they were
void loadAlso(Ctx& c, GuestFn orig, u32 data, u32 id, u32 mode) {
    const u32 r3 = c.r[3], r4 = c.r[4], r5 = c.r[5];
    c.r[3] = data, c.r[4] = id, c.r[5] = mode;
    orig(c);
    c.r[3] = r3, c.r[4] = r4, c.r[5] = r5;
}

u32 st(u32 field) { return rd32(kSlotState + field); }
void setSt(u32 field, u32 v) { wr32(kSlotState + field, v); }

// The character wanted now into the slots (fresh copies: their offsets not pointers yet); false: Snake as he is
bool fill() {
    std::string name;
    const Source src = wanted(name);
    const Files* f = src.model ? filesFor(src, name) : nullptr;
    setSt(kStModel, f ? src.model : 0), setSt(kStTri, f ? f->triId : 0), setSt(kStModelReady, 0);
    static std::string s_told = chars::kList[0].label;
    if (!f) name = chars::kList[0].label;
    if (s_told != name) logf("game", "play as %s from here on", (s_told = name).c_str());
    if (!f) return false;
    put(kSlotTri, f->tri);
    put(kSlotModel, f->model);
    return true;
}
u32 wantedModel() {
    std::string name;
    return wanted(name).model;
}
bool s_triDone = false;  // the character's textures registered already in this mode-3 pass (a change: before Snake's)
u32 s_bodyLater = 0;     // Snake's own body, its first pass held back to after his textures in this mode-3 pass
}  // namespace

void hle_LoadFile(Ctx& c) {
    static const GuestFn orig = lookupOrig(gameSym("LoadFile"));
    if (!orig) fatal("hle_LoadFile: LoadFile is not hooked at its symbols.txt address");
    const u32 id = c.r[4], mode = c.r[5];
    if ((id != kSnakeTri && id != kSnakeBody) || (mode != 2 && mode != 3)) {
        orig(c);
        return;
    }
    if (mode == 3) s_sawMode3 = true;
    // (guest memory without the slots' state: a save state from before; Snake as he is, his body ready)
    if (st(0) != kStateMagic) setSt(0, kStateMagic), setSt(kStModel, 0), setSt(kStModelReady, 0), setSt(kStSnakeReady, ~0u);
    if (id == kSnakeTri) {
        // mode 2: a group with Snake's textures read from the disc (r_sna, r_tux; the cutscene groups too):
        // the slots are filled afresh, the character's textures loaded right after his (relocated, registered)
        if (mode == 2 && fill()) {
            orig(c);
            loadAlso(c, orig, kSlotTri, st(kStTri), 2);
            return;
        }
        orig(c);
        if (mode == 3 && st(kStModel) && !s_triDone) loadAlso(c, orig, kSlotTri, st(kStTri), 3);
        if (mode == 3 && s_bodyLater) {  // the body held back: both its passes, now that its textures are there
            loadAlso(c, orig, s_bodyLater, kSnakeBody, 2);
            loadAlso(c, orig, s_bodyLater, kSnakeBody, 3);
            if (s_bodyLater == kSlotModel) setSt(kStModelReady, 1);
            else setSt(kStSnakeReady, s_bodyLater);
        }
        s_triDone = false, s_bodyLater = 0;
        return;
    }
    // Snake's body
    if (mode == 2) {
        if (st(kStModel)) {
            c.r[3] = kSlotModel;  // the character's model, under his body's id
            orig(c);
            setSt(kStModelReady, 1), setSt(kStSnakeReady, 0);
        } else {
            setSt(kStSnakeReady, c.r[3]);
            orig(c);
        }
        return;
    }
    // mode 3, at a stage change: a change of the setting since the slots were filled takes effect here (the
    // character's textures relocated and registered at once: this pass gives Snake's after his body)
    if (wantedModel() != st(kStModel) && fill()) {
        loadAlso(c, orig, kSlotTri, st(kStTri), 2);
        s_triDone = true;
    }
    const u32 body = st(kStModel) ? kSlotModel : c.r[3];
    const bool ready = st(kStModel) ? st(kStModelReady) != 0 : st(kStSnakeReady) == ~0u || st(kStSnakeReady) == c.r[3];
    if (!ready) {
        // a body never given its mode-2 pass (a fresh copy of the character's; Snake's own when he was swapped
        // then): that pass binds the model to its textures (7F3BE860, by the archive id in its header), which
        // this pass registers after the body. Both passes are given to it after Snake's textures (7F3CA640
        // does not look at LoadFile's result).
        s_bodyLater = body;
        return;
    }
    c.r[3] = body;
    orig(c);
}

}  // namespace rt
