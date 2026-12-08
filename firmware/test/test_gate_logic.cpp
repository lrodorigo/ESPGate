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
  // Last on / off time of each neutral and of L (0 = never).
  uint32_t n_on = 0, n_off = 0, n2_on = 0, n2_off = 0, pwr_off = 0;
  bool n2_ever = false;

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
    CHECK(!o.n2 || o.pwr);
    if (prev.n && !o.n) CHECK(prev.pwr && o.pwr);  // N opens while L still closed
    if (prev.n2 && !o.n2) CHECK(prev.pwr && o.pwr);
    if (prev.pwr && !o.pwr) CHECK(!o.n && !prev.n && !o.n2 && !prev.n2);  // L opens only after both N are open
    if (cfg.leaves == 2) CHECK(!o.aux);     // AUX relay is N2, driven only through n2
    if (o.dir_open != prev.dir_open) {      // DIR moves only with L/N open >= off_before_dir_ms
      CHECK(!o.pwr && !o.n && !o.n2);
      CHECK(now - last_off >= cfg.off_before_dir_ms);
    }
    if (o.n && !prev.n) n_on = now;
    if (!o.n && prev.n) n_off = now;
    if (o.n2 && !prev.n2) n2_on = now, n2_ever = true;
    if (!o.n2 && prev.n2) n2_off = now;
    if (!o.pwr && prev.pwr) pwr_off = now;
    if (o.pwr || o.n || o.n2) {
      // motor energised: DIR must have been stable for dir_to_l_ms (checked by phase order)
    } else if (prev.pwr || prev.n || prev.n2) {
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

static void test_no_auto_close_after_timeout_even_if_open_limit_appears() {
  Config c = Sim::default_cfg();
  c.auto_close_ms = 5000;  // default scope: only from fully open
  Sim s(c);
  s.in.limit_close = false;
  s.cmd(Cmd::OPEN);
  s.run(1000 + 2000 + 100 + 5000 + 3000 + 500);
  CHECK(s.g.timeout_fault());
  s.in.limit_open = true;  // late or flickering limit after the timeout
  s.run(100);
  CHECK(s.g.state() == State::OPEN);
  s.run(20000);
  CHECK(s.g.state() == State::OPEN && !s.g.outputs().pwr);
  s.cmd(Cmd::CLOSE);  // a command clears the fault: auto-close works again on the next opening
  CHECK(!s.g.timeout_fault());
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

// ---- 2 leaves ----

static Config two_cfg(LimitMode m) {
  Config c = Sim::default_cfg();
  c.leaves = 2;
  c.limit_mode = m;
  c.open_ms = 5000;
  c.close_ms = 5000;
  c.open2_ms = 4000;
  c.close2_ms = 4000;
  c.delay_open_ms = 1000;
  c.delay_close_ms = 500;
  c.travel_margin_ms = 500;
  return c;
}

static Sim two_sim(LimitMode m) {
  Sim s(two_cfg(m));
  s.in.limit_close = false;
  return s;
}

static bool sim_idle(const Sim &s) { return s.g.phase() == Phase::IDLE; }

// NONE: from an unknown position, close with the full times, leaving the gate CLOSED.
static void close_by_time(Sim &s) {
  s.cmd(Cmd::CLOSE);
  s.run_until(sim_idle, 20000);
  CHECK(s.g.state() == State::CLOSED && !s.g.timeout_fault());
}

static void test_two_leaves_by_time_cycle() {
  Sim s = two_sim(LimitMode::NONE);
  s.run(100);
  CHECK(s.g.state() == State::UNKNOWN);
  close_by_time(s);
  CHECK(s.g.leaf_pos_known(0) && s.g.leaf_pos(0) == 0 && s.g.leaf_pos_known(1) && s.g.leaf_pos(1) == 0);
  CHECK(s.n2_on - s.n_on == static_cast<uint32_t>(-500));  // closing: leaf 2 leads by delay_close
  s.cmd(Cmd::CLOSE);  // already closed: refused
  CHECK(s.g.phase() == Phase::IDLE);

  s.cmd(Cmd::OPEN);
  s.run_until([](const Sim &x) { return x.g.outputs().n; }, 10000);
  CHECK(s.g.outputs().pwr && s.g.outputs().dir_open && !s.g.outputs().n2);  // leaf 1 leads
  s.run(990);
  CHECK(!s.g.outputs().n2);
  s.run(20);
  CHECK(s.g.outputs().n2 && s.n2_on - s.n_on == 1000);
  s.run_until(sim_idle, 20000);
  CHECK(s.n_off - s.n_on == 5000 && s.n2_off - s.n2_on == 4000);  // each leaf runs its own time
  CHECK(s.pwr_off > s.n_off && s.pwr_off > s.n2_off);
  CHECK(s.g.state() == State::OPEN && !s.g.timeout_fault() && s.g.take_events() == 0);
  s.cmd(Cmd::OPEN);  // already open: refused
  CHECK(s.g.phase() == Phase::IDLE);
}

static void test_two_leaves_resume_uses_position_estimate() {
  Sim s = two_sim(LimitMode::NONE);
  close_by_time(s);
  s.cmd(Cmd::OPEN);
  s.run_until([](const Sim &x) { return x.g.outputs().n; }, 10000);
  s.run(2000);  // leaf 1 ran 2 s of 5, leaf 2 1 s of 4
  s.cmd(Cmd::STOP);
  s.run_until(sim_idle, 1000);
  CHECK(s.g.state() == State::STOPPED);
  CHECK(s.g.leaf_pos(0) == 4000 && s.g.leaf_pos(1) == 2500);
  s.cmd(Cmd::CLOSE);
  s.run_until(sim_idle, 20000);
  // closing: leaf 2 leads and runs 2500/10000 * 4 s + margin, leaf 1 starts 500 ms later for 2 s + margin
  CHECK(s.n2_off - s.n2_on == 1000 + 500);
  CHECK(s.n_off - s.n_on == 2000 + 500 && s.n_on - s.n2_on == 500);
  CHECK(s.g.state() == State::CLOSED);
}

static void test_two_leaves_pedestrian_moves_leaf1_only() {
  Config c = two_cfg(LimitMode::NONE);
  c.pedestrian_ms = 2000;
  Sim s(c);
  s.in.limit_close = false;
  close_by_time(s);
  s.n2_ever = false;
  s.run(100);
  s.cmd(Cmd::PEDESTRIAN);
  s.run_until(sim_idle, 20000);
  CHECK(s.g.state() == State::PEDESTRIAN_OPEN && !s.n2_ever && s.n_off - s.n_on == 2000);
  CHECK(s.g.leaf_pos(0) == 4000 && s.g.leaf_pos(1) == 0);
  s.cmd(Cmd::PEDESTRIAN);  // only from closed
  CHECK(s.g.phase() == Phase::IDLE);
  s.cmd(Cmd::CLOSE);
  s.run_until([](const Sim &x) { return x.g.outputs().pwr; }, 10000);
  s.run(60);
  CHECK(s.g.outputs().n && !s.g.outputs().n2);  // leaf 2 is closed: leaf 1 goes at once, no delay
  s.run_until(sim_idle, 20000);
  CHECK(!s.n2_ever && s.g.state() == State::CLOSED);
  s.run(100);
  s.cmd(Cmd::PEDESTRIAN);  // CLOSED reached again: allowed once more
  CHECK(s.g.phase() != Phase::IDLE);
}

static void test_two_leaves_open_during_pedestrian_moves_leaf2() {
  Config c = two_cfg(LimitMode::NONE);
  c.pedestrian_ms = 3000;
  Sim s(c);
  s.in.limit_close = false;
  close_by_time(s);
  s.run(100);
  s.cmd(Cmd::PEDESTRIAN);
  s.run_until([](const Sim &x) { return x.g.outputs().n; }, 10000);
  s.run(500);
  s.cmd(Cmd::OPEN);  // goes all the way: leaf 2 joins after delay_open
  s.run(400);
  CHECK(!s.g.outputs().n2);
  s.run(200);
  CHECK(s.g.outputs().n2);
  s.run_until(sim_idle, 20000);
  CHECK(s.g.state() == State::OPEN && s.n_off - s.n_on == 5000);
}

static void test_two_leaves_photocell_reverse_reopens_from_estimate() {
  Sim s = two_sim(LimitMode::NONE);
  close_by_time(s);
  s.cmd(Cmd::OPEN);
  s.run_until(sim_idle, 20000);
  CHECK(s.g.state() == State::OPEN);
  s.cmd(Cmd::CLOSE);
  s.run_until([](const Sim &x) { return x.g.outputs().n; }, 10000);  // leaf 1 starts 500 ms after leaf 2
  s.run(990);  // the beam is seen on the next step: leaf 2 closed 1.5 s, leaf 1 1 s
  s.in.photo1 = true;
  s.run(100);
  s.in.photo1 = false;
  CHECK(!s.g.outputs().n && !s.g.outputs().n2);
  CHECK(s.g.leaf_pos(0) == 8000 && s.g.leaf_pos(1) == 6250);
  s.run_until(sim_idle, 30000);
  CHECK(s.g.state() == State::OPEN);
  CHECK(s.n_off - s.n_on == 1000 + 500 && s.n2_off - s.n2_on == 1500 + 500);
}

static void test_two_leaves_shared_limits() {
  Sim s = two_sim(LimitMode::SHARED);
  s.in.limit_close = true;
  s.run(100);
  CHECK(s.g.state() == State::CLOSED);
  s.cmd(Cmd::OPEN);
  s.run_until([](const Sim &x) { return x.g.outputs().n; }, 10000);
  s.in.limit_close = false;
  s.run(3000);
  CHECK(s.g.outputs().n && s.g.outputs().n2);
  s.in.limit_open = true;  // all leaves open: stop everything
  s.run(100);
  CHECK(!s.g.outputs().n && !s.g.outputs().n2 && !s.g.outputs().pwr);
  CHECK(s.g.state() == State::OPEN && !s.g.timeout_fault());

  // No limit seen: each leaf stops at its time + margin, then timeout.
  s.cmd(Cmd::CLOSE);
  s.in.limit_open = false;
  s.run_until(sim_idle, 30000);
  CHECK(s.n2_off - s.n2_on == 4000 + 500 && s.n_off - s.n_on == 5000 + 500);
  CHECK(s.g.state() == State::STOPPED && s.g.timeout_fault() && (s.g.take_events() & EV_TIMEOUT));
  CHECK(!s.g.leaf_pos_known(0) && !s.g.leaf_pos_known(1));
}

static void test_two_leaves_per_leaf_limits() {
  Sim s = two_sim(LimitMode::PER_LEAF);
  s.in.leaf_end1 = s.in.leaf_end2 = true;
  s.run(100);
  CHECK(s.g.state() == State::UNKNOWN);
  // Unknown position, contacts never released: the leaves were already open.
  s.cmd(Cmd::OPEN);
  s.run_until(sim_idle, 20000);
  CHECK(s.g.state() == State::OPEN && !s.g.timeout_fault());
  CHECK(s.n_off - s.n_on == kLeafReleaseMs && s.n2_off - s.n2_on == kLeafReleaseMs);
  s.cmd(Cmd::OPEN);  // known open, contacts active: refused
  CHECK(s.g.phase() == Phase::IDLE);

  s.cmd(Cmd::CLOSE);
  s.run_until([](const Sim &x) { return x.g.outputs().n2; }, 10000);
  s.run(200);
  s.in.leaf_end2 = false;  // leaf 2 leaves its end
  s.run(400);
  s.in.leaf_end1 = false;
  s.run(1000);
  s.in.leaf_end2 = true;  // leaf 2 closed
  s.run(20);
  CHECK(!s.g.outputs().n2 && s.g.outputs().n && s.g.outputs().pwr);
  s.run(1000);
  s.in.leaf_end1 = true;
  s.run_until(sim_idle, 1000);
  CHECK(s.g.state() == State::CLOSED && !s.g.timeout_fault());

  // Known closed, contact never released while opening: timeout, not "already there".
  s.cmd(Cmd::OPEN);
  s.run_until(sim_idle, 30000);
  CHECK(s.g.timeout_fault() && s.g.state() == State::STOPPED);
  CHECK(s.n_off - s.n_on == 5000 + 500 && s.n2_off - s.n2_on == 4000 + 500);
}

static void test_two_leaves_per_leaf_moved_by_hand() {
  Sim s = two_sim(LimitMode::PER_LEAF);
  s.in.leaf_end1 = s.in.leaf_end2 = true;
  s.cmd(Cmd::CLOSE);
  s.run_until(sim_idle, 20000);
  CHECK(s.g.state() == State::CLOSED);
  s.in.leaf_end1 = false;
  s.run(100);
  CHECK(s.g.state() == State::STOPPED && !s.g.leaf_pos_known(0) && s.g.leaf_pos_known(1));
}

static void test_two_leaves_aux_is_neutral2() {
  Config c = two_cfg(LimitMode::NONE);
  c.aux_mode = AuxMode::COURTESY;
  Sim s(c);
  s.in.limit_close = false;
  s.cmd(Cmd::AUX);
  s.cmd(Cmd::STOP);
  s.run(100);
  CHECK(!s.g.outputs().aux);  // also checked on every step
  c.aux_mode = AuxMode::MANUAL;
  c.leaves = 1;
  s.g.set_config(c);
  s.cfg = c;
  s.cmd(Cmd::AUX);
  s.run(20);
  CHECK(s.g.outputs().aux);
  c.leaves = 2;
  s.g.set_config(c);  // switching to 2 leaves drops the manual AUX
  s.cfg = c;
  s.run(20);
  CHECK(!s.g.outputs().aux && s.g.state() == State::UNKNOWN);
}

static void test_settings_two_leaves_and_migration() {
  Settings s;
  s.leaves = 2;
  s.limit_mode = LimitMode::PER_LEAF;
  CHECK(s.validate() == nullptr);
  Settings a = s;
  a.open2_ms = 500;
  CHECK(a.validate() != nullptr);
  a = s;
  a.limit_mode = static_cast<LimitMode>(7);
  CHECK(a.validate() != nullptr);
  a = s;
  a.leaves = 1;
  CHECK(a.wiring_differs(s));  // leaves and limit use change only with the motor idle
  a = s;
  a.limit_mode = LimitMode::SHARED;
  CHECK(a.wiring_differs(s));
  uint8_t v = 0;
  CHECK(value_of(kLimitModeNames, "per_leaf", v) && v == static_cast<uint8_t>(LimitMode::PER_LEAF));

  Config c;
  s.open2_ms = 7000;
  s.close2_ms = 8000;
  s.delay_open_ms = 1500;
  s.apply_to(c);
  CHECK(c.leaves == 2 && c.limit_mode == LimitMode::PER_LEAF && c.open2_ms == 7000 && c.close2_ms == 8000 &&
        c.delay_open_ms == 1500);

  // v1 blob (the old layout is the prefix of the new one): user values kept, leaf 2 times = leaf 1.
  Settings old;
  old.version = 1;
  old.open_ms = 18000;
  old.close_ms = 19000;
  old.action[0] = Action::PEDESTRIAN;
  old.not_closed_alert_ms = 120000;
  uint8_t blob[kV1Size];
  std::memcpy(blob, &old, kV1Size);
  Settings defaults;
  defaults.open2_ms = 1;  // must be overwritten
  Settings m = Settings::migrate_v1(blob, defaults);
  CHECK(m.version == Settings::kVersion && m.open_ms == 18000 && m.close_ms == 19000);
  CHECK(m.open2_ms == 18000 && m.close2_ms == 19000 && m.limit_mode == LimitMode::NONE);
  CHECK(m.action[0] == Action::PEDESTRIAN && m.not_closed_alert_ms == 120000 && m.validate() == nullptr);
}

// ---- photocell WAIT: pause and resume (opening), reverse once clear (closing) ----

static Config wait_cfg() {
  Config c = Sim::default_cfg();
  c.photo_opening[0] = PhotoMode::WAIT;
  c.photo_closing[0] = PhotoMode::WAIT;
  return c;
}

static bool motor_on(const Sim &s) { return s.g.outputs().n; }

static void test_photo_pause_and_resume_when_opening() {
  Sim s(wait_cfg());
  s.cmd(Cmd::OPEN);
  s.run_until(motor_on, 10000);
  s.in.limit_close = false;
  s.run(1000);
  s.in.photo1 = true;
  s.run(100);
  CHECK(!s.g.outputs().pwr && !s.g.outputs().n && !s.g.outputs().lamp);
  CHECK(s.g.state() == State::OPENING && s.g.photo_waiting() && (s.g.take_events() & EV_PHOTO_WAIT));
  s.run(10000);  // beam still busy: stays paused
  CHECK(!s.g.outputs().pwr && s.g.photo_waiting());
  s.in.photo1 = false;
  s.run(kPhotoClearMs - 100);
  CHECK(!s.g.outputs().lamp);  // must stay clear kPhotoClearMs
  s.run(200);
  CHECK(s.g.outputs().lamp && !s.g.photo_waiting() && s.g.state() == State::OPENING);
  s.run_until(motor_on, 10000);
  CHECK(s.g.outputs().dir_open);
  s.in.limit_open = true;
  s.run(200);
  CHECK(s.g.state() == State::OPEN);
}

static void test_photo_wait_clear_restarts_after_flicker() {
  Sim s(wait_cfg());
  s.cmd(Cmd::OPEN);
  s.run_until(motor_on, 10000);
  s.in.limit_close = false;
  s.in.photo1 = true;
  s.run(100);
  s.in.photo1 = false;
  s.run(800);
  s.in.photo1 = true;  // busy again before kPhotoClearMs: count again
  s.run(50);
  s.in.photo1 = false;
  s.run(800);
  CHECK(!s.g.outputs().lamp && s.g.photo_waiting());
  s.run(300);
  CHECK(s.g.outputs().lamp);
}

static void test_photo_reverse_when_clear_while_closing() {
  Sim s(wait_cfg());
  closing_with(s);
  s.in.photo1 = true;
  s.run(100);
  CHECK(!s.g.outputs().pwr && s.g.photo_waiting() && s.g.state() == State::OPENING);
  s.run(8000);  // does not reopen onto the obstacle
  CHECK(!s.g.outputs().pwr && !s.g.outputs().lamp);
  s.in.photo1 = false;
  s.run(kPhotoClearMs + 50);
  CHECK(s.g.outputs().lamp);
  s.run_until(motor_on, 10000);
  CHECK(s.g.outputs().dir_open && s.g.state() == State::OPENING);
}

static void test_photo_wait_cancelled_by_command() {
  for (int c = 0; c < 3; c++) {
    Sim s(wait_cfg());
    closing_with(s);
    s.in.photo1 = true;
    s.run(100);
    CHECK(s.g.photo_waiting());
    s.cmd(c == 0 ? Cmd::STOP : c == 1 ? Cmd::TOGGLE : Cmd::PEDESTRIAN);
    if (c == 2) {  // pedestrian is refused while moving and leaves the pause alone
      CHECK(s.g.photo_waiting());
      continue;
    }
    CHECK(!s.g.photo_waiting() && s.g.state() == State::STOPPED);
    s.in.photo1 = false;
    s.run(5000);
    CHECK(!s.g.outputs().lamp && !s.g.outputs().pwr && s.g.state() == State::STOPPED);
  }
}

static void test_photo_wait_no_auto_close_and_ranking() {
  Config c = wait_cfg();
  c.auto_close_ms = 5000;
  c.auto_close_scope = AutoCloseScope::ALWAYS;
  c.photo_closing[1] = PhotoMode::REVERSE;
  Sim s(c);
  closing_with(s);
  s.in.photo1 = true;  // WAIT
  s.in.photo2 = true;  // REVERSE: WAIT wins
  s.run(100);
  CHECK(s.g.photo_waiting());
  s.in.photo2 = false;  // only the cell that asked to wait matters
  s.run(20000);         // and no auto-close while paused
  CHECK(!s.g.outputs().pwr && !s.g.outputs().lamp && s.g.photo_waiting());
}

static void test_photo_pause_resumes_pedestrian_with_remaining_time() {
  Config c = wait_cfg();
  c.pedestrian_ms = 3000;
  Sim s(c);
  s.run(100);
  s.cmd(Cmd::PEDESTRIAN);
  s.run_until(motor_on, 10000);
  s.in.limit_close = false;
  s.run(1000);
  s.in.photo1 = true;
  s.run(10);
  CHECK(!s.g.outputs().n && s.g.photo_waiting());
  s.in.photo1 = false;
  s.run(kPhotoClearMs + 50);
  s.run_until(motor_on, 10000);
  const uint32_t on = s.now;
  s.run_until(sim_idle, 10000);
  CHECK(s.g.state() == State::PEDESTRIAN_OPEN);
  CHECK(s.n_off - on >= 1950 && s.n_off - on <= 2050);  // the 2 s left, not 3 s again
}

static void test_two_leaves_photo_pause_resumes_from_estimate() {
  Config c = two_cfg(LimitMode::NONE);
  c.photo_opening[0] = PhotoMode::WAIT;
  Sim s(c);
  s.in.limit_close = false;
  close_by_time(s);
  s.cmd(Cmd::OPEN);
  s.run_until(motor_on, 10000);
  s.run(1990);
  s.in.photo1 = true;
  s.run(10);  // leaf 1 ran 2 s of 5, leaf 2 1 s of 4
  CHECK(s.g.photo_waiting() && s.g.leaf_pos(0) == 4000 && s.g.leaf_pos(1) == 2500);
  s.in.photo1 = false;
  s.run_until([](const Sim &x) { return !x.g.photo_waiting(); }, 5000);
  s.run_until(sim_idle, 30000);
  CHECK(s.g.state() == State::OPEN);
  CHECK(s.n_off - s.n_on == 3000 + 500 && s.n2_off - s.n2_on == 3000 + 500);  // 3 s left each, + margin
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
  test_no_auto_close_after_timeout_even_if_open_limit_appears();
  test_event_timeout_once();
  test_event_photo_block_and_reverse();
  test_aux_courtesy_follows_last_command();
  test_aux_lock_pulses_only_when_opening();
  test_settings_validation();
  test_settings_names_and_apply();
  test_two_leaves_by_time_cycle();
  test_two_leaves_resume_uses_position_estimate();
  test_two_leaves_pedestrian_moves_leaf1_only();
  test_two_leaves_open_during_pedestrian_moves_leaf2();
  test_two_leaves_photocell_reverse_reopens_from_estimate();
  test_two_leaves_shared_limits();
  test_two_leaves_per_leaf_limits();
  test_two_leaves_per_leaf_moved_by_hand();
  test_two_leaves_aux_is_neutral2();
  test_settings_two_leaves_and_migration();
  test_photo_pause_and_resume_when_opening();
  test_photo_wait_clear_restarts_after_flicker();
  test_photo_reverse_when_clear_while_closing();
  test_photo_wait_cancelled_by_command();
  test_photo_wait_no_auto_close_and_ranking();
  test_photo_pause_resumes_pedestrian_with_remaining_time();
  test_two_leaves_photo_pause_resumes_from_estimate();
  std::puts("all tests passed");
  return 0;
}
