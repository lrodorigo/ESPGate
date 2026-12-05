#include "gate_logic.h"

namespace gate_fsm {

static inline uint32_t elapsed(uint32_t now, uint32_t since) { return now - since; }

void GateLogic::set_config(const Config &cfg) {
  cfg_ = cfg;
  if (cfg_.aux_mode == AuxMode::MANUAL) {
    aux_timed_ = false;
  } else {
    aux_manual_ = false;
  }
  out_.aux = aux_manual_ || aux_timed_;
}

void GateLogic::pulse_aux(uint32_t now, uint32_t ms) {
  aux_timed_ = true;
  aux_until_ = now + ms;
}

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
  if (d == Dir::OPEN && in.limit_open) return;
  if (d == Dir::CLOSE && in.limit_close) return;
  if (phase_ == Phase::IDLE) {
    dir_ = d;
    start_preflash(now);
    return;
  }
  if (d == dir_ && pending_ == Dir::NONE) return;  // already going that way
  // Moving (or about to) the other way: stop first, then restart from preflash.
  pending_ = d;
  if (phase_ != Phase::STOP_N) begin_stop(State::STOPPED, now);
}

void GateLogic::begin_stop(State next, uint32_t now) {
  stop_state_ = next;
  auto_close_armed_ = false;
  switch (phase_) {
    case Phase::RUNNING:
      out_.n = false;  // neutral opens first: it takes the arc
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
  out_.pwr = false;
  last_off_ = now;
  phase_ = Phase::IDLE;
  state_ = stop_state_;
  pedestrian_ = false;
  const bool ped_done = ped_done_;
  ped_done_ = false;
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

void GateLogic::command(Cmd cmd, uint32_t now, const Inputs &in) {
  auto_close_armed_ = false;
  ped_close_armed_ = false;
  if (cfg_.aux_mode == AuxMode::COURTESY) pulse_aux(now, cfg_.aux_hold_ms);
  const bool moving = phase_ != Phase::IDLE;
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
        request_move(Dir::OPEN, now, in);
        pedestrian_ = phase_ != Phase::IDLE;
      }
      break;
    case Cmd::AUX:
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
          const Dir target = (pending_ != Dir::NONE ? pending_ : dir_) == Dir::OPEN ? Dir::CLOSE : Dir::OPEN;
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
  if (in.limit_open && !in.limit_close) {
    state_ = State::OPEN;
  } else if (in.limit_close && !in.limit_open) {
    state_ = State::CLOSED;
  } else if (state_ == State::OPEN || state_ == State::CLOSED || state_ == State::UNKNOWN) {
    state_ = in.limit_open && in.limit_close ? State::UNKNOWN : State::STOPPED;
  }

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

  const bool can_auto_close =
      state_ == State::OPEN ||
      (cfg_.auto_close_scope == AutoCloseScope::ALWAYS && state_ == State::STOPPED && !timeout_fault_);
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
  if (in.limit_close && !prev_limit_close_) ped_locked_ = false;
  prev_limit_close_ = in.limit_close;
  if (aux_timed_ && static_cast<int32_t>(now - aux_until_) >= 0) aux_timed_ = false;
  out_.aux = aux_manual_ || aux_timed_;

  // Photocells. Closing reacts to the level; opening only to a new interruption, so a reversal
  // away from a beam that is still busy is not immediately blocked again.
  // When several photocells hit, the strongest reaction wins (REVERSE > BLOCK).
  PhotoMode action = PhotoMode::IGNORE;
  const bool tracking = phase_ != Phase::IDLE && phase_ != Phase::STOP_N && pending_ == Dir::NONE && dir_ != Dir::NONE;
  for (int i = 0; i < 2; i++) {
    const bool on = in.photo(i);
    const bool rising = on && !prev_photo_[i];
    prev_photo_[i] = on;
    if (!tracking || !on || !(rising || dir_ == Dir::CLOSE)) continue;
    PhotoMode m = photo_mode(i, dir_);
    if (m == PhotoMode::REVERSE && dir_ == Dir::OPEN) m = PhotoMode::BLOCK;  // never reverse into a closing
    if (static_cast<uint8_t>(m) > static_cast<uint8_t>(action)) action = m;
  }
  if (action == PhotoMode::REVERSE) {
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
      // Interlock: DIR may move only with L and N open for at least off_before_dir_ms.
      if (!out_.pwr && !out_.n && elapsed(now, last_off_) >= cfg_.off_before_dir_ms) {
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
        out_.n = true;  // neutral closes last
        phase_ = Phase::RUNNING;
        phase_start_ = now;
        last_dir_ = dir_;
        if (pedestrian_) ped_locked_ = true;
      }
      break;

    case Phase::RUNNING: {
      const bool opening = dir_ == Dir::OPEN;
      if (opening ? in.limit_open : in.limit_close) {
        begin_stop(opening ? State::OPEN : State::CLOSED, now);
      } else if (pedestrian_ && opening && elapsed(now, phase_start_) >= cfg_.pedestrian_ms) {
        ped_done_ = true;
        begin_stop(State::PEDESTRIAN_OPEN, now);
      } else if (elapsed(now, phase_start_) >= (opening ? cfg_.open_ms : cfg_.close_ms) + cfg_.travel_margin_ms) {
        timeout_fault_ = true;
        events_ |= EV_TIMEOUT;
        begin_stop(State::STOPPED, now);
      }
      break;
    }

    case Phase::STOP_N:
      if (elapsed(now, phase_start_) >= cfg_.l_to_n_ms) finish_stop(now);
      break;
  }
}

}  // namespace gate_fsm
