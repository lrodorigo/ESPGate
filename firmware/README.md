# ESPGate firmware (ESPHome)

Piano di sviluppo + guida al flusso di lavoro. Il firmware è un **external component ESPHome in C++** (macchina a stati) pilotato da un file YAML sottile. Si ottengono così OTA, API Home Assistant, Wi-Fi e logger "gratis".

## 1. Layout previsto

```
firmware/
├── espgate.yaml                    # config ESPHome (pin, entità, parametri)
├── secrets.yaml                    # NON committare (wifi, api key, ota password)
├── components/
│   └── gate_controller/
│       ├── __init__.py             # schema YAML + codegen
│       ├── gate_logic.h/.cpp       # logica pura C++ (nessuna dipendenza ESPHome)
│       ├── gate_controller.h/.cpp  # glue: GPIO, entità HA, loop()
├── test/
│   ├── test_gate_logic.cpp         # unit test host (g++), niente hardware
│   └── Makefile
└── README.md
```

Principio chiave: **`gate_logic` non include nulla di ESPHome/Arduino**. Riceve `tick(now_ms, inputs)` e restituisce `outputs` (stato dei relè). Si testa sul Mac in millisecondi e la sequenza dei relè (parte critica per sicurezza) è verificabile prima di toccare la scheda.

## 2. Requisiti funzionali

### Relè (tutti attivi HIGH)
| Relè | GPIO | Ruolo |
|---|---|---|
| `MOTOR PWR` | 16 | Fase L generale (abilitazione) |
| `MOTOR DIR` | 7 | Direzione NC/NO (condiviso fra le ante) |
| `N1` | 15 | Neutro anta 1 (**protetto**) |
| `N2` (AUX) | 5 | Neutro anta 2 (**protetto**) |
| `LAMP` | 6 | SSR lampeggiante |

### Regole di sequenza dei relè (invarianti, da coprire con test)
1. **Il neutro è l'unico relè che commuta sotto carico**: chiude per ultimo, apre per primo.
   - Avvio: `DIR` già assestato → `PWR` ON → attesa `L_TO_N_DELAY` (~50 ms) → `N` ON.
   - Stop: `N` OFF → attesa `L_TO_N_DELAY` (~50 ms) → `PWR` OFF.
2. **`DIR` si muove solo se `PWR`=OFF e tutti gli `N`=OFF da almeno 500 ms** (`off_before_dir`; dopo lo spostamento di DIR basta `dir_to_l_delay`, 50 ms). Mai mai `DIR` con `PWR` o `N` chiusi.
3. Inversione di marcia = stop (sequenza 1) → attesa ≥500 ms → cambio `DIR` → attesa ≥500 ms (assestamento contatto) → avvio.
4. Anta 2: avvio ritardato di `leaf2_delay` (programmabile) in apertura; in chiusura anta 2 parte subito e anta 1 ritarda (tipico). Ogni anta ha il suo `N`, `PWR` e `DIR` comuni: `PWR` si apre solo quando **entrambi** gli `N` sono aperti.
5. Reset/boot/errore → stato sicuro: tutti i relè OFF. Nel boot lasciare 500 ms prima di qualsiasi comando.
6. Watchdog logico: se `now - last_tick > 200 ms` (loop bloccato) → apri tutto.

### Macchina a stati (livello alto)
`UNKNOWN` · `CLOSED` · `OPENING` · `OPEN` · `CLOSING` · `STOPPED` (intermedio) · `FAULT`
Fasi interne di transizione: `STOPPING_N → STOPPING_L → DIR_LOCKOUT → DIR_SWITCH → DIR_SETTLE → STARTING_L → STARTING_N → RUNNING`.

### Finecorsa
`L1`=aperto, `L2`=chiuso (GPIO12/11, attivi LOW). Raggiunto il finecorsa nel verso di marcia → stop e stato `OPEN`/`CLOSED`. Se nessun finecorsa è attivo all'avvio: stato `UNKNOWN`. Timeout di corsa: `open_duration` / `close_duration` (+ margine); allo scadere senza finecorsa → stop, stato `STOPPED` (o `OPEN`/`CLOSED` presunto se i finecorsa non sono usati).

### Fotocellule (P1, P2; GPIO9/10 attivi LOW)
Modalità configurabile per ciascuna: `block` | `reverse` | `ignore`, e attiva in `closing`, `opening`, o entrambe (default: solo in chiusura).
- `block`: ferma il movimento; riprende alla pressione successiva (o ripartenza automatica dopo X s, opzionale).
- `reverse`: ferma e inverte (riapre); mai inversione automatica da apertura a chiusura.
- A cancello fermo e fotocellula occupata: impedisce la chiusura (anche da autochiusura, che riprova dopo il rilascio).

### Pulsanti (B1 GPIO38, B2 GPIO39; anche RF CH1-4)
- B1 "passo-passo": se lo stato è noto (`OPEN`/`CLOSED`/finecorsa valido) → apri/chiudi in alternanza; se in movimento → stop; se stato `UNKNOWN`/`STOPPED` senza finecorsa noto → **inverti** rispetto all'ultima direzione.
- B2: chiudi / pedonale (apre solo anta 1, `pedestrian_duration`).
- Debounce 30–50 ms.

### Autochiusura
`auto_close_timeout` (0 = disabilitata, numero HA modificabile e persistente). Parte quando lo stato diventa `OPEN` (rilevato da L1 o da timeout); si azzera con nuovi comandi/fotocellula occupata. Prima della chiusura: pre-lampeggio `LAMP` per `pre_flash_ms`.

### Lampeggiante
ON durante qualsiasi movimento (+ pre-lampeggio), OFF a stop.

### Entità Home Assistant
`cover` (open/close/stop/position stimata), `binary_sensor` (P1, P2, L1, L2, B1, B2, RF1-4), `sensor` testo "fase" e "fault", `number` (open/close duration, ritardo ante, autochiusura), `switch` (modalità fotocellule), `button` (restart). OTA + API cifrata + web fallback AP.

## 3. Piano a tappe

| # | Obiettivo | Verifica |
|---|---|---|
| 0 | Toolchain ESPHome installata, `espgate.yaml` minimale compila, primo flash via UART | Compare in HA, OTA funziona |
| 1 | Pin map + input come `binary_sensor` + relè come `switch` **interbloccati (template, no motore collegato)** | LED/relè a banco, click dei relè |
| 2 | External component `gate_controller` scheletro (compila, `setup/loop` logga) | log seriale |
| 3 | `gate_logic` + unit test host: sequenza relè, interblocco DIR, timeout | `make -C test` verde |
| 4 | Integrazione: cover HA + comandi + finecorsa + timeout corsa | banco, nessun motore |
| 5 | Fotocellule (block/reverse), pulsanti, RF | tabella di test a banco |
| 6 | Autochiusura + lampeggiante + anta 2 + ritardi | test a banco + log temporale |
| 7 | Prove con motore reale (con carico a lampadina 230 V prima del motore!) | scope/log, 1000 cicli |
| 8 | Hardening: fault, watchdog, persistenza parametri, documentazione | checklist sicurezza |

Si raccomanda di **fermarsi dopo il passo 3** per rivedere insieme le invarianti dei relè prima di scrivere il resto.

## 4. Guida: flusso di sviluppo

### 4.1 Installazione (macOS)
```bash
cd firmware
/opt/homebrew/bin/python3.11 -m venv .venv && source .venv/bin/activate   # serve Python >= 3.11 (il 3.9 di sistema non basta)
pip install esphome
esphome version
```
Aggiungere `.venv/`, `secrets.yaml`, `.esphome/` a `.gitignore`.

### 4.2 `espgate.yaml` minimale (passo 0)
```yaml
esphome:
  name: espgate
esp32:
  board: esp32-s3-devkitc-1
  variant: esp32s3
  framework:
    type: esp-idf
logger:                 # UART0 = GPIO43/44 (header J4)
api:
  encryption:
    key: !secret api_key
ota:
  - platform: esphome
wifi:
  ap:
    ssid: "ESPGate"
    password: !secret ap_password
```
`secrets.yaml` contiene solo `api_key` (`esphome` ne genera una nel wizard o `openssl rand -base64 32`, serve a Home Assistant) e `ap_password` (password dell'AP). Wi-Fi di casa, token e chat Telegram si inseriscono dalla UI e restano in NVS. L'OTA non ha password: la protegge la password del Wi-Fi.

Nota: GPIO0 (FLASH) e GPIO13 (CONFIG) sono strapping/utente: usarli solo come input.

### 4.3 Primo flash e cicli successivi
```bash
esphome config espgate.yaml            # valida lo YAML
esphome compile espgate.yaml           # compila (primo build lungo: scarica toolchain)
esphome run espgate.yaml --device /dev/cu.usbserial-XXXX   # 1° flash via UART (FLASH + RESET per bootloader)
esphome run espgate.yaml --device espgate.local            # dal 2° in poi: OTA
esphome logs espgate.yaml
```
Cicli rapidi di sviluppo: modifica C++ → `esphome run … --device espgate.local` (OTA, ~30–60 s).

### 4.4 Come compilare la macchina a stati C++ con ESPHome
Si usa un **external component locale**; ESPHome compila automaticamente tutti i `.cpp/.h` nella cartella del componente con PlatformIO/ESP-IDF, senza altri passaggi.

In `espgate.yaml`:
```yaml
external_components:
  - source:
      type: local
      path: components

gate_controller:
  id: gate
  pwr_relay: relay_pwr      # output/switch ID
  dir_relay: relay_dir
  n1_relay: relay_n1
  n2_relay: relay_n2
  lamp: relay_lamp
  open_duration: 25s
  close_duration: 25s
  off_before_dir: 500ms
  dir_to_l_delay: 50ms
  l_to_n_delay: 50ms
  auto_close_timeout: 60s
```
`components/gate_controller/__init__.py` definisce lo schema (`cv.Schema`) e il `to_code` (che crea l'istanza C++ e collega i pin). Il `.cpp` eredita da `esphome::Component` con `setup()`, `loop()` (chiamata ogni ~16 ms; il tick della logica avviene qui con `millis()`), `dump_config()`. Regole: **mai `delay()`** nel loop: le attese sono stati della macchina a stati + timestamp.

I relè in YAML sono semplici `output: platform: gpio` (`GPIO16/7/15/5/6`, non esposti a HA): solo il componente li comanda, così l'interblocco non è aggirabile da HA.

### 4.5 Test sulla logica (senza hardware)
`gate_logic.cpp` è C++17 puro:
```bash
cd firmware/test
make test      # g++ -std=c++17 -I../components/gate_controller test_gate_logic.cpp ../components/gate_controller/gate_logic.cpp
```
Test minimi: nessun cambio `DIR` con `PWR/N` chiusi; ≥500 ms fra apertura `N`/`PWR` e commutazione `DIR`; ordine `PWR→N` in avvio e `N→PWR` in stop; inversione fotocellula; pulsante con/senza finecorsa; autochiusura rispetta fotocellule; timeout di corsa; boot a relè tutti OFF. Si possono aggiungere assert runtime ("mai `DIR` toggled mentre `PWR||N`") anche nel firmware, che portano a `FAULT`.

### 4.6 Test a banco (prima del motore)
Seguire il README principale: verificare L1/L2/P1/P2/B1/B2 con i LED e nei log, poi osservare la sequenza dei relè con un multimetro/continuità o dal log con timestamp. Con rete 230 V collegata, prima una lampadina in serie su `COM/OPEN/CLOSE`, solo dopo il motore.

### 4.7 Debug
- `logger: level: DEBUG`, e log di ogni transizione di stato con timestamp.
- Esporre in HA un sensore testuale `phase` per diagnosticare dal telefono.
- Se OTA fallisce: UART su header J4 (FLASH+RESET).

## 5. Stato e decisioni

Implementato (tappe 0-4, scorrevole a singolo motore): `gate_logic` + test host, componente `gate_controller` (cover), `espgate.yaml`. Compila con ESPHome 2026.6.

Decisioni prese: finecorsa unico apre/chiude; fotocellule `reverse` in chiusura, `block` in apertura (in apertura reagiscono solo a una *nuova* interruzione); pre-lampeggio prima di ogni movimento; anta 2, pedonale e RF rimandati.

Dettagli della macchina a stati (fasi, sequenza relè, fotocellule, invarianti): [docs/state-machine.md](docs/state-machine.md).

Comandi: `make -C test test` (logica) · `.venv/bin/esphome compile espgate.yaml` · `.venv/bin/esphome run espgate.yaml --device ...`.
Prima del flash: compilare `secrets.yaml` (la `api_key` è già generata) e verificare il verso di `relay_dir` (HIGH = apertura; altrimenti `inverted: true`).
