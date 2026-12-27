// More than ten planes in the hangar.
//
// The game's carousel is written for ten: its loops, the size of its plane list, the turn of one step and the name of the
// menu's entries. Ten instructions and two constants hold that. The hooks below do each instruction's work again for the
// number of stands there is now; with the option off they return at once and the game's own number stands. default.xbe
// is not changed, so turning the option on or off does not translate the game again.
//
// With the title update merged in (xbe_merge.h) the update's versions of five of the functions run in place of the
// disc's, at other addresses, so those places are hooked in both.
//
// A plane that is not there: a save keeps the name of the plane it was flown with. The game flies a Devastator when it does
// not know that name, but its missions then ask for the plane by the old name, and Gauntlet would not go on. So the
// selected plane is read as the Devastator as long as its own files are not in use. The save keeps the name, and what the
// player owns and upgraded, for when they are again.
#include "campaign_hooks.h"

#include <atomic>
#include <cstring>
#include <initializer_list>
#include <mutex>

#include "core/log.h"
#include "cpu/x86_context.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"

namespace {

constexpr uint32_t kOwnStands = 10;
constexpr uint32_t kPlaneBytes = 32;  // one plane in the game's list
constexpr double kPi = 3.14159265358979323846;

uint32_t g_stands = 0;  // 0: as on the disc
uint32_t g_planes = 0;  // one bit each
std::atomic<bool> g_better{false};  // the player's Devastator is upgraded

struct Place {
    uint32_t disc, update;  // the same instruction in the disc's program and in the merged one
    std::initializer_list<uint8_t> bytes;
};
const Place kPlaces[] = {
    {0x1048B9, 0x36D189, {0x83, 0xFD, 0x0A}},                                // cmp ebp, 10
    {0x105AC5, 0x36D625, {0x83, 0xF8, 0x0B}},                                // cmp eax, 11
    {0x105D04, 0x36D864, {0xC7, 0x83, 0x58, 1, 0, 0, 0x0A, 0, 0, 0}},        // mov dword [ebx+158h], 10
    {0x1075CB, 0x36DE2B, {0x81, 0xFE, 0x40, 1, 0, 0}},                       // cmp esi, 320
    {0x107641, 0x36DEA1, {0x83, 0xFE, 0x0A}},                                // cmp esi, 10
    {0x108262, 0x108262, {0x6A, 0x03}},                                      // push 3
    {0x10985E, 0x36E03E, {0x83, 0xF8, 0x0A}},                                // cmp eax, 10
    {0x109871, 0x36E051, {0xB9, 0x0A, 0, 0, 0}},                             // mov ecx, 10
    {0x109E99, 0x109E99, {0x83, 0xF8, 0x0A}},                                // cmp eax, 10
    {0x109EA2, 0x109EA2, {0xB9, 0x0A, 0, 0, 0}},                             // mov ecx, 10
    {0x2C2EC0, 0x2C2EC0, {0, 0, 0x10, 0x42}},                                // 36.0f: degrees of one step
    {0x2C2F1C, 0x2C2F1C, {0x7C, 0xD9, 0x20, 0x3F}},                          // the same in radians
};
constexpr uint32_t kStepDegrees = 0x2C2EC0, kStepRadians = 0x2C2F1C;
constexpr uint32_t kUpdateCode = 0x34A000;  // where the merged program has the update's functions

uint32_t U32(const std::vector<uint8_t>& b, size_t at) {
    uint32_t v = 0;
    if (at <= b.size() && b.size() - at >= 4) std::memcpy(&v, b.data() + at, 4);
    return v;
}

// a guest string equals the ASCII text, capitals ignored
bool Is(const uint8_t* s, const char* text) {
    for (; *text; s++, text++) {
        auto low = [](uint8_t c) { return c >= 'A' && c <= 'Z' ? uint8_t(c + 32) : c; };
        if (low(*s) != low(uint8_t(*text))) return false;
    }
    return *s == 0;
}

// what cmp a, b leaves in the flags
void Compare(X86Context& ctx, uint32_t a, uint32_t b) {
    uint32_t r = a - b;
    ctx.cf = a < b;
    ctx.zf = r == 0;
    ctx.sf = r >> 31;
    ctx.of = ((a ^ b) & (a ^ r)) >> 31;
    ctx.pf = !__builtin_parity(r & 0xFF);
}

// the entries of the added planes, two each, in the order of the bits (campaign_build.h makes them)
const char* const kEntries[][2] = {{"AI_Fury_Cajun", "AI_Fury_Navajo"},
                                   {"PF_Firebrand", "PF_Firebrand_Upgrade"},
                                   {"PF_Hellhound", "PF_Hellhound_Upgrade"},
                                   {"PF_Vampire", "PF_Vampire_Upgrade"}};

}  // namespace

namespace campaign_hooks {

bool Fits(const std::vector<uint8_t>& xbe) {
    uint32_t base = U32(xbe, 0x104), count = U32(xbe, 0x11C), table = U32(xbe, 0x120) - base;
    auto holds = [&](uint32_t va, std::initializer_list<uint8_t> bytes) {
        for (uint32_t i = 0; i < count && i < 64; i++) {
            size_t s = size_t(table) + i * 56;
            uint32_t start = U32(xbe, s + 4), raw = U32(xbe, s + 12), size = U32(xbe, s + 16);
            if (va < start || va - start >= size) continue;
            size_t at = size_t(raw) + (va - start);
            return at + bytes.size() <= xbe.size() && std::memcmp(xbe.data() + at, bytes.begin(), bytes.size()) == 0;
        }
        return false;
    };
    bool merged = false;
    for (uint32_t i = 0; i < count && i < 64; i++) merged |= U32(xbe, size_t(table) + i * 56 + 4) == kUpdateCode;
    for (const Place& p : kPlaces)
        if (!holds(merged ? p.update : p.disc, p.bytes)) {
            LOGE("campaign planes: the program at %08X is not as in the known versions of the game", merged ? p.update : p.disc);
            return false;
        }
    return true;
}

void Set(uint32_t planes) {
    g_planes = planes;
    g_stands = planes ? kOwnStands + uint32_t(__builtin_popcount(planes)) : 0;
}

void Loaded() {
    if (!g_stands) return;
    const float degrees = 360.0f / float(g_stands), radians = float(2 * kPi / g_stands);
    std::memcpy(kernel::HostPtr(kStepDegrees), &degrees, sizeof degrees);
    std::memcpy(kernel::HostPtr(kStepRadians), &radians, sizeof radians);
    LOGR("campaign planes: %u stands in the hangar", g_stands);
}

bool GetVar(X86Context& ctx, uint8_t* base) {
    uint32_t caller, name;
    std::memcpy(&caller, base + ctx.esp, 4);
    std::memcpy(&name, base + ctx.esp + 4, 4);
    if (!name || !ctx.eax || (caller >= 0x43000 && caller < 0x45000)) return false;  // the variables' own code: the real name
    if (!Is(base + name, "g_Player0Plane") && !Is(base + name, "g_LC_GauntletPlane")) return false;
    for (size_t i = 0; i < std::size(kEntries); i++) {
        if (g_planes >> i & 1) continue;
        for (const char* entry : kEntries[i]) {
            if (!Is(base + ctx.eax, entry)) continue;
            static std::once_flag once;
            static uint32_t answers = 0;
            std::call_once(once, [&] {
                static const char kPlain[] = "PF_Devastator", kUpgraded[] = "PF_Devastator_Upgrade";
                answers = mem::AllocSystem(64);
                if (!answers) return;
                std::memcpy(base + answers, kPlain, sizeof kPlain);
                std::memcpy(base + answers + 32, kUpgraded, sizeof kUpgraded);
                LOGR("campaign planes: the save's plane is %s, which is not in use: the Devastator is flown", entry);
            });
            if (!answers) return false;
            ctx.eax = answers + (g_better ? 32 : 0);
            return true;
        }
    }
    return false;
}

void SetVar(X86Context& ctx, uint8_t* base) {
    uint32_t name, value;
    std::memcpy(&name, base + ctx.esp + 4, 4);
    std::memcpy(&value, base + ctx.esp + 8, 4);
    if (name && value && Is(base + name, "g_PF_Devastator")) g_better = base[value] == '2';
}

}  // namespace campaign_hooks

// each after the instruction it is named for

// planes turned with the carousel, one a round: while ebp <= stands
void Planes_TurnLimit(X86Context& ctx, uint8_t*) {
    if (g_stands) Compare(ctx, ctx.ebp, g_stands);
}
// one stand on; past the last it is the first again: eax == stands + 1
void Planes_ScrollOn(X86Context& ctx, uint8_t*) {
    if (g_stands) Compare(ctx, ctx.eax, g_stands + 1);
}
// one stand back, before the first: the last
void Planes_ScrollBack(X86Context& ctx, uint8_t* base) {
    if (g_stands) std::memcpy(base + uint32_t(ctx.ebx + 0x158), &g_stands, sizeof g_stands);
}
// a plane put on each stand; esi counts the bytes of the list
void Planes_FillLimit(X86Context& ctx, uint8_t*) {
    if (g_stands) Compare(ctx, ctx.esi, g_stands * kPlaneBytes);
}
// the arms behind the front one raised: while esi <= stands
void Planes_ArmLimit(X86Context& ctx, uint8_t*) {
    if (g_stands) Compare(ctx, ctx.esi, g_stands);
}
// how many letters of "Arm" the name of a menu entry must start with. Names come from the game's own table, which has
// Arm0 to Arm9; the added entries are Arrow, ArtistUI and so on
void Planes_NameLetters(X86Context& ctx, uint8_t* base) {
    const uint32_t letters = 2;
    if (g_stands) std::memcpy(base + ctx.esp, &letters, sizeof letters);
}
// is there a free place in the plane list, and how many
void Planes_ListFull(X86Context& ctx, uint8_t*) {
    if (g_stands) Compare(ctx, ctx.eax, g_stands);
}
void Planes_ListRoom(X86Context& ctx, uint8_t*) {
    if (g_stands) ctx.ecx = g_stands;
}
