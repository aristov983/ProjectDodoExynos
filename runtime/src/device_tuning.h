// Exynos devices (docs/ANDROID.md, "Exynos"): which chip this is, and the measuring that picks how the frame is replayed
// and how its threads run. No OS or Vulkan calls here: tests/device_tuning_test.cpp.
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace nx {

// From ro.soc.model, ro.board.platform and ro.hardware: Samsung names its chips s5eNNNN (exynosNNNN before 2020).
enum class Exynos { No, Other, E1380 };
inline Exynos exynos_chip(const std::string& soc, const std::string& board, const std::string& hardware) {
    Exynos found = Exynos::No;
    for (std::string s : {soc, board, hardware}) {
        for (char& c : s) c = c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
        if (s.find("s5e8835") != std::string::npos) return Exynos::E1380;
        if (s.rfind("s5e", 0) == 0 || s.find("exynos") != std::string::npos) found = Exynos::Other;
    }
    return found;
}

// How the replay runs (nvn_replay_mode.cpp).
enum class ReplayMode : int {
    Base = 0,       // a full barrier between passes, a submit cut every 150 draws
    Narrow = 1,     // a pass's end does not hold back the next one's vertex work (nvn_draw.cpp, narrow_pass_barrier)
    NarrowBig = 2,  // and the submit is cut every 600 draws: fewer kernel calls, fewer passes cut in two
};
constexpr int kReplayModes = 3;

// Tries the modes in turn in short blocks while the player is in a heavy scene, and keeps the fastest. Blocks are
// interleaved and compared round by round, so walking somewhere else or warming up does not favour one of them. The
// first mode is the one the others are measured against, and the one kept when none is clearly faster.
class ModeTuner {
public:
    static constexpr int kSkip = 12, kBlock = 60, kRounds = 5;
    explicit ModeTuner(int modes, uint64_t heavy_draws = 1200) : heavy_(heavy_draws), modes_(modes), rounds_(size_t(modes)), ratio_(size_t(modes)) {
        round_.resize(size_t(modes));
    }
    bool done() const { return done_; }
    int mode() const { return done_ ? best_ : started_ ? current() : 0; }
    double ratio(int m) const { return ratio_[size_t(m)]; }  // the mode's frame time over the first one's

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
        const double time = median(block_);
        seen_ = 0, block_.clear();
        if (current() == 0 && time <= double(period_ns) * 1.05) {  // on time already: nothing to learn in this scene
            at_ = 0;
            return;
        }
        round_[size_t(current())] = time;
        if (++at_ < modes_) return;
        at_ = 0;
        for (int m = 0; m < modes_; m++) rounds_[size_t(m)].push_back(round_[size_t(m)] / round_[0]);
        if (++n_ < kRounds) return;
        for (int m = 0; m < modes_; m++) ratio_[size_t(m)] = median(rounds_[size_t(m)]);
        for (int m = 1; m < modes_; m++)  // 3% at least: less is noise
            if (ratio_[size_t(m)] < 0.97 && ratio_[size_t(m)] < ratio_[size_t(best_)]) best_ = m;
        done_ = true;
    }

private:
    int current() const { return (at_ + n_) % modes_; }  // another one first each round
    static double median(std::vector<double> v) {
        std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
        return v[v.size() / 2];
    }
    uint64_t heavy_;
    int modes_;
    std::vector<double> block_, round_;
    std::vector<std::vector<double>> rounds_;
    std::vector<double> ratio_;
    int seen_ = 0, at_ = 0, n_ = 0, best_ = 0;
    bool done_ = false, started_ = false;
};

}  // namespace nx
