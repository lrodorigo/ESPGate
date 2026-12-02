#pragma once

#include <string_view>

#include "esphome/core/component.h"
#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/components/gate_telegram/gate_telegram.h"

namespace esphome::gate_ui {

// Serves the configuration page. Preview version: API is mocked, nothing is persisted yet.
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

  void set_telegram(gate_telegram::GateTelegram *t) { this->telegram_ = t; }

  bool canHandle(AsyncWebServerRequest *request) const override;
  void handleRequest(AsyncWebServerRequest *request) override;

 protected:
  web_server_base::WebServerBase *base_;
  gate_telegram::GateTelegram *telegram_{nullptr};
  const uint8_t *html_{nullptr};
  size_t html_len_{0};
  std::string_view state_{"closed"};
};

}  // namespace esphome::gate_ui
