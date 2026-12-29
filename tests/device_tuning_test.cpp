// The Tab S10 Lite profile's decisions (runtime/src/device_tuning.h).
#include <cstdio>
#include <random>

#include "device_tuning.h"

using namespace nx;
static int g_failed = 0;
#define CHECK(x) do { if (!(x)) std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x), g_failed++; } while (0)
static constexpr uint64_t kMs = 1'000'000, kPeriod = 33'333'333;

// A tablet where each mode takes `ms` a frame, with noise; frames never shorter than the period.
static ReplayTuner tune(const double (&ms)[4], bool parallel = true, bool drift = false, int* frames = nullptr) {
    ReplayTuner t(parallel);
    std::mt19937 rng(7);
    std::normal_distribution<double> noise(1.0, 0.08);
    int n = 0;
    for (; !t.done() && n < 20000; n++) {
        CHECK(parallel || t.mode() != ReplayMode::Parallel);
        double v = ms[int(t.mode())] * noise(rng) * (drift ? 1.0 + n / 3000.0 : 1.0);
        if (n % 97 == 0) v *= 6;  // hitches
        t.frame(uint64_t(std::max(v * double(kMs), double(kPeriod))), 4000, kPeriod);
    }
    if (frames) *frames = n;
    CHECK(t.done());
    return t;
}

int main() {
    CHECK(is_exynos1380("s5e8835", "", ""));
    CHECK(is_exynos1380("", "S5E8835", "SM-A546B"));
    CHECK(is_exynos1380("", "", "SM-X400"));
    CHECK(is_exynos1380("", "", "SM-X406B"));
    CHECK(!is_exynos1380("s5e8845", "s5e8845", "SM-X520"));  // Tab S10 FE: Exynos 1580
    CHECK(!is_exynos1380("SM8250", "kona", "SM-G781B"));
    CHECK(!is_exynos1380("", "", ""));

    int frames = 0;
    CHECK(tune({70, 60, 50, 65}, true, false, &frames).mode() == ReplayMode::NarrowBig);
    CHECK(frames < 1600);  // under two minutes at 14 fps
    CHECK(tune({70, 60, 62, 45}).mode() == ReplayMode::Parallel);
    CHECK(tune({70, 71, 69, 75}).mode() == ReplayMode::Base);  // within the noise
    CHECK(tune({70, 60, 50, 30}, false).mode() == ReplayMode::NarrowBig);
    CHECK(tune({60, 60, 60, 60}, true, true).mode() == ReplayMode::Base);       // getting hotter favours none
    CHECK(tune({60, 52, 60, 60}, true, true).mode() == ReplayMode::Narrow);
    {
        ReplayTuner t = tune({25, 20, 20, 20});  // at 30 fps already
        CHECK(t.at_cap() && t.mode() == ReplayMode::Base);
    }
    {   // light scenes and loads never count
        ReplayTuner t;
        for (int k = 0; k < 5000; k++) t.frame(50 * kMs, 300, kPeriod);
        for (int k = 0; k < 50; k++) t.frame(3000 * kMs, 4000, kPeriod);
        CHECK(!t.done() && t.mode() == ReplayMode::Base);
    }

    KeeperGovernor g;
    int d = 100;
    for (int k = 0; k < 500; k++) d = g.frame(70 * kMs, kPeriod, false);
    CHECK(d == 100);  // late: full
    CHECK(g.duty(true) == 40);
    for (int k = 0; k < 90 * 12; k++) d = g.frame(kPeriod, kPeriod, false);
    CHECK(d == 0);  // on time: off in the end
    for (int k = 0; k < 90; k++) d = g.frame(50 * kMs, kPeriod, false);
    CHECK(d == 100);  // late again: full at once
    for (int k = 0; k < 90 * 5; k++) d = g.frame(kPeriod, kPeriod, false);
    CHECK(d == 100);  // and held before the next try
    for (int k = 0; k < 90 * 2; k++) d = g.frame(kPeriod, kPeriod, false);
    CHECK(d < 100);
    d = g.frame(5000 * kMs, kPeriod, false);
    CHECK(d < 100);  // a load is not a late frame

    std::printf(g_failed ? "%d failed\n" : "ok\n", g_failed);
    return g_failed != 0;
}
