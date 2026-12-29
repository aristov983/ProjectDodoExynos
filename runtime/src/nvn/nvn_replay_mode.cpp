// The replay's mode on the Tab S10 Lite profile (device_profile_android.cpp sets NX_REPLAY_MODE=auto there; unset, the
// replay is upstream's). auto: the modes are tried in turn once, in a heavy scene, and the fastest is kept in
// config.ini (device.replay_mode). NX_REPLAY_MODE=base|narrow|narrow_big|parallel: that one, no measuring.
//
// Measured on a Tab S10 Lite (2026-12-29, frame time against base): narrow 0.83, narrow_big 0.66, parallel 1.32. So auto
// starts from narrow_big and only measures defer against it.
//
// config.ini says device.replay_trial = defer while that one is being tried: found there at the next start, the game
// ended in the middle of it, and it is not tried again.
#include "nvn_replay_mode.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include <nx/runtime.h>

#include "../config.h"
#include "../platform.h"

namespace nx::nvn {

int g_replay_mode = 0;

namespace {

const char* const kNames[kReplayModes] = {"base", "narrow", "narrow_big", "parallel", "defer"};
constexpr const char* kRound = "3";  // device.replay_round: what was measured, so a new build measures its own modes
constexpr uint64_t kBigChunk = 600;
std::atomic<int> g_wanted{0};
std::atomic<uint64_t> g_draws{0};

int named(const std::string& s) {
    for (int k = 0; k < kReplayModes; k++)
        if (s == kNames[k]) return k;
    return -1;
}

std::unique_ptr<ReplayTuner> g_tuner;  // game thread only
bool g_trial = false;                  // config.ini says defer is being tried

void start() {
    const char* e = std::getenv("NX_REPLAY_MODE");
    if (!e || !*e) return;
    // A switch of its own set by hand: that is what the player wants to see.
    for (const char* v : {"NX_PARALLEL_REPLAY", "NX_PASS_BARRIER_NARROW", "NX_SUBMIT_CHUNK_DRAWS", "NX_VK_DEFER"})
        if (std::getenv(v)) return log("replay mode: %s is set: left to it", v);
    if (const int m = named(e); m >= 0) {
        g_wanted = m;
        return log("replay mode: %s (NX_REPLAY_MODE)", kNames[m]);
    }
    if (std::string(e) != "auto") return log("replay mode: NX_REPLAY_MODE=%s is not a mode", e);
    if (config_get("device.replay_trial") == "defer") {
        log("replay mode: the game ended while defer was tried: not tried again");
        config_set("device.replay_bad", "defer"), config_set("device.replay_trial", "");
        config_set("device.replay_mode", "narrow_big"), config_set("device.replay_round", kRound);
        config_save();
    }
    if (const int m = named(config_get("device.replay_mode")); m >= 0 && config_get("device.replay_round") == kRound) {
        g_wanted = m;
        return log("replay mode: %s (measured before; device.replay_mode in config.ini)", kNames[m]);
    }
    g_wanted = int(ReplayMode::NarrowBig);
    if (config_get("device.replay_bad") == "defer") return log("replay mode: narrow_big");
    g_tuner = std::make_unique<ReplayTuner>(std::vector<int>{int(ReplayMode::NarrowBig), int(ReplayMode::Defer)});
    log("replay mode: narrow_big; defer to be measured against it on the island");
}

void trial(bool on) {
    if (on == g_trial) return;
    g_trial = on;
    config_set("device.replay_trial", on ? "defer" : "");
    config_save();
}

// Then the same for where the threads run (SchedMode; NX_SCHED_MODE=<number>: that one). Kept in device.sched_mode.
const char* const kSched[kSchedModes] = {"as_is", "main_big", "keeper_floats", "keeper_little", "boost"};

void sched_frame(uint64_t interval, uint64_t draws, uint64_t period_ns) {
    static std::unique_ptr<ReplayTuner> tuner;
    static int now = -1, fixed = -1;
    static bool started = false;
    if (!started) {
        started = true;
        const char* mode = std::getenv("NX_REPLAY_MODE");
        if (const char* e = std::getenv("NX_SCHED_MODE")) fixed = std::atoi(e);
        else if (!mode || std::string(mode) != "auto") fixed = 0, now = 0;
        else if (config_get("device.sched_round") == kRound) fixed = config_get_int("device.sched_mode", 0);
        if (fixed < 0) tuner = std::make_unique<ReplayTuner>(std::vector<int>{0, 1, 2, 3, 4});
        else log("sched: mode %d", fixed);
    }
    if (tuner) {
        tuner->frame(interval, draws, period_ns);
        if (tuner->done()) {
            fixed = int(tuner->mode());
            std::string line;
            for (int k = 1; k < kSchedModes; k++) {
                char b[48];
                std::snprintf(b, sizeof b, " %s %.2f", kSched[k], tuner->ratio(k));
                line += b;
            }
            log("sched: measured, frame time against as_is:%s: %s", line.c_str(), kSched[fixed]);
            config_set("device.sched_mode", std::to_string(fixed)), config_set("device.sched_round", kRound);
            config_save();
        }
    }
    const int want = fixed >= 0 ? fixed : int(tuner->mode());
    if (want != now && plat::sched_apply(want)) now = want;
    if (fixed >= 0) tuner.reset();
}

}  // namespace

void replay_mode_begin_submit() {
    const int m = g_wanted.load(std::memory_order_acquire);
    if (m == g_replay_mode) return;
    g_replay_mode = m;
    frame_set_chunk_draws(big_chunks_mode(m) ? kBigChunk : 0);
}

void replay_mode_end_submit(uint64_t draws) { g_draws.fetch_add(draws, std::memory_order_relaxed); }

void replay_mode_present(uint64_t now_ns, uint64_t period_ns) {
    static bool started = false;
    if (!started) started = true, start();
    static uint64_t last = 0;
    const uint64_t interval = last ? now_ns - last : 0;
    last = now_ns;
    const uint64_t draws = g_draws.exchange(0, std::memory_order_relaxed);
    if (!g_tuner) return sched_frame(interval, draws, period_ns);  // one measuring at a time
    ReplayTuner& t = *g_tuner;
    t.frame(interval, draws, period_ns);
    if (!t.done()) {
        trial(t.mode() == ReplayMode::Defer);  // saved before the first submit that uses it
        g_wanted.store(int(t.mode()), std::memory_order_release);
        return;
    }
    log("replay mode: measured, defer's frame time against narrow_big's: %.2f: %s", t.ratio(4), kNames[int(t.mode())]);
    g_wanted.store(int(t.mode()), std::memory_order_release);
    config_set("device.replay_mode", kNames[int(t.mode())]), config_set("device.replay_round", kRound);
    g_trial = true, trial(false);  // saves both
    g_tuner.reset();
}

}  // namespace nx::nvn
