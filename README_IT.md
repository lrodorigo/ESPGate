<p align="right">🇮🇹 <b>Italiano</b> · <a href="README.md">🇬🇧 English</a></p>

<h1 align="center">⛩️ ESPGate v1.0</h1>

<h3 align="center">Progettato per durare 10 anni. Isolato. Protetto dalle sovratensioni. Local-first.<br>Controller ESP32-S3 / ESPHome di livello industriale per cancelli scorrevoli e a battente a 230 V AC.</h3>

<p align="center">
  <img src="https://img.shields.io/badge/stato-collaudato%20sul%20campo-2ecc71?style=for-the-badge" alt="Stato: Collaudato sul campo">
  <img src="https://img.shields.io/badge/MCU-ESP32--S3-145ea8?style=for-the-badge" alt="ESP32-S3">
  <img src="https://img.shields.io/badge/ESPHome-Home%20Assistant-41bdf5?style=for-the-badge&logo=homeassistant&logoColor=white" alt="Home Assistant">
  <img src="https://img.shields.io/badge/carico-230V%20AC%20%C2%B7%201--2%20ante-d97706?style=for-the-badge" alt="230V AC 1-2 Ante">
  <img src="https://img.shields.io/badge/RF-433.92%20MHz%20Rolling%20Code-7c3aed?style=for-the-badge" alt="433.92 MHz Rolling Code">
  <img src="https://img.shields.io/badge/licenza-CERN--OHL--P%20%2F%20MIT-555?style=for-the-badge" alt="Licenza">
</p>

<p align="center">
  <img src="docs/render-1.png" alt="Render 3D ESPGate v1.0 - Fronte" width="49%">
  <img src="docs/render-2.png" alt="Render 3D ESPGate v1.0 - Retro" width="49%">
</p>

> 🏆 **Collaudato sul campo su un cancello del 1991:** Installato in produzione il **27 dicembre 2026** su un **cancello scorrevole da 300 W del 1991** che in precedenza dava mille problemi per rimbalzi dei contatti e accoppiamenti induttivi con i cavi AC nei vecchi corrugati. Grazie agli ingressi 24 V optoisolati con soglia Zener da 10 V, filtri RC hardware e relè di neutro con snubber, ogni falso segnale è sparito dal primo minuto: zero cloud, zero compromessi, funzionamento impeccabile.

---

## ⚡ Perché ESPGate?

| Caratteristica | Centrale commerciale | Accrocchio Shelly / relè DIN | **⛩️ ESPGate v1.0** |
|---|---|---|---|
| **Interblocco 230 V e snubber** | ✅ Sì | ⚠️ Fragile / contatti incollati | ✅ Interblocco hardware + neutro per primo/ultimo + snubber RC |
| **Ingressi 24 V immuni ai disturbi** | ✅ Sì | ❌ Falsi scatti su cavi lunghi | ✅ Optoisolatori + **soglia Zener 10 V** + TVS + filtro RC |
| **Home Assistant nativo &amp; Web UI** | ❌ Bridge cloud / contatti secchi | ✅ Sì | ✅ API ESPHome cifrata nativa + pagina web captive-portal |
| **Telecomandi 433,92 MHz Rolling Code** | 🔒 Proprietari / costosi | ❌ Serve ricevitore esterno | ✅ Modulo 4 canali `RC-RHCS-4CH` a bordo (KEELOQ + EV1527, 20 telecomandi) |
| **Autonomia 100% offline** | ✅ Sì | ⚠️ Spesso dipende da HA | ✅ Macchina a stati autonoma (funziona senza Wi-Fi né HA) |
| **Open Hardware e riparabile** | ❌ Scatola chiusa | ✅ Modulare | ✅ File KiCad 9 completi, Gerber, BOM, STEP e C++ testato su PC |

> ⚠️ **AVVISO DI SICUREZZA — ALTA TENSIONE**
> * Funziona direttamente a **230 V AC di rete**, una tensione letale. Togli sempre corrente dall'interruttore generale prima di cablare o fare manutenzione.
> * Progetto open hardware fai-da-te privo di certificazione CE commerciale: destinato a maker esperti o installatori qualificati, all'interno di un contenitore stagno IP56/IP65.

---

## 📖 Documentazione e Download

* 🔧 **Manuale dell'Installatore stampabile in PDF (schemi cablaggio, accesso da smartphone, risoluzione problemi):**
  * 🇮🇹 [docs/MANUALE_INSTALLATORE.html](docs/MANUALE_INSTALLATORE.html) *(apri nel browser → Stampa / Salva PDF)*
  * 🇬🇧 [docs/INSTALLER_MANUAL.html](docs/INSTALLER_MANUAL.html)
* 💾 **Firmware e Macchina a Stati:** [firmware/README.md](firmware/README.md) · [Macchina a stati e invarianti](firmware/docs/state-machine.md)
* 🏭 **File di produzione:** progetto KiCad 9 nella root · Gerber e BOM/CPL JLCPCB in [`export/`](export/) · BOM interattiva in [`bom/ibom.html`](bom/ibom.html) · modello 3D STEP [`export/ESPGate.step`](export/ESPGate.step)

---

## 📌 Stato del progetto

* ✅ **Hardware (Rev. 1.0 — 2 ante + RF 4 canali):** prodotto e assemblato SMT da JLCPCB, verificato a banco e **collaudato sul campo in uso quotidiano** (installato il 27 dicembre 2026 su cancello scorrevole 300 W del 1991).
* ✅ **Firmware (v1.0.0):** completo, verificato da 47 scenari automatici di simulazione C++ (controllo invarianti relè ogni 10 ms) e in servizio reale.
* 📬 **Vuoi costruirlo o hai domande?** Apri una issue o lascia una ⭐ per seguire gli sviluppi!

---

## 🛡️ Scelte progettuali

### Hardware pensato per i cavi sporchi del mondo reale
* **Isolamento galvanico completo:** due moduli AC/DC isolati Mean Well (`IRM-05-5` per logica 5 V/3,3 V, `IRM-10-24` per relè e ingressi 24 V) più fresature fisiche sul PCB (`Edge.Cuts`) tra la sezione 230 V AC e la bassa tensione 24 V DC.
* **Immune ad accoppiamenti AC e rimbalzi (provato su cavi del 1991!):** tutti e 6 gli ingressi di campo (`LTV-847S`) integrano una **soglia Zener da `10 V` (`BZT52C10`)** (taglia via ronzio e tensioni indotte su cavi paralleli alla 230 V), TVS `SMAJ26A`, filtro RC hardware da `4,7 µF`, debounce software, logica **NC** a sicurezza positiva su fotocellule/finecorsa e LED diagnostici a bordo (`P1 P2 LS1 LS2 B1 B2`).
* **Sequenza relè anti-arco:** `MOTOR DIR` (`G5Q-14-DC24`) non commuta mai sotto carico (pausa garantita `≥ 2 s` a motore fermo); i relè di neutro (`NM` su `GPIO15` e `AUX` su `GPIO5` per anta 2) **chiudono per ultimi e aprono per primi**, protetti da reti snubber RC.
* **Protezioni sostituibili:** tre fusibili `5×20 mm` (`FH1` 500 mA alimentatori, `FH3` 5 A motori/lampeggiante, `FH4` 500 mA ingressi 24 V) + varistori `14D471K` (`MOV`) su ingresso e uscite AC.
* **Lampeggiante e AUX pulito:** SSR optoisolato `BC2223A` per il lampeggiante 230 V + relè `AUX` a contatto pulito (luce di cortesia, elettroserratura, switch manuale Home Assistant, oppure neutro anta 2 ponticellando `AUX COM` su `N`).
* **Ricevitore 433,92 MHz a 4 canali a bordo:** modulo supereterodina `RC-RHCS-4CH` (KEELOQ HCS301 e EV1527/RT1530, fino a 20 telecomandi) con connettore `SMA` per antenna esterna (`ANT1`) e tasto `RADIO LEARN`.

### Firmware costruito come un elettrodomestico
* **Macchina a stati in C++ puro (`gate_logic`):** nessuna dipendenza ESPHome/Arduino, testata sul PC (`make -C firmware/test test`) con verifica rigorosa degli invarianti dei relè ogni 10 ms.
* **1 o 2 ante:** ritardi di apertura/chiusura programmabili, tempi per singola anta, stima della posizione a metà corsa e 3 modalità di finecorsa (*Solo a tempo*, *Comuni NC*, *Uno per anta*).
* **Sicurezza evoluta:** modalità indipendenti per fotocellula e direzione (*Disabilitata*, *Blocca*, *Inverti*, *Inverti a fascio libero / Pausa e ripresa*), pre-lampeggio, protezione timeout di corsa (sospende l'autochiusura in caso di anomalia) e apertura pedonale a tempo.
* **Web UI senza app né cloud:** pagina single-file compressa in flash, funziona come **captive portal** (`espgate-xxxxxx`, ingresso diretto sull'AP; login `admin` sul Wi-Fi di casa); consente di invertire direzione motore e finecorsa via software senza staccare un filo.
* **Home Assistant e Telegram:**
  * API ESPHome cifrata: entità `Cover`, pulsanti `Apertura pedonale` e `Apri-Chiudi o Inverti`, switch `AUX`, tutti i 10 ingressi, segnale Wi-Fi (RSSI), **uptime totale e contatori commutazioni relè persistenti in NVS**, uptime dall'ultimo avvio, motivo ultimo riavvio e diagnostica RAM.
  * Bot Telegram su task FreeRTOS dedicato (TLS keep-alive, ricerca guidata della chat dalla Web UI, risposte immediate ai comandi + esito a fine corsa, notifiche configurabili).

---

## 🏗️ Mappa scheda e architettura

<p align="center">
  <img src="docs/pcb-top.png" alt="Vista dall'alto ESPGate v1.0" width="90%">
</p>

<details>
<summary><b>Apri Architettura di sistema e Disegno meccanico</b></summary>

![Architettura ESPGate](docs/architecture.svg)

* 🔩 **Fissaggio:** `4×` viti **M4** su griglia `138 × 100 mm`.
* 📏 **Dimensioni PCB:** `150 × 111 mm` — entra in una scatola stagna standard **Gewiss GW44207** (`190 × 140 × 70 mm`, IP56).

![Disegno meccanico ESPGate](docs/mechanical.png)
</details>

---

## 🔩 Panoramica dei morsetti

| Morsettiera | Dominio | Morsetti (sx → dx) | Funzione |
|---|---|---|---|
| **J1 (`AC IN`)** | `230 V AC` | `L` · `N` · `PE` | Ingresso rete 230 V AC 50 Hz (`FH1` 500 mA alimentatori, `FH3` 5 A motori, `MOV`) |
| **J2 (`MOTOR 1`)** | `230 V AC` | `PE` · `NM` · `DIR1` · `DIR2` | Terra motore 1, neutro commutato (`NM`) e fasi direzione (condensatore tra `DIR1`–`DIR2`) |
| **J3 (`OUT / AUX`)** | `230 V AC` | `N` · `LAMP` · `COM` · `NO` | Lampeggiante (`N` + `LAMP` SSR) e relè pulito `AUX` (ponticello `N → COM` per neutro anta 2) |
| **J5 (`+24V INPUTS`)** | `24 V DC` | `-` · `-` · `+24` · `+24` | Alimentazione 24 V DC isolata per fotocellule (max 250 mA, protetta da `FH4` 500 mA) |
| **J6 (`PHOTOC`)** | `24 V DC` | `C` · `1` · `2` | Ingressi fotocellule **NC** optoisolati (`P1`, `P2`) |
| **J7 (`LIMIT SW`)** | `24 V DC` | `C` · `1` · `2` | Ingressi finecorsa **NC** optoisolati (`L1`, `L2`) |
| **J8 (`BUTTONS`)** | `24 V DC` | `C` · `1` · `2` | Ingressi pulsanti a muro **NO** optoisolati (`B1`, `B2`) |

<details>
<summary><b>Apri Mappa pin completa ESP32-S3</b></summary>

* 📤 **Uscite:**
  * `GPIO16` (`ESP_REL_MOT_PWR`, attivo `HIGH`): relè abilitazione fase motore (`MOTOR L PWR`).
  * `GPIO7` (`ESP_REL_DIR`, attivo `HIGH`): relè direzione condiviso (`MOT DIR`).
  * `GPIO15` (`ESP_N_MOT1`, attivo `HIGH`): relè neutro anta 1 (`MOTOR N PWR`).
  * `GPIO6` (`ESP_LAMP`, attivo `HIGH`): SSR lampeggiante (`LAMP`).
  * `GPIO5` (`ESP_AUX`, attivo `HIGH`): relè `AUX` (neutro anta 2 se `AUX COM` è ponticellato su `N`).
  * `GPIO4` (`ESP_LED_GR`, attivo `HIGH`): LED verde `STATUS`.
* 📥 **Ingressi:**
  * `GPIO9` / `GPIO10` (attivo `LOW` = NC aperto): Fotocellula 1 (`P1`) / Fotocellula 2 (`P2`).
  * `GPIO12` / `GPIO11` (attivo `LOW` = NC aperto): Finecorsa 1 (`LS1`) / Finecorsa 2 (`LS2`).
  * `GPIO38` / `GPIO39` (attivo `HIGH` = NO chiuso): Pulsante 1 (`B1`) / Pulsante 2 (`B2`).
  * `GPIO13` (`SW3`, `ESP CONF`, attivo `LOW`): **5 s** accende AP `espgate-xxxxxx` per 10 min; **15 s** (a cancello fermo) fa il factory reset.
* 📡 **Ricevitore RF (`J9`, 4 canali indipendenti, pull-up `10 kΩ` a `3,3 V`):**
  * `GPIO14` (`RF1`), `GPIO21` (`RF2`), `GPIO40` (`RF3`), `GPIO41` (`RF4`), più `SW4` (`RADIO LEARN`).
* 🔌 **UART di debug (`J4`):**
  * `GPIO0` (`SW1`, `FLASH`) · `EN` (`SW2`, `RESET`) · `GPIO43` (`TXD0`) · `GPIO44` (`RXD0`, resistenze serie `330 Ω`).
</details>

---

## 🚀 Avvio rapido

1. **Flash:** collega un adattatore USB-UART a `3,3 V` sull'header `ESP` (`-`, `RX`, `TX`), tieni premuto `FLASH`, premi `RESET`, compila `firmware/secrets.yaml` (`api_key`, `ap_password`, `ui_password`) e lancia:
   ```bash
   cd firmware && .venv/bin/esphome run espgate.yaml --device /dev/ttyUSB0
   ```
   *(Tutti gli aggiornamenti successivi si fanno via Wi-Fi in OTA.)*
2. **Configura dal telefono:** collegati al Wi-Fi `espgate-xxxxxx` → la pagina di configurazione si apre da sola (oppure vai su `http://192.168.4.1`) → imposta tipologia, cablaggio, ingressi e, se vuoi, Wi-Fi di casa e Telegram.
3. **Collaudo sicuro:** segui la checklist passo-passo nel **[Manuale dell'Installatore](docs/MANUALE_INSTALLATORE.html)** (verifica fotocellule e finecorsa a mano prima di alimentare il motore).

---

## 📜 Licenza e Disclaimer

* **Licenza:** Hardware sotto **CERN Open Hardware Licence v2 - Permissive (`CERN-OHL-P`)**; Firmware sotto **MIT**.
* **Responsabilità:** fornito così com'è, per scopi didattici e fai-da-te; l'autore non si assume alcuna responsabilità per lesioni personali, danni a cose o conformità normativa.
