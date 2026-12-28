// Hooks for default.xbe. A strong definition replaces the recompiled function at that address, for example:
//
// #include "xdk/hle.h"
//
// X86_EXTERN_FUNC(__imp__sub_00012345);
// X86_FUNC(sub_00012345) {
//     __imp__sub_00012345(ctx, base);  // the original
// }
//
// (2026-10-26: a verbose-only hook on sub_002DAA60, the game's pool free-size walk, found the Switch's oversized
// NtReadFile; see CLAUDE.md and the git history for it.)
// FIFA Street 1 needed a compare-and-swap on EA's sound engine guard (its sub_0022004B; see street-nx). FIFA Street 2's
// engine guards itself with a real semaphore (0x23044C enter, 0x230477 leave, object at [0x350C74]), so that race is gone.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

#include "core/input.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "../common/menu.h"

// EA sound engine: a channel (table at [0x350C28]+0x40..) keeps its voice object at +0x12C, made by 0x2302F2 through the
// voice factory at [0x350C70]. When the factory gives no voice the channel stays registered without one, and most of
// the engine calls through +0x12C without a check (the Xbox's factory never failed). Seen in Ryujinx at 23 s.

X86_EXTERN_FUNC(__imp__sub_002302F2);
// channel's voice creation: logs when it ends without a voice (returns the voice, 0 if none)
X86_FUNC(sub_002302F2) {
    const uint32_t channel_id = kernel::R32(ctx.esp + 4);
    __imp__sub_002302F2(ctx, base);
    static std::atomic<int> logged{0};
    if (!ctx.eax && logged.fetch_add(1, std::memory_order_relaxed) < 16)
        LOGW("sound: channel %08X ended without a voice (busy engine, unknown channel or the factory failed)", channel_id);
}

X86_EXTERN_FUNC(__imp__sub_0022FD8C);
// stops one channel (from the stop-all walk at 0x22FDF3): calls voice->[0xC], then marks the channel stopped. A channel
// without a voice has nothing to stop: mark it stopped as the original does and skip the null call.
X86_FUNC(sub_0022FD8C) {
    const uint32_t channel = kernel::R32(ctx.esp + 4);
    if (kernel::R32(channel + 0x12C)) {
        __imp__sub_0022FD8C(ctx, base);
        return;
    }
    static std::atomic<int> logged{0};
    if (logged.fetch_add(1, std::memory_order_relaxed) < 16)
        LOGW("sound: stop of channel %08X without a voice skipped", channel);
    kernel::W16(channel + 0x4, 0xFFFF);
    kernel::W16(channel + 0xA, kernel::R16(channel + 0xA) | 0x1F0);
    kernel::Return(ctx, 0, 0);
}

// The unlock_* settings. The game's own cheats open the locks of the player's progress, which are saved: here only the
// answer changes, so what was not won is closed again once the setting is off. The rewards screen (0x1870E0) reads the
// locks itself and is left alone: it keeps showing what is still to be won or bought.
X86_EXTERN_FUNC(__imp__sub_00037DA0);
// is it locked? (kind, id, second id), al: kind 0 clothes, 1 players, 2 venues
X86_FUNC(sub_00037DA0) {
    const uint32_t kind = kernel::R32(ctx.esp + 4);
    __imp__sub_00037DA0(ctx, base);
    if (kind < 3 && menu::g_unlock[kind]) ctx.eax &= ~0xFFu;
}

// [[hook]]s in game.toml: cl holds the lock just read
void UnlockPlayers(X86Context& ctx, uint8_t*) {
    if (menu::g_unlock[menu::kPlayers]) ctx.ecx &= ~0xFFu;
}
void UnlockVenues(X86Context& ctx, uint8_t*) {
    if (menu::g_unlock[menu::kVenues]) ctx.ecx &= ~0xFFu;
}

// The 720p mode's sides. The menus are Flash movies of 854x480 with backgrounds of their own for 16:9, and nearly all of it
// reaches the sides or ends in the open. The few shapes that were made to run off the side of a 4:3 TV stop short with a
// cut edge: they are listed below, by their bounds, and continued. The match HUD never reaches the edge.
X86_EXTERN_FUNC(__imp__sub_00178DD0);
X86_EXTERN_FUNC(sub_00290190);  // D3DDevice_SetScissors(count, exclusive, rects)

namespace {

constexpr uint32_t kGame = 0x340458;         // the game object: +0xC0 width, +0xC4 height, +0x28B wide, +0x28C anamorphic
constexpr uint32_t kShapeMatrix = 0x341930;  // the shape being drawn: 4x4, x scale at +0, position at +0x30

bool HasSides(uint8_t* base) {
    const uint32_t game = X86_MEM32(kGame);
    return game && X86_MEM8(game + 0x28B) && !X86_MEM8(game + 0x28C) && X86_MEM32(game + 0xC0) * 3 > X86_MEM32(game + 0xC4) * 4;
}

void SetScissor(X86Context& ctx, uint8_t* base, int x0, int x1, int y0, int y1) {
    const uint32_t esp = ctx.esp;
    const uint32_t rect = esp - 0x20;
    X86_MEM32(rect) = x0, X86_MEM32(rect + 4) = y0, X86_MEM32(rect + 8) = x1, X86_MEM32(rect + 12) = y1;
    ctx.esp = rect - 16;
    X86_MEM32(ctx.esp) = 0;  // the return address
    X86_MEM32(ctx.esp + 4) = x1 > x0, X86_MEM32(ctx.esp + 8) = 0, X86_MEM32(ctx.esp + 12) = rect;
    sub_00290190(ctx, base);
    ctx.esp = esp;
}

struct Side {
    float x0, y0, x1, y1;  // the shape's bounds
    float from;            // in the movie: from here to the side the shape is drawn wider, up to the screen's edge; 0: all of
                           // it is moved there as it is
    bool right;
};
constexpr Side kSides[] = {
    {-85.60f, 57.00f, 639.15f, 479.55f, 560, true},   // the starting four: the painted letter behind the teams, widened under one
    {0.00f, 0.00f, 485.00f, 411.00f, 700, true},      // the street behind them, 6 short of the side in that menu
    {0.00f, 0.00f, 451.00f, 342.00f, 400, true},      // the radio stations: the painting behind the radio
    {0.00f, 0.00f, 185.00f, 156.00f, 0, true},        // and the loudspeaker in the corner
    {0.00f, 0.00f, 416.00f, 355.00f, 836, true},      // the venues: the skyline, black at both ends
    {0.00f, 0.00f, 442.00f, 205.00f, 87, false},
};

const Side* FindSide(uint8_t* base, uint32_t shape) {
    const float x0 = X86_MEMF32(shape + 0x6C), y0 = X86_MEMF32(shape + 0x70), x1 = X86_MEMF32(shape + 0x7C), y1 = X86_MEMF32(shape + 0x80);
    for (const Side& l : kSides)
        if (std::abs(l.x0 - x0) < 0.1f && std::abs(l.y0 - y0) < 0.1f && std::abs(l.x1 - x1) < 0.1f && std::abs(l.y1 - y1) < 0.1f) return &l;
    return nullptr;
}

}  // namespace

// A controller's table of the game's actions, being filled: 16 bytes each from +0x34C, the first two words its buttons
// (3 A, 4 B, 5 X, 6 Y, 7 the left trigger). The controller is read by position, so in a match the Switch's A shoots, as
// the Xbox's B. The menus have actions of their own, 1 to 4 (in the pause too), as have the replays, 49 to rewind and 57
// to skip (the scenes too), and the menu's hold for the cheats, 112: these go by letter, the Switch's A being their A.
X86_EXTERN_FUNC(__imp__sub_0010A9F0);

namespace host {
bool ButtonsByName();
}

X86_FUNC(sub_0010A9F0) {
    const uint32_t pad = ctx.ecx;
    __imp__sub_0010A9F0(ctx, base);
    if (!host::ButtonsByName()) return;
    for (const uint32_t action : {1, 2, 3, 4, 49, 57, 112})
        for (uint32_t word = 0; word < 4; word += 2) {
            const uint32_t at = pad + 0x34C + action * 16 + word;
            const uint16_t button = X86_MEM16(at);
            if (button >= 3 && button <= 6) X86_MEM16(at) = uint16_t(((button - 3) ^ 1) + 3);
        }
}

// The controls screens (the menu's, the pause's and two of the loading ones, and the skill challenge's introduction) show
// the Switch controller of switch/textures/. A match goes by position, so the names by the four buttons stay; but - and +
// are at the top, and "Replay" and "Pause" go with their lines next to them.
X86_EXTERN_FUNC(__imp__sub_0016FD30);
X86_EXTERN_FUNC(__imp__sub_00175B20);

namespace {

struct Text {
    float x, y, dx, dy;  // where the movie puts it, and how far it goes
};
constexpr Text kTexts[] = {
    {136.85f, 228.45f, 8, -55}, {129.55f, 278.15f, 147, -138},                              // the menu: replay, pause
    {82.45f, 220.15f, 1, -64},  {80.70f, 266.65f, 159, -146},                               // the pause
    {115.45f, 221.30f, 2, -57}, {109.00f, 271.15f, 158, -129}, {105.00f, 271.15f, 158, -129},  // loading: attack, defence
};

struct Point {
    float x, y;
};
struct Line {
    float w, h, x, y;  // the shape's size and where the movie puts it
    Point a, b;        // in the shape, the line's ends: by the text and by the button
    Point to_a, to_b;  // in the movie, where they go
};
constexpr Line kLines[] = {
    {45.15f, 45.10f, 340.25f, 220.55f, {8.6f, 18.6f}, {40.6f, 19.4f}, {345, 187}, {411, 213}},
    {63.40f, 64.45f, 320.80f, 254.15f, {9.2f, 36.5f}, {54.5f, 16.5f}, {446, 160}, {466, 208}},
    {58.90f, 45.65f, 275.55f, 217.10f, {13.0f, 15.6f}, {55.4f, 26.4f}, {286, 172}, {360, 190}},
    {63.40f, 64.45f, 268.00f, 231.15f, {9.2f, 36.5f}, {54.5f, 16.5f}, {411, 141}, {419, 186}},
    {45.15f, 45.10f, 318.65f, 209.80f, {8.6f, 18.6f}, {40.6f, 19.4f}, {322, 176}, {391, 202}},
    {63.40f, 64.45f, 299.80f, 243.70f, {9.2f, 36.5f}, {54.5f, 16.5f}, {442, 158}, {447, 197}},
    {63.40f, 64.45f, 295.80f, 243.70f, {9.2f, 36.5f}, {54.5f, 16.5f}, {438, 158}, {443, 197}},
};

bool Near(float a, float b) { return std::abs(a - b) < 0.1f; }

struct Affine {
    float xx, xy, x, yx, yy, y;
};
// Takes the line a-b to another: along it, it reaches from one end to the other; across it, it stays as thick.
Affine Between(Point a, Point b, Point to_a, Point to_b) {
    const float ux = b.x - a.x, uy = b.y - a.y, vx = to_b.x - to_a.x, vy = to_b.y - to_a.y;
    const float u = std::hypot(ux, uy), v = std::hypot(vx, vy), k = v / u;
    const float cu = ux / u, su = uy / u, cv = vx / v, sv = vy / v;
    Affine t{k * cu * cv + su * sv, k * su * cv - cu * sv, 0, k * cu * sv - su * cv, k * su * sv + cu * cv, 0};
    t.x = to_a.x - a.x * t.xx - a.y * t.xy;
    t.y = to_a.y - a.x * t.yx - a.y * t.yy;
    return t;
}

enum class Moved { kNo, kYes, kHidden };

// Moves the shape about to be drawn if it is one of those lines.
Moved MoveLine(uint8_t* base, uint32_t shape) {
    const auto m = [&](int i) -> auto& { return X86_MEMF32(kShapeMatrix + i * 4); };
    const float x0 = X86_MEMF32(shape + 0x6C), y0 = X86_MEMF32(shape + 0x70);
    const float w = X86_MEMF32(shape + 0x7C) - x0, h = X86_MEMF32(shape + 0x80) - y0, x = m(12), y = m(13);
    // the white arrows drawn on the Xbox's Back and Start: the menu's and the pause's
    if ((Near(x0, 260.15f) && Near(y0, 255.55f) && Near(w, 17.10f)) || (Near(x0, 205.50f) && Near(y0, 232.40f) && Near(w, 18.00f))) return Moved::kHidden;
    // the pieces of the line to the button at the bottom, which ended between two of the Switch's
    if (Near(w, 32) && Near(h, 16) && x > 455 && x < 535 && y > 210 && y < 242 && m(1) > 0.03f && m(1) < 0.14f && m(5) > 0.97f) {
        m(13) = y + 5;
        return Moved::kYes;
    }
    for (const Line& l : kLines) {
        if (!Near(l.w, w) || !Near(l.h, h) || !Near(l.x, x) || !Near(l.y, y)) continue;
        const Affine t = Between(l.a, l.b, l.to_a, l.to_b);
        m(0) = t.xx, m(4) = t.xy, m(12) = t.x;
        m(1) = t.yx, m(5) = t.yy, m(13) = t.y;
        return Moved::kYes;
    }
    return Moved::kNo;
}

}  // namespace

namespace {

// Each text's name is asked for once, as its screen is made. The title for picking sides in the menus is the moment to pick
// the controllers too; the pause has that screen as well, and there it is left alone.
void SeeText(const char* name) {
    static bool paused = false;
    if (!std::strcmp(name, "~kTITLE_PAUSEMENU")) paused = true;
    else if (!std::strcmp(name, "~kMENU_PLAYNOW")) paused = false;
    else if (!paused && !std::strcmp(name, "~kTITLE_PICKSIDES")) input::PairingScreen();
}

}  // namespace

// The text of a name ("~kMENU_ON") in the game's language: (buffer of 0x800, name).
X86_FUNC(sub_0016FD30) {
    const uint32_t name = X86_MEM32(ctx.esp + 8);
    if (name) SeeText(reinterpret_cast<const char*>(&X86_MEM8(name)));
    __imp__sub_0016FD30(ctx, base);
}

// Draws a text of a menu, at the matrix's position in whole pixels of the movie.
X86_FUNC(sub_00175B20) {
    constexpr uint32_t kX = 0x341910, kY = 0x341914;
    const float x = X86_MEMF32(kX), y = X86_MEMF32(kY);
    for (const Text& t : kTexts) {
        if (!Near(t.x, X86_MEMF32(kShapeMatrix + 0x30)) || !Near(t.y, X86_MEMF32(kShapeMatrix + 0x34))) continue;
        X86_MEMF32(kX) = x + t.dx, X86_MEMF32(kY) = y + t.dy;
        __imp__sub_00175B20(ctx, base);
        X86_MEMF32(kX) = x, X86_MEMF32(kY) = y;
        return;
    }
    __imp__sub_00175B20(ctx, base);
}

// Draws one shape of a menu. A listed one is drawn in two parts, each clipped to its own: as it is up to Side::from, and
// from there on wider, so that its end meets the screen's.
X86_FUNC(sub_00178DD0) {
    const uint32_t shape = X86_MEM32(ctx.esp + 4), mask = X86_MEM32(ctx.esp + 8);
    uint8_t matrix[64];
    std::memcpy(matrix, &X86_MEM8(kShapeMatrix), sizeof matrix);
    const Moved moved = mask ? Moved::kNo : MoveLine(base, shape);
    if (moved == Moved::kHidden) return kernel::Return(ctx, 0, 0);
    if (moved == Moved::kYes) {
        __imp__sub_00178DD0(ctx, base);
        std::memcpy(&X86_MEM8(kShapeMatrix), matrix, sizeof matrix);
        return;
    }
    const float scale = X86_MEMF32(kShapeMatrix), x = X86_MEMF32(kShapeMatrix + 0x30);
    const bool turned = X86_MEMF32(kShapeMatrix + 4) != 0 || X86_MEMF32(kShapeMatrix + 0x10) != 0;
    constexpr float kMovie = 854;
    const float a = x + scale * X86_MEMF32(shape + 0x6C), b = x + scale * X86_MEMF32(shape + 0x7C);
    const float x0 = std::min(a, b), x1 = std::max(a, b);
    const Side* side = mask || turned || scale == 0 || !HasSides(base) ? nullptr : FindSide(base, shape);
    const float end = !side ? 0 : side->right ? x1 : x0, edge = side && side->right ? kMovie + 1 : -1;
    // only while it ends between there and the side: not as it slides in from further away
    if (!side || (side->right ? end <= side->from || end >= kMovie : end >= side->from || end <= 0)) {
        __imp__sub_00178DD0(ctx, base);
        return;
    }
    if (!side->from) {
        X86_MEMF32(kShapeMatrix + 0x30) = x + kMovie - x1;
        __imp__sub_00178DD0(ctx, base);
        X86_MEMF32(kShapeMatrix + 0x30) = x;
        return;
    }
    const uint32_t game = X86_MEM32(kGame);
    const int width = int(X86_MEM32(game + 0xC0)), height = int(X86_MEM32(game + 0xC4));
    const int cut = int(std::lround(side->from * float(width) / kMovie));
    const X86Context before = ctx;
    SetScissor(ctx, base, side->right ? 0 : cut, side->right ? cut : width, 0, height);
    __imp__sub_00178DD0(ctx, base);
    const X86Context after = ctx;

    ctx = before;
    const float radius = X86_MEMF32(shape + 0x98), k = (edge - side->from) / (end - side->from);
    X86_MEMF32(shape + 0x98) = 1e9f;  // its bounding sphere, or the wider one could be culled
    X86_MEMF32(kShapeMatrix) = scale * k;
    X86_MEMF32(kShapeMatrix + 0x30) = side->from + (x - side->from) * k;
    SetScissor(ctx, base, side->right ? cut : 0, side->right ? width : cut, 0, height);
    __imp__sub_00178DD0(ctx, base);
    X86_MEMF32(shape + 0x98) = radius;
    X86_MEMF32(kShapeMatrix) = scale;
    X86_MEMF32(kShapeMatrix + 0x30) = x;
    SetScissor(ctx, base, 0, 0, 0, 0);  // none
    ctx = after;
}
