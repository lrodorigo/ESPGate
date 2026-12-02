#include "gate_controller.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::gate_controller {

static const char *const TAG = "gate_controller";

cover::CoverTraits GateController::get_traits() {
  cover::CoverTraits traits;
  traits.set_is_assumed_state(true);
  traits.set_supports_position(false);
  traits.set_supports_stop(true);
  traits.set_supports_toggle(true);
  return traits;
}

void GateController::set_button(binary_sensor::BinarySensor *s) {
  s->add_on_state_callback([this](bool pressed) {
    if (pressed && this->logic_ != nullptr) this->logic_->command(gate_fsm::Cmd::TOGGLE, millis(), this->read_inputs_());
  });
}

gate_fsm::Inputs GateController::read_inputs_() const {
  gate_fsm::Inputs in;
  in.photo1 = this->photo1_ != nullptr && this->photo1_->state;
  in.photo2 = this->photo2_ != nullptr && this->photo2_->state;
  in.limit_open = this->limit_open_ != nullptr && this->limit_open_->state;
  in.limit_close = this->limit_close_ != nullptr && this->limit_close_->state;
  return in;
}

void GateController::apply_outputs_(bool force) {
  const gate_fsm::Outputs &o = this->logic_->outputs();
  // Order matters when several relays change in the same tick: N opens first, N closes last.
  if (force || o.n != this->applied_.n) {
    if (!o.n) this->n_->set_state(false);
  }
  if (force || o.pwr != this->applied_.pwr) this->pwr_->set_state(o.pwr);
  if (force || o.dir_open != this->applied_.dir_open) this->dir_->set_state(o.dir_open);
  if (force || o.n != this->applied_.n) {
    if (o.n) this->n_->set_state(true);
  }
  if (o.lamp && !this->applied_.lamp) this->lamp_on_since_ = millis();
  this->applied_ = o;
  this->apply_lamp_(force);
}

void GateController::apply_lamp_(bool force) {
  if (this->lamp_ == nullptr) return;
  bool level = this->applied_.lamp;
  if (level && this->lamp_blink_ms_ > 0) level = ((millis() - this->lamp_on_since_) / this->lamp_blink_ms_) % 2 == 0;
  if (force || level != this->lamp_level_) this->lamp_->set_state(level);
  this->lamp_level_ = level;
}

void GateController::setup() {
  this->logic_ = new gate_fsm::GateLogic(millis(), this->cfg_);  // NOLINT
  this->apply_outputs_(true);  // safe state: everything off
}

void GateController::loop() {
  const gate_fsm::Inputs in = this->read_inputs_();
  this->logic_->tick(millis(), in);
  this->apply_outputs_(false);
  this->publish_();
}

void GateController::publish_() {
  const gate_fsm::State st = this->logic_->state();
  const gate_fsm::Phase ph = this->logic_->phase();
  if (this->published_once_ && st == this->published_state_ && ph == this->published_phase_) return;
  if (st != this->published_state_ || !this->published_once_) ESP_LOGI(TAG, "state=%d phase=%d", (int) st, (int) ph);
  this->published_state_ = st;
  this->published_phase_ = ph;
  this->published_once_ = true;

  switch (st) {
    case gate_fsm::State::OPEN:
      this->position = cover::COVER_OPEN;
      this->current_operation = cover::COVER_OPERATION_IDLE;
      break;
    case gate_fsm::State::CLOSED:
      this->position = cover::COVER_CLOSED;
      this->current_operation = cover::COVER_OPERATION_IDLE;
      break;
    case gate_fsm::State::OPENING:
      this->position = 0.5f;
      this->current_operation = cover::COVER_OPERATION_OPENING;
      break;
    case gate_fsm::State::CLOSING:
      this->position = 0.5f;
      this->current_operation = cover::COVER_OPERATION_CLOSING;
      break;
    default:
      this->position = 0.5f;
      this->current_operation = cover::COVER_OPERATION_IDLE;
      break;
  }
  this->publish_state(false);
}

void GateController::control(const cover::CoverCall &call) {
  if (this->logic_ == nullptr) return;
  const gate_fsm::Inputs in = this->read_inputs_();
  if (call.get_stop()) {
    this->logic_->command(gate_fsm::Cmd::STOP, millis(), in);
  } else if (call.get_toggle().has_value()) {
    this->logic_->command(gate_fsm::Cmd::TOGGLE, millis(), in);
  } else if (call.get_position().has_value()) {
    const float p = *call.get_position();
    this->logic_->command(p >= 0.5f ? gate_fsm::Cmd::OPEN : gate_fsm::Cmd::CLOSE, millis(), in);
  }
}

void GateController::dump_config() {
  LOG_COVER("", "Gate Controller", this);
  ESP_LOGCONFIG(TAG,
                "  Open/close duration: %u/%u ms, pre-flash: %u ms, auto-close: %u ms\n"
                "  Off before DIR: %u ms, DIR->L delay: %u ms, L->N delay: %u ms, lamp blink: %u ms",
                (unsigned) this->cfg_.open_ms, (unsigned) this->cfg_.close_ms, (unsigned) this->cfg_.preflash_ms,
                (unsigned) this->cfg_.auto_close_ms, (unsigned) this->cfg_.off_before_dir_ms,
                (unsigned) this->cfg_.dir_to_l_ms, (unsigned) this->cfg_.l_to_n_ms, (unsigned) this->lamp_blink_ms_);
}

}  // namespace esphome::gate_controller
