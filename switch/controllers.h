#pragma once
// Which controller is which player, and a single Joy-Con held sideways as a whole one. No libnx here: input.cpp feeds it,
// and tools/test_controllers.cpp tests it on the PC. The rules (each source on its own, the system's numbers, a second of
// grace, what was held in the system's screen kept from the game) follow the NX Controller Integration Guide by
// JohnJames29.
#include <cstdint>
#include <cstdlib>

namespace controllers {

// libnx's HidNpadButton bits (input.cpp checks them)
enum Button : uint64_t {
    kA = 1u << 0, kB = 1u << 1, kX = 1u << 2, kY = 1u << 3, kStickL = 1u << 4, kStickR = 1u << 5, kL = 1u << 6, kR = 1u << 7,
    kZL = 1u << 8, kZR = 1u << 9, kPlus = 1u << 10, kMinus = 1u << 11, kLeft = 1u << 12, kUp = 1u << 13, kRight = 1u << 14,
    kDown = 1u << 15, kLeftSL = 1u << 24, kLeftSR = 1u << 25, kRightSL = 1u << 26, kRightSR = 1u << 27,
};

struct Stick {
    int x = 0, y = 0;  // +-32767, up positive
};
struct Reading {
    uint64_t buttons = 0;
    Stick left, right;
};

enum class Half { kNone, kLeft, kRight };  // a single Joy-Con, or not

// The system gives a single Joy-Con as it stands upright. Sideways, its four buttons are A B X Y by their place, SL and SR
// are L and R (the game's two triggers), and - or + is +. There is no second stick, and the tricks are on it: with the
// stick pressed in, or the Joy-Con's own L, ZL, R or ZR held, the stick is the right one, and - or + is -.
inline Reading Sideways(Half half, const Reading& raw) {
    if (half == Half::kNone) return raw;
    struct Pair {
        uint64_t from, to;
    };
    static constexpr Pair kLeftOnes[] = {{kDown, kA}, {kLeft, kB}, {kRight, kX}, {kUp, kY}, {kLeftSL, kL}, {kLeftSR, kR}};
    static constexpr Pair kRightOnes[] = {{kX, kA}, {kA, kB}, {kY, kX}, {kB, kY}, {kRightSL, kL}, {kRightSR, kR}};
    const bool left = half == Half::kLeft;
    Reading r;
    for (const Pair& p : left ? kLeftOnes : kRightOnes)
        if (raw.buttons & p.from) r.buttons |= p.to;
    const bool second = raw.buttons & (left ? kStickL | kL | kZL : kStickR | kR | kZR);
    if (raw.buttons & (left ? kMinus : kPlus)) r.buttons |= second ? kMinus : kPlus;
    // its top (L or ZL, R or ZR) points left on the left one, right on the right one
    const Stick turned = left ? Stick{-raw.left.y, raw.left.x} : Stick{raw.right.y, -raw.right.x};
    (second ? r.right : r.left) = turned;
    return r;
}

// L with ZL and R with ZR, the others as they are: the triggers setting
inline uint64_t SwapTriggers(uint64_t b) {
    const uint64_t upper = b & (kL | kR), lower = b & (kZL | kZR);
    return (b & ~uint64_t(kL | kR | kZL | kZR)) | upper << 2 | lower >> 2;
}

constexpr int kPlayers = 4, kSources = 9;  // the console's own rails, then the system's numbers 1 to 8
constexpr uint32_t kGraceMs = 1000;

// The players' sources. A wireless controller is the player its lights say. The Joy-Cons on the console are player 1, and
// the others come after them, once one of their buttons is pressed: until then they are taken as put away, so a Pro
// Controller beside a console with its Joy-Cons on still is player 1.
class Seats {
public:
    // connected and pressed: by source, [0] the rails (never when docked)
    void Update(const bool (&connected)[kSources], bool rails_pressed, uint32_t now) {
        bool wireless = false;
        for (int s = 1; s < kSources; s++) wireless |= connected[s];
        if (!connected[0]) rails_used_ = false;
        else if (rails_pressed) rails_used_ = true;
        rails_ = connected[0] && (rails_used_ || !wireless);
        for (int p = 0; p < kPlayers; p++) {
            const int s = rails_ ? p : p + 1;
            if (connected[s]) {
                source_[p] = s;
                there_[p] = true;
            } else {
                if (source_[p] >= 0) left_at_[p] = now;
                source_[p] = -1;
                // gone for a moment (a Bluetooth cut, the Joy-Cons taken off): still there, with nothing pressed
                if (there_[p] && now - left_at_[p] >= kGraceMs) there_[p] = false;
            }
        }
    }
    void DropAbsent() {  // no grace: the player chose them again
        for (int p = 0; p < kPlayers; p++)
            if (source_[p] < 0) there_[p] = false;
    }
    int Source(int player) const { return source_[player]; }   // -1: none to read
    bool There(int player) const { return there_[player]; }    // for the game
    bool Rails() const { return rails_; }                      // player 1 plays on the console's own Joy-Cons

private:
    int source_[kPlayers] = {-1, -1, -1, -1};
    bool there_[kPlayers] = {};
    uint32_t left_at_[kPlayers] = {};
    bool rails_used_ = false, rails_ = false;
};

// Keeps from the game what was held when the system's screen closed, until it is let go.
class Gate {
public:
    void Close(uint32_t now) {
        until_ = now + 150;
        closed_ = sticks_ = true;
        blocked_ = 0;
    }
    void Filter(Reading& r, uint32_t now) {
        if (closed_) {
            blocked_ = r.buttons;
            if (int32_t(now - until_) >= 0) closed_ = false;
        }
        blocked_ &= r.buttons;
        r.buttons &= ~blocked_;
        if (!sticks_) return;
        const auto still = [](const Stick& s) { return std::abs(s.x) < 9800 && std::abs(s.y) < 9800; };
        if (!closed_ && still(r.left) && still(r.right)) sticks_ = false;
        else r.left = r.right = Stick{};
    }

private:
    uint64_t blocked_ = 0;
    uint32_t until_ = 0;
    bool closed_ = false, sticks_ = false;
};

// When to show the system's controller screen by itself: on coming to Pick Sides, if the controllers are not those of the
// last time. Never for someone alone on the console's own Joy-Cons.
class Visits {
public:
    bool Seen(uint32_t now, uint64_t controllers, bool alone) {  // each time the game's screen is known to be up
        const bool fresh = !seen_ || now - last_ > 2000;
        seen_ = true;
        last_ = now;
        return fresh && !alone && controllers != shown_;
    }
    void Shown(uint64_t controllers) { shown_ = controllers; }

private:
    bool seen_ = false;
    uint32_t last_ = 0;
    uint64_t shown_ = 0;
};

}  // namespace controllers
