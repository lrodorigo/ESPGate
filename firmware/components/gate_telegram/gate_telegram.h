#pragma once

#include <string>
#include <vector>

#include "esphome/components/json/json_util.h"
#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"

#include <esp_http_client.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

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
  bool enabled() const;
  bool has_token() const;
  std::string chat_id() const;

  // Forgets token and chat and stops polling Telegram.
  void reset();

  // Chat discovery: polls getUpdates for DISCOVERY_MS even without a chat (or with the bot disabled) and lists the
  // chats that wrote to the bot. A non-empty token replaces (and saves) the stored one.
  static constexpr uint32_t DISCOVERY_MS = 180000;
  struct Chat {
    int64_t id;
    char name[48];
  };
  void start_discovery(const std::string &token);
  // Snapshot for the UI: seconds left (0 = not searching), last error (empty if none), chats seen.
  uint32_t discovery(std::vector<Chat> &chats, std::string &error);

 protected:
  struct HttpBuf {
    std::string *out{nullptr};
    bool overflow{false};
  };
  static esp_err_t on_http_event_(esp_http_client_event_t *e);
  static void task_main_(void *arg);
  void run_();
  int http_(const std::string &method, const std::string &url, const std::string &body, std::string &out);
  void close_http_();
  void poll_(bool active);
  void post_message_(const char *text) { this->post_message_(this->t_chat_.c_str(), text); }
  void post_message_(const char *chat, const char *text);
  bool remember_chat_(JsonObject chat);
  bool discovering_() const;
  void check_stacks_();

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
  uint32_t discover_until_{0};  // millis(); guarded by lock_, like chats_ and error_
  std::vector<Chat> chats_;
  std::string error_;
  std::vector<Trigger<std::string> *> triggers_;
  TaskHandle_t task_{nullptr};
  esp_http_client_handle_t http_client_{nullptr};
  HttpBuf http_buf_;
  uint32_t stack_check_at_{0}, stack_min_tg_{UINT32_MAX}, stack_min_httpd_{UINT32_MAX}, stack_min_loop_{UINT32_MAX};
  QueueHandle_t rx_{nullptr};  // task -> loop: command words
  QueueHandle_t tx_{nullptr};  // loop/others -> task: texts to send
};

class CommandTrigger : public Trigger<std::string> {
 public:
  explicit CommandTrigger(GateTelegram *parent) { parent->add_command_trigger(this); }
};

}  // namespace esphome::gate_telegram
