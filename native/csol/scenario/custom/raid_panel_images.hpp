// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>

namespace csol::raid::prompt
{
// CRoundPanel 39 in row order, followed by CZBSUseKeyMessagePanel's children.
// Resource hashes are checked by the material and HUD preflight tools.
struct Image
{
    const char* path;
    int width, height;
    const char* sha256;
};
inline constexpr std::array Images{
    Image{"resource/control/Frame/window_default_top_left.tga", 24, 24,
          "4194b907c5d44af02f6c9cb0873fd0c845791e0d2ddc84a9f9000248661a69e2"},
    Image{"resource/control/Frame/window_default_top_center.tga", 1, 24,
          "d0ac8e3d85defbcafe8d632270b1f949e96ee1d16afa669034f048d898a165f4"},
    Image{"resource/control/Frame/window_default_top_right.tga", 24, 24,
          "943279c84ab9bf6926519c0d99c30afb49e9a0d82b1e6fe5c54def144a9b7e04"},
    Image{"resource/control/Frame/window_default_center_left.tga", 24, 1,
          "b38f07e70381b94b03dbb2ae627a1f31dc75d09d6229661bfbb85ad4c84baab6"},
    Image{"resource/control/Frame/window_default_center_center.tga", 1, 1,
          "da7cfd8853d900c3e7b65d22a07317e1fb7d6b2ca0ba9c5242e8535e37e7ca18"},
    Image{"resource/control/Frame/window_default_center_right.tga", 24, 1,
          "9051003a08ba6f80d3c65ffa87213352e86438128a07f8e1b5d1dec9abe73010"},
    Image{"resource/control/Frame/window_default_bottom_left.tga", 24, 24,
          "b3d0c7297b0821f046a17481a315c0745d9b0a365400119adbb3ec684a3204a1"},
    Image{"resource/control/Frame/window_default_bottom_center.tga", 1, 24,
          "84c1d88b45312cd7b091a089caf5393063b8589f8ad59e1fdbf86948f27b352c"},
    Image{"resource/control/Frame/window_default_bottom_right.tga", 24, 24,
          "b24f9b224dd57a214c9bb1b5d5bd98718789879a83743716aad8847fe19e61f7"},
    Image{"resource/Hud/ZBS/zbsCircularGaugeBg.tga", 76, 76,
          "14211e4c60338fd693213b2500f7183b6db96b808fa65761ae65aa610148a6c1"},
    Image{"resource/Hud/ZBS/zbsCircularGauge.tga", 76, 76,
          "63736334e9181e0a2cb3a8f410eb6815cf9508445753594a98744fbcc28e8cca"},
    Image{"resource/Hud/ZBS/zbsEkey.tga", 30, 30,
          "e5c0cdd8f595a57cf2c4eb866d2915a86a4e6bf1fab6b721ee2eef5655ed8dc3"}
};
}
