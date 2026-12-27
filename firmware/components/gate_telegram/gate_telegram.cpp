#include "gate_telegram.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <cinttypes>
#include <string_view>

#include "esphome/components/json/json_util.h"
#include "esphome/components/network/util.h"
#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <esp_crt_bundle.h>
#include <esp_http_client.h>

namespace esphome::gate_telegram {

static const char *const TAG = "gate_telegram";
static constexpr size_t CMD_LEN = 24;
static constexpr size_t MSG_LEN = 320;
// Safety cap on Telegram API response size so a huge group payload cannot exhaust SRAM.
static constexpr size_t MAX_HTTP_BODY = 16384;
// TLS handshakes with certificate checks (esp_http_client + mbedTLS) need well over 8 KB: 8 KB overflowed.
static constexpr uint32_t TASK_STACK = 16384;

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
  xTaskCreate(&GateTelegram::task_main_, "telegram", TASK_STACK, this, tskIDLE_PRIORITY + 1, &this->task_);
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

bool GateTelegram::enabled() const {
  if (this->lock_ == nullptr) return this->enabled_;
  xSemaphoreTake(this->lock_, portMAX_DELAY);
  const bool v = this->enabled_;
  xSemaphoreGive(this->lock_);
  return v;
}

bool GateTelegram::has_token() const {
  if (this->lock_ == nullptr) return !this->token_.empty();
  xSemaphoreTake(this->lock_, portMAX_DELAY);
  const bool v = !this->token_.empty();
  xSemaphoreGive(this->lock_);
  return v;
}

std::string GateTelegram::chat_id() const {
  if (this->lock_ == nullptr) return this->chat_id_;
  xSemaphoreTake(this->lock_, portMAX_DELAY);
  std::string v = this->chat_id_;
  xSemaphoreGive(this->lock_);
  return v;
}

void GateTelegram::reset() {
  xSemaphoreTake(this->lock_, portMAX_DELAY);
  this->enabled_ = false;
  this->token_.clear();
  this->chat_id_.clear();
  this->discover_until_ = 0;
  this->chats_.clear();
  this->error_.clear();
  this->settings_changed_ = true;
  xSemaphoreGive(this->lock_);
  this->save_();
  ESP_LOGI(TAG, "settings reset");
}

void GateTelegram::start_discovery(const std::string &token) {
  xSemaphoreTake(this->lock_, portMAX_DELAY);
  const bool new_token = !token.empty() && token != this->token_;
  if (new_token) {
    this->token_ = token;
    this->settings_changed_ = true;
  }
  this->discover_until_ = (millis() + DISCOVERY_MS) | 1;  // never 0, which means "off"
  this->chats_.clear();
  this->error_ = this->token_.empty() ? "Manca il token del bot" : "";
  xSemaphoreGive(this->lock_);
  if (new_token) this->save_();
  ESP_LOGI(TAG, "chat discovery started");
}

bool GateTelegram::discovering_() const {
  return this->discover_until_ != 0 && static_cast<int32_t>(this->discover_until_ - millis()) > 0;
}

uint32_t GateTelegram::discovery(std::vector<Chat> &chats, std::string &error) {
  xSemaphoreTake(this->lock_, portMAX_DELAY);
  const uint32_t left = this->discovering_() ? (this->discover_until_ - millis()) / 1000 + 1 : 0;
  chats = this->chats_;
  error = this->error_;
  xSemaphoreGive(this->lock_);
  return left;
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

// Logs the smallest free stack seen so far (bytes) of the Telegram, httpd, and loop tasks, each time it
// drops: a value near 0 means that task needs a bigger stack.
void GateTelegram::check_stacks_() {
  const uint32_t now = millis();
  if (now - this->stack_check_at_ < 10000) return;
  this->stack_check_at_ = now;
  struct Probe {
    const char *name;
    TaskHandle_t h;
    uint32_t &min;
  } probes[] = {
      {"telegram", this->task_, this->stack_min_tg_},
      {"httpd", xTaskGetHandle("httpd"), this->stack_min_httpd_},
      {"loopTask", xTaskGetCurrentTaskHandle(), this->stack_min_loop_},
  };
  for (auto &p : probes) {
    if (p.h == nullptr) continue;
    const uint32_t free_b = uxTaskGetStackHighWaterMark(p.h);
    if (free_b >= p.min) continue;
    p.min = free_b;
    if (free_b < 1024) ESP_LOGW(TAG, "stack of task %s: only %" PRIu32 " bytes left at most", p.name, free_b);
    else ESP_LOGD(TAG, "stack of task %s: %" PRIu32 " bytes free at least", p.name, free_b);
  }
}

void GateTelegram::loop() {
  this->check_stacks_();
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
    xSemaphoreTake(this->lock_, portMAX_DELAY);
    const bool active = this->enabled_ && !this->token_.empty() && !this->chat_id_.empty();
    const bool discover = !this->token_.empty() && this->discovering_();
    if (this->settings_changed_) {
      this->settings_changed_ = false;
      this->announced_ = false;
      this->offset_ = 0;
      this->close_http_();
    }
    this->t_token_ = this->token_;
    this->t_chat_ = this->chat_id_;
    xSemaphoreGive(this->lock_);
    if (!active) {
      while (xQueueReceive(this->tx_, msg, 0) == pdTRUE) {
      }  // nowhere to send them
    }
    if (discover && !network::is_connected()) {
      xSemaphoreTake(this->lock_, portMAX_DELAY);
      this->error_ = "ESPGate non è collegato al Wi-Fi di casa";
      xSemaphoreGive(this->lock_);
    }
    if ((!active && !discover) || !network::is_connected()) {
      this->close_http_();  // release TLS session RAM while idle or offline
      vTaskDelay(pdMS_TO_TICKS(2000));
      continue;
    }
    if (active && !this->announced_) {
      this->announced_ = true;
      char ip[network::IP_ADDRESS_BUFFER_SIZE] = "?";
      const auto addrs = network::get_ip_addresses();
      if (!addrs.empty() && addrs[0].is_set()) addrs[0].str_to(ip);
      char text[MSG_LEN];
      snprintf(text, sizeof(text), "ESPGate online\nhttp://%s\nhttp://%s.local", ip, App.get_name().c_str());
      this->post_message_(text);
    }
    while (xQueueReceive(this->tx_, msg, 0) == pdTRUE) this->post_message_(msg);
    this->poll_(active);
  }
}

esp_err_t GateTelegram::on_http_event_(esp_http_client_event_t *e) {
  if (e->event_id == HTTP_EVENT_ON_DATA && e->user_data != nullptr) {
    auto *b = static_cast<HttpBuf *>(e->user_data);
    if (b->out == nullptr || b->overflow) return ESP_OK;
    if (b->out->size() + static_cast<size_t>(e->data_len) > MAX_HTTP_BODY) {
      b->overflow = true;
      return ESP_OK;
    }
    b->out->append(static_cast<const char *>(e->data), e->data_len);
  }
  return ESP_OK;
}

void GateTelegram::close_http_() {
  if (this->http_client_ != nullptr) {
    esp_http_client_cleanup(this->http_client_);
    this->http_client_ = nullptr;
  }
}

int GateTelegram::http_(const std::string &method, const std::string &url, const std::string &body,
                         std::string &out) {
  // Reuse the persistent keep-alive TLS client across requests to avoid ~21k TLS handshakes/day and heap churn.
  // If a reused connection fails (e.g. server closed idle keep-alive), reconnect once transparently.
  for (int attempt = 0; attempt < 2; attempt++) {
    const bool reused = this->http_client_ != nullptr;
    if (!reused) {
      esp_http_client_config_t cfg = {};
      cfg.url = url.c_str();
      cfg.event_handler = &GateTelegram::on_http_event_;
      cfg.user_data = &this->http_buf_;
      cfg.timeout_ms = 15000;
      cfg.keep_alive_enable = true;
      cfg.keep_alive_idle = 30;
      cfg.keep_alive_interval = 5;
      cfg.keep_alive_count = 3;
      if (this->verify_ssl_) cfg.crt_bundle_attach = esp_crt_bundle_attach;
      else cfg.skip_cert_common_name_check = true;
      this->http_client_ = esp_http_client_init(&cfg);
      if (this->http_client_ == nullptr) return -1;
    } else {
      esp_http_client_set_url(this->http_client_, url.c_str());
    }
    if (method == "POST") {
      esp_http_client_set_method(this->http_client_, HTTP_METHOD_POST);
      esp_http_client_set_header(this->http_client_, "Content-Type", "application/json");
      esp_http_client_set_post_field(this->http_client_, body.c_str(), body.size());
    } else {
      esp_http_client_set_method(this->http_client_, HTTP_METHOD_GET);
      esp_http_client_delete_header(this->http_client_, "Content-Type");
      esp_http_client_set_post_field(this->http_client_, nullptr, 0);
    }
    out.clear();
    this->http_buf_.out = &out;
    this->http_buf_.overflow = false;
    const esp_err_t err = esp_http_client_perform(this->http_client_);
    this->http_buf_.out = nullptr;
    if (err != ESP_OK) {
      this->close_http_();
      if (reused && attempt == 0) continue;  // retry once on a fresh TLS connection
      ESP_LOGW(TAG, "HTTP %s failed: %s", method.c_str(), esp_err_to_name(err));
      return -1;
    }
    const int status = esp_http_client_get_status_code(this->http_client_);
    if (this->http_buf_.overflow) {
      ESP_LOGW(TAG, "HTTP %s response exceeded %u bytes, dropped", method.c_str(), (unsigned) MAX_HTTP_BODY);
      out.clear();
      this->close_http_();
      return -1;
    }
    if (status != 200) {
      ESP_LOGW(TAG, "HTTP %s failed: status %d", method.c_str(), status);
      return status;
    }
    return status;
  }
  return -1;
}

void GateTelegram::post_message_(const char *chat, const char *text) {
  const std::string payload = json::build_json([&](JsonObject root) {
    root["chat_id"] = chat;
    root["text"] = text;
  });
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

// Adds or renames a chat in the discovery list. Returns true if it was not listed yet.
bool GateTelegram::remember_chat_(JsonObject chat) {
  if (chat.isNull()) return false;
  Chat c{};
  c.id = chat["id"].as<int64_t>();
  const char *title = chat["title"] | "", *first = chat["first_name"] | "", *last = chat["last_name"] | "",
             *user = chat["username"] | "";
  if (*title) snprintf(c.name, sizeof(c.name), "%s", title);
  else if (*first) snprintf(c.name, sizeof(c.name), "%s%s%s", first, *last ? " " : "", last);
  else if (*user) snprintf(c.name, sizeof(c.name), "@%s", user);
  else snprintf(c.name, sizeof(c.name), "%" PRId64, c.id);
  bool added = false;
  xSemaphoreTake(this->lock_, portMAX_DELAY);
  auto it = std::find_if(this->chats_.begin(), this->chats_.end(), [&](const Chat &x) { return x.id == c.id; });
  if (it != this->chats_.end()) *it = c;
  else if (this->chats_.size() < 8) {
    this->chats_.push_back(c);
    added = true;
  }
  xSemaphoreGive(this->lock_);
  return added;
}

void GateTelegram::poll_(bool active) {
  char url[160];
  // Short long-poll with bounded batch size: keeps outgoing messages responsive and responses small.
  snprintf(url, sizeof(url), "/getUpdates?limit=5&timeout=4&offset=%" PRId64, this->offset_);
  std::string out;
  const int status = this->http_("GET", "https://api.telegram.org/bot" + this->t_token_ + url, "", out);
  {
    const char *e = status == 200                   ? ""
                    : status == 401 || status == 404 ? "Token non valido: ricopialo da BotFather"
                    : status == 409 ? "Il bot è già usato da un altro programma o ha un webhook"
                                    : "Telegram non raggiungibile: il Wi-Fi di casa ha internet?";
    xSemaphoreTake(this->lock_, portMAX_DELAY);
    this->error_ = e;
    xSemaphoreGive(this->lock_);
  }
  if (status != 200) {
    vTaskDelay(pdMS_TO_TICKS(5000));
    return;
  }
  xSemaphoreTake(this->lock_, portMAX_DELAY);
  const bool discover = this->discovering_();
  xSemaphoreGive(this->lock_);
  std::vector<int64_t> found;  // new chats, greeted after parsing
  json::parse_json(out, [&](JsonObject root) -> bool {
    for (JsonObject upd : root["result"].as<JsonArray>()) {
      this->offset_ = upd["update_id"].as<int64_t>() + 1;
      JsonObject m = upd["message"];
      if (discover) {
        JsonObject chat;
        for (const char *k : {"message", "edited_message", "channel_post", "my_chat_member"}) {
          chat = upd[k]["chat"].as<JsonObject>();
          if (!chat.isNull()) break;
        }
        // A bot removed from a group cannot write there.
        const char *st = upd["my_chat_member"]["new_chat_member"]["status"] | "";
        if (this->remember_chat_(chat) && strcmp(st, "left") != 0 && strcmp(st, "kicked") != 0)
          found.push_back(chat["id"].as<int64_t>());
      }
      if (m.isNull() || !active) continue;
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
  for (int64_t id : found) {
    char chat[24];
    snprintf(chat, sizeof(chat), "%" PRId64, id);
    ESP_LOGI(TAG, "discovered chat %s", chat);
    if (this->t_chat_ != chat)
      this->post_message_(chat, "✅ ESPGate ha trovato questa chat. Torna alla pagina di configurazione, "
                                "selezionala e premi Salva configurazione.");
  }
}

}  // namespace esphome::gate_telegram
