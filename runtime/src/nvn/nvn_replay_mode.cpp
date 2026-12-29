// The replay's mode, chosen by measuring (NX_REPLAY_MODE=auto; Exynos devices by default, exynos_android.cpp). Unset:
// off, the replay as it always was. Once, in heavy scenes where the game is late, the modes are tried in turn
// (ModeTuner, device_tuning.h) and the fastest is kept in config.ini (device.replay_mode); then the same for the
// priority of the frame's two busiest threads (device.thread_boost). About two minutes of play in all.
// NX_REPLAY_MODE=base|narrow|narrow_big: that one, nothing measured.
//
// Galaxy Tab S10 Lite (Exynos 1380, Mali-G68), on the island at 540 rows, frame time against base: narrow 0.83,
// narrow_big 0.66; the threads' priority after it 0.94. Tried there and not kept: the parallel replay (1.32), the
// recorder thread of nvn_vk_defer.cpp (0.99).
#include "nvn_replay_mode.h"

#include <atomic>
#include <cstdlib>
#include <memory>
#include <string>

#include <nx/runtime.h>

#include "../config.h"
#include "../platform.h"

namespace nx::nvn {

int g_replay_mode = 0;

namespace {

const char* const kNames[kReplayModes] = {"base", "narrow", "narrow_big"};
constexpr uint64_t kBigChunk = 600;
std::atomic<int> g_wanted{0};
std::atomic<uint64_t> g_draws{0};

// The presenting guest thread's only.
std::unique_ptr<ModeTuner> g_replay, g_boost;
bool g_boost_wanted = false, g_boost_done = true;

int named(const std::string& s) {
    for (int k = 0; k < kReplayModes; k++)
        if (s == kNames[k]) return k;
    return -1;
}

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
    if (const int m = named(config_get("device.replay_mode")); m >= 0) {
        g_wanted = m;
        log("replay mode: %s (measured before; device.replay_mode in config.ini)", kNames[m]);
    } else {
        g_replay = std::make_unique<ModeTuner>(kReplayModes);
        log("replay mode: to be measured in a heavy scene");
    }
    if (const std::string b = config_get("device.thread_boost"); !b.empty())
        g_boost_wanted = b == "1", g_boost_done = !g_boost_wanted;
    else
        g_boost = std::make_unique<ModeTuner>(2);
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
    if (g_replay) {
        g_replay->frame(interval, draws, period_ns);
        g_wanted.store(g_replay->mode(), std::memory_order_release);
        if (!g_replay->done()) return;
        const int m = g_replay->mode();
        log("replay mode: measured, frame time against base: narrow %.2f, narrow_big %.2f: %s", g_replay->ratio(1),
            g_replay->ratio(2), kNames[m]);
        config_set("device.replay_mode", kNames[m]), config_save();
        g_replay.reset();
        return;
    }
    if (g_boost_done && !g_boost) return;
    // The threads are found by their CPU time in a heavy scene (a load has other busy ones).
    if (!plat::frame_threads_known(draws >= 1200)) return;
    if (g_boost) {
        g_boost->frame(interval, draws, period_ns);
        if (const bool on = g_boost->mode() == 1; on != g_boost_wanted) plat::frame_threads_boost(g_boost_wanted = on);
        if (!g_boost->done()) return;
        log("replay mode: measured, frame time with the frame's threads ahead of the others: %.2f: %s", g_boost->ratio(1),
            g_boost_wanted ? "kept" : "not kept");
        config_set("device.thread_boost", g_boost_wanted ? "1" : "0"), config_save();
        g_boost.reset();
    } else {
        plat::frame_threads_boost(true);
    }
    g_boost_done = true;
}

}  // namespace nx::nvn
