#include "gate_ui.h"
#include "esphome/core/application.h"
#include "esphome/core/log.h"
#include "esphome/components/json/json_util.h"
#include "esphome/components/wifi/wifi_component.h"
#include <string_view>

namespace esphome::gate_ui {

static const char *const TAG = "gate_ui";

void GateUI::setup() {
  // Registered before captive_portal's own handler (handlers match in registration order).
  this->base_->add_handler_without_auth(this);
  this->base_->init();
}

void GateUI::dump_config() { ESP_LOGCONFIG(TAG, "Gate UI: %u bytes (gzip)", (unsigned) this->html_len_); }

// Any GET gets the UI: OS connectivity probes (/generate_204, /hotspot-detect.html, /connecttest.txt, ...)
// then see a non-"success" answer and flag the network as a captive portal.
bool GateUI::canHandle(AsyncWebServerRequest *request) const {
  return request->method() == HTTP_GET || request->method() == HTTP_POST;
}

void GateUI::handleRequest(AsyncWebServerRequest *request) {
  char buf[AsyncWebServerRequest::URL_BUF_SIZE];
  StringRef ref = request->url_to(buf);
  std::string_view url(ref.c_str(), ref.size());

  if (!url.starts_with("/api/")) {
    auto *r = request->beginResponse(200, "text/html", this->html_, this->html_len_);
    r->addHeader("Content-Encoding", "gzip");
    r->addHeader("Cache-Control", "no-store");
    request->send(r);
  } else if (url == "/api/status") {
    auto body = json::build_json([this](JsonObject root) {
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
      root["version"] = "preview";
      JsonObject w = root["wifi"].to<JsonObject>();
      auto *wc = wifi::global_wifi_component;
      w["connected"] = wc->is_connected();
      if (wc->is_connected()) {
        char ssid[wifi::SSID_BUFFER_SIZE];
        w["ssid"] = wc->wifi_ssid_to(ssid);
        w["rssi"] = wc->wifi_rssi();
        char ip[network::IP_ADDRESS_BUFFER_SIZE] = "";
        const auto addrs = wc->wifi_sta_ip_addresses();
        if (addrs[0].is_set()) addrs[0].str_to(ip);
        w["ip"] = ip;
      }
      w["host"] = App.get_name().c_str();
    });
    request->send(200, "application/json", body.c_str());
  } else if (url == "/api/config") {
    if (request->method() == HTTP_POST) {
      ESP_LOGI(TAG, "config POST received (preview: not saved)");
      request->send(200, "text/plain", "ok");
    } else {
      auto body = json::build_json([this](JsonObject root) {
        root["leaves"] = 1;
        root["photo1_closing"] = "reverse";
        root["photo1_opening"] = "block";
        root["photo2_closing"] = "reverse";
        root["photo2_opening"] = "block";
        root["open_s"] = 25;
        root["close_s"] = 25;
        root["auto_close_s"] = 0;
        root["b1_action"] = "toggle";
        root["b2_action"] = "close";
        root["rf1_action"] = "toggle";
        root["rf2_action"] = "open";
        root["rf3_action"] = "close";
        root["rf4_action"] = "disabled";
        root["rf_lockout_s"] = 1;
        char ssid[wifi::SSID_BUFFER_SIZE];
        root["wifi_ssid"] = wifi::global_wifi_component->wifi_ssid_to(ssid);
        root["wifi_connected"] = wifi::global_wifi_component->is_connected();
        if (this->telegram_ != nullptr) {
          root["telegram_on"] = this->telegram_->enabled();
          root["telegram_token_set"] = this->telegram_->has_token();
          root["telegram_chat_id"] = this->telegram_->chat_id();
        }
        root["pedestrian_s"] = 6;
        root["pedestrian_close_s"] = 30;
        root["aux_mode"] = "ha";
        root["aux_hold_s"] = 120;
        root["aux_pulse_s"] = 1;
      });
      request->send(200, "application/json", body.c_str());
    }
  } else if (url == "/api/net" && request->method() == HTTP_POST) {
    // Form values travel in the query string (this web server only exposes those). Never logged.
    const std::string ssid = request->arg("ssid");
    if (!ssid.empty()) {
      const std::string psk = request->arg("psk");
      // Deferred: NVS writes belong to the main loop, not the HTTP thread.
      this->defer([ssid, psk]() { wifi::global_wifi_component->save_wifi_sta(ssid, psk); });
    }
    if (this->telegram_ != nullptr && request->hasArg("tg_on")) {
      const bool on = request->arg("tg_on") == "1";
      const std::string token = request->arg("tg_token"), chat = request->arg("tg_chat");
      this->defer([this, on, token, chat]() { this->telegram_->configure(on, token, chat); });
    }
    request->send(200, "text/plain", "ok");
  } else if (url == "/api/cmd") {
    const auto &c = request->arg("c");
    ESP_LOGI(TAG, "cmd: %s", c.c_str());
    if (c == "open") this->state_ = "open";
    else if (c == "close") this->state_ = "closed";
    else if (c == "stop") this->state_ = "stopped";
    request->send(200, "text/plain", "ok");
  } else {
    request->send(404, "text/plain", "not found");
  }
}

}  // namespace esphome::gate_ui
