#pragma once

#ifdef USE_BUTTON
#include "esphome/components/button/button.h"
#include "esphome/core/log.h"

#include "gate_controller.h"

namespace esphome::gate_controller {

// Triggers a gate command from Home Assistant (follows the same state-machine rules as B1/RF/Telegram).
class GateCommandButton : public button::Button, public Component {
 public:
  void set_parent(GateController *p) { this->parent_ = p; }
  void set_command(gate_fsm::Cmd cmd) { this->cmd_ = cmd; }
  void dump_config() override {
    static const char *const TAG = "gate_button";
    LOG_BUTTON("", "Gate Command Button", this);
  }

 protected:
  void press_action() override {
    if (this->parent_ != nullptr) this->parent_->command(this->cmd_);
  }

  GateController *parent_{nullptr};
  gate_fsm::Cmd cmd_{gate_fsm::Cmd::PEDESTRIAN};
};

}  // namespace esphome::gate_controller
#endif
