#pragma once

#include "esphome/core/component.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/cover/cover.h"
#include "esphome/components/output/binary_output.h"

#include "gate_logic.h"

namespace esphome::gate_controller {

class GateController : public cover::Cover, public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::HARDWARE; }
  cover::CoverTraits get_traits() override;

  void set_pwr_output(output::BinaryOutput *o) { this->pwr_ = o; }
  void set_dir_output(output::BinaryOutput *o) { this->dir_ = o; }
  void set_neutral_output(output::BinaryOutput *o) { this->n_ = o; }
  void set_lamp_output(output::BinaryOutput *o) { this->lamp_ = o; }
  void set_photo1(binary_sensor::BinarySensor *s) { this->photo1_ = s; }
  void set_photo2(binary_sensor::BinarySensor *s) { this->photo2_ = s; }
  void set_limit_open(binary_sensor::BinarySensor *s) { this->limit_open_ = s; }
  void set_limit_close(binary_sensor::BinarySensor *s) { this->limit_close_ = s; }
  void set_button(binary_sensor::BinarySensor *s);
  void set_open_duration(uint32_t v) { this->cfg_.open_ms = v; }
  void set_close_duration(uint32_t v) { this->cfg_.close_ms = v; }
  void set_travel_margin(uint32_t v) { this->cfg_.travel_margin_ms = v; }
  void set_preflash(uint32_t v) { this->cfg_.preflash_ms = v; }
  void set_auto_close(uint32_t v) { this->cfg_.auto_close_ms = v; }
  void set_lamp_blink(uint32_t v) { this->lamp_blink_ms_ = v; }
  void set_off_before_dir(uint32_t v) { this->cfg_.off_before_dir_ms = v; }
  void set_dir_to_l(uint32_t v) { this->cfg_.dir_to_l_ms = v; }
  void set_l_to_n_delay(uint32_t v) { this->cfg_.l_to_n_ms = v; }
  void set_photo_mode(uint8_t cell, bool closing, uint8_t m) {
    auto mode = static_cast<gate_fsm::PhotoMode>(m);
    (closing ? this->cfg_.photo_closing : this->cfg_.photo_opening)[cell] = mode;
  }

 protected:
  void control(const cover::CoverCall &call) override;
  gate_fsm::Inputs read_inputs_() const;
  void apply_outputs_(bool force);
  void apply_lamp_(bool force);
  void publish_();

  output::BinaryOutput *pwr_{nullptr}, *dir_{nullptr}, *n_{nullptr}, *lamp_{nullptr};
  binary_sensor::BinarySensor *photo1_{nullptr}, *photo2_{nullptr};
  binary_sensor::BinarySensor *limit_open_{nullptr}, *limit_close_{nullptr};
  gate_fsm::Config cfg_;
  gate_fsm::GateLogic *logic_{nullptr};
  gate_fsm::Outputs applied_;
  gate_fsm::State published_state_{gate_fsm::State::UNKNOWN};
  gate_fsm::Phase published_phase_{gate_fsm::Phase::IDLE};
  bool published_once_{false};
  uint32_t lamp_blink_ms_{0};
  uint32_t lamp_on_since_{0};
  bool lamp_level_{false};
};

}  // namespace esphome::gate_controller
