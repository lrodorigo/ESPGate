#pragma once

#ifdef USE_SWITCH
#include "esphome/components/switch/switch.h"
#include "esphome/core/log.h"

#include "gate_controller.h"

namespace esphome::gate_controller {

// AUX relay as a switch (e.g. for Home Assistant). Only acts when the AUX function is "manual".
class GateAuxSwitch : public switch_::Switch, public Component {
 public:
  void set_parent(GateController *p) { this->parent_ = p; }

  // Mirrors the relay, so changes made by a button or RF input show up too.
  void loop() override {
    const bool on = this->parent_->aux_active();
    if (!this->published_ || on != this->state) {
      this->published_ = true;
      this->publish_state(on);
    }
  }

 protected:
  void write_state(bool state) override {
    const auto &s = this->parent_->settings();
    if (s.aux_mode != gate_fsm::AuxMode::MANUAL || s.leaves != 1) {
      ESP_LOGW("gate_aux_switch", "AUX is not manual (or 2 leaves): ignored");
      this->publish_state(this->parent_->aux_active());
      return;
    }
    if (state != this->parent_->aux_active()) this->parent_->command(gate_fsm::Cmd::AUX);
  }

  GateController *parent_{nullptr};
  bool published_{false};
};

}  // namespace esphome::gate_controller
#endif
