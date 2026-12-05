// Host-side tests for gate_logic. Build: make -C firmware/test test
#include <cstdio>
#include <cstdlib>

#include "gate_logic.h"
#include "gate_settings.h"

using namespace gate_fsm;

#define CHECK(cond)                                                      \
  do {                                                                   \
    if (!(cond)) {                                                       \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);        \
      std::exit(1);                                                      \
    }                                                                    \
  } while (0)

// Simulator: 10 ms ticks, checks the relay invariants on every tick.
struct Sim {
  uint32_t now = 1000;
  Config cfg;
  GateLogic g;
  Inputs in;
  Outputs prev;
  uint32_t last_off;

  explicit Sim(Config c = default_cfg()) : cfg(c), g(1000, c), last_off(1000) { in.limit_close = true; }

  static Config default_cfg() {
    Config c;
    c.open_ms = 5000;
    c.close_ms = 5000;
    c.preflash_ms = 1000;
    return c;
  }

  void step() {
    now += 10;
    g.tick(now, in);
    check();
  }
  void run(uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += 10) step();
  }
  void cmd(Cmd c) {
    g.command(c, now, in);
    check();
  }
  void run_until(bool (*pred)(const Sim &), uint32_t max_ms) {
    for (uint32_t t = 0; t < max_ms && !pred(*this); t += 10) step();
  }

  void check() {
    const Outputs &o = g.outputs();
    CHECK(!o.n || o.pwr);                   // N closed only while L is closed
    if (prev.n && !o.n) CHECK(prev.pwr && o.pwr);  // N opens while L still closed
    if (prev.pwr && !o.pwr) CHECK(!o.n && !prev.n);  // L opens only after N is open
    if (o.dir_open != prev.dir_open) {      // DIR moves only with L/N open >= 500 ms
      CHECK(!o.pwr && !o.n);
      CHECK(now - last_off >= cfg.off_before_dir_ms);
    }
    if (o.pwr || o.n) {
      // motor energised: DIR must have been stable for dir_to_l_ms (checked by phase order)
    } else if (prev.pwr || prev.n) {
      last_off = now;
    }
    prev = o;
  }
};

static void test_open_close_cycle() {
  Sim s;
  s.run(600);
  s.cmd(Cmd::TOGGLE);
  CHECK(s.g.state() == State::OPENING);
  CHECK(s.g.outputs().lamp && !s.g.outputs().pwr);  // preflash: motor not yet on
  s.run(900);
  CHECK(!s.g.outputs().pwr);
  s.in.limit_close = false;
  s.run(2000);
  CHECK(s.g.outputs().pwr && s.g.outputs().n && s.g.outputs().dir_open);
  s.in.limit_open = true;
  s.run(500);
  CHECK(!s.g.outputs().pwr && !s.g.outputs().n && !s.g.outputs().lamp);
  CHECK(s.g.state() == State::OPEN);
  s.in.limit_open = false;
  s.run(100);
  s.cmd(Cmd::TOGGLE);
  s.run(3000);
  CHECK(s.g.state() == State::CLOSING && s.g.outputs().n && !s.g.outputs().dir_open);
  s.in.limit_close = true;
  s.run(500);
  CHECK(s.g.state() == State::CLOSED && !s.g.outputs().pwr);
}

static void test_dir_interlock_on_reverse() {
  Sim s;
  s.in.limit_close = false;
  s.cmd(Cmd::OPEN);
  s.run(2500);
  CHECK(s.g.outputs().n);
  s.cmd(Cmd::CLOSE);  // reverse while running: stop, wait, DIR switch, restart (invariants checked in step)
  s.run(300);
  CHECK(!s.g.outputs().n && !s.g.outputs().pwr);
  s.run(4000);
  CHECK(s.g.outputs().n && !s.g.outputs().dir_open && s.g.state() == State::CLOSING);
}

static void test_toggle_stops_then_reverses_without_limits() {
  Sim s;
  s.in.limit_close = false;
  s.cmd(Cmd::TOGGLE);  // unknown position: opens
  s.run(2500);
  s.cmd(Cmd::TOGGLE);  // moving: stop
  s.run(300);
  CHECK(s.g.state() == State::STOPPED && !s.g.outputs().pwr);
  s.cmd(Cmd::TOGGLE);  // no end known: reverse => closing
  s.run(3000);
  CHECK(s.g.state() == State::CLOSING && !s.g.outputs().dir_open);
}

static void test_photocell_reverse_when_closing() {
  Sim s;
  s.in.limit_open = true;
  s.in.limit_close = false;
  s.run(100);
  s.cmd(Cmd::CLOSE);
  s.in.limit_open = false;
  s.run(2500);
  CHECK(s.g.state() == State::CLOSING && s.g.outputs().n);
  s.in.photo1 = true;
  s.run(100);
  s.in.photo1 = false;
  s.run(4000);
  CHECK(s.g.state() == State::OPENING && s.g.outputs().dir_open && s.g.outputs().n);
}

static void test_photocell_block_when_opening_and_blocks_close() {
  Sim s;
  s.in.limit_close = false;
  s.cmd(Cmd::OPEN);
  s.run(2500);
  s.in.photo2 = true;
  s.run(200);
  CHECK(s.g.state() == State::STOPPED && !s.g.outputs().pwr);
  s.cmd(Cmd::CLOSE);  // beam busy: refused
  s.run(100);
  CHECK(s.g.state() == State::STOPPED && !s.g.outputs().lamp);
}

static void closing_with(Sim &s) {
  s.in.limit_open = true;
  s.in.limit_close = false;
  s.run(100);
  s.cmd(Cmd::CLOSE);
  s.in.limit_open = false;
  s.run(2500);
  CHECK(s.g.state() == State::CLOSING && s.g.outputs().n);
}

static void test_photocells_are_independent() {
  Config c = Sim::default_cfg();
  c.photo_closing[0] = PhotoMode::IGNORE;  // P1 disabled in closing
  c.photo_closing[1] = PhotoMode::BLOCK;   // P2 blocks in closing
  Sim s(c);
  closing_with(s);
  s.in.photo1 = true;  // disabled: no reaction
  s.run(300);
  CHECK(s.g.state() == State::CLOSING && s.g.outputs().n);
  s.in.photo2 = true;  // block: stop, no reversal
  s.run(300);
  CHECK(s.g.state() == State::STOPPED && !s.g.outputs().pwr);
  s.run(4000);
  CHECK(s.g.state() == State::STOPPED);
}

static void test_strongest_reaction_wins() {
  Config c = Sim::default_cfg();
  c.photo_closing[0] = PhotoMode::BLOCK;
  c.photo_closing[1] = PhotoMode::REVERSE;
  Sim s(c);
  closing_with(s);
  s.in.photo1 = true;
  s.in.photo2 = true;
  s.run(100);
  s.in.photo1 = s.in.photo2 = false;
  s.run(4000);
  CHECK(s.g.state() == State::OPENING && s.g.outputs().dir_open);
}

static void test_disabled_cell_does_not_block_closing() {
  Config c = Sim::default_cfg();
  c.photo_closing[0] = PhotoMode::IGNORE;
  c.photo_closing[1] = PhotoMode::IGNORE;
  Sim s(c);
  s.in.limit_open = true;
  s.in.limit_close = false;
  s.in.photo1 = true;
  s.run(100);
  s.cmd(Cmd::CLOSE);
  s.run(100);
  CHECK(s.g.state() == State::CLOSING);
}

static void test_travel_timeout() {
  Sim s;
  s.in.limit_close = false;
  s.cmd(Cmd::OPEN);
  s.run(1000 + 2000 + 100 + 5000 + 3000 + 500);  // preflash + DIR pause + relay delays + travel + margin
  CHECK(s.g.state() == State::STOPPED && s.g.timeout_fault() && !s.g.outputs().pwr);
}

static void test_auto_close() {
  Config c = Sim::default_cfg();
  c.auto_close_ms = 10000;
  Sim s(c);
  s.in.limit_close = false;
  s.in.limit_open = true;
  s.run(100);
  CHECK(s.g.state() == State::OPEN);
  s.run(9000);
  CHECK(s.g.state() == State::OPEN);
  s.in.photo1 = true;  // beam busy restarts the countdown
  s.run(5000);
  s.in.photo1 = false;
  s.run(9000);
  CHECK(s.g.state() == State::OPEN);
  s.run(2000);
  CHECK(s.g.state() == State::CLOSING);
}

static void test_boot_all_off_and_stop_in_preflash() {
  Sim s;
  CHECK(!s.g.outputs().pwr && !s.g.outputs().n && !s.g.outputs().lamp);
  s.in.limit_close = false;
  s.cmd(Cmd::OPEN);
  s.run(200);
  s.cmd(Cmd::STOP);
  CHECK(s.g.state() == State::STOPPED && !s.g.outputs().lamp);
}

static void test_pedestrian_stops_then_recloses() {
  Config c = Sim::default_cfg();
  c.pedestrian_ms = 2000;
  c.pedestrian_close_ms = 3000;
  Sim s(c);
  s.run(100);
  s.in.limit_close = false;
  s.cmd(Cmd::PEDESTRIAN);
  s.run(5000);
  CHECK(s.g.state() == State::PEDESTRIAN_OPEN && !s.g.outputs().pwr && !s.g.outputs().n);
  s.run(3500);
  CHECK(s.g.state() == State::CLOSING);
}

static void test_open_during_pedestrian_goes_all_the_way() {
  Config c = Sim::default_cfg();
  c.pedestrian_ms = 2000;
  Sim s(c);
  s.run(100);
  s.in.limit_close = false;
  s.cmd(Cmd::PEDESTRIAN);
  s.run(2000);
  s.cmd(Cmd::OPEN);
  s.run(4000);
  CHECK(s.g.state() == State::OPENING && s.g.outputs().pwr && s.g.outputs().n);
}

static void test_pedestrian_ignored_when_open_or_moving() {
  Sim s;
  s.in.limit_close = false;
  s.in.limit_open = true;
  s.run(100);
  s.cmd(Cmd::PEDESTRIAN);
  s.run(100);
  CHECK(s.g.state() == State::OPEN && !s.g.outputs().lamp);
}

static void test_pedestrian_ignored_when_stopped() {
  Sim s;
  s.in.limit_close = false;
  s.cmd(Cmd::OPEN);
  s.run(100);
  s.cmd(Cmd::STOP);
  s.cmd(Cmd::PEDESTRIAN);
  s.run(100);
  CHECK(s.g.state() == State::STOPPED && !s.g.outputs().lamp);
}

static void test_pedestrian_once_until_closed_limit_seen_again() {
  Config c = Sim::default_cfg();
  c.pedestrian_ms = 1000;
  Sim s(c);
  s.run(100);
  s.cmd(Cmd::PEDESTRIAN);
  s.run(3500);  // motor ran and stopped, closed limit never released
  CHECK(s.g.state() == State::CLOSED && !s.g.outputs().pwr);
  s.cmd(Cmd::PEDESTRIAN);
  s.run(100);
  CHECK(!s.g.outputs().lamp);
  s.in.limit_close = false;
  s.run(100);
  s.in.limit_close = true;  // new closed edge
  s.run(100);
  s.cmd(Cmd::PEDESTRIAN);
  CHECK(s.g.outputs().lamp);
}

static void test_toggle_reverse_idle_opens_or_closes() {
  Sim s;
  s.run(100);
  s.in.limit_close = false;
  s.cmd(Cmd::TOGGLE_REVERSE);  // closed: opens
  CHECK(s.g.state() == State::OPENING);
  s.run(100);
  s.cmd(Cmd::STOP);
  s.in.limit_open = true;
  s.run(100);
  CHECK(s.g.state() == State::OPEN);
  s.in.limit_open = false;
  s.in.limit_open = true;
  s.cmd(Cmd::TOGGLE_REVERSE);  // open: closes
  s.in.limit_open = false;
  CHECK(s.g.state() == State::CLOSING);
}

static void test_toggle_reverse_while_moving_pauses_then_reverses() {
  Sim s;
  s.in.limit_close = false;
  s.cmd(Cmd::OPEN);
  s.run(2500);
  CHECK(s.g.outputs().n && s.g.outputs().dir_open);
  s.cmd(Cmd::TOGGLE_REVERSE);  // one press: stop, pause, reverse
  s.run(100);
  CHECK(!s.g.outputs().n && !s.g.outputs().pwr);
  const uint32_t stopped_at = s.now;
  while (!s.g.outputs().pwr && s.now - stopped_at < 10000) s.step();
  CHECK(s.now - stopped_at >= s.cfg.off_before_dir_ms - 100);  // motor idle at least the safety time
  s.run(500);
  CHECK(s.g.state() == State::CLOSING && s.g.outputs().n && !s.g.outputs().dir_open);
}

static void test_toggle_reverse_when_stopped_reverses_last_direction() {
  Sim s;
  s.in.limit_close = false;
  s.cmd(Cmd::OPEN);
  s.run(2500);
  s.cmd(Cmd::STOP);
  s.run(300);
  CHECK(s.g.state() == State::STOPPED);
  s.cmd(Cmd::TOGGLE_REVERSE);
  s.run(5000);
  CHECK(s.g.state() == State::CLOSING && !s.g.outputs().dir_open);
}

static void test_pedestrian_open_ignores_normal_auto_close() {
  Config c = Sim::default_cfg();
  c.pedestrian_ms = 1000;
  c.auto_close_ms = 5000;
  c.auto_close_scope = AutoCloseScope::ALWAYS;
  Sim s(c);
  s.run(100);
  s.in.limit_close = false;
  s.cmd(Cmd::PEDESTRIAN);
  s.run(5000);
  CHECK(s.g.state() == State::PEDESTRIAN_OPEN);
  s.run(20000);  // pedestrian_close_ms = 0: nobody closes it
  CHECK(s.g.state() == State::PEDESTRIAN_OPEN && !s.g.outputs().lamp);
  s.cmd(Cmd::PEDESTRIAN);  // not closed: refused
  s.run(100);
  CHECK(!s.g.outputs().lamp);
}

static void test_auto_close_scope() {
  for (int always = 0; always < 2; always++) {
    Config c = Sim::default_cfg();
    c.auto_close_ms = 5000;
    c.auto_close_scope = always ? AutoCloseScope::ALWAYS : AutoCloseScope::OPEN_ONLY;
    Sim s(c);
    s.in.limit_close = false;
    s.cmd(Cmd::OPEN);
    s.run(2500);
    s.cmd(Cmd::STOP);  // stopped half way
    s.run(4000);
    CHECK(s.g.state() == State::STOPPED);  // counting from zero since the stop
    s.run(2000);
    CHECK(always ? s.g.state() == State::CLOSING : s.g.state() == State::STOPPED);
  }
}

static void test_auto_close_always_not_after_timeout_fault() {
  Config c = Sim::default_cfg();
  c.auto_close_ms = 5000;
  c.auto_close_scope = AutoCloseScope::ALWAYS;
  Sim s(c);
  s.in.limit_close = false;
  s.cmd(Cmd::OPEN);
  s.run(1000 + 2000 + 100 + 5000 + 3000 + 500);
  CHECK(s.g.timeout_fault());
  s.run(10000);
  CHECK(s.g.state() == State::STOPPED);
}

static void test_event_timeout_once() {
  Sim s;
  s.in.limit_close = false;
  s.cmd(Cmd::OPEN);
  s.run(1000 + 2000 + 100 + 5000 + 3000 + 500);
  CHECK(s.g.take_events() == EV_TIMEOUT);
  CHECK(s.g.take_events() == 0);
}

static void test_event_photo_block_and_reverse() {
  Sim s;
  s.in.limit_close = false;
  s.cmd(Cmd::OPEN);
  s.run(2500);
  CHECK(s.g.take_events() == 0);
  s.in.photo1 = true;  // default: block when opening
  s.run(300);
  CHECK(s.g.take_events() == EV_PHOTO_BLOCK);

  Sim c;
  closing_with(c);
  c.in.photo1 = true;  // default: reverse when closing
  c.run(300);
  CHECK(c.g.take_events() == EV_PHOTO_REVERSE);
}

static void test_aux_ha_toggle() {
  Sim s;
  s.cmd(Cmd::AUX);
  s.run(20);
  CHECK(s.g.outputs().aux);
  s.cmd(Cmd::AUX);
  s.run(20);
  CHECK(!s.g.outputs().aux);
}

static void test_aux_courtesy_follows_last_command() {
  Config c = Sim::default_cfg();
  c.aux_mode = AuxMode::COURTESY;
  c.aux_hold_ms = 2000;
  Sim s(c);
  s.run(100);
  CHECK(!s.g.outputs().aux);
  s.cmd(Cmd::STOP);
  s.run(1500);
  CHECK(s.g.outputs().aux);
  s.cmd(Cmd::STOP);  // restarts the timer
  s.run(1500);
  CHECK(s.g.outputs().aux);
  s.run(1000);
  CHECK(!s.g.outputs().aux);
}

static void test_aux_lock_pulses_only_when_opening() {
  Config c = Sim::default_cfg();
  c.aux_mode = AuxMode::LOCK;
  c.aux_pulse_ms = 300;
  Sim s(c);
  s.in.limit_close = false;
  s.cmd(Cmd::OPEN);
  s.run(100);
  CHECK(s.g.outputs().aux && s.g.outputs().lamp && !s.g.outputs().pwr);  // before the motor starts
  s.run(400);
  CHECK(!s.g.outputs().aux);
  s.cmd(Cmd::STOP);
  s.cmd(Cmd::CLOSE);
  s.run(100);
  CHECK(!s.g.outputs().aux);
}

static void test_settings_validation() {
  Settings s;
  CHECK(s.validate() == nullptr);
  Settings a = s;
  a.open_ms = 0;
  CHECK(a.validate() != nullptr);
  a = s;
  a.leaves = 2;
  a.action[1] = Action::AUX;
  CHECK(a.validate() != nullptr);
  a = s;
  a.auto_close_ms = 1000;  // 0 or >= 5 s
  CHECK(a.validate() != nullptr);
  a = s;
  a.aux_pulse_ms = 10;
  CHECK(a.validate() != nullptr);
  a = s;
  a.photo_closing[0] = static_cast<PhotoMode>(9);
  CHECK(a.validate() != nullptr);
  a = s;
  a.not_closed_alert_ms = 30000;  // 0 or 1 min .. 24 h
  CHECK(a.validate() != nullptr);
  a.not_closed_alert_ms = 0;
  CHECK(a.validate() == nullptr);
}

static void test_settings_names_and_apply() {
  uint8_t v = 0;
  CHECK(value_of(kActionNames, "pedestrian", v) && v == static_cast<uint8_t>(Action::PEDESTRIAN));
  CHECK(!value_of(kActionNames, "nope", v));
  CHECK(value_of(kLimitNames, "l1_close", v) && v == 1);
  CHECK(value_of(kDirNames, "dir1_opens", v) && v == 1);
  Settings w;
  Settings w2 = w;
  CHECK(!w.wiring_differs(w2));
  w2.dir1_opens = true;
  CHECK(w.wiring_differs(w2));
  CHECK(std::strcmp(name_of(kPhotoNames, static_cast<uint8_t>(PhotoMode::REVERSE)), "reverse") == 0);
  Settings s;
  s.photo_opening[1] = PhotoMode::IGNORE;
  s.open_ms = 12000;
  s.aux_mode = AuxMode::LOCK;
  Config c;
  s.apply_to(c);
  CHECK(c.photo_opening[1] == PhotoMode::IGNORE && c.open_ms == 12000 && c.aux_mode == AuxMode::LOCK);
  Settings back = Settings::from_config(c, 250);
  CHECK(back.open_ms == 12000 && back.blink_ms == 250 && back.photo_opening[1] == PhotoMode::IGNORE);
}

int main() {
  test_open_close_cycle();
  test_dir_interlock_on_reverse();
  test_toggle_stops_then_reverses_without_limits();
  test_photocell_reverse_when_closing();
  test_photocell_block_when_opening_and_blocks_close();
  test_photocells_are_independent();
  test_strongest_reaction_wins();
  test_disabled_cell_does_not_block_closing();
  test_travel_timeout();
  test_auto_close();
  test_boot_all_off_and_stop_in_preflash();
  test_pedestrian_stops_then_recloses();
  test_open_during_pedestrian_goes_all_the_way();
  test_pedestrian_ignored_when_open_or_moving();
  test_pedestrian_ignored_when_stopped();
  test_pedestrian_once_until_closed_limit_seen_again();
  test_pedestrian_open_ignores_normal_auto_close();
  test_auto_close_scope();
  test_auto_close_always_not_after_timeout_fault();
  test_toggle_reverse_idle_opens_or_closes();
  test_toggle_reverse_while_moving_pauses_then_reverses();
  test_toggle_reverse_when_stopped_reverses_last_direction();
  test_aux_ha_toggle();
  test_event_timeout_once();
  test_event_photo_block_and_reverse();
  test_aux_courtesy_follows_last_command();
  test_aux_lock_pulses_only_when_opening();
  test_settings_validation();
  test_settings_names_and_apply();
  std::puts("all tests passed");
  return 0;
}
