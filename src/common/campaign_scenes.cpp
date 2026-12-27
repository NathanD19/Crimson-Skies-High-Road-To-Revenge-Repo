// The landing and take-off scenes for the added planes.
//
// The game asks for a scene by a name made of the plane's model and the place, "nathan_land_airplanepf_piranha_on_pandoradock.cin",
// and every level has one for each of its own planes. The downloads have none, as nobody lands in multiplayer: the game then
// plays an empty default and goes on. Here an added plane borrows the scenes of the game's own plane that is nearest to it
// in size: the name is changed where the game puts it together. No scene is copied or changed, and one that a level does
// not have is passed over by the game as before.
//
// At the Pandora these scenes move the plane as a whole, the camera and the airship. At a service station and a landing strip
// they also move its flaps, rudders, propeller and wheels, each to where the lender has it. Those are left out: an added
// plane keeps its own parts where they are. It has no wheels, and its pilot is a part of the hull. For the same reason Nathan,
// who climbs out of the lender or into it at a landing strip, is left out: he would sit in the air beside the hull, and the
// plane has its pilot already.
//
// The game goes on when the scene's camera has come to its end. Should that not happen, the scene is ended here.
#include "campaign_scenes.h"

#include <cstring>
#include <iterator>

#include "campaign_hooks.h"
#include "core/log.h"
#include "cpu/x86_context.h"

namespace {

// in the order of the bits; the model's name as the game writes it into a scene's name
struct Loan {
    const char *model, *lender;
    const char* strip;  // the lender at a landing strip, where the camera goes close: the CopPlane's ends under the belly
};
constexpr Loan kLoans[] = {{"airplanepf_fury", "airplanepf_gangster", "airplanepf_gangster"},
                           {"airplanepf_firebrand", "airplanepf_piranha", "airplanepf_piranha"},
                           {"airplanepf_hellhound", "airplanepf_copplane", "airplanepf_piranha"},
                           {"airplanepf_vampire", "airplanepf_desertfox", "airplanepf_desertfox"}};
constexpr const char* kPlaces[] = {"PandoraDock", "PandoraGun", "CH_serviceStation", "LandingStrip"};

constexpr uint32_t kClock = 0x3219C0;     // float, seconds of the level
constexpr uint32_t kSceneEnd = 0x12C;     // in the scene player: float, when the scene is over by its length
constexpr float kGrace = 2.0f;            // seconds a scene may run beyond that
constexpr const char* kNathan = "Char_Nathan";
constexpr uint32_t kNoText = 0x28E8CB;    // the 0 at the end of the program's own "Char_Nathan"

uint32_t g_planes = 0;
bool g_lent = false;     // the scene name made last is a lender's
uint32_t g_scene = 0;    // the scene player while it plays a lent scene

const campaign_hooks::Place kCode[] = {
    {0x33AD4, 0x33AD4, {0x85, 0xC0, 0x74, 0x51}},                          // the plane's name for a landing: test eax, eax
    {0x33C44, 0x33C44, {0x85, 0xC0, 0x74, 0x51}},                          // the same for a take-off
    {0x1B040, 0x34AC40, {0x8B, 0x44, 0x24, 0x08, 0x81, 0xEC, 0xC8, 2}},    // a scene starts
    {0x1AAE6, 0x34A9E6, {0x84, 0xC0, 0x75, 0x24, 0x8B, 0xCE}},             // does its camera still move: test al, al
    {0x114E56, 0x3721D6, {0x85, 0xC0, 0x74, 0x53}},                        // the plane's name after changing planes: test eax, eax
    {0x11D95, 0x11D95, {0x8B, 0xF8, 0x85, 0xFF}},                          // the part that a scene's track moves: mov edi, eax
    {0x1B5AA, 0x34B1AA, {0x8B, 0xF8, 0x85, 0xFF, 0x75, 0x1B}},              // the figure that a track moves: mov edi, eax
    {0x13391, 0x13391, {0x8B, 0x0D, 0xC8, 0x19, 0x32, 0x00, 0xE8}},         // a scene's command goes out: mov ecx, [3219C8h]
};

template <class T>
T Get(const uint8_t* base, uint32_t at) {
    T v;
    std::memcpy(&v, base + at, sizeof v);
    return v;
}

// a guest string starts with the ASCII text, capitals ignored
bool Starts(const uint8_t* s, const char* text) {
    for (; *text; s++, text++) {
        auto low = [](uint8_t c) { return c >= 'A' && c <= 'Z' ? uint8_t(c + 32) : c; };
        if (low(*s) != low(uint8_t(*text))) return false;
    }
    return true;
}
bool Is(const uint8_t* s, const char* text) { return Starts(s, text) && !s[std::strlen(text)]; }
// the same for a model's file, "pandoradock.x|135"
bool IsFile(const uint8_t* s, const char* text) { return Starts(s, text) && (!s[std::strlen(text)] || s[std::strlen(text)] == '.'); }

// the name of the file an object of the level was made from
const uint8_t* FileOf(const uint8_t* base, uint32_t file) {
    return base + (Get<uint32_t>(base, file + 0x20) < 16 ? file + 0xC : Get<uint32_t>(base, file + 0xC));
}

// name: the model's, in a buffer of 64 bytes
void Lend(uint8_t* base, uint32_t name, uint32_t place) {
    g_lent = false;
    const uint32_t file = place ? Get<uint32_t>(base, place + 0x118) : 0;
    bool known = false;
    for (const char* p : kPlaces) known |= file && IsFile(FileOf(base, file), p);
    for (size_t i = 0; known && name && i < std::size(kLoans); i++) {
        if (!(g_planes >> i & 1) || !Is(base + name, kLoans[i].model)) continue;
        const char* lender = IsFile(FileOf(base, file), "LandingStrip") ? kLoans[i].strip : kLoans[i].lender;
        std::memcpy(base + name, lender, std::strlen(lender) + 1);
        g_lent = true;
        return;
    }
}

}  // namespace

namespace campaign_scenes {

bool Fits(const std::vector<uint8_t>& xbe) {
    uint32_t where;
    for (const campaign_hooks::Place& p : kCode)
        if (!campaign_hooks::Holds(xbe, p, where)) {
            LOGE("campaign planes: no landing scenes, the program at %08X is not as in the known versions of the game", where);
            return false;
        }
    return true;
}

void Set(uint32_t planes) { g_planes = planes; }

}  // namespace campaign_scenes

// each before the instruction it is named for

// the plane's name for a scene of landing at a place or leaving it: eax points at it, the place is the third argument
void Planes_SceneName(X86Context& ctx, uint8_t* base) {
    if (g_planes) Lend(base, ctx.eax, Get<uint32_t>(base, ctx.esp + 0x58));
}
// the same for the take-off after the player took another plane, whose place is in a local variable
void Planes_SceneNameChanged(X86Context& ctx, uint8_t* base) {
    if (g_planes) Lend(base, ctx.eax, Get<uint32_t>(base, ctx.esp + 0x10));
}
// a scene starts: ecx is the scene player, its name the third argument
void Planes_SceneStart(X86Context& ctx, uint8_t* base) {
    if (!g_planes) return;
    const uint32_t name = Get<uint32_t>(base, ctx.esp + 0xC);
    const bool ours = g_lent && name && (Starts(base + name, "nathan_land_airplane") || Starts(base + name, "nathan_takeoff_airplane"));
    const bool again = g_scene == uint32_t(ctx.ecx);  // with the title update the call comes through both programs' code
    g_scene = ours ? uint32_t(ctx.ecx) : 0;
    if (ours && !again) LOGR("campaign planes: scene %s", reinterpret_cast<const char*>(base + name));
}
// every picture of a scene: al is 0 when its camera has come to the end; esi is the scene player
void Planes_SceneRuns(X86Context& ctx, uint8_t* base) {
    if (!g_scene || ctx.esi != g_scene) return;
    if (ctx.eax & 0xFF) {
        if (Get<float>(base, kClock) <= Get<float>(base, g_scene + kSceneEnd) + kGrace) return;
        LOGE("campaign planes: the scene did not end by itself");
        ctx.eax &= ~0xFFu;
    }
    g_scene = 0;
}
// a scene's track looks for the parts it moves: eax is the part it found, esi its number in the track, ebx the track's own
// player with the plane's model. A part that is not there is passed over by the game. The first is the plane as a whole
void Planes_ScenePart(X86Context& ctx, uint8_t* base) {
    if (!g_scene || !ctx.eax || !ctx.esi) return;
    const uint32_t model = Get<uint32_t>(base, ctx.ebx + 0x10);
    if (!model) return;
    for (size_t i = 0; i < std::size(kLoans); i++)
        if (g_planes >> i & 1 && Starts(FileOf(base, model), kLoans[i].model)) ctx.eax = 0;
}
// a scene's track looks for the figure it moves: eax is the figure, its name is in a local variable. A track without one is
// passed over by the game
void Planes_SceneFigure(X86Context& ctx, uint8_t* base) {
    if (!g_scene || !ctx.eax) return;
    const uint32_t name = Get<uint32_t>(base, ctx.esp + 0x18);
    if (name && Is(base + name, kNathan)) ctx.eax = 0;
}
// a scene gives the game a command, the text is the first argument: "Char_Nathan.show" would show him where he was left
void Planes_SceneCommand(X86Context& ctx, uint8_t* base) {
    if (!g_scene) return;
    const uint32_t text = Get<uint32_t>(base, ctx.esp);
    if (!text || !Starts(base + text, kNathan) || base[text + std::strlen(kNathan)] != '.') return;
    const uint32_t none = kNoText;
    std::memcpy(base + ctx.esp, &none, sizeof none);
}
