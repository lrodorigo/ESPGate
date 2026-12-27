#include "gate_ui.h"
#include "esphome/core/application.h"
#include "esphome/core/log.h"
#include "esphome/components/json/json_util.h"
#include "esphome/components/wifi/wifi_component.h"
#ifdef USE_CAPTIVE_PORTAL
#include "esphome/components/captive_portal/captive_portal.h"
#endif
#include <cinttypes>
#include <cmath>
#include <memory>
#include <string_view>

#ifdef USE_WEBSERVER_AUTH
#include <esp_http_server.h>
#include <esp_netif.h>
#include <esp_mac.h>
#include <lwip/sockets.h>
#endif

namespace esphome::gate_ui {

static const char *const TAG = "gate_ui";
static constexpr size_t MAX_BODY = 2048;

#ifdef USE_GATE_CONTROLLER
namespace {
using gate_fsm::Settings;

const char *const PHOTO_KEYS[2][2] = {{"photo1_closing", "photo1_opening"}, {"photo2_closing", "photo2_opening"}};
const char *const ACTION_KEYS[gate_fsm::kInputs] = {"b1_action",  "b2_action",  "rf1_action",
                                                    "rf2_action", "rf3_action", "rf4_action"};

// Reads the UI's JSON into Settings. A missing key keeps the current value; a wrong type rejects the request.
struct Reader {
  JsonObject o;
  bool bad{false};

  bool num(const char *k, double &d) {
    JsonVariant v = this->o[k];
    if (v.isNull()) return false;
    if (!v.is<double>()) {
      this->bad = true;
      return false;
    }
    d = v.as<double>();
    if (!(d >= 0 && d <= 1e7)) {
      this->bad = true;
      return false;
    }
    return true;
  }
  void seconds(const char *k, uint32_t &ms) {
    double d;
    if (this->num(k, d)) ms = static_cast<uint32_t>(std::lround(d * 1000.0));
  }
  void millis_(const char *k, uint32_t &ms) {
    double d;
    if (this->num(k, d)) ms = static_cast<uint32_t>(std::lround(d));
  }
  void minutes(const char *k, uint32_t &ms) {
    double d;
    if (this->num(k, d)) ms = static_cast<uint32_t>(std::lround(d * 60000.0));
  }
  void flag(const char *k, bool &out) {
    JsonVariant v = this->o[k];
    if (v.isNull()) return;
    if (!v.is<bool>()) {
      this->bad = true;
      return;
    }
    out = v.as<bool>();
  }
  template<size_t N, typename E> void pick(const char *k, const gate_fsm::Name (&t)[N], E &out) {
    JsonVariant v = this->o[k];
    if (v.isNull()) return;
    uint8_t val;
    if (!v.is<const char *>() || !gate_fsm::value_of(t, v.as<const char *>(), val)) {
      this->bad = true;
      return;
    }
    out = static_cast<E>(val);
  }
};

const char *parse_settings(JsonObject o, Settings &s) {
  Reader r{o};
  double d;
  if (r.num("leaves", d)) s.leaves = d > 255 ? 0 : static_cast<uint8_t>(d);
  for (int i = 0; i < 2; i++) {
    r.pick(PHOTO_KEYS[i][0], gate_fsm::kPhotoNames, s.photo_closing[i]);
    r.pick(PHOTO_KEYS[i][1], gate_fsm::kPhotoNames, s.photo_opening[i]);
  }
  for (int i = 0; i < gate_fsm::kInputs; i++) r.pick(ACTION_KEYS[i], gate_fsm::kActionNames, s.action[i]);
  r.pick("aux_mode", gate_fsm::kAuxNames, s.aux_mode);
  r.pick("limit_map", gate_fsm::kLimitNames, s.limits_swapped);
  r.pick("dir_map", gate_fsm::kDirNames, s.dir1_opens);
  r.pick("limit_mode", gate_fsm::kLimitModeNames, s.limit_mode);
  r.pick("auto_close_scope", gate_fsm::kScopeNames, s.auto_close_scope);
  r.seconds("delay_open", s.delay_open_ms);
  r.seconds("delay_close", s.delay_close_ms);
  r.seconds("open_s", s.open_ms);
  r.seconds("close_s", s.close_ms);
  r.seconds("open2_s", s.open2_ms);
  r.seconds("close2_s", s.close2_ms);
  r.seconds("margin_s", s.margin_ms);
  r.seconds("preflash_s", s.preflash_ms);
  r.millis_("blink_ms", s.blink_ms);
  r.seconds("auto_close_s", s.auto_close_ms);
  r.seconds("rf_lockout_s", s.rf_lockout_ms);
  r.seconds("pedestrian_s", s.pedestrian_ms);
  r.seconds("pedestrian_close_s", s.pedestrian_close_ms);
  r.seconds("aux_hold_s", s.aux_hold_ms);
  r.seconds("aux_pulse_s", s.aux_pulse_ms);
  r.flag("notify_timeout", s.notify_timeout);
  r.flag("notify_photo", s.notify_photo);
  r.flag("notify_not_closed", s.notify_not_closed);
  r.flag("notify_state", s.notify_state);
  r.minutes("not_closed_alert_min", s.not_closed_alert_ms);
  if (r.bad) return "valore non valido";
  return s.validate();
}

void write_settings(JsonObject root, const Settings &s) {
  root["leaves"] = s.leaves;
  for (int i = 0; i < 2; i++) {
    root[PHOTO_KEYS[i][0]] = gate_fsm::name_of(gate_fsm::kPhotoNames, static_cast<uint8_t>(s.photo_closing[i]));
    root[PHOTO_KEYS[i][1]] = gate_fsm::name_of(gate_fsm::kPhotoNames, static_cast<uint8_t>(s.photo_opening[i]));
  }
  for (int i = 0; i < gate_fsm::kInputs; i++)
    root[ACTION_KEYS[i]] = gate_fsm::name_of(gate_fsm::kActionNames, static_cast<uint8_t>(s.action[i]));
  root["aux_mode"] = gate_fsm::name_of(gate_fsm::kAuxNames, static_cast<uint8_t>(s.aux_mode));
  root["limit_map"] = gate_fsm::name_of(gate_fsm::kLimitNames, s.limits_swapped ? 1 : 0);
  root["dir_map"] = gate_fsm::name_of(gate_fsm::kDirNames, s.dir1_opens ? 1 : 0);
  root["limit_mode"] = gate_fsm::name_of(gate_fsm::kLimitModeNames, static_cast<uint8_t>(s.limit_mode));
  root["auto_close_scope"] = gate_fsm::name_of(gate_fsm::kScopeNames, static_cast<uint8_t>(s.auto_close_scope));
  root["delay_open"] = s.delay_open_ms / 1000.0;
  root["delay_close"] = s.delay_close_ms / 1000.0;
  root["open_s"] = s.open_ms / 1000.0;
  root["close_s"] = s.close_ms / 1000.0;
  root["open2_s"] = s.open2_ms / 1000.0;
  root["close2_s"] = s.close2_ms / 1000.0;
  root["margin_s"] = s.margin_ms / 1000.0;
  root["preflash_s"] = s.preflash_ms / 1000.0;
  root["blink_ms"] = s.blink_ms;
  root["auto_close_s"] = s.auto_close_ms / 1000.0;
  root["rf_lockout_s"] = s.rf_lockout_ms / 1000.0;
  root["pedestrian_s"] = s.pedestrian_ms / 1000.0;
  root["pedestrian_close_s"] = s.pedestrian_close_ms / 1000.0;
  root["aux_hold_s"] = s.aux_hold_ms / 1000.0;
  root["aux_pulse_s"] = s.aux_pulse_ms / 1000.0;
  root["notify_timeout"] = s.notify_timeout;
  root["notify_photo"] = s.notify_photo;
  root["notify_not_closed"] = s.notify_not_closed;
  root["notify_state"] = s.notify_state;
  root["not_closed_alert_min"] = s.not_closed_alert_ms / 60000.0;
}
}  // namespace
#endif

// The httpd task has only ~4.3 KB of stack (fixed by ESPHome) and ran out of it. These helpers keep the big
// things off it: JSON is built in a heap string, and each route runs in its own frame (noinline), so the
// buffers of different routes are never on the stack together.
static void __attribute__((noinline)) send_json(AsyncWebServerRequest *request, const json::json_build_t &f) {
  std::string out;
  {
    JsonDocument doc;  // heap-allocated pool
    f(doc.to<JsonObject>());
    serializeJson(doc, out);
  }
  request->send(200, "application/json", out.c_str());
}

void GateUI::handleBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
  if (index == 0) {
    this->body_.clear();
    this->body_too_big_ = total > MAX_BODY;
  }
  if (!this->body_too_big_) this->body_.append(reinterpret_cast<const char *>(data), len);
}

// The ESP-IDF web server only reads form-urlencoded bodies (up to 1 KB) and never calls handleBody():
// a JSON POST falls back to the plain handler with the body still unread, so read it from the socket here.
bool GateUI::read_body_(AsyncWebServerRequest *request) {
#ifdef USE_ESP_IDF
  httpd_req_t *r = *request;
  const size_t len = r->content_len;
  this->body_.clear();
  this->body_too_big_ = len > MAX_BODY;
  if (this->body_too_big_ || len == 0) return false;
  this->body_.resize(len);
  size_t got = 0;
  int timeouts = 0;
  while (got < len) {
    const int n = httpd_req_recv(r, &this->body_[got], len - got);
    if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3) continue;
    if (n <= 0) {
      this->body_.clear();
      return false;
    }
    got += n;
  }
#endif
  return !this->body_.empty();
}

void GateUI::config_post_(AsyncWebServerRequest *request) {
#ifdef USE_GATE_CONTROLLER
  const bool ok = this->read_body_(request);
  const std::string body = std::move(this->body_);
  this->body_.clear();
  if (!ok || this->body_too_big_ || body.empty()) {
    request->send(400, "text/plain", "richiesta non valida");
    return;
  }
  // Static, not on the small httpd stack: the single httpd task serves one request at a time.
  static Settings s;
  s = this->controller_->settings();
  const char *err = nullptr;
  if (!json::parse_json(body, [&](JsonObject o) {
        err = parse_settings(o, s);
        return err == nullptr;
      })) {
    request->send(400, "text/plain", err != nullptr ? err : "JSON non valido");
    return;
  }
  if (s.wiring_differs(this->controller_->settings()) && !this->controller_->idle()) {
    request->send(400, "text/plain", "ferma il cancello prima di cambiare finecorsa o direzione");
    return;
  }
  // Deferred: persisting to NVS and touching the state machine belong to the main loop.
  auto next = std::make_shared<Settings>(s);
  this->defer([this, next]() {
    if (const char *e = this->controller_->apply_settings(*next)) ESP_LOGW(TAG, "settings rejected: %s", e);
  });
#else
  ESP_LOGI(TAG, "config POST received (preview: not saved)");
#endif
  request->send(200, "text/plain", "ok");
}

// ESPHome has no public way to force the fallback AP: reach the protected WiFiComponent::setup_ap_config_()
// through an explicit instantiation, which is exempt from access checks.
void call_setup_ap(wifi::WiFiComponent *w);
template <typename Tag, void (wifi::WiFiComponent::*Fn)()> struct Access {
  friend void call_setup_ap(wifi::WiFiComponent *w) { (w->*Fn)(); }
};
struct SetupApTag {};
template struct Access<SetupApTag, &wifi::WiFiComponent::setup_ap_config_>;

bool GateUI::start_setup_ap() {
  auto *w = wifi::global_wifi_component;
  if (w->is_ap_active()) return false;
  ESP_LOGI(TAG, "Starting setup AP on request");
  call_setup_ap(w);
#ifdef USE_CAPTIVE_PORTAL
  if (captive_portal::global_captive_portal != nullptr) captive_portal::global_captive_portal->start();
#endif
  return true;
}

void GateUI::setup() {
  // Registered before captive_portal's own handler (handlers match in registration order).
  this->base_->add_handler_without_auth(this);
  this->base_->init();
}

void GateUI::dump_config() { ESP_LOGCONFIG(TAG, "Gate UI: %u bytes (gzip), password: %s", (unsigned) this->html_len_,
                YESNO(!this->password_.empty())); }

// Any GET gets the UI: OS connectivity probes (/generate_204, /hotspot-detect.html, /connecttest.txt, ...)
// then see a non-"success" answer and flag the network as a captive portal.
#ifdef USE_WEBSERVER_AUTH
// True if the request reached us through the setup AP "ESPGate" (already protected by its Wi-Fi password).
// There the page opens with no login, so the phone's captive portal window works.
static bool __attribute__((noinline)) via_setup_ap(AsyncWebServerRequest *request) {
  if (!wifi::global_wifi_component->is_ap_active()) return false;
  esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  esp_netif_ip_info_t info;
  if (ap == nullptr || esp_netif_get_ip_info(ap, &info) != ESP_OK || info.ip.addr == 0) return false;
  struct sockaddr_storage local {};
  socklen_t len = sizeof(local);
  const int fd = httpd_req_to_sockfd(static_cast<httpd_req_t *>(*request));
  if (fd < 0 || getsockname(fd, reinterpret_cast<struct sockaddr *>(&local), &len) != 0) return false;
  uint32_t addr = 0;  // our address on this connection, network byte order
  if (local.ss_family == AF_INET) {
    addr = reinterpret_cast<struct sockaddr_in *>(&local)->sin_addr.s_addr;
  }
#if LWIP_IPV6
  else if (local.ss_family == AF_INET6) {  // IPv4-mapped (::ffff:a.b.c.d)
    addr = reinterpret_cast<struct sockaddr_in6 *>(&local)->sin6_addr.un.u32_addr[3];
  }
#endif
  return addr == info.ip.addr;
}
#endif

bool GateUI::canHandle(AsyncWebServerRequest *request) const {
  return request->method() == HTTP_GET || request->method() == HTTP_POST;
}

void GateUI::handleRequest(AsyncWebServerRequest *request) {
#ifdef USE_WEBSERVER_AUTH
  if (!this->password_.empty() && !via_setup_ap(request) &&
      !request->authenticate("admin", this->password_.c_str())) {
    request->requestAuthentication("ESPGate");
    return;
  }
#endif
  // Static, not on the small httpd stack: the single httpd task serves one request at a time.
  static char buf[AsyncWebServerRequest::URL_BUF_SIZE];
  StringRef ref = request->url_to(buf);
  std::string_view url(ref.c_str(), ref.size());

  if (!url.starts_with("/api/")) {
    auto *r = request->beginResponse(200, "text/html", this->html_, this->html_len_);
    r->addHeader("Content-Encoding", "gzip");
    r->addHeader("Cache-Control", "no-store");
    request->send(r);
  } else if (url == "/api/status") {
    send_json(request, [this](JsonObject root) {
#ifdef USE_GATE_CONTROLLER
      auto *c = this->controller_;
      root["state"] = c->state_name();
      const gate_fsm::Inputs fin = c->inputs();
      JsonObject in = root["in"].to<JsonObject>();
      in["p1"] = fin.photo1;
      in["p2"] = fin.photo2;
      in["lo"] = fin.limit_open;
      in["lc"] = fin.limit_close;
      in["b1"] = c->input_active(0);
      in["b2"] = c->input_active(1);
      in["rf1"] = c->input_active(2);
      in["rf2"] = c->input_active(3);
      in["rf3"] = c->input_active(4);
      in["rf4"] = c->input_active(5);
      JsonObject out = root["out"].to<JsonObject>();
      const gate_fsm::Outputs &o = c->outputs();
      out["pwr"] = o.pwr;
      out["n"] = o.n;
      out["dir"] = o.dir_open;
      out["lamp"] = o.lamp;
      out["aux"] = c->aux_active();  // the relay: AUX function, or the leaf 2 neutral with 2 leaves
      const auto &st = c->stats();
      JsonObject stats = root["stats"].to<JsonObject>();
      stats["uptime_s"] = st.uptime_s;
      stats["boot_uptime_s"] = c->boot_uptime_s();
      stats["pwr"] = st.pwr_cycles;
      stats["dir"] = st.dir_cycles;
      stats["n1"] = st.n1_cycles;
      stats["aux"] = st.aux_cycles;
      root["version"] = ESPHOME_PROJECT_VERSION;
      root["build"] = __DATE__ " " __TIME__;
#else
      root["state"] = this->state_;
      const bool moving = this->state_ == "opening" || this->state_ == "closing";
      JsonObject in = root["in"].to<JsonObject>();
      in["p1"] = false;
      in["p2"] = false;
      in["lo"] = this->state_ == "open";
      in["lc"] = this->state_ == "closed";
      in["b1"] = false;
      in["b2"] = false;
      for (const char *k : {"rf1", "rf2", "rf3", "rf4"}) in[k] = false;
      JsonObject out = root["out"].to<JsonObject>();
      out["pwr"] = moving;
      out["n"] = moving;
      out["dir"] = this->state_ == "opening";
      out["lamp"] = moving;
      out["aux"] = false;
      JsonObject stats = root["stats"].to<JsonObject>();
      stats["uptime_s"] = 0;
      stats["boot_uptime_s"] = 0;
      stats["pwr"] = 0;
      stats["dir"] = 0;
      stats["n1"] = 0;
      stats["aux"] = 0;
      root["version"] = "preview";
#endif
      JsonObject w = root["wifi"].to<JsonObject>();
      auto *wc = wifi::global_wifi_component;
      w["connected"] = wc->is_connected();
      if (wc->is_connected()) {
        static char ssid[wifi::SSID_BUFFER_SIZE];
        w["ssid"] = wc->wifi_ssid_to(ssid);
        w["rssi"] = wc->wifi_rssi();
        static char ip[network::IP_ADDRESS_BUFFER_SIZE];
        ip[0] = '\0';
        const auto addrs = wc->wifi_sta_ip_addresses();
        if (addrs[0].is_set()) addrs[0].str_to(ip);
        w["ip"] = ip;
      }
      w["host"] = App.get_name().c_str();
      uint8_t m[6];
      esp_read_mac(m, ESP_MAC_WIFI_STA);
      static char mac[18];
      snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
      w["mac"] = mac;
    });
  } else if (url == "/api/config") {
    if (request->method() == HTTP_POST) {
      this->config_post_(request);
    } else {
      send_json(request, [this](JsonObject root) {
#ifdef USE_GATE_CONTROLLER
        write_settings(root, this->controller_->settings());
#else
        root["leaves"] = 1;
        root["photo1_closing"] = "reverse";
        root["photo1_opening"] = "block";
        root["photo2_closing"] = "reverse";
        root["photo2_opening"] = "block";
        root["open_s"] = 25;
        root["close_s"] = 25;
        root["open2_s"] = 25;
        root["close2_s"] = 25;
        root["limit_mode"] = "none";
        root["auto_close_s"] = 0;
        root["b1_action"] = "toggle";
        root["b2_action"] = "close";
        root["rf1_action"] = "toggle";
        root["rf2_action"] = "open";
        root["rf3_action"] = "close";
        root["rf4_action"] = "disabled";
        root["rf_lockout_s"] = 1;
        root["pedestrian_s"] = 6;
        root["pedestrian_close_s"] = 30;
        root["aux_mode"] = "manual";
        root["aux_hold_s"] = 120;
        root["aux_pulse_s"] = 1;
        root["notify_timeout"] = true;
        root["notify_photo"] = false;
        root["notify_not_closed"] = true;
        root["notify_state"] = false;
        root["not_closed_alert_min"] = 10;
#endif
        static char ssid[wifi::SSID_BUFFER_SIZE];
        root["wifi_ssid"] = wifi::global_wifi_component->wifi_ssid_to(ssid);
        root["wifi_connected"] = wifi::global_wifi_component->is_connected();
        if (this->telegram_ != nullptr) {
          root["telegram_on"] = this->telegram_->enabled();
          root["telegram_token_set"] = this->telegram_->has_token();
          root["telegram_chat_id"] = this->telegram_->chat_id();
        }
      });
    }
  } else if (url == "/api/wifi" && request->method() == HTTP_POST) {
    // Home Wi-Fi, saved on its own so the page can confirm it. Values in the query string, never logged.
    const std::string ssid = request->arg("ssid"), psk = request->arg("psk");
    if (ssid.empty() || ssid.size() > 32) {
      request->send(400, "text/plain", "Nome della rete: da 1 a 32 caratteri");
      return;
    }
    if (!psk.empty() && (psk.size() < 8 || psk.size() > 64)) {
      request->send(400, "text/plain", "Password: da 8 a 64 caratteri (vuota per una rete aperta)");
      return;
    }
#ifdef USE_GATE_CONTROLLER
    if (!this->controller_->idle()) {
      request->send(409, "text/plain", "Cancello in movimento: riprova a cancello fermo");
      return;
    }
#endif
    // Already on a network: ESPHome would keep it until the next reconnect, so reboot to use the new one.
    // From the setup AP the new network is tried at once, and the AP stays up until it connects.
    const bool reboot = wifi::global_wifi_component->is_connected();
    // Deferred: NVS writes belong to the main loop, not the HTTP thread.
    this->defer([this, ssid, psk, reboot]() {
      wifi::global_wifi_component->save_wifi_sta(ssid, psk);
      ESP_LOGI(TAG, "home Wi-Fi saved%s", reboot ? ", rebooting" : "");
      if (reboot) this->set_timeout(1500, []() { App.safe_reboot(); });  // let the answer reach the page
    });
    request->send(200, "application/json", reboot ? R"({"mode":"reboot"})" : R"({"mode":"connecting"})");
  } else if (url == "/api/net" && request->method() == HTTP_POST) {
    // Telegram settings. Form values travel in the query string (this web server only exposes those).
    if (this->telegram_ != nullptr && request->hasArg("tg_on")) {
      const bool on = request->arg("tg_on") == "1";
      const std::string token = request->arg("tg_token"), chat = request->arg("tg_chat");
      this->defer([this, on, token, chat]() { this->telegram_->configure(on, token, chat); });
    }
    request->send(200, "text/plain", "ok");
  } else if (url == "/api/tg/find" && request->method() == HTTP_POST) {
    if (this->telegram_ == nullptr) {
      request->send(404, "text/plain", "Telegram non disponibile");
      return;
    }
    const std::string token = request->arg("tg_token");  // empty: use the saved one
    if (token.empty() && !this->telegram_->has_token()) {
      request->send(400, "text/plain", "Incolla prima il token del bot");
      return;
    }
    this->defer([this, token]() { this->telegram_->start_discovery(token); });
    request->send(200, "text/plain", "ok");
  } else if (url == "/api/tg/chats") {
    std::vector<gate_telegram::GateTelegram::Chat> chats;
    std::string error;
    const uint32_t left = this->telegram_ != nullptr ? this->telegram_->discovery(chats, error) : 0;
    send_json(request, [&](JsonObject root) {
      root["left_s"] = left;
      root["error"] = error;
      JsonArray a = root["chats"].to<JsonArray>();
      for (const auto &c : chats) {
        JsonObject o = a.add<JsonObject>();
        char id[24];
        snprintf(id, sizeof(id), "%" PRId64, c.id);
        o["id"] = id;  // as text, ready for the chat id field
        o["name"] = c.name;
      }
    });
  } else if (url == "/api/tg/reset" && request->method() == HTTP_POST) {
    if (this->telegram_ != nullptr) this->defer([this]() { this->telegram_->reset(); });
    request->send(200, "text/plain", "ok");
  } else if (url == "/api/cmd") {
    const auto &c = request->arg("c");
    ESP_LOGI(TAG, "cmd: %s", c.c_str());
#ifdef USE_GATE_CONTROLLER
    gate_fsm::Cmd cmd;
    if (c == "open") cmd = gate_fsm::Cmd::OPEN;
    else if (c == "close") cmd = gate_fsm::Cmd::CLOSE;
    else if (c == "stop") cmd = gate_fsm::Cmd::STOP;
    else {
      request->send(400, "text/plain", "comando sconosciuto");
      return;
    }
    this->defer([this, cmd]() { this->controller_->command(cmd); });
#else
    if (c == "open") this->state_ = "open";
    else if (c == "close") this->state_ = "closed";
    else if (c == "stop") this->state_ = "stopped";
#endif
    request->send(200, "text/plain", "ok");
  } else {
    request->send(404, "text/plain", "not found");
  }
}

}  // namespace esphome::gate_ui
