// Decisions of the Galaxy Tab S10 Lite profile (Exynos 1380, Mali-G68): how hard the clock keeper spins, and which way
// of replaying the game's draws is the fastest on this tablet. No OS or Vulkan calls here: tests/device_tuning_test.cpp.
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace nx {

// The Exynos 1380's names: ro.soc.model / ro.board.platform / ro.hardware, and the Tab S10 Lite's model numbers
// (SM-X400 Wi-Fi, SM-X406 5G). Other tablets with the same chip (Tab S9 FE, A54) get the profile too.
inline bool is_exynos1380(std::string soc, std::string board, std::string model) {
    for (std::string* s : {&soc, &board, &model})
        for (char& c : *s) c = c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
    return soc.find("s5e8835") != std::string::npos || board.find("s5e8835") != std::string::npos ||
           soc.find("exynos1380") != std::string::npos || soc.find("exynos 1380") != std::string::npos ||
           model.rfind("sm-x40", 0) == 0;
}

// The clock keeper's duty (percent of each 2 ms it spins). Full while frames are late; a step down after every window
// that was on time, so a tablet that holds 30 fps does not burn its battery and heat up for nothing; full again at the
// first late window, and the step that failed is then tried less and less often. `hot` (near severe throttling) limits
// it: more heat would only bring the clocks down.
class KeeperGovernor {
public:
    static constexpr int kWindow = 90;
    int frame(uint64_t interval_ns, uint64_t period_ns, bool hot) {
        if (!interval_ns || !period_ns || interval_ns > 1'000'000'000ull) return duty(hot);  // a load, a pause
        n_++;
        late_ += interval_ns > period_ns + period_ns * 15 / 100;
        if (n_ < kWindow) return duty(hot);
        const bool late = late_ * 10 > n_;  // more than one frame in ten
        n_ = late_ = 0;
        if (late) {
            if (level_ > 0) hold_ = backoff_, backoff_ = std::min(backoff_ * 2, 40);
            level_ = 0;
        } else if (hold_ > 0) {
            hold_--;
        } else if (level_ + 1 < int(kDuty.size())) {
            level_++;
        }
        return duty(hot);
    }
    int duty(bool hot) const { return hot ? std::min(kDuty[size_t(level_)], 40) : kDuty[size_t(level_)]; }

private:
    static constexpr std::array<int, 5> kDuty{100, 70, 40, 20, 0};
    int level_ = 0, n_ = 0, late_ = 0, hold_ = 0, backoff_ = 5;
};

// How the replay runs (nvn_vk.cpp).
enum class ReplayMode : int {
    Base = 0,       // as upstream
    Narrow = 1,     // a pass's end does not hold back the next one's vertex work (a tile GPU overlaps the two)
    NarrowBig = 2,  // and the submit is cut every 600 draws, not 150: fewer kernel calls, fewer passes cut in two
    Parallel = 3,   // docs/PARALLEL_REPLAY.md: the draws recorded by several threads
    Defer = 4,      // NarrowBig, with the driver's calls and the submits on a thread of their own (nvn_vk_defer.cpp)
};
constexpr int kReplayModes = 5;
inline bool narrow_mode(int m) {
    return m == int(ReplayMode::Narrow) || m == int(ReplayMode::NarrowBig) || m == int(ReplayMode::Defer);
}
inline bool big_chunks_mode(int m) { return m == int(ReplayMode::NarrowBig) || m == int(ReplayMode::Defer); }

// Tries the modes in turn in short blocks while the player is in a heavy scene, and keeps the fastest. Blocks are
// interleaved and compared round by round, so walking somewhere else or warming up does not favour one of them.
class ReplayTuner {
public:
    static constexpr int kSkip = 12, kBlock = 60, kRounds = 5;
    // The first mode is the one the others are measured against, and the one kept when none is clearly faster.
    explicit ReplayTuner(std::vector<int> modes, uint64_t heavy_draws = 1200)
        : heavy_(heavy_draws), modes_(std::move(modes)), best_(modes_.at(0)) {}
    bool done() const { return done_; }
    ReplayMode mode() const { return done_ ? ReplayMode(best_) : started_ ? ReplayMode(current()) : ReplayMode(modes_[0]); }
    double ratio(int m) const { return ratio_[size_t(m)]; }  // the mode's frame time over the first one's (0: not measured)

    // One game frame: the time since the last one, the draws it replayed, the period the game asks for.
    void frame(uint64_t interval_ns, uint64_t draws, uint64_t period_ns) {
        if (done_ || !interval_ns) return;
        if (draws < heavy_ || interval_ns > 1'000'000'000ull) {  // a menu, a load: this block again from its start
            seen_ = 0, block_.clear();
            return;
        }
        started_ = true;
        if (++seen_ <= kSkip) return;  // frames still in flight from the mode before
        block_.push_back(double(interval_ns));
        if (int(block_.size()) < kBlock) return;
        const double ms = median(block_);
        seen_ = 0, block_.clear();
        // The first mode already at the game's full rate: nothing to learn in this scene. This round again, until the
        // game is late (the first measuring of defer ran in an easy scene at 30 fps and said nothing).
        if (current() == modes_[0] && ms <= double(period_ns) * 1.05) {
            at_ = 0;
            return;
        }
        round_[size_t(current())] = ms;
        if (++at_ < int(modes_.size())) return;
        at_ = 0;
        const double base = round_[size_t(modes_[0])];
        if (base > 0)
            for (int m : modes_) ratios_[size_t(m)].push_back(round_[size_t(m)] / base);
        if (++rounds_ < kRounds) return;
        done_ = true;
        for (int m : modes_) ratio_[size_t(m)] = median(ratios_[size_t(m)]);
        for (int m : modes_)  // 3% at least: less is noise
            if (ratio_[size_t(m)] < 0.97 && ratio_[size_t(m)] < ratio_[size_t(best_)]) best_ = m;
    }

private:
    int current() const { return modes_[size_t((at_ + rounds_) % int(modes_.size()))]; }  // another first each round
    static double median(std::vector<double> v) {
        if (v.empty()) return 0;
        std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
        return v[v.size() / 2];
    }
    uint64_t heavy_;
    std::vector<int> modes_;
    std::vector<double> block_;
    std::array<double, kReplayModes> round_{}, ratio_{};
    std::array<std::vector<double>, kReplayModes> ratios_;
    int best_;
    int seen_ = 0, at_ = 0, rounds_ = 0;
    bool done_ = false, started_ = false;
};

// Where the frame's threads run (perf_hint.cpp, sched_apply), tried in the same way.
enum class SchedMode : int {
    AsIs = 0,          // the replay on the big cores, the game's main thread wherever the scheduler leaves it
    MainBig = 1,       // the main thread on the big cores too
    KeeperFloats = 2,  // and the big cluster's clock keeper on any of its cores, not always the first
    KeeperLittle = 3,  // and no keeper on the big cluster
    Boost = 4,         // as MainBig, and the two threads ahead of the game's others (nice -10)
};
constexpr int kSchedModes = 5;

}  // namespace nx
