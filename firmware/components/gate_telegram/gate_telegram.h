#pragma once

#include <string>

#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

namespace esphome::gate_telegram {

// Telegram bot using long polling (getUpdates). All network I/O runs in its own FreeRTOS task;
// the component's loop() only moves messages to and from two queues, so it never blocks ESPHome.
class GateTelegram : public Component {
 public:
  // Defaults from YAML, used until the user saves settings from the UI.
  void set_token(const std::string &v) { this->token_ = v; }
  void set_chat_id(const std::string &v) { this->chat_id_ = v; }
  void set_verify_ssl(bool v) { this->verify_ssl_ = v; }
  void add_command_trigger(Trigger<std::string> *t) { this->triggers_.push_back(t); }

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }

  // Thread-safe; messages are dropped if the outgoing queue is full.
  void send(const std::string &text);

  // Runtime settings (from the UI), persisted in NVS. An empty token keeps the stored one.
  void configure(bool enabled, const std::string &token, const std::string &chat_id);
  bool enabled() const { return this->enabled_; }
  bool has_token() const { return !this->token_.empty(); }
  const std::string &chat_id() const { return this->chat_id_; }

 protected:
  static void task_main_(void *arg);
  void run_();
  bool http_(const std::string &method, const std::string &url, const std::string &body, std::string &out);
  void poll_();
  void post_message_(const char *text);

  struct Saved {
    bool enabled;
    char token[64];
    char chat_id[24];
  };
  void save_();

  std::string token_, chat_id_;  // shared with the task: guarded by lock_
  bool enabled_{false};
  std::string t_token_, t_chat_;  // task-private copies
  bool settings_changed_{false};
  SemaphoreHandle_t lock_{nullptr};
  ESPPreferenceObject pref_;
  bool verify_ssl_{true};
  int64_t offset_{0};
  bool announced_{false};
  std::vector<Trigger<std::string> *> triggers_;
  QueueHandle_t rx_{nullptr};  // task -> loop: command words
  QueueHandle_t tx_{nullptr};  // loop/others -> task: texts to send
};

class CommandTrigger : public Trigger<std::string> {
 public:
  explicit CommandTrigger(GateTelegram *parent) { parent->add_command_trigger(this); }
};

}  // namespace esphome::gate_telegram
