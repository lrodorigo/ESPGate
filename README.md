<p align="right">🇬🇧 <b>English</b> · <a href="README_IT.md">🇮🇹 Italiano</a></p>

<h1 align="center">⛩️ ESPGate v1.0</h1>

<h3 align="center">Built to last 10 years. Isolated. Surge-protected. Local-first.<br>An industrial-grade ESP32-S3 / ESPHome controller for 230 V AC sliding &amp; swing gates.</h3>

<p align="center">
  <img src="https://img.shields.io/badge/status-field--proven-2ecc71?style=for-the-badge" alt="Status: Field-Proven">
  <img src="https://img.shields.io/badge/MCU-ESP32--S3-145ea8?style=for-the-badge" alt="ESP32-S3">
  <img src="https://img.shields.io/badge/ESPHome-Home%20Assistant-41bdf5?style=for-the-badge&logo=homeassistant&logoColor=white" alt="Home Assistant">
  <img src="https://img.shields.io/badge/load-230V%20AC%20%C2%B7%201--2%20leaves-d97706?style=for-the-badge" alt="230V AC 1-2 Leaves">
  <img src="https://img.shields.io/badge/RF-433.92%20MHz%20Rolling%20Code-7c3aed?style=for-the-badge" alt="433.92 MHz Rolling Code">
  <img src="https://img.shields.io/badge/license-CERN--OHL--P%20%2F%20MIT-555?style=for-the-badge" alt="License">
</p>

<p align="center">
  <img src="docs/render-1.png" alt="ESPGate v1.0 3D Render - Front" width="49%">
  <img src="docs/render-2.png" alt="ESPGate v1.0 3D Render - Rear" width="49%">
</p>

> 🏆 **Field-Proven on a 1991 Gate:** Installed in production on **December 27, 2026** on a **1991 300 W sliding gate** whose old wiring suffered constant phantom triggers from contact bounce and mains AC coupling along shared ducts. ESPGate's 24 V Zener-threshold opto-isolated inputs, RC hardware filtering, and snubber-protected neutral-switching relays cured every single glitch on day one—zero clouds, zero hacks, rock-solid operation.

---

## ⚡ Why ESPGate?

| Feature | Commercial Gate Board | DIY Shelly / DIN Relay Hack | **⛩️ ESPGate v1.0** |
|---|---|---|---|
| **230 V Motor Interlock &amp; Snubbers** | ✅ Yes | ⚠️ Fragile / welded contacts | ✅ Hardware interlock + neutral-first switching + RC snubbers |
| **Noise-Immune 24 V Inputs** | ✅ Yes | ❌ Ghost triggers on long cables | ✅ Galvanic optos + **10 V Zener threshold** + TVS + RC filter |
| **Native Home Assistant &amp; Local UI** | ❌ Cloud bridges / dry contacts | ✅ Yes | ✅ Native encrypted ESPHome API + captive-portal Web UI |
| **433.92 MHz Rolling-Code Remotes** | 🔒 Proprietary / pricey | ❌ External receiver needed | ✅ Built-in 4-ch `RC-RHCS-4CH` (KEELOQ + EV1527, 20 remotes) |
| **100% Offline Autonomy** | ✅ Yes | ⚠️ Often depends on HA | ✅ Full standalone FSM (works with Wi-Fi &amp; HA offline) |
| **Open Hardware &amp; Repairable** | ❌ Black box | ✅ Modular | ✅ Full KiCad 9 files, Gerbers, BOM, STEP &amp; host-tested C++ |

> ⚠️ **HIGH VOLTAGE SAFETY WARNING**
> * Operates directly on lethal **230 V AC mains voltage**. Always disconnect power at the upstream breaker/RCD before wiring or servicing.
> * Open-hardware DIY project without commercial CE certification—intended for experienced makers or qualified installers inside an IP56/IP65 enclosure.

---

## 📖 Documentation &amp; Downloads

* 🔧 **Printable Installer Manual (wiring diagrams, phone setup, troubleshooting):**
  * 🇬🇧 [docs/INSTALLER_MANUAL.html](docs/INSTALLER_MANUAL.html) *(open in any browser → Print / Save PDF)*
  * 🇮🇹 [docs/MANUALE_INSTALLATORE.html](docs/MANUALE_INSTALLATORE.html)
* 💾 **Firmware &amp; State Machine:** [firmware/README.md](firmware/README.md) · [State Machine &amp; Invariants](firmware/docs/state-machine.md)
* 🏭 **Manufacturing Files:** KiCad 9 project in repo root · Gerbers &amp; JLCPCB BOM/CPL in [`export/`](export/) · Interactive BOM in [`bom/ibom.html`](bom/ibom.html) · 3D STEP model [`export/ESPGate.step`](export/ESPGate.step)

---

## 📌 Project Status

* ✅ **Hardware (Rev. 1.0 — 2-leaf + 4-ch RF):** Produced &amp; SMT-assembled by JLCPCB, bench-verified, and **field-proven in daily operation** (installed Dec 27, 2026 on a 1991 300 W sliding gate).
* ✅ **Firmware (v1.0.0):** Complete, host-tested (47 automated C++ simulator scenarios verifying relay safety invariants every 10 ms), running in production.
* 📬 **Building one or have questions?** Open an issue or drop a ⭐ to follow the project!

---

## 🛡️ Engineering Highlights

### Hardware built for real-world dirty cables
* **Galvanic isolation end-to-end:** Dual isolated Mean Well AC/DC modules (`IRM-05-5` for 5 V/3.3 V logic, `IRM-10-24` for 24 V relays &amp; field inputs) plus milled `Edge.Cuts` creepage slots separating 230 V AC from 24 V DC.
* **Built to reject AC coupling &amp; bounce (tested on 1991 cabling!):** All 6 field inputs (`LTV-847S` optocouplers) feature a **`10 V` Zener threshold (`BZT52C10`)**, `SMAJ26A` TVS surge protection, `4.7 µF` hardware RC filtering, software debounce, fail-safe **NC** photocells/limits, and onboard diagnostic LEDs (`P1 P2 LS1 LS2 B1 B2`).
* **Zero-arc relay sequencing:** `MOTOR DIR` (`G5Q-14-DC24`) never switches under load (`≥ 2 s` guaranteed off-time); the neutral relays (`NM` on `GPIO15`, and `AUX` on `GPIO5` for Leaf 2) **close last and open first** with RC snubbers taking the inductive turn-off spike.
* **Replaceable protection:** Three `5×20 mm` fuses (`FH1` 500 mA logic/PSUs, `FH3` 5 A motors/beacon, `FH4` 500 mA 24 V inputs) + `14D471K` MOVs on AC input and outputs.
* **Flashing beacon &amp; dry AUX:** Opto-isolated `BC2223A` SSR for 230 V beacon + voltage-free `AUX` relay (courtesy light, electric lock, manual Home Assistant switch, or Leaf 2 neutral when `AUX COM` is jumpered to `N`).
* **4-Channel 433.92 MHz RF on board:** Superheterodyne `RC-RHCS-4CH` receiver (KEELOQ HCS301 &amp; EV1527/RT1530, up to 20 remotes) with `SMA` external antenna connector (`ANT1`) and `RADIO LEARN` button.

### Firmware engineered like an appliance
* **Pure C++ State Machine (`gate_logic`):** Zero ESPHome/Arduino dependencies, verified on your PC (`make -C firmware/test test`) with strict 10 ms relay-safety invariant checks.
* **1 or 2 Leaves:** Staggered open/close delays, per-leaf travel times, mid-travel position estimation, and 3 limit-switch modes (*None/timed*, *Shared NC*, *One per leaf*).
* **Smart Safety:** Per-photocell &amp; per-direction modes (*Disabled*, *Block*, *Reverse*, *Wait-until-clear / Pause &amp; resume*), configurable pre-flash, travel timeout protection (auto-disables auto-close on fault), and timed pedestrian opening.
* **Zero-friction Web UI:** Gzipped single-page app served straight from flash; acts as a **captive portal** (`espgate-xxxxxx`, no login on setup AP; HTTP Basic auth on home Wi-Fi); swap motor `DIR` or limit inputs in software without touching a screwdriver.
* **Home Assistant &amp; Telegram:**
  * Encrypted ESPHome API: `Cover` entity, `Pedestrian` &amp; `Open-Close / Reverse` command buttons, `AUX` switch, all 10 inputs, Wi-Fi RSSI, **persistent NVS lifetime uptime &amp; relay cycle counters**, boot uptime, reset reason &amp; free heap diagnostics.
  * Dedicated FreeRTOS Telegram task (keep-alive TLS, guided chat discovery from the Web UI, instant command replies + end-of-travel status, configurable alerts).

---

## 🏗️ Board Layout &amp; System Architecture

<p align="center">
  <img src="docs/pcb-top.png" alt="ESPGate v1.0 Top View" width="90%">
</p>

<details>
<summary><b>Click to view System Architecture &amp; Mechanical Drawing</b></summary>

![ESPGate Architecture](docs/architecture.svg)

* 🔩 **Mounting:** `4×` **M4** corner holes on a `138 × 100 mm` grid.
* 📏 **Board Size:** `150 × 111 mm` — fits a standard **Gewiss GW44207** (`190 × 140 × 70 mm`, IP56) enclosure.

![ESPGate mechanical drawing](docs/mechanical.png)
</details>

---

## 🔩 Terminal Block Overview

| Terminal | Domain | Pins (L → R) | Function |
|---|---|---|---|
| **J1 (`AC IN`)** | `230 V AC` | `L` · `N` · `PE` | Mains 230 V AC 50 Hz input (`FH1` 500 mA PSU fuse, `FH3` 5 A motor fuse, `MOV`s) |
| **J2 (`MOTOR 1`)** | `230 V AC` | `PE` · `NM` · `DIR1` · `DIR2` | Motor 1 earth, switched neutral (`NM`), and direction phases (keep run capacitor across `DIR1`–`DIR2`) |
| **J3 (`OUT / AUX`)** | `230 V AC` | `N` · `LAMP` · `COM` · `NO` | Beacon (`N` + `LAMP` SSR) &amp; dry `AUX` relay (jumper `N → COM` for Leaf 2 neutral in 2-leaf mode) |
| **J5 (`+24V INPUTS`)** | `24 V DC` | `-` · `-` · `+24` · `+24` | Isolated 24 V DC field supply for photocells (max 250 mA, protected by `FH4` 500 mA) |
| **J6 (`PHOTOC`)** | `24 V DC` | `C` · `1` · `2` | Opto-isolated **NC** photocell inputs (`P1`, `P2`) |
| **J7 (`LIMIT SW`)** | `24 V DC` | `C` · `1` · `2` | Opto-isolated **NC** limit switch inputs (`L1`, `L2`) |
| **J8 (`BUTTONS`)** | `24 V DC` | `C` · `1` · `2` | Opto-isolated **NO** wall push-button inputs (`B1`, `B2`) |

<details>
<summary><b>Click to view full ESP32-S3 Pinout Map</b></summary>

* 📤 **Outputs:**
  * `GPIO16` (`ESP_REL_MOT_PWR`, Active `HIGH`): Motor live enable relay (`MOTOR L PWR`).
  * `GPIO7` (`ESP_REL_DIR`, Active `HIGH`): Shared direction relay (`MOT DIR`).
  * `GPIO15` (`ESP_N_MOT1`, Active `HIGH`): Leaf 1 neutral relay (`MOTOR N PWR`).
  * `GPIO6` (`ESP_LAMP`, Active `HIGH`): Flashing beacon SSR (`LAMP`).
  * `GPIO5` (`ESP_AUX`, Active `HIGH`): `AUX` relay (Leaf 2 neutral when `AUX COM` is jumpered to `N`).
  * `GPIO4` (`ESP_LED_GR`, Active `HIGH`): Green `STATUS` LED.
* 📥 **Inputs:**
  * `GPIO9` / `GPIO10` (Active `LOW` = NC open): Photocell 1 (`P1`) / Photocell 2 (`P2`).
  * `GPIO12` / `GPIO11` (Active `LOW` = NC open): Limit 1 (`LS1`) / Limit 2 (`LS2`).
  * `GPIO38` / `GPIO39` (Active `HIGH` = NO closed): Push-button 1 (`B1`) / Push-button 2 (`B2`).
  * `GPIO13` (`SW3`, `ESP CONF`, Active `LOW`): Hold **5 s** to raise setup AP `espgate-xxxxxx` (10 min); hold **15 s** (gate idle) for factory reset.
* 📡 **RF Receiver (`J9`, 4 independent channels, `10 kΩ` pull-ups to `3.3 V`):**
  * `GPIO14` (`RF1`), `GPIO21` (`RF2`), `GPIO40` (`RF3`), `GPIO41` (`RF4`), plus `SW4` (`RADIO LEARN`).
* 🔌 **Debug UART (`J4`):**
  * `GPIO0` (`SW1`, `FLASH`) · `EN` (`SW2`, `RESET`) · `GPIO43` (`TXD0`) · `GPIO44` (`RXD0`, `330 Ω` series resistors).
</details>

---

## 🚀 Quick Start

1. **Flash:** Connect a `3.3 V` USB-to-UART adapter to header `ESP` (`-`, `RX`, `TX`), hold `FLASH`, press `RESET`, fill `firmware/secrets.yaml` (`api_key`, `ap_password`, `ui_password`), and run:
   ```bash
   cd firmware && .venv/bin/esphome run espgate.yaml --device /dev/ttyUSB0
   ```
   *(All subsequent updates run over Wi-Fi via OTA.)*
2. **Configure from your phone:** Join Wi-Fi `espgate-xxxxxx` → the setup page opens automatically (or browse to `http://192.168.4.1`) → configure gate type, wiring, inputs, and optionally home Wi-Fi &amp; Telegram.
3. **Commission safely:** Follow the step-by-step checklist in **[docs/INSTALLER_MANUAL.html](docs/INSTALLER_MANUAL.html)** (verify photocells &amp; limit switches by hand before powering the motor).

---

## 📜 License &amp; Disclaimer

* **License:** Hardware under **CERN Open Hardware Licence v2 - Permissive (`CERN-OHL-P`)**; Firmware under **MIT**.
* **Disclaimer:** Provided as-is for educational and DIY purposes; the author assumes no liability for personal injury, property damage, or regulatory compliance.
