// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/client/host_frame_pacing.hpp"

#include <cassert>
#include <cstdio>
#include <limits>

using namespace goldcraft::frame_pacing;

namespace {
void draw(Schedule& s, double now, float cap = 100) {
    s.move(now, true);
    s.view(true);
    s.redraw(7, true, cap, 0);
}
bool returns(Schedule& s) {
    for (unsigned i = 0; i < Schedule::idleReturns; ++i) assert(!s.due());
    return s.due();
}
Schedule warm() {
    Schedule s;
    s.join(7);
    for (int i = 0; i < 4; ++i) {
        draw(s, 1 + .01 * i);
        assert(!returns(s));
    }
    draw(s, 1.04);
    return s;
}
}

int main() {
    Schedule s;
    for (int i = 0; i < 10; ++i) {
        draw(s, 1 + .01 * i);
        assert(!s.joined() && !returns(s));
    }
    s = warm();
    assert(returns(s));
    for (int i = 0; i < 10000; ++i) assert(!s.due());
    assert(!s.budget(1.047, 8));
    assert(!s.budget(1.039, 7));
    assert(!s.budget(1.050, 7));
    assert(!s.budget(1.0492, 7));
    assert(s.budget(1.042, 7) == Schedule::maxWaitUs);
    const auto normal = s.budget(1.047, 7);
    assert(normal >= 2349 && normal <= 2350);
    s.feedback(1000, 2000);
    assert(s.budget(1.047, 7) < normal);
    for (int i = 0; i < 200; ++i) s.feedback(1000, 1100);
    assert(s.budget(1.047, 7) == normal);
    for (int i = 1; i <= 8; ++i) {
        draw(s, 1.04 + .01 * i);
        assert(!returns(s));
    }
    draw(s, 1.13);
    assert(returns(s));

    s = warm();
    draw(s, 1.045);
    assert(!returns(s));
    s = warm();
    s.reset();
    assert(s.joined() && !returns(s));
    s = warm();
    s.join(0);
    assert(!s.joined() && !returns(s));
    s = warm();
    s.move(1.05, true);
    assert(!returns(s));
    s.redraw(7, true, 100, 0); // no view
    assert(!returns(s));
    s = warm();
    s.move(1.05, false);
    s.view(true);
    s.redraw(7, true, 100, 0);
    assert(!returns(s));
    s = warm();
    s.move(1.05, true);
    s.view(false);
    s.redraw(7, true, 100, 0);
    assert(!returns(s));
    for (const float cap : {0.f, 30.f, -1.f, 144.f, 500.f, std::numeric_limits<float>::quiet_NaN()}) {
        s = warm();
        draw(s, 1.05, cap);
        assert(!returns(s));
    }
    for (int i = 0; i < 3; ++i) {
        s = warm();
        s.move(1.05, true);
        s.view(true);
        s.redraw(i == 0 ? 8 : 7, i != 1, 100, i == 2 ? 1.f : 0.f);
        assert(!returns(s));
    }
    for (const float cap : {60.f, 99.5f, 144.f, 240.f}) {
        s.join(7);
        for (int i = 0; i < 9; ++i) draw(s, 2.0 + i / double(cap), cap);
        assert(returns(s));
    }

    Timer t;
    assert(!t.ready() && t.wait(1200) == Wake::none);
    if (!t.open()) {
        assert(!t.ready() && t.wait(1200) == Wake::none);
        std::puts("Schedule passed, high resolution timer unavailable, fallback verified");
        return 0;
    }
    assert(t.open() && t.ready());
    assert(t.wait(0) == Wake::none && t.wait(Schedule::maxWaitUs + 1) == Wake::none);
    MSG msg{};
    PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);
    constexpr UINT testMessage = WM_APP + 123;
    assert(PostThreadMessageW(GetCurrentThreadId(), testMessage, 0, 0));
    assert(t.wait(3000) == Wake::message);
    assert(PeekMessageW(&msg, nullptr, testMessage, testMessage, PM_REMOVE) && msg.message == testMessage);
    unsigned fired{}, timeouts{};
    for (unsigned i = 0; i < 256; ++i) {
        const auto result = t.wait(300 + (i * 113) % 2701);
        assert(t.ready() && !t.error());
        if (result == Wake::timer) ++fired;
        else if (result == Wake::timeout) ++timeouts;
        else assert(result == Wake::message);
    }
    assert(fired + timeouts > 0);
    std::printf("Fired %u, watchdog %u\n", fired, timeouts);
    t.close();
    t.close();
    assert(!t.ready());
    std::puts("Schedule, session changes, credit, late wake, queued message and Win32 timer passed");
}
