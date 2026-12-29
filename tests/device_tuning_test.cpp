// Exynos detection and the measuring of the replay's modes (runtime/src/device_tuning.h).
#include <cstdio>
#include <random>

#include "device_tuning.h"

using namespace nx;
static int g_failed = 0;
#define CHECK(x) do { if (!(x)) std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x), g_failed++; } while (0)
static constexpr uint64_t kMs = 1'000'000, kPeriod = 33'333'333;

// A device where each mode takes `ms` a frame, with noise and hitches; frames never shorter than the period.
static int tuned(std::vector<double> ms, bool drift = false) {
    ModeTuner t(int(ms.size()));
    std::mt19937 rng(7);
    std::normal_distribution<double> noise(1.0, 0.08);
    int n = 0;
    for (; !t.done() && n < 20000; n++) {
        double v = ms[size_t(t.mode())] * noise(rng) * (drift ? 1.0 + n / 3000.0 : 1.0);
        if (n % 97 == 0) v *= 6;
        t.frame(uint64_t(std::max(v * double(kMs), double(kPeriod))), 4000, kPeriod);
    }
    CHECK(t.done() && n < 1200);
    return t.mode();
}

int main() {
    CHECK(exynos_chip("s5e8835", "erd8835", "") == Exynos::E1380);  // Galaxy Tab S10 Lite, as it answers
    CHECK(exynos_chip("", "", "S5E8835") == Exynos::E1380);
    CHECK(exynos_chip("s5e8845", "", "") == Exynos::Other);
    CHECK(exynos_chip("", "exynos990", "exynos990") == Exynos::Other);
    CHECK(exynos_chip("SM8250", "kona", "qcom") == Exynos::No);
    CHECK(exynos_chip("Tensor G3", "zuma", "zuma") == Exynos::No);
    CHECK(exynos_chip("", "", "") == Exynos::No);

    CHECK(tuned({70, 58, 46}) == int(ReplayMode::NarrowBig));
    CHECK(tuned({70, 58, 62}) == int(ReplayMode::Narrow));
    CHECK(tuned({70, 71, 69}) == int(ReplayMode::Base));  // within the noise
    CHECK(tuned({60, 60, 60}, true) == int(ReplayMode::Base));  // getting hotter favours none
    CHECK(tuned({60, 52, 60}, true) == int(ReplayMode::Narrow));
    CHECK(tuned({40, 37}) == 1);

    ModeTuner t(2);
    for (int k = 0; k < 5000; k++) t.frame(50 * kMs, 300, kPeriod);     // light scenes
    for (int k = 0; k < 50; k++) t.frame(3000 * kMs, 4000, kPeriod);    // loads
    CHECK(!t.done() && t.mode() == 0);
    for (int k = 0; k < 3000; k++) {  // heavy, but on time: nothing decided
        t.frame(kPeriod, 4000, kPeriod);
        CHECK(!t.done() && t.mode() == 0);
    }
    for (int k = 0; !t.done() && k < 3000; k++) t.frame((t.mode() ? 36 : 42) * kMs, 4000, kPeriod);
    CHECK(t.done() && t.mode() == 1);

    std::printf(g_failed ? "%d failed\n" : "ok\n", g_failed);
    return g_failed != 0;
}
