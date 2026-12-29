// The Galaxy Tab S10 Lite's profile (Exynos 1380: 4 Cortex-A78 and 4 A55, Mali-G68 MP5, 6 GB): what differs from the
// other phones' defaults, applied by itself on that chip. config.txt's lines still win, and what is changed in the
// settings screen stays: the settings are written once (device.profile in config.ini).
// NX_DEVICE_PROFILE=off: none of it. NX_DEVICE_PROFILE=exynos1380: on another chip too.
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
constexpr const char* kVersion = "exynos1380-1";
}  // namespace

void device_profile() {
    const char* e = std::getenv("NX_DEVICE_PROFILE");
    const std::string asked = e ? e : "";
    const std::string soc = property("ro.soc.model"), board = property("ro.board.platform"), model = property("ro.product.model");
    log("device: %s, chip %s (%s)", model.c_str(), soc.c_str(), board.c_str());
    if (asked == "off" || (asked != "exynos1380" && !is_exynos1380(soc, board, model))) return;

    // Switches with no setting of their own; config.txt's are in the environment already and are kept.
    for (const auto& [k, v] : {
             std::pair{"NX_CLOCK_KEEPER", "auto"},    // perf_hint.cpp: the clocks held up while frames are late
             std::pair{"NX_REPLAY_MODE", "auto"},     // nvn_replay_mode.cpp
             std::pair{"NX_CPU_LOG", "1"},            // nvn_queue.cpp: the threads' CPU time, for the log
             std::pair{"NX_PASS_CENSUS", "1"},        // nvn_draw.cpp: where the draws are, for the log
             // 60% of the 5.3 GB Android shows would end the game at 3.2 GB; past this the system would end it.
             std::pair{"NX_MEM_LIMIT_GB", "3.9"},
         })
        setenv(k, v, 0);

    // Added in a later build: only what it adds, so that nothing the player changed since is undone.
    if (config_get("video.half_rate").empty()) config_set("video.half_rate", "1"), config_save();
    if (config_get("device.profile") == kVersion) return log("device: Exynos 1380 profile on");
    for (const auto& [k, v] : {
             std::pair{"video.frame_rate", "30"},
             std::pair{"video.mode", "handheld"},
             std::pair{"video.resolution", "540"},
             std::pair{"video.upscaler", "fsr"},
             std::pair{"video.shadows", "off"},     // ~1,000 of the island's ~4,900 draws
             std::pair{"video.antialiasing", "off"},
             std::pair{"video.temporal", "off"},
             std::pair{"video.anisotropy", "game"},
             std::pair{"video.frame_gen", "off"},
             std::pair{"video.thermal", "performance"},
             std::pair{"video.show_fps", "1"},
             std::pair{"video.preset", "custom"},
             std::pair{"audio.reverb", "0"},        // about one core
         })
        config_set(k, v);
    config_set("device.profile", kVersion);
    log("device: Exynos 1380 profile: its settings written%s", config_save() ? "" : " (not saved)");
}

}  // namespace nx::plat
