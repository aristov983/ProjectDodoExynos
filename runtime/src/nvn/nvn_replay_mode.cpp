// The replay's mode on the Tab S10 Lite profile (device_profile_android.cpp sets NX_REPLAY_MODE=auto there; unset, the
// replay is upstream's). auto: the modes are tried in turn once, in a heavy scene, and the fastest is kept in
// config.ini (device.replay_mode). NX_REPLAY_MODE=base|narrow|narrow_big|parallel: that one, no measuring.
//
// The parallel replay runs the driver from several threads at once, which nobody measured on Mali. So config.ini says
// device.replay_trial = parallel while it is being tried: found there at the next start, the game ended in the middle
// of it, and it is not tried again.
#include "nvn_replay_mode.h"

#include <atomic>
#include <cstdlib>
#include <memory>
#include <string>

#include <nx/runtime.h>

#include "../config.h"

namespace nx::nvn {

int g_replay_mode = 0;

namespace {

const char* const kNames[kReplayModes] = {"base", "narrow", "narrow_big", "parallel"};
constexpr uint64_t kBigChunk = 600;
std::atomic<int> g_wanted{0};
std::atomic<uint64_t> g_draws{0};

int named(const std::string& s) {
    for (int k = 0; k < kReplayModes; k++)
        if (s == kNames[k]) return k;
    return -1;
}

std::unique_ptr<ReplayTuner> g_tuner;  // game thread only
bool g_trial = false;                  // config.ini says the parallel replay is being tried

void start() {
    const char* e = std::getenv("NX_REPLAY_MODE");
    if (!e || !*e) return;
    // A switch of its own set by hand: that is what the player wants to see.
    for (const char* v : {"NX_PARALLEL_REPLAY", "NX_PASS_BARRIER_NARROW", "NX_SUBMIT_CHUNK_DRAWS"})
        if (std::getenv(v)) return log("replay mode: %s is set: left to it", v);
    if (const int m = named(e); m >= 0) {
        g_wanted = m;
        return log("replay mode: %s (NX_REPLAY_MODE)", kNames[m]);
    }
    if (std::string(e) != "auto") return log("replay mode: NX_REPLAY_MODE=%s is not a mode", e);
    if (config_get("device.replay_trial") == "parallel") {
        log("replay mode: the game ended while the parallel replay was tried: not tried again");
        config_set("device.replay_bad", "parallel"), config_set("device.replay_trial", "");
        if (config_get("device.replay_mode") == "parallel") config_set("device.replay_mode", "");
        config_save();
    }
    if (const int m = named(config_get("device.replay_mode")); m >= 0) {
        g_wanted = m;
        return log("replay mode: %s (measured before; device.replay_mode in config.ini)", kNames[m]);
    }
    const bool parallel = config_get("device.replay_bad") != "parallel";
    g_tuner = std::make_unique<ReplayTuner>(parallel);
    log("replay mode: to be measured on the island (%s)", parallel ? "4 modes" : "3 modes, without the parallel one");
}

void trial(bool on) {
    if (on == g_trial) return;
    g_trial = on;
    config_set("device.replay_trial", on ? "parallel" : "");
    config_save();
}

}  // namespace

void replay_mode_begin_submit() {
    const int m = g_wanted.load(std::memory_order_acquire);
    if (m == g_replay_mode) return;
    g_replay_mode = m;
    frame_set_chunk_draws(m == int(ReplayMode::NarrowBig) ? kBigChunk : 0);
}

void replay_mode_end_submit(uint64_t draws) { g_draws.fetch_add(draws, std::memory_order_relaxed); }

void replay_mode_present(uint64_t now_ns, uint64_t period_ns) {
    static bool started = false;
    if (!started) started = true, start();
    static uint64_t last = 0;
    const uint64_t interval = last ? now_ns - last : 0;
    last = now_ns;
    const uint64_t draws = g_draws.exchange(0, std::memory_order_relaxed);
    if (!g_tuner) return;
    ReplayTuner& t = *g_tuner;
    t.frame(interval, draws, period_ns);
    if (!t.done()) {
        trial(t.mode() == ReplayMode::Parallel);  // saved before the first submit that uses it
        g_wanted.store(int(t.mode()), std::memory_order_release);
        return;
    }
    log("replay mode: measured, frame time against base: narrow %.2f, narrow_big %.2f, parallel %.2f (0: not tried): %s%s",
        t.ratio(1), t.ratio(2), t.ratio(3), kNames[int(t.mode())],
        t.at_cap() ? " (already at the full rate: measured again at the next start)" : "");
    g_wanted.store(int(t.mode()), std::memory_order_release);
    if (!t.at_cap()) config_set("device.replay_mode", kNames[int(t.mode())]);
    g_trial = true, trial(false);  // saves both
    g_tuner.reset();
}

}  // namespace nx::nvn
