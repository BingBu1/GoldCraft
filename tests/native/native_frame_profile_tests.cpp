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

    NativeFrameProfile capture;
    assert(!capture.begin(nullptr) && !capture.begin(""));
    assert(!capture.record({}, true));
    assert(capture.begin(dest.c_str()));
    assert(!capture.begin(dest.c_str()));
    capture.observe(19, 0.125f);
    capture.observe(15, 0.25f);
    capture.observe(19, 0.125f);
    assert(capture.record({1.5, 0.25, 3.0f, {1,2,3}, {4,5,6}, false, true}, false));
    assert(!capture.record({}, true));
    assert(!capture.record({}, true));
    capture.stop();
    assert(!capture.take_failure());
    const auto first = contents();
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
