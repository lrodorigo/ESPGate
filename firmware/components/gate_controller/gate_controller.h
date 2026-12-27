#pragma once

#include <functional>
#include <string>

#include "esphome/core/component.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/cover/cover.h"
#include "esphome/components/output/binary_output.h"
#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#include "esphome/core/preferences.h"

#include "gate_logic.h"
#include "gate_settings.h"

namespace esphome::gate_controller {

class GateController : public cover::Cover, public Component {
 public:
  // Persistent lifetime counters (stored in NVS under "gate_stats", flushed periodically and on shutdown).
  struct Stats {
    static constexpr uint8_t kVersion = 1;
    uint8_t version = kVersion;
    uint8_t reserved[3]{};
    uint32_t uptime_s = 0;
    uint32_t pwr_cycles = 0;
    uint32_t dir_cycles = 0;
    uint32_t n1_cycles = 0;
    uint32_t aux_cycles = 0;
  };

  void setup() override;
  void loop() override;
  void on_shutdown() override;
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
  void set_aux_output(output::BinaryOutput *o) { this->aux_ = o; }
  // Slots: 0 = B1, 1 = B2, 2..5 = RF1..RF4. What each one does is a runtime setting.
  void set_input(uint8_t idx, binary_sensor::BinarySensor *s);
  void set_button(binary_sensor::BinarySensor *s) { this->set_input(0, s); }
  void set_button2(binary_sensor::BinarySensor *s) { this->set_input(1, s); }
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
#ifdef USE_SENSOR
  void set_uptime_sensor(sensor::Sensor *s) { this->uptime_sensor_ = s; }
  void set_boot_uptime_sensor(sensor::Sensor *s) { this->boot_uptime_sensor_ = s; }
  void set_pwr_cycles_sensor(sensor::Sensor *s) { this->pwr_cycles_sensor_ = s; }
  void set_dir_cycles_sensor(sensor::Sensor *s) { this->dir_cycles_sensor_ = s; }
  void set_n1_cycles_sensor(sensor::Sensor *s) { this->n1_cycles_sensor_ = s; }
  void set_aux_cycles_sensor(sensor::Sensor *s) { this->aux_cycles_sensor_ = s; }
#endif

  // Runtime API (used by the web UI). Call from the main loop only: use defer() from other tasks.
  const gate_fsm::Settings &settings() const { return this->settings_; }
  const Stats &stats() const { return this->stats_; }
  uint32_t boot_uptime_s() const { return this->boot_uptime_s_; }
  // Validates, persists to NVS and applies. Returns nullptr, or the reason it was rejected.
  const char *apply_settings(const gate_fsm::Settings &s);
  void command(gate_fsm::Cmd c);
  const char *state_name() const;
  // State in Italian, for messages ("Chiuso", "In apertura", ...).
  std::string state_text() const;
  // Runs a command that came from a chat. Returns the immediate reply ("In apertura", "Già chiuso", ...) and,
  // if the gate starts moving, reports the final state through the notifier when the movement ends.
  std::string command_reply(gate_fsm::Cmd c);
  gate_fsm::Inputs inputs() const { return this->read_inputs_(); }
  bool input_active(uint8_t idx) const { return this->inputs_[idx] != nullptr && this->inputs_[idx]->state; }
  const gate_fsm::Outputs &outputs() const { return this->applied_; }
  bool aux_active() const { return this->aux_level_; }
  // Not idle while paused by a photocell either: the gate will restart by itself.
  bool idle() const {
    return this->logic_ != nullptr && this->logic_->phase() == gate_fsm::Phase::IDLE && !this->logic_->photo_waiting();
  }
  // Receives short texts for the user (called from the main loop). The YAML wires it to Telegram.
  void set_notifier(std::function<void(const std::string &)> f) { this->notifier_ = std::move(f); }

 protected:
  enum NotifyKind : uint8_t { N_TIMEOUT, N_PHOTO, N_NOT_CLOSED, N_STATE };
  void notify_(NotifyKind kind, const std::string &text);
  void check_events_(uint32_t now);
  bool report_final_(gate_fsm::State st);
  void on_input_(uint8_t idx);
  void push_settings_();
  void control(const cover::CoverCall &call) override;
  gate_fsm::Inputs read_inputs_() const;
  void apply_outputs_(bool force);
  void apply_lamp_(bool force);
  void update_uptime_(uint32_t now);
  void save_stats_(uint32_t now);
  void publish_stats_(bool force, uint32_t now);
  void publish_();

  output::BinaryOutput *pwr_{nullptr}, *dir_{nullptr}, *n_{nullptr}, *lamp_{nullptr}, *aux_{nullptr};
  binary_sensor::BinarySensor *photo1_{nullptr}, *photo2_{nullptr};
  binary_sensor::BinarySensor *limit_open_{nullptr}, *limit_close_{nullptr};
  binary_sensor::BinarySensor *inputs_[gate_fsm::kInputs]{};
  gate_fsm::Config cfg_;  // YAML values; the UI settings are layered on top
  gate_fsm::Settings settings_;
  ESPPreferenceObject pref_;
  Stats stats_;
  Stats published_stats_;
  ESPPreferenceObject stats_pref_;
  uint32_t boot_uptime_s_{0};
  uint32_t uptime_last_ms_{0};
  uint32_t stats_saved_at_{0};
  uint32_t uptime_pub_at_{0};
  bool stats_dirty_{false};
#ifdef USE_SENSOR
  sensor::Sensor *uptime_sensor_{nullptr};
  sensor::Sensor *boot_uptime_sensor_{nullptr};
  sensor::Sensor *pwr_cycles_sensor_{nullptr};
  sensor::Sensor *dir_cycles_sensor_{nullptr};
  sensor::Sensor *n1_cycles_sensor_{nullptr};
  sensor::Sensor *aux_cycles_sensor_{nullptr};
#endif
  uint32_t rf_last_[4]{};
  uint8_t rf_seen_{0};
  bool aux_level_{false};
  bool dir_level_{false};
  std::function<void(const std::string &)> notifier_;
  uint32_t notify_last_[N_STATE]{};  // anti-spam, per kind (state changes are not throttled)
  uint8_t notify_seen_{0};
  uint32_t not_closed_since_{0};
  bool not_closed_armed_{false};
  bool not_closed_sent_{false};
  bool watch_{false};  // a chat command is moving the gate: report where it ends up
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
