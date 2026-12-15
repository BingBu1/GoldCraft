// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/client/native_frame_profile.hpp"

#include <cassert>
#include <filesystem>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    using namespace goldcraft::diagnostics;
    namespace fs = std::filesystem;
    assert(argc == 2);
    const auto root = fs::absolute(argv[1]);
    fs::create_directories(root);
    const auto file = root / "native-frame-profile.json";
    const auto dest = (root / "motion.csv").string();
    auto contents = [&] {
        std::ifstream in(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };

    // Only one sample per entity per frame. Missing submissions, model
    // replacements, older messages and capture restarts break continuity.
    FrameTimeline timeline;
    timeline.enter(1);
    timeline.leave(2);
    assert(timeline.take().calls == 0);
    timeline.begin(10);
    timeline.leave(10.125);
    timeline.enter(10.25);
    timeline.leave(10.375);
    timeline.enter(10.5);
    timeline.mark(&FrameMarkers::view, 10.625);
    timeline.mark(&FrameMarkers::view, 10.75);
    timeline.wait(1250, 1300.5, 1);
    auto markers = timeline.take();
    assert(markers.waitUs == 1250 && markers.waitedUs == 1300.5 && markers.wake == 1);
    assert(markers.calls == 2 && markers.returns == 2 && markers.hostBegin == 500);
    assert(markers.firstReturn == 125 && markers.lastReturn == 375);
    assert(markers.view == 625 && markers.normal == -1);
    auto empty = timeline.take();
    assert(!empty.waitUs && !empty.waitedUs && !empty.wake);
    assert(empty.calls == 0 && empty.firstReturn == -1 && empty.view == -1);
    timeline.enter(11);
    timeline.stop();
    timeline.begin(12);
    assert(timeline.take().hostBegin == -1);
    timeline.stop();

    StepMotion steps;
    SubmittedMotion counts;
    const StepMotion::Point still{}, moving{1,2,3}, later{4,5,6};
    steps.begin();
    steps.observe(counts, 1, 200, 1, 7, moving, still);
    steps.observe(counts, 1, 200, 1, 7, moving, moving);
    steps.observe(counts, 2, 200, 1, 7, moving, moving);
    steps.observe(counts, 3, 200, 1, 8, later, moving);
    steps.observe(counts, 4, 200, 1, 9, later, later);
    steps.observe(counts, 5, 200, 1, 6, still, still);
    steps.observe(counts, 6, 200, 2, 7, moving, moving);
    steps.observe(counts, 8, 200, 2, 7, later, later);
    steps.observe(counts, 9, StepMotion::slotCount, 1, 7, later, later);
    steps.observe(counts, 9, 0, 1, 7, later, later);
    steps.begin();
    steps.observe(counts, 9, 200, 2, 8, moving, moving);
    assert(counts.compared == 3 && counts.moved == 2 && counts.snapshots == 2);
    assert(counts.networkMoved == 1 && counts.movedBetween == 1);

    NativeFrameProfile capture;
    assert(!capture.begin(nullptr) && !capture.begin(""));
    assert(!capture.record({}, true));
    assert(capture.begin(dest.c_str(), {50000, 60, 0.125f}));
    assert(!capture.begin(dest.c_str()));
    capture.observe_step(1, 1, 5, moving, still);
    capture.observe(19, 0.125f);
    capture.observe(15, 0.25f);
    capture.observe(19, 0.125f);
    assert(capture.record({1.5, 0.25, 3.0f, {1,2,3}, {4,5,6}, false, true}, false));
    capture.observe_step(1, 1, 5, moving, moving);
    assert(!capture.record({}, true));
    assert(!capture.record({}, true));
    capture.stop();
    assert(!capture.take_failure());
    const auto first = contents();
    assert(first.find(R"("rate":50000,"cl_updaterate":60,"ex_interp":0.125)") != std::string::npos);
    assert(first.find(R"("stepPairs":1,"stepMoves":1,"stepUpdates":0,"stepServerMoves":0,"stepBetweenMoves":1)") != std::string::npos);
    assert(first.find(R"("hostBegin":-1,"hostFirstReturn":-1,"hostLastReturn":-1,"hostCalls":0)") != std::string::npos);
    assert(first.find(R"("waitUs":0,"waitedUs":0,"wake":0)") != std::string::npos);
    assert(first.starts_with(R"({"schema":1,"scope":)"));
    assert(first.find(R"("origin":[1,2,3],"angles":[4,5,6],"studioAdds":3,"studioMessage":19,"studioTime":0.125})") != std::string::npos);
    assert(first.ends_with(R"("studioAdds":0,"studioMessage":0,"studioTime":0}]})"));

    for (int i = 0; i < 32; ++i) {
        assert(capture.begin(dest.c_str()));
        capture.observe(5, 1);
        assert(capture.record({}, false));
        capture.cancel();
        capture.stop();
        assert(!capture.take_failure() && contents() == first);
    }
    const auto bad = (file / "invalid.csv").string();
    assert(capture.begin(bad.c_str()));
    assert(!capture.record({}, true));
    capture.stop();
    assert(capture.take_failure() && !capture.take_failure() && contents() == first);

    assert(capture.begin(dest.c_str()));
    for (std::size_t n = 1; n <= capture.capacity; ++n) {
        capture.observe(static_cast<int>(n), 0);
        const bool more = capture.record({}, false);
        assert(more == (n < capture.capacity));
    }
    capture.stop();
    capture.stop();
    assert(!capture.take_failure());
    const auto full = contents();
    assert(full.ends_with(R"("studioMessage":8192,"studioTime":0}]})"));
    std::size_t count = 0;
    for (std::size_t p = 0; (p = full.find(R"("time":)", p)) != std::string::npos; ++p) ++count;
    assert(count == capture.capacity);
    std::cout << "Native profile frames=" << count << " cancellations=32 failures=0\n";
}
