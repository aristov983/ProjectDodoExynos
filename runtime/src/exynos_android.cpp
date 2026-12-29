// Exynos devices (docs/ANDROID.md, "Exynos"), found by themselves: the replay's mode is measured there
// (nvn/nvn_replay_mode.cpp), and the Exynos 1380 (Mali-G68, 6 GB in the Galaxy Tab S10 Lite) starts with lighter settings.
// config.txt's lines and the settings already chosen win. NX_EXYNOS=0: none of it.
#include <sys/system_properties.h>

#include <cstdlib>
#include <string>
#include <utility>

#include <nx/runtime.h>

#include "config.h"
#include "device_tuning.h"
#include "platform_android.h"

namespace nx::plat {

namespace {
std::string property(const char* name) {
    char v[PROP_VALUE_MAX] = "";
    __system_property_get(name, v);
    return v;
}
}  // namespace

void exynos_defaults() {
    if (const char* e = std::getenv("NX_EXYNOS"); e && e[0] == '0') return;
    const std::string soc = property("ro.soc.model"), board = property("ro.board.platform");
    const Exynos chip = exynos_chip(soc, board, property("ro.hardware"));
    if (chip == Exynos::No) return;
    log("exynos: %s (%s, %s)", property("ro.product.model").c_str(), soc.c_str(), board.c_str());
    setenv("NX_REPLAY_MODE", "auto", 0);
    if (chip != Exynos::E1380 || config_get("device.exynos1380") == "1") return;
    // Once, and only what the player has not chosen.
    for (const auto& [k, v] : {
             std::pair{"video.resolution", "540"},  // 720 rows: 22 fps where 540 gave 26
             std::pair{"video.upscaler", "fsr"},
             std::pair{"video.shadows", "off"},
             std::pair{"audio.reverb", "0"},        // about one core
             std::pair{"video.thermal", "performance"},
         })
        if (config_get(k).empty()) config_set(k, v);
    config_set("device.exynos1380", "1");
    config_save();
}

}  // namespace nx::plat
