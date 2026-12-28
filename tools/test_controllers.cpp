// Tests of switch/controllers.h, on the PC: clang++ -std=c++20 -I switch tools/test_controllers.cpp && a.exe
#include <cstdio>
#include <initializer_list>

#include "controllers.h"

using namespace controllers;

static int failed = 0, done = 0;
#define CHECK(x) (done++, (x) ? void() : (failed++, void(std::printf("line %d: %s\n", __LINE__, #x))))

int main() {
    // left Joy-Con, its top to the left: upright right is up, upright up is left
    auto l = [](uint64_t b, int x = 0, int y = 0) { return Sideways(Half::kLeft, {b, {x, y}, {}}); };
    auto r = [](uint64_t b, int x = 0, int y = 0) { return Sideways(Half::kRight, {b, {}, {x, y}}); };
    CHECK(l(0, 100, 0).left.y == 100 && l(0, 100, 0).left.x == 0);
    CHECK(l(0, 0, 100).left.x == -100);
    CHECK(l(kRight).buttons == kX && l(kLeft).buttons == kB && l(kUp).buttons == kY && l(kDown).buttons == kA);
    CHECK(l(kLeftSL | kLeftSR).buttons == (kL | kR));
    CHECK(l(kMinus).buttons == kPlus && l(kMinus | kStickL).buttons == kMinus);
    // right Joy-Con, its top to the right: upright up is right, upright left is up
    CHECK(r(0, 0, 100).left.x == 100 && r(0, 0, 100).left.y == 0);
    CHECK(r(0, -100, 0).left.y == 100);
    CHECK(r(kY).buttons == kX && r(kA).buttons == kB && r(kB).buttons == kY && r(kX).buttons == kA);
    CHECK(r(kRightSL | kRightSR).buttons == (kL | kR));
    CHECK(r(kPlus).buttons == kPlus && r(kPlus | kZR).buttons == kMinus);
    // tricks: the stick pressed, or the buttons at its end; both triggers still there
    for (uint64_t b : {uint64_t(kStickL), uint64_t(kL), uint64_t(kZL)}) {
        const Reading t = l(b | kLeftSL | kLeftSR, 100, 0);
        CHECK(t.right.y == 100 && t.left.y == 0 && t.buttons == (kL | kR));
    }
    for (uint64_t b : {uint64_t(kStickR), uint64_t(kR), uint64_t(kZR)}) CHECK(r(b, 0, 100).right.x == 100 && r(b, 0, 100).left.x == 0);
    CHECK(Sideways(Half::kNone, {kDown, {1, 2}, {3, 4}}).buttons == kDown && Sideways(Half::kNone, {0, {1, 2}, {3, 4}}).right.y == 4);

    {  // docked: the numbers are the players
        Seats s;
        bool c[kSources] = {};
        c[1] = c[2] = true;
        s.Update(c, false, 0);
        CHECK(!s.Rails() && s.Source(0) == 1 && s.Source(1) == 2 && !s.There(2));
        c[1] = false;  // a cut shorter than a second: the game does not see it
        s.Update(c, false, 100);
        CHECK(s.There(0) && s.Source(0) == -1);
        s.Update(c, false, 1000);
        CHECK(s.There(0));
        c[1] = true;
        s.Update(c, false, 1050);
        CHECK(s.There(0) && s.Source(0) == 1);
        c[1] = false;
        s.Update(c, false, 2000);
        s.Update(c, false, 3000);
        CHECK(!s.There(0) && s.There(1));
        c[2] = false;
        s.Update(c, false, 3100);
        CHECK(s.There(1));
        s.DropAbsent();
        CHECK(!s.There(1));
    }
    {  // handheld
        Seats s;
        bool c[kSources] = {true};
        s.Update(c, false, 0);
        CHECK(s.Rails() && s.Source(0) == 0 && !s.There(1));
        s.Update(c, true, 10);
        c[1] = true;  // a second controller is player 2, not another player 1
        s.Update(c, false, 20);
        CHECK(s.Rails() && s.Source(0) == 0 && s.Source(1) == 1);
        c[0] = false;  // put in the dock: controller 1 is player 1, player 2 goes after its second
        s.Update(c, false, 30);
        CHECK(!s.Rails() && s.Source(0) == 1 && s.Source(1) == -1);
        s.Update(c, false, 1040);
        CHECK(!s.There(1));
    }
    {  // a Pro Controller, the Joy-Cons left on the console
        Seats s;
        bool c[kSources] = {true, true};
        s.Update(c, false, 0);
        CHECK(!s.Rails() && s.Source(0) == 1 && !s.There(1));
        s.Update(c, true, 10);
        CHECK(s.Rails() && s.Source(0) == 0 && s.Source(1) == 1);
    }
    {
        Gate g;
        Reading a{kA, {20000, 0}, {}};
        g.Filter(a, 0);
        CHECK(a.buttons == kA && a.left.x == 20000);  // open
        g.Close(100);
        g.Filter(a, 110);
        CHECK(!a.buttons && !a.left.x);
        a = {kA, {20000, 0}, {}};
        g.Filter(a, 400);
        CHECK(!a.buttons && !a.left.x);  // still held
        a = {kB, {}, {}};
        g.Filter(a, 410);
        CHECK(a.buttons == kB);
        a = {kA, {20000, 0}, {}};
        g.Filter(a, 420);
        CHECK(a.buttons == kA && a.left.x == 20000);
    }
    {
        Visits v;
        CHECK(!v.Seen(0, 5, true) && !v.Seen(16, 5, false));  // alone; and the same visit
        CHECK(v.Seen(5000, 5, false));
        v.Shown(6);
        CHECK(!v.Seen(9000, 6, false) && v.Seen(12000, 7, false) && !v.Seen(12016, 7, false));
    }
    std::printf("%d checks, %d failed\n", done, failed);
    return failed != 0;
}
