// How the replay runs, submit by submit (nvn_replay_mode.cpp; device_tuning.h has the modes).
#pragma once
#include <cstdint>

#include "../device_tuning.h"

namespace nx::nvn {
extern int g_replay_mode;  // of the submit being replayed: written by the replay thread only, between submits
inline bool replay_mode_narrow() { return g_replay_mode != int(ReplayMode::Base); }
void replay_mode_begin_submit();               // replay thread, before the submit's first command buffer
void replay_mode_end_submit(uint64_t draws);   // replay thread: the draws it replayed
void replay_mode_present(uint64_t now_ns, uint64_t period_ns);  // the presenting guest thread, once per game frame
void frame_set_chunk_draws(uint64_t draws);    // nvn_frames.cpp; 0: what the start chose
}  // namespace nx::nvn
