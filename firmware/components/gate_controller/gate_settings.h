#pragma once
// Runtime settings edited from the web UI. Plain C++ (no ESPHome): persisted as a blob and host-tested.
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "gate_logic.h"

namespace gate_fsm {

enum class Action : uint8_t { DISABLED, OPEN, CLOSE, TOGGLE, STOP, PEDESTRIAN, AUX, TOGGLE_REVERSE };

// Input slots: B1, B2, RF1..RF4.
constexpr int kInputs = 6;

struct Settings {
  uint8_t version = 1;
  uint8_t leaves = 1;  // 2 is stored but not driven yet
  bool limits_swapped = false;  // false: L1 = open, L2 = close
  bool dir1_opens = false;    // false: DIR2 (relay energised) opens, DIR1 (at rest) closes
  // Which events are sent to Telegram.
  bool notify_timeout = true;
  bool notify_photo = false;
  bool notify_not_closed = true;
  bool notify_state = false;  // open / closed / pedestrian reached
  PhotoMode photo_closing[2] = {PhotoMode::REVERSE, PhotoMode::REVERSE};
  PhotoMode photo_opening[2] = {PhotoMode::BLOCK, PhotoMode::BLOCK};
  Action action[kInputs] = {Action::TOGGLE, Action::CLOSE, Action::TOGGLE, Action::OPEN, Action::CLOSE, Action::DISABLED};
  AuxMode aux_mode = AuxMode::MANUAL;
  AutoCloseScope auto_close_scope = AutoCloseScope::OPEN_ONLY;
  uint32_t delay_open_ms = 3000;   // 2 leaves only
  uint32_t delay_close_ms = 2000;  // 2 leaves only
  uint32_t open_ms = 25000;
  uint32_t close_ms = 25000;
  uint32_t margin_ms = 3000;
  uint32_t preflash_ms = 3000;
  uint32_t blink_ms = 500;
  uint32_t auto_close_ms = 0;
  uint32_t rf_lockout_ms = 1000;
  uint32_t pedestrian_ms = 6000;
  uint32_t pedestrian_close_ms = 0;
  uint32_t aux_hold_ms = 120000;
  uint32_t aux_pulse_ms = 1000;
  uint32_t not_closed_alert_ms = 600000;  // not closed for this long: notify. 0 = off

  // Start from the YAML values for everything the UI does not edit.
  static Settings from_config(const Config &c, uint32_t blink_ms) {
    Settings s;
    s.open_ms = c.open_ms;
    s.close_ms = c.close_ms;
    s.margin_ms = c.travel_margin_ms;
    s.preflash_ms = c.preflash_ms;
    s.auto_close_ms = c.auto_close_ms;
    s.blink_ms = blink_ms;
    for (int i = 0; i < 2; i++) {
      s.photo_closing[i] = c.photo_closing[i];
      s.photo_opening[i] = c.photo_opening[i];
    }
    return s;
  }

  void apply_to(Config &c) const {
    c.open_ms = open_ms;
    c.close_ms = close_ms;
    c.travel_margin_ms = margin_ms;
    c.preflash_ms = preflash_ms;
    c.auto_close_ms = auto_close_ms;
    c.auto_close_scope = auto_close_scope;
    c.pedestrian_ms = pedestrian_ms;
    c.pedestrian_close_ms = pedestrian_close_ms;
    c.aux_mode = aux_mode;
    c.aux_hold_ms = aux_hold_ms;
    c.aux_pulse_ms = aux_pulse_ms;
    for (int i = 0; i < 2; i++) {
      c.photo_closing[i] = photo_closing[i];
      c.photo_opening[i] = photo_opening[i];
    }
  }

  // Limit mapping and DIR polarity may only change with the motor idle.
  bool wiring_differs(const Settings &o) const { return limits_swapped != o.limits_swapped || dir1_opens != o.dir1_opens; }

  // nullptr when valid, otherwise a message for the UI. Limits mirror the form fields in ui/config.html.
  const char *validate() const {
    if (leaves < 1 || leaves > 2) return "ante: 1 o 2";
    for (int i = 0; i < 2; i++) {
      if (static_cast<uint8_t>(photo_closing[i]) > static_cast<uint8_t>(PhotoMode::REVERSE) ||
          static_cast<uint8_t>(photo_opening[i]) > static_cast<uint8_t>(PhotoMode::REVERSE))
        return "modalita' fotocellula non valida";
    }
    for (int i = 0; i < kInputs; i++) {
      if (static_cast<uint8_t>(action[i]) > static_cast<uint8_t>(Action::TOGGLE_REVERSE)) return "azione ingresso non valida";
      if (leaves == 2 && action[i] == Action::AUX) return "AUX e' il neutro dell'anta 2: azione non ammessa con 2 ante";
    }
    if (static_cast<uint8_t>(aux_mode) > static_cast<uint8_t>(AuxMode::LOCK)) return "funzione AUX non valida";
    if (static_cast<uint8_t>(auto_close_scope) > static_cast<uint8_t>(AutoCloseScope::ALWAYS))
      return "ambito autochiusura non valido";
    if (delay_open_ms > 30000 || delay_close_ms > 30000) return "ritardo anta: 0-30 s";
    if (open_ms < 1000 || open_ms > 120000) return "corsa apertura: 1-120 s";
    if (close_ms < 1000 || close_ms > 120000) return "corsa chiusura: 1-120 s";
    if (margin_ms > 20000) return "margine timeout: 0-20 s";
    if (preflash_ms > 20000) return "pre-lampeggio: 0-20 s";
    if (blink_ms > 3000) return "periodo lampeggio: 0-3000 ms";
    if (auto_close_ms != 0 && (auto_close_ms < 5000 || auto_close_ms > 600000)) return "autochiusura: 5-600 s";
    if (rf_lockout_ms > 5000) return "blocco RF: 0-5 s";
    if (pedestrian_ms < 1000 || pedestrian_ms > 60000) return "pedonale: 1-60 s";
    if (pedestrian_close_ms > 600000) return "richiusura pedonale: 0-600 s";
    if (aux_hold_ms < 1000 || aux_hold_ms > 3600000) return "AUX spegni dopo: 1-3600 s";
    if (aux_pulse_ms < 200 || aux_pulse_ms > 5000) return "impulso AUX: 0.2-5 s";
    if (not_closed_alert_ms != 0 && (not_closed_alert_ms < 60000 || not_closed_alert_ms > 86400000))
      return "avviso non chiuso: 1-1440 min";
    return nullptr;
  }
};

struct Name {
  uint8_t value;
  const char *text;
};

constexpr Name kPhotoNames[] = {{0, "ignore"}, {1, "block"}, {2, "reverse"}};
constexpr Name kActionNames[] = {{0, "disabled"}, {1, "open"},       {2, "close"}, {3, "toggle"},
                                 {4, "stop"},     {5, "pedestrian"}, {6, "aux"},  {7, "toggle_reverse"}};
constexpr Name kAuxNames[] = {{0, "manual"}, {1, "courtesy"}, {2, "lock"}};
constexpr Name kScopeNames[] = {{0, "open_only"}, {1, "always"}};
constexpr Name kLimitNames[] = {{0, "l1_open"}, {1, "l1_close"}};
constexpr Name kDirNames[] = {{0, "dir2_opens"}, {1, "dir1_opens"}};

template <size_t N> inline const char *name_of(const Name (&t)[N], uint8_t v) {
  for (const Name &n : t)
    if (n.value == v) return n.text;
  return "";
}
template <size_t N> inline bool value_of(const Name (&t)[N], const char *s, uint8_t &out) {
  for (const Name &n : t)
    if (std::strcmp(n.text, s) == 0) {
      out = n.value;
      return true;
    }
  return false;
}

}  // namespace gate_fsm
