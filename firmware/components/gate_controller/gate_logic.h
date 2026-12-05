#pragma once
// Pure C++ gate state machine (sliding gate, single motor). No ESPHome/Arduino dependencies.
#include <cstdint>

namespace gate_fsm {

enum class PhotoMode : uint8_t { IGNORE, BLOCK, REVERSE };
// PEDESTRIAN_OPEN: a pedestrian opening ran its time and stopped with no limit active.
enum class State : uint8_t { UNKNOWN, CLOSED, OPEN, OPENING, CLOSING, STOPPED, PEDESTRIAN_OPEN };
enum class Dir : uint8_t { NONE, OPEN, CLOSE };
enum class Cmd : uint8_t { OPEN, CLOSE, STOP, TOGGLE, PEDESTRIAN, AUX, TOGGLE_REVERSE };
// MANUAL: AUX is a free output (Cmd::AUX toggles it). COURTESY: on at every command, off aux_hold_ms after the last.
// LOCK: pulse of aux_pulse_ms when an opening starts.
enum class AuxMode : uint8_t { MANUAL, COURTESY, LOCK };
// OPEN_ONLY: auto-close only from fully open. ALWAYS: also from STOPPED (not after a travel timeout).
// Never from PEDESTRIAN_OPEN, which has its own timer.
enum class AutoCloseScope : uint8_t { OPEN_ONLY, ALWAYS };
// Things worth telling the user; collected by take_events().
enum Event : uint8_t { EV_TIMEOUT = 1, EV_PHOTO_BLOCK = 2, EV_PHOTO_REVERSE = 4 };
enum class Phase : uint8_t {
  IDLE,
  PREFLASH,    // lamp on, relays untouched
  DIR_WAIT,    // waiting for L and N to have been open >= off_before_dir_ms, then DIR is set
  DIR_SETTLE,  // DIR moved, waiting dir_to_l_ms before closing L
  START_L,     // L closed, N still open, waiting l_to_n_ms
  RUNNING,     // L and N closed
  STOP_N,      // N opened, waiting l_to_n_ms before opening L
};

struct Config {
  uint32_t off_before_dir_ms = 2000;  // L and N must be open this long before DIR may move
  uint32_t dir_to_l_ms = 50;         // DIR contact settling before L closes (no load)
  uint32_t l_to_n_ms = 50;
  uint32_t preflash_ms = 3000;
  uint32_t open_ms = 25000;
  uint32_t close_ms = 25000;
  uint32_t travel_margin_ms = 3000;
  uint32_t auto_close_ms = 0;  // 0 = disabled
  AutoCloseScope auto_close_scope = AutoCloseScope::OPEN_ONLY;
  uint32_t pedestrian_ms = 6000;        // partial opening: motor-on time
  uint32_t pedestrian_close_ms = 0;     // re-close delay after a pedestrian opening, 0 = disabled
  AuxMode aux_mode = AuxMode::MANUAL;
  uint32_t aux_hold_ms = 120000;
  uint32_t aux_pulse_ms = 1000;
  // Reaction per photocell (index 0 = P1, 1 = P2) and direction of travel.
  PhotoMode photo_closing[2] = {PhotoMode::REVERSE, PhotoMode::REVERSE};
  PhotoMode photo_opening[2] = {PhotoMode::BLOCK, PhotoMode::BLOCK};
};

struct Inputs {
  bool photo1 = false;  // true = beam interrupted
  bool photo2 = false;
  bool limit_open = false;  // true = limit reached
  bool limit_close = false;

  bool photo(int cell) const { return cell == 0 ? photo1 : photo2; }
};

struct Outputs {
  bool pwr = false;       // L enable relay
  bool dir_open = false;  // DIR relay: true = opening direction
  bool n = false;         // neutral relay (the only one that switches under load)
  bool lamp = false;
  bool aux = false;
};

class GateLogic {
 public:
  explicit GateLogic(uint32_t now_ms, Config cfg = {}) : cfg_(cfg), last_off_(now_ms) {}

  void set_config(const Config &cfg);
  void command(Cmd cmd, uint32_t now_ms, const Inputs &in);
  void tick(uint32_t now_ms, const Inputs &in);

  const Outputs &outputs() const { return out_; }
  State state() const { return state_; }
  Phase phase() const { return phase_; }
  bool timeout_fault() const { return timeout_fault_; }
  // Events since the last call (bitmask of Event).
  uint8_t take_events() {
    const uint8_t e = events_;
    events_ = 0;
    return e;
  }

 private:
  PhotoMode photo_mode(int cell, Dir d) const {
    return d == Dir::CLOSE ? cfg_.photo_closing[cell] : cfg_.photo_opening[cell];
  }
  // True when an interrupted photocell is configured to react while closing.
  bool close_blocked(const Inputs &in) const {
    for (int i = 0; i < 2; i++)
      if (in.photo(i) && cfg_.photo_closing[i] != PhotoMode::IGNORE) return true;
    return false;
  }
  void request_move(Dir d, uint32_t now, const Inputs &in);
  void begin_stop(State next, uint32_t now);
  void finish_stop(uint32_t now);
  void start_preflash(uint32_t now);
  void update_idle_state(uint32_t now, const Inputs &in);
  void pulse_aux(uint32_t now, uint32_t ms);

  Config cfg_;
  Outputs out_;
  State state_ = State::UNKNOWN;
  Phase phase_ = Phase::IDLE;
  Dir dir_ = Dir::NONE;       // current/target direction
  Dir last_dir_ = Dir::NONE;  // last direction actually driven
  Dir pending_ = Dir::NONE;   // move to start once the motor is fully stopped
  State stop_state_ = State::STOPPED;
  uint32_t phase_start_ = 0;
  uint32_t last_off_;  // when L and N were last both open (boot counts as "just opened")
  uint32_t auto_close_at_ = 0;
  bool auto_close_armed_ = false;
  bool timeout_fault_ = false;
  bool prev_photo_[2] = {false, false};
  uint8_t events_ = 0;
  bool pedestrian_ = false;       // current opening stops after pedestrian_ms
  bool ped_done_ = false;         // pedestrian stop in progress: arm re-close when it ends
  bool ped_close_armed_ = false;
  bool ped_locked_ = false;  // pedestrian ran: needs a new closed-limit edge before the next one
  bool prev_limit_close_ = false;
  uint32_t ped_close_at_ = 0;
  bool aux_manual_ = false;       // MANUAL mode toggle
  bool aux_timed_ = false;        // COURTESY / LOCK output
  uint32_t aux_until_ = 0;
};

}  // namespace gate_fsm
