#include "gate_controller.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome::gate_controller {

static const char *const TAG = "gate_controller";

cover::CoverTraits GateController::get_traits() {
  cover::CoverTraits traits;
  traits.set_is_assumed_state(true);
  traits.set_supports_position(false);
  traits.set_supports_stop(true);
  traits.set_supports_toggle(true);
  return traits;
}

void GateController::set_input(uint8_t idx, binary_sensor::BinarySensor *s) {
  this->inputs_[idx] = s;
  s->add_on_state_callback([this, idx](bool on) {
    if (on) this->on_input_(idx);
  });
}

static bool to_cmd(gate_fsm::Action a, gate_fsm::Cmd &c) {
  using gate_fsm::Action;
  using gate_fsm::Cmd;
  switch (a) {
    case Action::OPEN: c = Cmd::OPEN; return true;
    case Action::CLOSE: c = Cmd::CLOSE; return true;
    case Action::TOGGLE: c = Cmd::TOGGLE; return true;
    case Action::TOGGLE_REVERSE: c = Cmd::TOGGLE_REVERSE; return true;
    case Action::STOP: c = Cmd::STOP; return true;
    case Action::PEDESTRIAN: c = Cmd::PEDESTRIAN; return true;
    case Action::AUX: c = Cmd::AUX; return true;
    default: return false;
  }
}

// Actions fire on the activation edge only.
void GateController::on_input_(uint8_t idx) {
  if (this->logic_ == nullptr) return;
  const uint32_t now = millis();
  if (idx >= 2) {
    const uint8_t ch = idx - 2;
    if ((this->rf_seen_ & (1u << ch)) && now - this->rf_last_[ch] < this->settings_.rf_lockout_ms) return;
    this->rf_seen_ |= 1u << ch;
    this->rf_last_[ch] = now;
  }
  gate_fsm::Cmd c;
  if (to_cmd(this->settings_.action[idx], c)) this->logic_->command(c, now, this->read_inputs_());
}

void GateController::command(gate_fsm::Cmd c) {
  if (this->logic_ != nullptr) this->logic_->command(c, millis(), this->read_inputs_());
}

const char *GateController::state_name() const {
  switch (this->logic_ == nullptr ? gate_fsm::State::UNKNOWN : this->logic_->state()) {
    case gate_fsm::State::CLOSED: return "closed";
    case gate_fsm::State::OPEN: return "open";
    case gate_fsm::State::OPENING: return "opening";
    case gate_fsm::State::CLOSING: return "closing";
    case gate_fsm::State::STOPPED: return "stopped";
    case gate_fsm::State::PEDESTRIAN_OPEN: return "pedestrian";
    default: return "unknown";
  }
}

std::string GateController::state_text() const {
  switch (this->logic_ == nullptr ? gate_fsm::State::UNKNOWN : this->logic_->state()) {
    case gate_fsm::State::CLOSED: return "Chiuso";
    case gate_fsm::State::OPEN: return "Aperto";
    case gate_fsm::State::OPENING: return "In apertura";
    case gate_fsm::State::CLOSING: return "In chiusura";
    case gate_fsm::State::STOPPED: return "Fermo a metà corsa";
    case gate_fsm::State::PEDESTRIAN_OPEN: return "Aperto pedonale";
    default: return "Sconosciuto";
  }
}

std::string GateController::command_reply(gate_fsm::Cmd c) {
  using gate_fsm::Cmd;
  using gate_fsm::Phase;
  using gate_fsm::State;
  if (this->logic_ == nullptr) return "Non pronto";
  const State before = this->logic_->state();
  const bool moving_before = !this->idle();
  this->command(c);
  const bool moving_after = !this->idle();
  switch (c) {
    case Cmd::OPEN:
      if (before == State::OPEN) return "Già aperto";
      if (before == State::OPENING) return "Già in apertura";
      if (!moving_after) return "Apertura non accettata (stato: " + this->state_text() + ")";
      this->watch_ = true;
      return moving_before ? "Inversione: il cancello si ferma e poi si apre" : "In apertura";
    case Cmd::CLOSE: {
      if (before == State::CLOSED) return "Già chiuso";
      if (before == State::CLOSING) return "Già in chiusura";
      if (!moving_after) {
        const gate_fsm::Inputs in = this->read_inputs_();
        if (in.photo1 || in.photo2) return "Chiusura non accettata: fotocellula occupata";
        return "Chiusura non accettata (stato: " + this->state_text() + ")";
      }
      this->watch_ = true;
      return moving_before ? "Inversione: il cancello si ferma e poi si chiude" : "In chiusura";
    }
    case Cmd::STOP:
      this->watch_ = false;
      return moving_before ? "Fermato" : "Il cancello è già fermo (" + this->state_text() + ")";
    case Cmd::PEDESTRIAN:
      if (moving_after && !moving_before) {
        this->watch_ = true;
        return "Pedonale avviato";
      }
      return "Pedonale non accettato (stato: " + this->state_text() + ")";
    default:
      return "Comando eseguito";
  }
}

// Called on a state change: when a chat-driven movement is over, say where the gate ended up.
bool GateController::report_final_(gate_fsm::State st) {
  if (!this->watch_ || st == gate_fsm::State::OPENING || st == gate_fsm::State::CLOSING) return false;
  this->watch_ = false;
  if (this->notifier_ == nullptr) return false;
  this->notifier_(this->state_text());
  return true;
}

void GateController::push_settings_() {
  gate_fsm::Config c = this->cfg_;
  this->settings_.apply_to(c);
  this->logic_->set_config(c);
  this->lamp_blink_ms_ = this->settings_.blink_ms;
}

const char *GateController::apply_settings(const gate_fsm::Settings &s) {
  if (const char *err = s.validate()) return err;
  if (s.wiring_differs(this->settings_) && !this->idle()) return "ferma il cancello prima di cambiare finecorsa o direzione";
  this->settings_ = s;
  this->pref_.save(&this->settings_);
  global_preferences->sync();
  this->push_settings_();
  return nullptr;
}

gate_fsm::Inputs GateController::read_inputs_() const {
  gate_fsm::Inputs in;
  in.photo1 = this->photo1_ != nullptr && this->photo1_->state;
  in.photo2 = this->photo2_ != nullptr && this->photo2_->state;
  // limit_open_ / limit_close_ are the physical L1 / L2 inputs; the UI says which one is which.
  auto *lim_open = this->settings_.limits_swapped ? this->limit_close_ : this->limit_open_;
  auto *lim_close = this->settings_.limits_swapped ? this->limit_open_ : this->limit_close_;
  in.limit_open = lim_open != nullptr && lim_open->state;
  in.limit_close = lim_close != nullptr && lim_close->state;
  // 2 leaves, one contact per leaf: the same swap says which input belongs to leaf 1.
  in.leaf_end1 = in.limit_open;
  in.leaf_end2 = in.limit_close;
  return in;
}

void GateController::apply_outputs_(bool force) {
  const gate_fsm::Outputs &o = this->logic_->outputs();
  // With 2 leaves the AUX relay is the neutral of leaf 2 (AUX COM wired to N).
  const bool two = this->settings_.leaves == 2;
  const bool aux = two ? o.n2 : o.aux;
  // Order matters when several relays change in the same tick: neutrals open first, close last.
  if (force || o.n != this->applied_.n) {
    if (!o.n) this->n_->set_state(false);
  }
  if (this->aux_ != nullptr && (force || aux != this->aux_level_) && !aux) this->aux_->set_state(false);
  if (force || o.pwr != this->applied_.pwr) this->pwr_->set_state(o.pwr);
  const bool dir = o.dir_open != this->settings_.dir1_opens;
  if (force || dir != this->dir_level_) this->dir_->set_state(dir);
  this->dir_level_ = dir;
  if (force || o.n != this->applied_.n) {
    if (o.n) this->n_->set_state(true);
  }
  if (this->aux_ != nullptr && (force || aux != this->aux_level_) && aux) this->aux_->set_state(true);
  this->aux_level_ = aux;
  if (o.lamp && !this->applied_.lamp) this->lamp_on_since_ = millis();
  this->applied_ = o;
  this->apply_lamp_(force);
}

void GateController::apply_lamp_(bool force) {
  if (this->lamp_ == nullptr) return;
  bool level = this->applied_.lamp;
  if (level && this->lamp_blink_ms_ > 0) level = ((millis() - this->lamp_on_since_) / this->lamp_blink_ms_) % 2 == 0;
  if (force || level != this->lamp_level_) this->lamp_->set_state(level);
  this->lamp_level_ = level;
}

void GateController::setup() {
  this->settings_ = gate_fsm::Settings::from_config(this->cfg_, this->lamp_blink_ms_);
  this->pref_ = global_preferences->make_preference<gate_fsm::Settings>(fnv1_hash("gate_settings"));
  gate_fsm::Settings saved;
  struct V1Blob {
    uint8_t data[gate_fsm::kV1Size];
  };
  V1Blob v1;
  ESPPreferenceObject pref_v1 = global_preferences->make_preference<V1Blob>(fnv1_hash("gate_settings"));
  if (this->pref_.load(&saved)) {
    if (saved.version == gate_fsm::Settings::kVersion && saved.validate() == nullptr) {
      this->settings_ = saved;
    } else {
      ESP_LOGW(TAG, "Stored settings are invalid, using the YAML defaults");
    }
  } else if (pref_v1.load(&v1) && v1.data[0] == 1) {
    // Firmware update from the 1-leaf layout: keep the user's settings.
    saved = gate_fsm::Settings::migrate_v1(v1.data, this->settings_);
    if (saved.validate() == nullptr) {
      this->settings_ = saved;
      this->pref_.save(&this->settings_);
      global_preferences->sync();
      ESP_LOGI(TAG, "Settings migrated from v1");
    } else {
      ESP_LOGW(TAG, "Stored v1 settings are invalid, using the YAML defaults");
    }
  }
  gate_fsm::Config c = this->cfg_;
  this->settings_.apply_to(c);
  this->lamp_blink_ms_ = this->settings_.blink_ms;
  this->logic_ = new gate_fsm::GateLogic(millis(), c);  // NOLINT
  this->apply_outputs_(true);  // safe state: everything off
}

void GateController::loop() {
  const gate_fsm::Inputs in = this->read_inputs_();
  const uint32_t now = millis();
  this->logic_->tick(now, in);
  this->apply_outputs_(false);
  this->check_events_(now);
  this->publish_();
}

void GateController::notify_(NotifyKind kind, const std::string &text) {
  if (this->notifier_ == nullptr) return;
  const uint32_t now = millis();
  if (kind < N_STATE) {
    if ((this->notify_seen_ & (1u << kind)) && now - this->notify_last_[kind] < 10000) return;
    this->notify_seen_ |= 1u << kind;
    this->notify_last_[kind] = now;
  }
  this->notifier_(text);
}

void GateController::check_events_(uint32_t now) {
  const uint8_t ev = this->logic_->take_events();
  if (ev & gate_fsm::EV_TIMEOUT) {
    ESP_LOGW(TAG, "travel timeout");
    if (this->settings_.notify_timeout)
      this->notify_(N_TIMEOUT, "Timeout di corsa: il cancello si è fermato senza raggiungere il finecorsa");
  }
  if ((ev & (gate_fsm::EV_PHOTO_BLOCK | gate_fsm::EV_PHOTO_REVERSE | gate_fsm::EV_PHOTO_WAIT)) &&
      this->settings_.notify_photo)
    this->notify_(N_PHOTO, (ev & gate_fsm::EV_PHOTO_WAIT)
                               ? "Fotocellula intervenuta: il cancello è in pausa e aprirà quando il fascio è libero"
                           : (ev & gate_fsm::EV_PHOTO_REVERSE) ? "Fotocellula intervenuta: il cancello ha invertito"
                                                               : "Fotocellula intervenuta: il cancello si è fermato");

  if (this->logic_->state() == gate_fsm::State::CLOSED) {
    this->not_closed_armed_ = false;
    this->not_closed_sent_ = false;
  } else if (!this->not_closed_armed_) {
    this->not_closed_armed_ = true;
    this->not_closed_since_ = now;
  } else if (!this->not_closed_sent_ && this->settings_.notify_not_closed && this->settings_.not_closed_alert_ms > 0 &&
             now - this->not_closed_since_ >= this->settings_.not_closed_alert_ms) {
    this->not_closed_sent_ = true;
    this->notify_(N_NOT_CLOSED, "Il cancello non è chiuso da " + std::to_string((now - this->not_closed_since_) / 60000) +
                                    " min (stato: " + this->state_text() + ")");
  }
}

void GateController::publish_() {
  const gate_fsm::State st = this->logic_->state();
  const gate_fsm::Phase ph = this->logic_->phase();
  if (this->published_once_ && st == this->published_state_ && ph == this->published_phase_) return;
  if (st != this->published_state_ || !this->published_once_) ESP_LOGI(TAG, "state=%d phase=%d", (int) st, (int) ph);
  const bool state_changed = this->published_once_ && st != this->published_state_;
  this->published_state_ = st;
  this->published_phase_ = ph;
  this->published_once_ = true;
  const bool reported = state_changed && this->report_final_(st);
  if (state_changed && !reported && this->settings_.notify_state) {
    if (st == gate_fsm::State::OPEN) this->notify_(N_STATE, "Cancello aperto");
    else if (st == gate_fsm::State::CLOSED) this->notify_(N_STATE, "Cancello chiuso");
    else if (st == gate_fsm::State::PEDESTRIAN_OPEN) this->notify_(N_STATE, "Cancello aperto (pedonale)");
  }

  switch (st) {
    case gate_fsm::State::OPEN:
      this->position = cover::COVER_OPEN;
      this->current_operation = cover::COVER_OPERATION_IDLE;
      break;
    case gate_fsm::State::CLOSED:
      this->position = cover::COVER_CLOSED;
      this->current_operation = cover::COVER_OPERATION_IDLE;
      break;
    case gate_fsm::State::OPENING:
      this->position = 0.5f;
      this->current_operation = cover::COVER_OPERATION_OPENING;
      break;
    case gate_fsm::State::CLOSING:
      this->position = 0.5f;
      this->current_operation = cover::COVER_OPERATION_CLOSING;
      break;
    default:
      this->position = 0.5f;
      this->current_operation = cover::COVER_OPERATION_IDLE;
      break;
  }
  this->publish_state(false);
}

void GateController::control(const cover::CoverCall &call) {
  if (this->logic_ == nullptr) return;
  const gate_fsm::Inputs in = this->read_inputs_();
  if (call.get_stop()) {
    this->logic_->command(gate_fsm::Cmd::STOP, millis(), in);
  } else if (call.get_toggle().has_value()) {
    this->logic_->command(gate_fsm::Cmd::TOGGLE, millis(), in);
  } else if (call.get_position().has_value()) {
    const float p = *call.get_position();
    this->logic_->command(p >= 0.5f ? gate_fsm::Cmd::OPEN : gate_fsm::Cmd::CLOSE, millis(), in);
  }
}

void GateController::dump_config() {
  LOG_COVER("", "Gate Controller", this);
  ESP_LOGCONFIG(TAG, "  AUX output: %s, leaves: %u", this->aux_ != nullptr ? "yes" : "no",
                (unsigned) this->settings_.leaves);
  ESP_LOGCONFIG(TAG,
                "  Open/close duration: %u/%u ms, pre-flash: %u ms, auto-close: %u ms\n"
                "  Off before DIR: %u ms, DIR->L delay: %u ms, L->N delay: %u ms, lamp blink: %u ms",
                (unsigned) this->cfg_.open_ms, (unsigned) this->cfg_.close_ms, (unsigned) this->cfg_.preflash_ms,
                (unsigned) this->cfg_.auto_close_ms, (unsigned) this->cfg_.off_before_dir_ms,
                (unsigned) this->cfg_.dir_to_l_ms, (unsigned) this->cfg_.l_to_n_ms, (unsigned) this->lamp_blink_ms_);
}

}  // namespace esphome::gate_controller
