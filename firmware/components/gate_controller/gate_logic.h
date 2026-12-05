#pragma once
// Pure C++ gate state machine (1 or 2 leaves, shared L and DIR, one neutral per leaf). No ESPHome/Arduino dependencies.
#include <cstdint>

namespace gate_fsm {

// WAIT: stop, then open once the beam has been clear for kPhotoClearMs. While opening this is "pause and resume";
// while closing it is "reverse once the beam is clear" (a swing leaf does not reopen onto the obstacle).
enum class PhotoMode : uint8_t { IGNORE, BLOCK, REVERSE, WAIT };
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
// How the two limit inputs are used with 2 leaves (1 leaf always uses them as open / close limits).
// NONE: no limits, every leaf runs for its (estimated) travel time and the end state is declared by time.
// SHARED: open / close limits common to both leaves (NC contacts in parallel: active when all leaves are there);
//         each leaf stops at its time + margin, the limit stops everything and gives the end state.
// PER_LEAF: one end-of-travel contact per leaf (leaf_end1 / leaf_end2), same contact for both directions.
enum class LimitMode : uint8_t { NONE, SHARED, PER_LEAF };
// Things worth telling the user; collected by take_events().
enum Event : uint8_t { EV_TIMEOUT = 1, EV_PHOTO_BLOCK = 2, EV_PHOTO_REVERSE = 4, EV_PHOTO_WAIT = 8 };
enum class Phase : uint8_t {
  IDLE,
  PREFLASH,    // lamp on, relays untouched
  DIR_WAIT,    // waiting for L and N to have been open >= off_before_dir_ms, then DIR is set
  DIR_SETTLE,  // DIR moved, waiting dir_to_l_ms before closing L
  START_L,     // L closed, N still open, waiting l_to_n_ms
  RUNNING,     // L and N closed
  STOP_N,      // N opened, waiting l_to_n_ms before opening L
};

// Leaf position estimate, 0 = closed, kPosFull = open (2 leaves only).
constexpr int32_t kPosFull = 10000;
// PER_LEAF, position unknown: an end contact still active after this long means the leaf was already there.
constexpr uint32_t kLeafReleaseMs = 3000;
// PhotoMode::WAIT: the beam must stay clear this long before the gate opens again.
constexpr uint32_t kPhotoClearMs = 1000;

struct Config {
  uint32_t off_before_dir_ms = 2000;  // L and N must be open this long before DIR may move
  uint32_t dir_to_l_ms = 50;         // DIR contact settling before L closes (no load)
  uint32_t l_to_n_ms = 50;
  uint32_t preflash_ms = 3000;
  uint32_t open_ms = 25000;
  uint32_t close_ms = 25000;
  uint32_t travel_margin_ms = 3000;
  uint8_t leaves = 1;
  LimitMode limit_mode = LimitMode::NONE;  // 2 leaves only
  uint32_t open2_ms = 25000;  // leaf 2 travel times (open_ms / close_ms are leaf 1)
  uint32_t close2_ms = 25000;
  uint32_t delay_open_ms = 3000;   // opening: leaf 1 first, leaf 2 this much later
  uint32_t delay_close_ms = 2000;  // closing: leaf 2 first, leaf 1 this much later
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
  bool leaf_end1 = false;  // LimitMode::PER_LEAF: leaf at an end of travel
  bool leaf_end2 = false;

  bool photo(int cell) const { return cell == 0 ? photo1 : photo2; }
  bool leaf_end(int leaf) const { return leaf == 0 ? leaf_end1 : leaf_end2; }
};

struct Outputs {
  bool pwr = false;       // L enable relay
  bool dir_open = false;  // DIR relay: true = opening direction
  bool n = false;         // neutral relay of leaf 1 (the neutrals are the only relays that switch under load)
  bool n2 = false;        // neutral relay of leaf 2 (the AUX relay, with AUX COM wired to N)
  bool lamp = false;
  bool aux = false;       // AUX function, 1 leaf only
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
  // Stopped by a WAIT photocell: opens by itself once the beam is clear (state stays OPENING).
  bool photo_waiting() const { return photo_wait_; }
  // 2 leaves: estimated position (0 = closed, kPosFull = open), and whether it is known.
  int32_t leaf_pos(int leaf) const { return pos_[leaf]; }
  bool leaf_pos_known(int leaf) const { return pos_known_[leaf]; }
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
  struct Leaf {
    bool run = false;  // part of the current movement and not finished
    bool on = false;   // neutral closed
    bool released = false;  // PER_LEAF: end contact seen inactive since the leaf started
    bool timed_out = false;
    uint32_t start_after = 0;  // from run_start_
    uint32_t budget = 0;       // max time with the neutral closed
    uint32_t on_at = 0;
  };
  bool two() const { return cfg_.leaves == 2; }
  // The open / close limit inputs decide arrival and idle state (1 leaf, or 2 leaves SHARED).
  bool uses_limits() const { return !two() || cfg_.limit_mode == LimitMode::SHARED; }
  uint32_t travel_ms(int leaf, Dir d) const;
  uint32_t remaining_ms(int leaf, Dir d) const;
  bool leaf_at(int leaf, Dir d, const Inputs &in) const;
  bool at_end(Dir d, const Inputs &in) const;
  void set_n(int leaf, bool on) { (leaf == 0 ? out_.n : out_.n2) = on; }
  void plan_leaf(int leaf, uint32_t start_after, const Inputs &in);
  void plan_run(uint32_t now, const Inputs &in);
  void stop_leaf(int leaf, uint32_t now, bool arrived, bool timeout);
  void run_leaves(uint32_t now, const Inputs &in);
  void forget_positions();
  // Reaction strength when several cells hit: BLOCK < REVERSE < WAIT (waiting never moves onto the obstacle).
  static uint8_t photo_rank(PhotoMode m) {
    return m == PhotoMode::WAIT ? 3 : m == PhotoMode::REVERSE ? 2 : m == PhotoMode::BLOCK ? 1 : 0;
  }
  void update_photo_wait(uint32_t now, const Inputs &in);
  void cancel_photo_wait();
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
  uint32_t ped_ran_ms_ = 0;       // pedestrian motor time before a photocell pause
  bool ped_done_ = false;         // pedestrian stop in progress: arm re-close when it ends
  bool ped_close_armed_ = false;
  bool ped_locked_ = false;  // pedestrian ran: needs a new closed-limit edge before the next one
  bool prev_closed_ = false;  // closed limit (or CLOSED state without limits), for the pedestrian re-arm
  uint32_t ped_close_at_ = 0;
  bool aux_manual_ = false;       // MANUAL mode toggle
  bool aux_timed_ = false;        // COURTESY / LOCK output
  uint32_t aux_until_ = 0;
  bool photo_wait_ = false;  // stopped by a WAIT photocell, will open when the beam clears
  bool wait_ped_ = false;    // ... resuming a pedestrian opening
  uint8_t wait_mask_ = 0;    // cells that caused the wait (bit per cell)
  bool wait_clear_ = false;
  uint32_t wait_clear_since_ = 0;
  Leaf leaf_[2];
  uint32_t run_start_ = 0;  // when the first neutral was allowed to close
  int32_t pos_[2] = {0, 0};
  bool pos_known_[2] = {false, false};
};

}  // namespace gate_fsm
