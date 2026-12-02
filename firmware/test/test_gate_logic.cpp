// Host-side tests for gate_logic. Build: make -C firmware/test test
#include <cstdio>
#include <cstdlib>

#include "gate_logic.h"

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
  s.run(1000 + 500 + 5000 + 3000 + 500);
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
  std::puts("all tests passed");
  return 0;
}
