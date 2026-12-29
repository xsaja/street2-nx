// controllers through libnx's HID: which is which player, and a single Joy-Con held sideways, are in controllers.h. The
// face buttons as they lie on an Xbox pad: bottom B is the Xbox A, right A is B, left Y is X, top X is Y. So a match plays
// as it did there; the menus go by letter all the same (game/hooks.cpp), unless face_buttons = "position". L and R are the triggers, which the game shows as L and R; ZL and ZR the
// white and black buttons (triggers = "zl_zr" swaps the pairs); + is Start and - is Back.
#include "core/input.h"

#include <switch.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>

#include "app/app.h"
#include "common/menu.h"
#include "controllers.h"
#include "core/log.h"
#include "host.h"

namespace input {

namespace {

using controllers::Half;
using controllers::kPlayers;
using controllers::kSources;
using controllers::Reading;

static_assert(uint64_t(controllers::kA) == HidNpadButton_A && uint64_t(controllers::kB) == HidNpadButton_B &&
              uint64_t(controllers::kX) == HidNpadButton_X && uint64_t(controllers::kY) == HidNpadButton_Y &&
              uint64_t(controllers::kStickL) == HidNpadButton_StickL && uint64_t(controllers::kStickR) == HidNpadButton_StickR &&
              uint64_t(controllers::kL) == HidNpadButton_L && uint64_t(controllers::kR) == HidNpadButton_R &&
              uint64_t(controllers::kZL) == HidNpadButton_ZL && uint64_t(controllers::kZR) == HidNpadButton_ZR &&
              uint64_t(controllers::kPlus) == HidNpadButton_Plus && uint64_t(controllers::kMinus) == HidNpadButton_Minus &&
              uint64_t(controllers::kLeft) == HidNpadButton_Left && uint64_t(controllers::kUp) == HidNpadButton_Up &&
              uint64_t(controllers::kRight) == HidNpadButton_Right && uint64_t(controllers::kDown) == HidNpadButton_Down &&
              uint64_t(controllers::kLeftSL) == HidNpadButton_LeftSL && uint64_t(controllers::kLeftSR) == HidNpadButton_LeftSR &&
              uint64_t(controllers::kRightSL) == HidNpadButton_RightSL && uint64_t(controllers::kRightSR) == HidNpadButton_RightSR);

// [0] the Joy-Cons on the console, then the system's controllers 1 to 8
constexpr HidNpadIdType kIds[kSources] = {HidNpadIdType_Handheld, HidNpadIdType_No1, HidNpadIdType_No2,
                                          HidNpadIdType_No3,      HidNpadIdType_No4, HidNpadIdType_No5,
                                          HidNpadIdType_No6,      HidNpadIdType_No7, HidNpadIdType_No8};

struct Source {
    PadState pad;
    u32 style = 0;  // 0: not connected
    u32 halves = 0;  // 1 the left Joy-Con, 2 the right one: a pair can come with only one. For the log
    Reading now;
    // its motors, asked for again when it is another kind of controller
    HidVibrationDeviceHandle motors[2];
    u32 motors_style = 0;
    int motor_count = 0;
    bool shaking = false, sent = false;
};

std::mutex g_lock;  // all of it, down to g_stopped
Source g_sources[kSources];
controllers::Seats g_seats;
controllers::Gate g_gates[kPlayers];
controllers::Visits g_visits;
Reading g_players[kPlayers];
uint32_t g_read_at = 0;
bool g_read = false;
bool g_stopped = false;  // HID is about to close: no more calls into it

// the system's controller screen: asked for by the title thread, shown by the main one, the title waiting meanwhile
enum class Pairing { kNone, kAsked, kShown };
std::mutex g_pairing_lock;
std::condition_variable g_pairing_done;
std::atomic<Pairing> g_pairing{Pairing::kNone};

uint32_t NowMs() { return uint32_t(armTicksToNs(armGetSystemTick()) / 1000000); }

Half HalfOf(u32 style) {
    if (style & (HidNpadStyleTag_NpadFullKey | HidNpadStyleTag_NpadHandheld | HidNpadStyleTag_NpadJoyDual)) return Half::kNone;
    if (style & HidNpadStyleTag_NpadJoyLeft) return Half::kLeft;
    if (style & HidNpadStyleTag_NpadJoyRight) return Half::kRight;
    return Half::kNone;
}

const char* StyleName(int source, u32 style) {
    if (!style) return "none";
    if (!source) return "on the console";
    if (style & HidNpadStyleTag_NpadFullKey) return "Pro";
    if (style & HidNpadStyleTag_NpadJoyDual) return "Joy-Con pair";
    switch (HalfOf(style)) {
        case Half::kLeft: return "left Joy-Con";
        case Half::kRight: return "right Joy-Con";
        default: return "other";
    }
}

// all the sources, then the players; at most once a millisecond, as the game reads the four ports one after another
void Update(bool force = false) {
    const uint32_t now = NowMs();
    if (g_stopped || (g_read && !force && now == g_read_at)) return;
    g_read = true;
    g_read_at = now;
    const bool docked = appletGetOperationMode() == AppletOperationMode_Console;
    bool connected[kSources];
    for (int i = 0; i < kSources; i++) {
        Source& s = g_sources[i];
        padUpdate(&s.pad);
        const u32 style = padIsConnected(&s.pad) && !(i == 0 && docked) ? padGetStyleSet(&s.pad) : 0;
        const u32 a = style ? padGetAttributes(&s.pad) : 0;
        const u32 halves = (a & HidNpadAttribute_IsLeftConnected ? 1 : 0) | (a & HidNpadAttribute_IsRightConnected ? 2 : 0);
        if (style != s.style || halves != s.halves) {
            constexpr const char* kHalves[] = {"no halves", "only the left half", "only the right half", "both halves"};
            LOGR("input: controller %d: %s (style 0x%X, attributes 0x%X, %s)", i, StyleName(i, style), style, a, kHalves[halves]);
        }
        s.style = style;
        s.halves = halves;
        connected[i] = style != 0;
        s.now = {};
        if (!style) continue;
        const HidAnalogStickState l = padGetStickPos(&s.pad, 0), r = padGetStickPos(&s.pad, 1);
        const Half half = i ? HalfOf(style) : Half::kNone;
        s.now = controllers::Sideways(half, {padGetButtons(&s.pad), {l.x, l.y}, {r.x, r.y}});
        // a single Joy-Con's triggers are always SL and SR
        if (menu::g_zl_triggers && half == Half::kNone) s.now.buttons = controllers::SwapTriggers(s.now.buttons);
    }
    int before[kPlayers];
    for (int p = 0; p < kPlayers; p++) before[p] = g_seats.There(p) ? g_seats.Source(p) : -2;
    g_seats.Update(connected, g_sources[0].now.buttons != 0, now);
    for (int p = 0; p < kPlayers; p++) {
        const int s = g_seats.Source(p), after = g_seats.There(p) ? s : -2;
        if (after != before[p] && after != -1) {
            if (after >= 0) LOGR("input: player %d: controller %d (%s)", p + 1, s, StyleName(s, g_sources[s].style));
            else LOGR("input: player %d: none", p + 1);
        }
        g_players[p] = s >= 0 ? g_sources[s].now : Reading{};
        g_gates[p].Filter(g_players[p], now);
    }
}

// changes when a controller comes, goes or is another kind
uint64_t Signature() {
    uint64_t h = 1469598103934665603ull;
    for (const Source& s : g_sources) h = (h ^ s.style) * 1099511628211ull;
    return h;
}

void Shake(int source, float left, float right) {
    Source& s = g_sources[source];
    const bool on = left > 0 || right > 0;
    if (!s.style || (!on && !s.shaking)) return;
    if (s.motors_style != s.style) {
        s.motors_style = s.style;
        s.motor_count = 0;
        const Half half = source ? HalfOf(s.style) : Half::kNone;
        const HidNpadStyleTag tag = !source                                  ? HidNpadStyleTag_NpadHandheld
                                    : s.style & HidNpadStyleTag_NpadFullKey  ? HidNpadStyleTag_NpadFullKey
                                    : half == Half::kLeft                    ? HidNpadStyleTag_NpadJoyLeft
                                    : half == Half::kRight                   ? HidNpadStyleTag_NpadJoyRight
                                                                             : HidNpadStyleTag_NpadJoyDual;
        const int n = half == Half::kNone ? 2 : 1;
        const Result rc = hidInitializeVibrationDevices(s.motors, n, kIds[source], tag);
        s.sent = false;
        if (R_SUCCEEDED(rc)) s.motor_count = n;
        else LOGW("input: no vibration on controller %d (0x%X)", source, rc);
    }
    if (!s.motor_count) return;
    HidVibrationValue v[2] = {};
    for (int i = 0; i < s.motor_count; i++) {
        const bool one = s.motor_count == 1;  // a single Joy-Con has the two in one
        v[i].amp_low = one ? left : i ? right : left;
        v[i].freq_low = 160.0f;
        v[i].amp_high = one ? right : i ? right : left;
        v[i].freq_high = 320.0f;
    }
    const Result sent = hidSendVibrationValues(s.motors, v, s.motor_count);
    if (!s.sent) {  // the first on these motors: what the console answers, and its own setting for all games
        s.sent = true;
        bool permitted = false;
        const Result asked = hidIsVibrationPermitted(&permitted);
        LOGR("input: vibration on controller %d, %d motors, %.2f %.2f: 0x%X, the console's setting %s", source, s.motor_count, left, right,
             sent, R_FAILED(asked) ? "unknown" : permitted ? "on" : "off");
    }
    s.shaking = on;
}

Pad ToPad(const Reading& in) {
    Pad p;
    p.connected = true;
    const u64 b = in.buttons;
    // dpad up/down/left/right, start, back, left thumb, right thumb
    constexpr u64 kButtons[8] = {HidNpadButton_Up,   HidNpadButton_Down,  HidNpadButton_Left,     HidNpadButton_Right,
                                 HidNpadButton_Plus, HidNpadButton_Minus, HidNpadButton_StickL, HidNpadButton_StickR};
    for (int i = 0; i < 8; i++)
        if (b & kButtons[i]) p.buttons |= uint16_t(1u << i);
    // A B X Y black white left trigger right trigger: always by position. The menus' own go by letter in game/hooks.cpp
    constexpr u64 kByPosition[8] = {HidNpadButton_B,  HidNpadButton_A,  HidNpadButton_Y, HidNpadButton_X,
                                    HidNpadButton_ZR, HidNpadButton_ZL, HidNpadButton_L, HidNpadButton_R};
    for (int i = 0; i < 8; i++) p.analog[i] = (b & kByPosition[i]) ? 0xFF : 0;
    // libnx's sticks are +-32767 with up positive, as the console's
    p.lx = int16_t(std::clamp(in.left.x, -32767, 32767));
    p.ly = int16_t(std::clamp(in.left.y, -32767, 32767));
    p.rx = int16_t(std::clamp(in.right.x, -32767, 32767));
    p.ry = int16_t(std::clamp(in.right.y, -32767, 32767));
    return p;
}

void Ask(const char* why) {
    Pairing none = Pairing::kNone;
    if (g_pairing.compare_exchange_strong(none, Pairing::kAsked)) LOGR("input: the controller screen asked for (%s)", why);
}

}  // namespace

void Init() {
    padConfigureInput(kPlayers, HidNpadStyleSet_NpadStandard);
    // a single Joy-Con is held sideways: what the system's controller screen shows and accepts. Which Joy-Cons go in pairs
    // is left to that screen and its player; nothing is split or joined here, so there is nothing to undo at exit
    hidSetNpadJoyHoldType(HidNpadJoyHoldType_Horizontal);
    // one state for each, never two in one
    for (int i = 0; i < kSources; i++) padInitializeWithMask(&g_sources[i].pad, 1ull << kIds[i]);
    std::lock_guard lock(g_lock);
    Update(true);
    LOGI("input: libnx HID, %d players", kPlayers);
}

Pad Poll(int port) {
    Pad p;
    if (port < 0 || port >= kPlayers) return p;
    {
        std::lock_guard lock(g_lock);
        Update();
        if (!g_stopped && g_seats.There(port)) p = ToPad(g_players[port]);
    }
    if (app::kGame.pad) app::kGame.pad(port, p);
    return p;
}

// the motors run until set again
void Rumble(int port, uint16_t left, uint16_t right) {
    if (app::kGame.rumble) app::kGame.rumble(port, left, right);
    if (port < 0 || port >= kPlayers) return;
    std::lock_guard lock(g_lock);
    if (g_stopped || g_pairing == Pairing::kShown) return;
    const int source = g_seats.Source(port);
    // one that shook for another player, or for this one before it changed controllers
    for (int s = 0; s < kSources; s++) {
        bool used = false;
        for (int p = 0; p < kPlayers; p++) used |= g_seats.Source(p) == s;
        if (!used) Shake(s, 0, 0);
    }
    if (source >= 0) Shake(source, left / 65535.0f, right / 65535.0f);
}

// the lock waits out a poll in progress, so nothing is inside HID when the caller goes on to close it
void Stop() {
    std::lock_guard lock(g_lock);
    g_stopped = true;
}

void AskPairing() { Ask("the menu"); }

void PairingScreen() {
    bool ask;
    {
        std::lock_guard lock(g_lock);
        Update();
        const bool alone = g_seats.Rails() && g_seats.Source(1) < 0 && g_seats.Source(2) < 0 && g_seats.Source(3) < 0;
        ask = !g_stopped && g_visits.Seen(NowMs(), Signature(), alone);
    }
    if (ask) Ask("Pick Sides");
}

void WaitPairing() {
    if (g_pairing == Pairing::kNone) return;
    std::unique_lock lock(g_pairing_lock);
    // the main thread answers in a tenth of a second; if it does not, the program is closing
    g_pairing_done.wait_for(lock, std::chrono::seconds(2), [] { return g_pairing != Pairing::kAsked; });
    g_pairing_done.wait(lock, [] { return g_pairing != Pairing::kShown; });
}

void ShowPairing() {
    if (g_pairing != Pairing::kAsked) return;
    bool rails;
    {
        std::lock_guard lock(g_lock);
        for (int s = 0; s < kSources; s++) Shake(s, 0, 0);
        rails = g_seats.Rails();
    }
    {
        std::lock_guard lock(g_pairing_lock);
        g_pairing = Pairing::kShown;
    }
    g_pairing_done.notify_all();
    HidLaControllerSupportArg arg;
    hidLaCreateControllerSupportArg(&arg);  // those connected stay, no gaps in the numbers, pairs allowed
    // the Joy-Cons on the console cannot be chosen there with more than one player: they stay player 1, and it is for the rest
    arg.hdr.player_count_min = rails ? 0 : 1;
    arg.hdr.player_count_max = rails ? kPlayers - 1 : kPlayers;
    std::string language = app::Get().language;
    if (language.empty() || language == "auto") language = app::SystemLanguage();
    arg.enable_explain_text = 1;
    for (int i = 0; i < arg.hdr.player_count_max; i++)
        hidLaSetExplainText(&arg, language == "es" ? "1 Joy-Con: aprieta el stick para los trucos" : "1 Joy-Con: press the stick in for tricks",
                            HidNpadIdType(i));
    HidLaControllerSupportResultInfo info = {};
    const Result rc = hidLaShowControllerSupportForSystem(&info, &arg, false);
    const bool left = rc == MAKERESULT(Module_Libnx, LibnxError_LibAppletBadExit);
    if (R_FAILED(rc) && !left) LOGW("input: the controller screen failed (0x%X)", rc);
    else LOGR("input: the controller screen closed (%s, %d players%s)", left ? "left" : "chosen", info.player_count, rails ? " and the console's" : "");
    {
        std::lock_guard lock(g_lock);
        const uint32_t now = NowMs();
        for (auto& g : g_gates) g.Close(now);
        Update(true);
        g_seats.DropAbsent();
        g_visits.Shown(Signature());
    }
    {
        std::lock_guard lock(g_pairing_lock);
        g_pairing = Pairing::kNone;
    }
    g_pairing_done.notify_all();
}

uint64_t NavButtons() {
    std::lock_guard lock(g_lock);
    return g_players[0].buttons;
}

void NavStick(float& x, float& y) {
    std::lock_guard lock(g_lock);
    x = g_players[0].left.x / 32767.0f;
    y = g_players[0].left.y / 32767.0f;
}

}  // namespace input
