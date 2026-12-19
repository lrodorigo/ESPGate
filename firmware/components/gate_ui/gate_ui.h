#pragma once

#include <string_view>

#include "esphome/core/component.h"
#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/components/gate_telegram/gate_telegram.h"
#ifdef USE_GATE_CONTROLLER
#include "esphome/components/gate_controller/gate_controller.h"
#endif

namespace esphome::gate_ui {

// Serves the configuration page and its JSON API. Without a gate controller (USE_GATE_CONTROLLER) the API is
// mocked for bench previews and nothing is persisted.
class GateUI : public AsyncWebHandler, public Component {
 public:
  explicit GateUI(web_server_base::WebServerBase *base) : base_(base) {}
  void setup() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::WIFI + 2.0f; }

  void set_html(const uint8_t *data, size_t len) {
    this->html_ = data;
    this->html_len_ = len;
  }

  void set_password(const std::string &p) { this->password_ = p; }
  void set_telegram(gate_telegram::GateTelegram *t) { this->telegram_ = t; }
#ifdef USE_GATE_CONTROLLER
  void set_controller(gate_controller::GateController *c) { this->controller_ = c; }
#endif

  // Raises the setup AP (and captive portal) on demand, even while the home Wi-Fi is connected.
  // Returns false if the AP is already up.
  bool start_setup_ap();

  bool canHandle(AsyncWebServerRequest *request) const override;
  void handleBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) override;
  void handleRequest(AsyncWebServerRequest *request) override;

 protected:
  void __attribute__((noinline)) config_post_(AsyncWebServerRequest *request);
  bool read_body_(AsyncWebServerRequest *request);

  web_server_base::WebServerBase *base_;
  gate_telegram::GateTelegram *telegram_{nullptr};
#ifdef USE_GATE_CONTROLLER
  gate_controller::GateController *controller_{nullptr};
#endif
  std::string password_;  // HTTP Basic, user "admin"; empty = open
  std::string body_;  // JSON POST body: read_body_() on ESP-IDF, handleBody() on other web server backends
  bool body_too_big_{false};
  const uint8_t *html_{nullptr};
  size_t html_len_{0};
  std::string_view state_{"closed"};
};

}  // namespace esphome::gate_ui
