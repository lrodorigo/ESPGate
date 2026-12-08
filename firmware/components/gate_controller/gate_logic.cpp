#include "gate_logic.h"

namespace gate_fsm {

static inline uint32_t elapsed(uint32_t now, uint32_t since) { return now - since; }

void GateLogic::set_config(const Config &cfg) {
  const bool layout_changed = cfg.leaves != cfg_.leaves || cfg.limit_mode != cfg_.limit_mode;
  cfg_ = cfg;
  if (layout_changed) {
    forget_positions();
    if (phase_ == Phase::IDLE) state_ = State::UNKNOWN;  // re-derived from the new layout
  }
  if (two() || cfg_.aux_mode == AuxMode::MANUAL) aux_timed_ = false;
  if (two() || cfg_.aux_mode != AuxMode::MANUAL) aux_manual_ = false;
  out_.aux = aux_manual_ || aux_timed_;
}

void GateLogic::forget_positions() {
  pos_known_[0] = pos_known_[1] = false;
}

void GateLogic::pulse_aux(uint32_t now, uint32_t ms) {
  if (two()) return;  // AUX is the neutral of leaf 2
  aux_timed_ = true;
  aux_until_ = now + ms;
}

// ---- leaves ----

uint32_t GateLogic::travel_ms(int leaf, Dir d) const {
  if (leaf == 0) return d == Dir::OPEN ? cfg_.open_ms : cfg_.close_ms;
  return d == Dir::OPEN ? cfg_.open2_ms : cfg_.close2_ms;
}

uint32_t GateLogic::remaining_ms(int leaf, Dir d) const {
  const uint32_t full = travel_ms(leaf, d);
  if (!pos_known_[leaf]) return full;
  const int32_t left = d == Dir::OPEN ? kPosFull - pos_[leaf] : pos_[leaf];
  return static_cast<uint32_t>(static_cast<uint64_t>(full) * static_cast<uint32_t>(left) / kPosFull);
}

// 2 leaves: the leaf is known to be at the end of travel in direction d.
bool GateLogic::leaf_at(int leaf, Dir d, const Inputs &in) const {
  if (!pos_known_[leaf] || pos_[leaf] != (d == Dir::OPEN ? kPosFull : 0)) return false;
  return cfg_.limit_mode != LimitMode::PER_LEAF || in.leaf_end(leaf);
}

// Nothing to do: the gate is already at the end of travel in direction d.
bool GateLogic::at_end(Dir d, const Inputs &in) const {
  if (uses_limits()) return d == Dir::OPEN ? in.limit_open : in.limit_close;
  return leaf_at(0, d, in) && leaf_at(1, d, in);
}

void GateLogic::plan_leaf(int leaf, uint32_t start_after, const Inputs &in) {
  Leaf &l = leaf_[leaf];
  l = Leaf{};
  if (two() && leaf_at(leaf, dir_, in)) return;  // already there
  const uint32_t full = travel_ms(leaf, dir_);
  l.run = true;
  l.start_after = start_after;
  if (!two()) {
    l.budget = full + cfg_.travel_margin_ms;  // 1 leaf: timeout, the limit ends the run
  } else if (cfg_.limit_mode == LimitMode::NONE) {
    // The time is the travel. From a known mid position add the margin to absorb the estimate error.
    const uint32_t rem = remaining_ms(leaf, dir_) + cfg_.travel_margin_ms;
    l.budget = pos_known_[leaf] && rem < full ? rem : full;
  } else {
    l.budget = remaining_ms(leaf, dir_) + cfg_.travel_margin_ms;  // timeout, a limit ends the run
  }
}

// Called when the first neutral may close. Opening: leaf 1 leads; closing: leaf 2 leads.
// The other leaf waits its delay, unless the leading one has nothing to do.
void GateLogic::plan_run(uint32_t now, const Inputs &in) {
  run_start_ = now;
  plan_leaf(0, 0, in);
  leaf_[1] = Leaf{};
  if (two() && !pedestrian_) plan_leaf(1, 0, in);  // pedestrian: leaf 1 only
  const int lead = dir_ == Dir::OPEN ? 0 : 1;
  if (leaf_[lead].run && leaf_[1 - lead].run)
    leaf_[1 - lead].start_after = dir_ == Dir::OPEN ? cfg_.delay_open_ms : cfg_.delay_close_ms;
}

// Opens the leaf's neutral and updates its position estimate.
void GateLogic::stop_leaf(int leaf, uint32_t now, bool arrived, bool timeout) {
  Leaf &l = leaf_[leaf];
  const bool was_on = l.on;
  l.run = false;
  l.on = false;
  l.timed_out = timeout;
  set_n(leaf, false);
  if (!two()) return;
  if (arrived) {
    pos_[leaf] = dir_ == Dir::OPEN ? kPosFull : 0;
    pos_known_[leaf] = true;
  } else if (timeout) {
    pos_known_[leaf] = false;  // the end was not seen: next run uses the full time
  } else if (was_on && pos_known_[leaf]) {
    const uint32_t full = travel_ms(leaf, dir_);
    const int64_t moved = full == 0 ? kPosFull : static_cast<int64_t>(elapsed(now, l.on_at)) * kPosFull / full;
    int64_t p = pos_[leaf] + (dir_ == Dir::OPEN ? moved : -moved);
    pos_[leaf] = static_cast<int32_t>(p < 0 ? 0 : (p > kPosFull ? kPosFull : p));
  }
}

// RUNNING: start the leaves on schedule, stop each one at its end, end the movement when none is left.
void GateLogic::run_leaves(uint32_t now, const Inputs &in) {
  bool any = false;
  for (int i = 0; i < 2; i++) {
    Leaf &l = leaf_[i];
    if (!l.run) continue;
    if (!l.on) {
      if (elapsed(now, run_start_) >= l.start_after) {
        l.on = true;  // neutral closes last (L is already closed)
        l.on_at = now;
        l.released = !in.leaf_end(i);
        set_n(i, true);
      }
      any = true;
      continue;
    }
    const uint32_t t = elapsed(now, l.on_at);
    bool arrived = false;
    if (two() && cfg_.limit_mode == LimitMode::PER_LEAF) {
      if (!in.leaf_end(i)) {
        l.released = true;
      } else if (l.released || (!pos_known_[i] && t >= kLeafReleaseMs)) {
        arrived = true;  // reached the end, or never left it because it was already there
      }
    }
    if (arrived) {
      stop_leaf(i, now, true, false);
    } else if (t >= l.budget) {
      const bool by_time = two() && cfg_.limit_mode == LimitMode::NONE;
      stop_leaf(i, now, by_time, !by_time);
    } else {
      any = true;
    }
  }
  if (any) return;
  // Every leaf is done: arrival when none timed out (SHARED never arrives by time).
  const bool timeout = leaf_[0].timed_out || leaf_[1].timed_out;
  if (timeout) {
    timeout_fault_ = true;
    events_ |= EV_TIMEOUT;
  }
  begin_stop(timeout ? State::STOPPED : (dir_ == Dir::OPEN ? State::OPEN : State::CLOSED), now);
}

// ---- movement ----

void GateLogic::start_preflash(uint32_t now) {
  phase_ = Phase::PREFLASH;
  phase_start_ = now;
  out_.lamp = true;
  state_ = dir_ == Dir::OPEN ? State::OPENING : State::CLOSING;
  auto_close_armed_ = false;
  timeout_fault_ = false;
  if (cfg_.aux_mode == AuxMode::LOCK && dir_ == Dir::OPEN) pulse_aux(now, cfg_.aux_pulse_ms);
}

void GateLogic::request_move(Dir d, uint32_t now, const Inputs &in) {
  if (d == Dir::CLOSE && close_blocked(in)) return;
  if (at_end(d, in)) return;
  if (phase_ == Phase::IDLE) {
    dir_ = d;
    start_preflash(now);
    return;
  }
  if (d == dir_ && pending_ == Dir::NONE) {  // already going that way
    // An open during a pedestrian opening goes all the way: leaf 2 joins the run.
    if (two() && phase_ == Phase::RUNNING && d == Dir::OPEN && !pedestrian_ && !leaf_[1].run && !leaf_[1].timed_out &&
        !leaf_at(1, d, in)) {
      const uint32_t since = elapsed(now, run_start_);
      plan_leaf(1, since > cfg_.delay_open_ms ? since : cfg_.delay_open_ms, in);
    }
    return;
  }
  // Moving (or about to) the other way: stop first, then restart from preflash.
  pending_ = d;
  if (phase_ != Phase::STOP_N) begin_stop(State::STOPPED, now);
}

void GateLogic::begin_stop(State next, uint32_t now) {
  stop_state_ = next;
  auto_close_armed_ = false;
  switch (phase_) {
    case Phase::RUNNING:
      if (pedestrian_ && leaf_[0].on) ped_ran_ms_ += elapsed(now, leaf_[0].on_at);
      for (int i = 0; i < 2; i++)
        if (leaf_[i].run) stop_leaf(i, now, false, false);  // neutrals open first: they take the arc
      phase_ = Phase::STOP_N;
      phase_start_ = now;
      return;
    case Phase::STOP_N:
      return;
    case Phase::START_L:
      out_.pwr = false;  // N is still open, nothing to break
      break;
    default:
      break;  // PREFLASH / DIR_WAIT / DIR_SETTLE: relays L and N are already open
  }
  finish_stop(now);
}

void GateLogic::finish_stop(uint32_t now) {
  out_.n = false;
  out_.n2 = false;
  out_.pwr = false;
  leaf_[0] = Leaf{};
  leaf_[1] = Leaf{};
  last_off_ = now;
  phase_ = Phase::IDLE;
  state_ = stop_state_;
  // Without the open / close limits a stop can still leave both leaves at a known end.
  if (state_ == State::STOPPED && !uses_limits() && pos_known_[0] && pos_known_[1] && pos_[0] == pos_[1] &&
      (pos_[0] == 0 || pos_[0] == kPosFull))
    state_ = pos_[0] == 0 ? State::CLOSED : State::OPEN;
  const bool was_ped = pedestrian_;
  pedestrian_ = false;
  const bool ped_done = ped_done_;
  ped_done_ = false;
  if (photo_wait_) {
    // Paused by a photocell: still "opening" for the user, lamp off until the restart pre-flash.
    pending_ = Dir::NONE;
    wait_ped_ = was_ped && dir_ == Dir::OPEN;
    state_ = State::OPENING;
    out_.lamp = false;
    dir_ = Dir::NONE;
    return;
  }
  if (pending_ != Dir::NONE) {
    dir_ = pending_;
    pending_ = Dir::NONE;
    start_preflash(now);  // lamp stays on
    return;
  }
  if (ped_done && cfg_.pedestrian_close_ms > 0) {
    ped_close_armed_ = true;
    ped_close_at_ = now + cfg_.pedestrian_close_ms;
  }
  out_.lamp = false;
  dir_ = Dir::NONE;
}

void GateLogic::cancel_photo_wait() {
  if (!photo_wait_) return;
  photo_wait_ = false;
  wait_ped_ = false;
  if (phase_ == Phase::IDLE) state_ = State::STOPPED;  // limits (if any) fix it on the next tick
}

// Idle, waiting for the beams that stopped the gate: open again once they have been clear for kPhotoClearMs.
void GateLogic::update_photo_wait(uint32_t now, const Inputs &in) {
  bool busy = false;
  for (int i = 0; i < 2; i++)
    if ((wait_mask_ & (1u << i)) && in.photo(i)) busy = true;
  if (busy) {
    wait_clear_ = false;
    return;
  }
  if (!wait_clear_) {
    wait_clear_ = true;
    wait_clear_since_ = now;
    return;
  }
  if (elapsed(now, wait_clear_since_) < kPhotoClearMs) return;
  const bool ped = wait_ped_;
  photo_wait_ = false;
  wait_ped_ = false;
  state_ = State::STOPPED;
  request_move(Dir::OPEN, now, in);  // refused only if already open: the state then follows the limits
  pedestrian_ = ped && phase_ != Phase::IDLE;
}

void GateLogic::command(Cmd cmd, uint32_t now, const Inputs &in) {
  auto_close_armed_ = false;
  ped_close_armed_ = false;
  if (cfg_.aux_mode == AuxMode::COURTESY) pulse_aux(now, cfg_.aux_hold_ms);
  // A gate paused by a photocell counts as moving: any command takes over from the automatic restart.
  // AUX and PEDESTRIAN (refused while moving) leave the pause alone.
  const bool waiting = photo_wait_ && cmd != Cmd::AUX && cmd != Cmd::PEDESTRIAN;
  if (waiting) cancel_photo_wait();
  const bool moving = phase_ != Phase::IDLE || waiting;
  switch (cmd) {
    case Cmd::STOP:
      pending_ = Dir::NONE;
      if (moving) begin_stop(State::STOPPED, now);
      break;
    case Cmd::OPEN:
      pedestrian_ = false;  // an open during a pedestrian opening goes all the way
      request_move(Dir::OPEN, now, in);
      break;
    case Cmd::PEDESTRIAN:
      if (!moving && state_ == State::CLOSED && !ped_locked_) {
        ped_ran_ms_ = 0;
        request_move(Dir::OPEN, now, in);
        pedestrian_ = phase_ != Phase::IDLE;
      }
      break;
    case Cmd::AUX:
      if (two()) break;  // AUX is the neutral of leaf 2
      if (cfg_.aux_mode == AuxMode::MANUAL) {
        aux_manual_ = !aux_manual_;
      } else if (cfg_.aux_mode == AuxMode::LOCK) {
        pulse_aux(now, cfg_.aux_pulse_ms);
      }
      break;
    case Cmd::CLOSE:
      request_move(Dir::CLOSE, now, in);
      break;
    case Cmd::TOGGLE:
    case Cmd::TOGGLE_REVERSE:
      if (moving) {
        if (cmd == Cmd::TOGGLE) {
          pending_ = Dir::NONE;
          begin_stop(State::STOPPED, now);
        } else {
          // Stop, wait off_before_dir_ms with L and N open, then restart the other way.
          // While paused by a photocell the gate was going to open: reversing means closing.
          const Dir cur = pending_ != Dir::NONE ? pending_ : (dir_ != Dir::NONE ? dir_ : Dir::OPEN);
          const Dir target = cur == Dir::OPEN ? Dir::CLOSE : Dir::OPEN;
          pedestrian_ = false;
          request_move(target, now, in);
          if (pending_ != target) {  // reversal refused (beam busy / limit): just stop
            pending_ = Dir::NONE;
            begin_stop(State::STOPPED, now);
          }
        }
      } else if (state_ == State::CLOSED) {
        request_move(Dir::OPEN, now, in);
      } else if (state_ == State::OPEN) {
        request_move(Dir::CLOSE, now, in);
      } else {
        // No end position known: reverse the last direction (first run: open).
        request_move(last_dir_ == Dir::OPEN ? Dir::CLOSE : Dir::OPEN, now, in);
      }
      break;
  }
}

void GateLogic::update_idle_state(uint32_t now, const Inputs &in) {
  if (photo_wait_) {
    update_photo_wait(now, in);  // no auto-close or idle state update while paused
    return;
  }
  if (uses_limits()) {
    if (in.limit_open && !in.limit_close) {
      state_ = State::OPEN;
    } else if (in.limit_close && !in.limit_open) {
      state_ = State::CLOSED;
    } else if (state_ == State::OPEN || state_ == State::CLOSED || state_ == State::UNKNOWN) {
      state_ = in.limit_open && in.limit_close ? State::UNKNOWN : State::STOPPED;
    }
    if (two() && in.limit_open != in.limit_close) {  // SHARED: both leaves are at that end
      pos_[0] = pos_[1] = in.limit_open ? kPosFull : 0;
      pos_known_[0] = pos_known_[1] = true;
    }
  } else if (cfg_.limit_mode == LimitMode::PER_LEAF) {
    // A leaf that leaves its end while idle was moved by hand.
    for (int i = 0; i < 2; i++) {
      if (in.leaf_end(i)) continue;
      if (pos_known_[i] && (pos_[i] == 0 || pos_[i] == kPosFull)) pos_known_[i] = false;
      if (state_ == State::OPEN || state_ == State::CLOSED || state_ == State::UNKNOWN) state_ = State::STOPPED;
    }
  }
  // LimitMode::NONE: no sensor, the state only changes with a movement.

  if (ped_close_armed_) {
    if (state_ != State::PEDESTRIAN_OPEN) {
      ped_close_armed_ = false;
    } else if (close_blocked(in)) {
      ped_close_at_ = now + cfg_.pedestrian_close_ms;  // beam busy: count again
    } else if (static_cast<int32_t>(now - ped_close_at_) >= 0) {
      ped_close_armed_ = false;
      request_move(Dir::CLOSE, now, in);
      return;
    }
  }

  // After a travel timeout nothing closes by itself, even if a limit later reports "open": only a command
  // (which clears the fault) moves the gate again.
  const bool can_auto_close =
      !timeout_fault_ &&
      (state_ == State::OPEN || (cfg_.auto_close_scope == AutoCloseScope::ALWAYS && state_ == State::STOPPED));
  if (cfg_.auto_close_ms == 0 || !can_auto_close) {
    auto_close_armed_ = false;
    return;
  }
  if (!auto_close_armed_ || close_blocked(in)) {
    auto_close_armed_ = true;  // (re)start counting; also restarts while the beam is busy
    auto_close_at_ = now + cfg_.auto_close_ms;
  } else if (static_cast<int32_t>(now - auto_close_at_) >= 0) {
    auto_close_armed_ = false;
    request_move(Dir::CLOSE, now, in);
  }
}

void GateLogic::tick(uint32_t now, const Inputs &in) {
  // The pedestrian opening re-arms on a new "closed": the closed limit, or the CLOSED state without limits.
  const bool closed = uses_limits() ? in.limit_close : state_ == State::CLOSED;
  if (closed && !prev_closed_) ped_locked_ = false;
  prev_closed_ = closed;
  if (aux_timed_ && static_cast<int32_t>(now - aux_until_) >= 0) aux_timed_ = false;
  out_.aux = aux_manual_ || aux_timed_;

  // Photocells. Closing reacts to the level; opening only to a new interruption, so a reversal
  // away from a beam that is still busy is not immediately blocked again.
  // When several photocells hit, the strongest reaction wins (REVERSE > BLOCK).
  PhotoMode action = PhotoMode::IGNORE;
  if (!photo_wait_) wait_mask_ = 0;
  const bool tracking = phase_ != Phase::IDLE && phase_ != Phase::STOP_N && pending_ == Dir::NONE && dir_ != Dir::NONE;
  for (int i = 0; i < 2; i++) {
    const bool on = in.photo(i);
    const bool rising = on && !prev_photo_[i];
    prev_photo_[i] = on;
    if (!tracking || !on || !(rising || dir_ == Dir::CLOSE)) continue;
    PhotoMode m = photo_mode(i, dir_);
    if (m == PhotoMode::REVERSE && dir_ == Dir::OPEN) m = PhotoMode::BLOCK;  // never reverse into a closing
    if (photo_rank(m) > photo_rank(action)) action = m;
    if (m == PhotoMode::WAIT) wait_mask_ |= 1u << i;
  }
  if (action == PhotoMode::WAIT) {
    events_ |= EV_PHOTO_WAIT;
    photo_wait_ = true;
    wait_clear_ = false;
    begin_stop(State::STOPPED, now);
  } else if (action == PhotoMode::REVERSE) {
    events_ |= EV_PHOTO_REVERSE;
    pending_ = Dir::OPEN;
    begin_stop(State::STOPPED, now);
  } else if (action == PhotoMode::BLOCK) {
    events_ |= EV_PHOTO_BLOCK;
    begin_stop(State::STOPPED, now);
  }

  switch (phase_) {
    case Phase::IDLE:
      update_idle_state(now, in);
      break;

    case Phase::PREFLASH:
      if (elapsed(now, phase_start_) >= cfg_.preflash_ms) {
        phase_ = Phase::DIR_WAIT;
        phase_start_ = now;
      }
      break;

    case Phase::DIR_WAIT:
      // Interlock: DIR may move only with L and both neutrals open for at least off_before_dir_ms.
      if (!out_.pwr && !out_.n && !out_.n2 && elapsed(now, last_off_) >= cfg_.off_before_dir_ms) {
        const bool want_open = dir_ == Dir::OPEN;
        if (out_.dir_open != want_open) {
          out_.dir_open = want_open;
          phase_ = Phase::DIR_SETTLE;
        } else {
          out_.pwr = true;
          phase_ = Phase::START_L;
        }
        phase_start_ = now;
      }
      break;

    case Phase::DIR_SETTLE:
      if (elapsed(now, phase_start_) >= cfg_.dir_to_l_ms) {
        out_.pwr = true;
        phase_ = Phase::START_L;
        phase_start_ = now;
      }
      break;

    case Phase::START_L:
      if (elapsed(now, phase_start_) >= cfg_.l_to_n_ms) {
        phase_ = Phase::RUNNING;
        phase_start_ = now;
        last_dir_ = dir_;
        if (pedestrian_) ped_locked_ = true;
        plan_run(now, in);
        run_leaves(now, in);  // the leading neutral closes now
      }
      break;

    case Phase::RUNNING: {
      const bool opening = dir_ == Dir::OPEN;
      if (uses_limits() && (opening ? in.limit_open : in.limit_close)) {
        begin_stop(opening ? State::OPEN : State::CLOSED, now);
        if (two()) {
          pos_[0] = pos_[1] = opening ? kPosFull : 0;
          pos_known_[0] = pos_known_[1] = true;
        }
      } else if (pedestrian_ && opening && leaf_[0].on &&
                 ped_ran_ms_ + elapsed(now, leaf_[0].on_at) >= cfg_.pedestrian_ms) {
        ped_done_ = true;
        begin_stop(State::PEDESTRIAN_OPEN, now);
      } else {
        run_leaves(now, in);
      }
      break;
    }

    case Phase::STOP_N:
      if (elapsed(now, phase_start_) >= cfg_.l_to_n_ms) finish_stop(now);
      break;
  }
}

}  // namespace gate_fsm
