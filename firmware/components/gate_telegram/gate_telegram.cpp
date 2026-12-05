#include "gate_telegram.h"

#include <cctype>
#include <cinttypes>
#include <string_view>

#include "esphome/components/json/json_util.h"
#include "esphome/components/network/util.h"
#include "esphome/core/application.h"
#include "esphome/core/log.h"

#include <esp_crt_bundle.h>
#include <esp_http_client.h>

namespace esphome::gate_telegram {

static const char *const TAG = "gate_telegram";
static constexpr size_t CMD_LEN = 24;
static constexpr size_t MSG_LEN = 320;

void GateTelegram::setup() {
  this->lock_ = xSemaphoreCreateMutex();
  this->pref_ = global_preferences->make_preference<Saved>(fnv1_hash("gate_telegram"));
  Saved s{};
  if (this->pref_.load(&s)) {
    s.token[sizeof(s.token) - 1] = s.chat_id[sizeof(s.chat_id) - 1] = '\0';
    this->enabled_ = s.enabled;
    this->token_ = s.token;
    this->chat_id_ = s.chat_id;
  } else {
    this->enabled_ = !this->token_.empty() && !this->chat_id_.empty();
  }
  this->rx_ = xQueueCreate(8, CMD_LEN);
  this->tx_ = xQueueCreate(8, MSG_LEN);
  xTaskCreate(&GateTelegram::task_main_, "telegram", 8192, this, tskIDLE_PRIORITY + 1, nullptr);
}

void GateTelegram::dump_config() {
  ESP_LOGCONFIG(TAG, "Telegram bot: enabled: %s, chat %s, verify SSL: %s", YESNO(this->enabled_),
                this->chat_id_.c_str(), YESNO(this->verify_ssl_));
}

void GateTelegram::configure(bool enabled, const std::string &token, const std::string &chat_id) {
  xSemaphoreTake(this->lock_, portMAX_DELAY);
  this->enabled_ = enabled;
  if (!token.empty()) this->token_ = token;
  this->chat_id_ = chat_id;
  this->settings_changed_ = true;
  xSemaphoreGive(this->lock_);
  this->save_();
}

void GateTelegram::save_() {
  Saved s{};
  s.enabled = this->enabled_;
  snprintf(s.token, sizeof(s.token), "%s", this->token_.c_str());
  snprintf(s.chat_id, sizeof(s.chat_id), "%s", this->chat_id_.c_str());
  this->pref_.save(&s);
  global_preferences->sync();
}

void GateTelegram::send(const std::string &text) {
  if (!this->enabled_) return;  // else stale messages pile up and go out when it is enabled
  char buf[MSG_LEN];
  snprintf(buf, sizeof(buf), "%s", text.c_str());
  xQueueSend(this->tx_, buf, 0);
}

void GateTelegram::loop() {
  char cmd[CMD_LEN];
  while (xQueueReceive(this->rx_, cmd, 0) == pdTRUE) {
    ESP_LOGI(TAG, "command: %s", cmd);
    for (auto *t : this->triggers_) t->trigger(cmd);
  }
}

void GateTelegram::task_main_(void *arg) { static_cast<GateTelegram *>(arg)->run_(); }

void GateTelegram::run_() {
  char msg[MSG_LEN];
  for (;;) {
    bool on;
    xSemaphoreTake(this->lock_, portMAX_DELAY);
    on = this->enabled_ && !this->token_.empty() && !this->chat_id_.empty();
    if (this->settings_changed_) {
      this->settings_changed_ = false;
      this->announced_ = false;
      this->offset_ = 0;
    }
    this->t_token_ = this->token_;
    this->t_chat_ = this->chat_id_;
    xSemaphoreGive(this->lock_);
    if (!on || !network::is_connected()) {
      vTaskDelay(pdMS_TO_TICKS(2000));
      continue;
    }
    if (!this->announced_) {
      this->announced_ = true;
      char ip[network::IP_ADDRESS_BUFFER_SIZE] = "?";
      const auto addrs = network::get_ip_addresses();
      if (!addrs.empty() && addrs[0].is_set()) addrs[0].str_to(ip);
      char text[MSG_LEN];
      snprintf(text, sizeof(text), "ESPGate online\nhttp://%s\nhttp://%s.local", ip, App.get_name().c_str());
      this->post_message_(text);
    }
    while (xQueueReceive(this->tx_, msg, 0) == pdTRUE) this->post_message_(msg);
    this->poll_();
  }
}

static esp_err_t on_http_event(esp_http_client_event_t *e) {
  if (e->event_id == HTTP_EVENT_ON_DATA && e->user_data != nullptr)
    static_cast<std::string *>(e->user_data)->append(static_cast<const char *>(e->data), e->data_len);
  return ESP_OK;
}

bool GateTelegram::http_(const std::string &method, const std::string &url, const std::string &body,
                         std::string &out) {
  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.event_handler = on_http_event;
  cfg.user_data = &out;
  cfg.timeout_ms = 15000;
  if (this->verify_ssl_) cfg.crt_bundle_attach = esp_crt_bundle_attach;
  else cfg.skip_cert_common_name_check = true;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (c == nullptr) return false;
  if (method == "POST") {
    esp_http_client_set_method(c, HTTP_METHOD_POST);
    esp_http_client_set_header(c, "Content-Type", "application/json");
    esp_http_client_set_post_field(c, body.c_str(), body.size());
  }
  const esp_err_t err = esp_http_client_perform(c);
  const int status = esp_http_client_get_status_code(c);
  esp_http_client_cleanup(c);
  if (err != ESP_OK || status != 200) {
    ESP_LOGW(TAG, "HTTP %s failed: %s, status %d", method.c_str(), esp_err_to_name(err), status);
    return false;
  }
  return true;
}

void GateTelegram::post_message_(const char *text) {
  const std::string payload = json::build_json([&](JsonObject root) {
    root["chat_id"] = this->t_chat_;
    root["text"] = text;
  }).c_str();
  std::string out;
  this->http_("POST", "https://api.telegram.org/bot" + this->t_token_ + "/sendMessage", payload, out);
}

// "/Apri@MyBot now" -> "apri"
static std::string command_word(std::string_view text) {
  std::string w;
  if (text.empty() || text[0] != '/') return w;
  for (char ch : text.substr(1)) {
    if (ch == '@' || ch == ' ' || ch == '\n') break;
    w += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  return w;
}

void GateTelegram::poll_() {
  char url[160];
  // Short long-poll: keeps outgoing messages responsive.
  snprintf(url, sizeof(url), "/getUpdates?timeout=4&offset=%" PRId64, this->offset_);
  std::string out;
  if (!this->http_("GET", "https://api.telegram.org/bot" + this->t_token_ + url, "", out)) {
    vTaskDelay(pdMS_TO_TICKS(5000));
    return;
  }
  json::parse_json(out, [this](JsonObject root) -> bool {
    for (JsonObject upd : root["result"].as<JsonArray>()) {
      this->offset_ = upd["update_id"].as<int64_t>() + 1;
      JsonObject m = upd["message"];
      if (m.isNull()) continue;
      char chat[24];
      snprintf(chat, sizeof(chat), "%" PRId64, m["chat"]["id"].as<int64_t>());
      if (this->t_chat_ != chat) {
        ESP_LOGW(TAG, "ignored message from chat %s", chat);
        continue;
      }
      const std::string cmd = command_word(m["text"].as<const char *>() ? m["text"].as<const char *>() : "");
      if (cmd.empty() || cmd.size() >= CMD_LEN) continue;
      char buf[CMD_LEN];
      snprintf(buf, sizeof(buf), "%s", cmd.c_str());
      xQueueSend(this->rx_, buf, 0);
    }
    return true;
  });
}

}  // namespace esphome::gate_telegram
