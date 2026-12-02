#pragma once
// Pure C++ gate state machine (sliding gate, single motor). No ESPHome/Arduino dependencies.
#include <cstdint>

namespace gate_fsm {

enum class PhotoMode : uint8_t { IGNORE, BLOCK, REVERSE };
enum class State : uint8_t { UNKNOWN, CLOSED, OPEN, OPENING, CLOSING, STOPPED };
enum class Dir : uint8_t { NONE, OPEN, CLOSE };
enum class Cmd : uint8_t { OPEN, CLOSE, STOP, TOGGLE };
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
  uint32_t off_before_dir_ms = 500;  // L and N must be open this long before DIR may move
  uint32_t dir_to_l_ms = 50;         // DIR contact settling before L closes (no load)
  uint32_t l_to_n_ms = 50;
  uint32_t preflash_ms = 3000;
  uint32_t open_ms = 25000;
  uint32_t close_ms = 25000;
  uint32_t travel_margin_ms = 3000;
  uint32_t auto_close_ms = 0;  // 0 = disabled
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
};

class GateLogic {
 public:
  explicit GateLogic(uint32_t now_ms, Config cfg = {}) : cfg_(cfg), last_off_(now_ms) {}

  void set_config(const Config &cfg) { cfg_ = cfg; }
  void command(Cmd cmd, uint32_t now_ms, const Inputs &in);
  void tick(uint32_t now_ms, const Inputs &in);

  const Outputs &outputs() const { return out_; }
  State state() const { return state_; }
  Phase phase() const { return phase_; }
  bool timeout_fault() const { return timeout_fault_; }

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
};

}  // namespace gate_fsm
