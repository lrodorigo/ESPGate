# ESPGate firmware (ESPHome)

Firmware per la scheda ESPGate: automazione di cancelli scorrevoli e a battente con motore a 230 V, finecorsa, fotocellule, pulsanti, ricevitore RF e lampeggiante. È un insieme di **external component ESPHome in C++** pilotati da un file YAML sottile: la logica di movimento (macchina a stati) non dipende da ESPHome ed è testabile sul PC. Si ottengono Wi-Fi, OTA, API Home Assistant e logger da ESPHome, più una **pagina web di configurazione** (`gate_ui`) e un **bot Telegram** (`gate_telegram`).

Stato dei lavori e cose non ancora implementate: sezione [11](#11-stato-e-limiti-noti).

## 1. Struttura del progetto

```
firmware/
├── espgate.yaml                    # config ESPHome (pin, entità, valori di default)
├── ui-preview-c3.yaml              # anteprima della UI su una ESP32-C3 nuda (API simulate)
├── blink-test.yaml                 # prova minima della scheda
├── secrets.yaml                    # NON committare: api_key, ap_password
├── ui/
│   └── config.html                 # pagina di configurazione (incorporata nel firmware, gzip)
├── components/
│   ├── gate_controller/            # cover + macchina a stati + impostazioni
│   │   ├── __init__.py, cover.py, switch.py   # schema YAML e codegen
│   │   ├── gate_logic.h/.cpp       # macchina a stati, C++ puro (nessuna dipendenza ESPHome)
│   │   ├── gate_settings.h         # impostazioni modificabili da UI: struct, limiti, nomi
│   │   ├── gate_controller.h/.cpp  # glue: GPIO, ingressi, NVS, entità HA
│   │   └── gate_aux_switch.h       # switch "AUX" per Home Assistant
│   ├── gate_ui/                    # web server: pagina + API JSON (/api/*)
│   └── gate_telegram/              # bot Telegram (long polling in un task dedicato)
├── docs/
│   ├── state-machine.md            # fasi, sequenza relè, invarianti
│   └── plan-inputs-aux.md          # piano originale ingressi/AUX/2 ante
├── test/
│   ├── test_gate_logic.cpp         # test host (g++), senza hardware
│   └── Makefile
└── README.md
```

Principio chiave: `gate_logic` riceve `tick(now_ms, inputs)` e `command(cmd, now_ms, inputs)` e restituisce lo stato dei relè. Si testa sul PC in millisecondi, e l'ordine di commutazione dei relè (la parte critica per la sicurezza) si verifica prima di toccare la scheda.

## 2. Hardware e pin

### Uscite (tutte attive HIGH, non esposte a Home Assistant)

| Uscita | GPIO | Ruolo |
|---|---|---|
| `relay_pwr` (MOTOR PWR) | 16 | Fase L: abilitazione del motore |
| `relay_dir` (MOTOR DIR) | 7 | Direzione: relè con contatti DIR1 e DIR2, in comune alle ante |
| `relay_n1` | 15 | Neutro motore (anta 1). **Unico relè che commuta sotto carico** |
| `relay_lamp` | 6 | SSR del lampeggiante |
| `relay_aux` | 5 | Contatto libero AUX (neutro anta 2 con 2 ante, quando sarà implementato) |
| `status_led` | 4 | LED verde di stato |

Solo il componente `gate_controller` pilota i relè: l'interblocco non si può aggirare da Home Assistant.

### Ingressi (optoisolati a 24 V, con filtro di rimbalzo)

| Ingresso | GPIO | Polarità | Note |
|---|---|---|---|
| Fotocellula 1 / 2 (P1, P2) | 9 / 10 | attivi LOW | filtro 30 ms |
| Finecorsa ingresso 1 / 2 (L1, L2) | 12 / 11 | attivi LOW | quale apre e quale chiude si sceglie da UI |
| Pulsante B1 / B2 | 38 / 39 | attivi HIGH (misurato a banco) | filtro 40 ms |
| RF 1 / 2 / 3 / 4 | 14 / 21 / 40 / 41 | attivi LOW (da verificare a banco) | pull-up esterno, nessun filtro: c'è l'anti-ripetizione |

Note: GPIO0 (FLASH) e GPIO13 (CONFIG) sono pin di strapping/utente: si usano solo come ingressi.

## 3. Sequenza dei relè e sicurezza

Regole (invarianti, coperte dai test host ad ogni passo di 10 ms):

1. **Il neutro chiude per ultimo e apre per primo.** Avvio: `DIR` già assestato → `PWR` ON → attesa `l_to_n_delay` → `N` ON. Stop: `N` OFF → attesa `l_to_n_delay` → `PWR` OFF.
2. **`DIR` si muove solo con `PWR` e `N` aperti da almeno `off_before_dir`** (default **2 s**, minimo 2 s anche da YAML). Dopo lo spostamento di `DIR` si aspetta `dir_to_l_delay` (50 ms) prima di chiudere `PWR`.
3. **Inversione di marcia** = stop (regola 1) → pausa di almeno 2 s con motore fermo → cambio `DIR` → avvio. Vale per qualsiasi azione che inverta il verso.
4. **Boot e reset:** tutti i relè OFF, e `off_before_dir` conta dall'accensione.
5. Il neutro è l'unico relè che interrompe corrente: vedi gli snubber RC sui contatti nel README principale del progetto.

Prima di ogni movimento c'è il **pre-lampeggio** (`preflash`, default 3 s): il lampeggiante è acceso e i relè di potenza non vengono toccati.

Sequenza completa di un avvio:

```
comando → pre-lampeggio → (attesa che L e N siano aperti da off_before_dir)
        → DIR se serve → dir_to_l_delay → L ON → l_to_n_delay → N ON → in corsa
```

## 4. Stati

| Stato (API) | Significato |
|---|---|
| `unknown` | Posizione non nota (all'accensione senza finecorsa, o entrambi attivi) |
| `closed` / `open` | Finecorsa Chiusura / Apertura attivo a motore fermo |
| `opening` / `closing` | Comando accettato: dal pre-lampeggio fino allo stop |
| `stopped` | Fermo a metà corsa (stop, fotocellula, timeout) |
| `pedestrian` | "Aperto pedonale": il pedonale ha finito il suo tempo e nessun finecorsa è attivo |

Fasi interne (pre-lampeggio, attesa DIR, assestamento DIR, avvio L, corsa, stop N) e il diagramma completo: [docs/state-machine.md](docs/state-machine.md).

## 5. Funzionamento

### 5.1 Finecorsa e timeout

- Il **Finecorsa Apertura** e il **Finecorsa Chiusura** sono due dei morsetti 1 e 2 della morsettiera LIMIT SW. Quale ingresso fa cosa si sceglie da UI (scheda Tipologia e Cablaggio): il firmware scambia i due ingressi fisici, e la Diagnostica mostra lo stato dopo la rimappatura.
- Raggiunto il finecorsa nel verso di marcia: stop e stato `open` o `closed`. Con il finecorsa del verso richiesto già attivo, il comando è ignorato.
- **Timeout di corsa:** `open_s` / `close_s` + `margin_s`. Scaduto il tempo senza finecorsa: stop, stato `stopped` e segnalazione di timeout.

### 5.2 Fotocellule

Per ciascuna fotocellula, separatamente in apertura e in chiusura, la modalità è `ignore` (Disabilitata), `block` (Blocca) o `reverse` (Inverti). Default: in chiusura `reverse`, in apertura `block`.

- In **chiusura** la fotocellula reagisce al livello (finché è interrotta). In **apertura** reagisce solo a una *nuova* interruzione, così un'inversione verso un fascio ancora occupato non viene bloccata subito.
- `reverse` in apertura equivale a `block`: non si inverte mai da apertura a chiusura.
- Con più fotocellule interrotte vince la reazione più forte (`reverse` > `block`).
- A cancello fermo e fotocellula occupata (e non `ignore`) la chiusura è rifiutata, anche quella automatica, che si riavvia dopo il rilascio.

### 5.3 Pulsanti e telecomandi: azioni

B1, B2 e i quattro canali RF hanno ciascuno un'azione configurabile da UI (scheda Ingressi). L'azione scatta **sul fronte di attivazione**, mai sul livello. Default: B1 = Apri-Ferma-Chiudi, B2 = Solo chiude, RF1 = Apri-Ferma-Chiudi, RF2 = Solo apre, RF3 = Solo chiude, RF4 = Disabilitato.

| Azione (UI) | Effetto |
|---|---|
| Disabilitato | Ingresso ignorato |
| Solo apre | Apre. Se è già aperto o in apertura non fa nulla; in chiusura inverte (con la pausa di sicurezza) |
| Solo chiude | Chiude (rispetta le fotocellule). In apertura inverte con la pausa |
| **Apri-Ferma-Chiudi** | In movimento: ferma. Da chiuso: apre. Da aperto: chiude. Fermo a metà o con stato ignoto: inverte l'ultima direzione (la prima volta apre) |
| **Apri/Chiudi o Inverti** | Da chiuso: apre. Da aperto: chiude. In movimento: ferma, pausa di sicurezza e riparte nel verso opposto **con una sola pressione**. Fermo a metà o stato ignoto: inverte l'ultima direzione. Se l'inversione è rifiutata (fotocellula occupata o finecorsa già attivo) si limita a fermare |
| Stop | Ferma |
| Pedonale | Apertura parziale (vedi 5.4) |
| AUX | Azione sul relè AUX, dipende dalla sua funzione (vedi 5.6). Non ammessa con 2 ante |

**Anti-ripetizione RF:** dopo ogni attivazione il canale resta bloccato `rf_lockout_s` (default 1 s), così gli impulsi ravvicinati di un telecomando non contano due volte. B1 e B2 usano solo il filtro di rimbalzo.

Anche la UI (Apri, Stop, Chiudi), il cover di Home Assistant e Telegram usano gli stessi comandi della macchina a stati, quindi interblocchi, fotocellule e pre-lampeggio valgono sempre.

### 5.4 Apertura pedonale

- Si accetta **solo a cancello chiuso** e **una volta sola**: per ripeterla serve un nuovo fronte del Finecorsa Chiusura (il cancello deve aver lasciato e raggiunto di nuovo il finecorsa).
- Apre solo l'anta 1, a tempo: `pedestrian_s` dalla partenza del motore. Poi stop con la sequenza normale e stato **`pedestrian`** (Aperto pedonale).
- Se durante il pedonale arriva "Solo apre" o simile, il cancello prosegue fino all'apertura completa.
- **Richiusura:** `pedestrian_close_s` (0 = nessuna). Dopo quel tempo chiude da solo, con le regole delle fotocellule (se il fascio è occupato il conto riparte); ogni comando la annulla.
- In stato `pedestrian` l'autochiusura normale non vale mai: si richiude solo con "Richiudi dopo".
- Non è precisa: dipende da carico e temperatura, perché non c'è un sensore di posizione.

### 5.5 Autochiusura

Abilitata con `auto_close_s` (da 5 a 600 s, 0 = disabilitata). Il conto parte quando il cancello è fermo; la chiusura è normale (pre-lampeggio, pausa, fotocellule). Ogni comando azzera il conto, e una fotocellula interrotta lo fa ripartire da capo.

Il menu "Attivazione chiusura automatica" sceglie da quali stati parte:
- **Solo da completamente aperto** (default): solo con il Finecorsa Apertura attivo.
- **Sempre**: anche se il cancello è fermo a metà corsa (stato `stopped`). Non parte da stato ignoto, né dopo un timeout di corsa (per evitare cicli timeout-chiusura-timeout), né dopo il pedonale.

### 5.6 Uscita AUX (1 anta)

Relè a contatto libero (`AUX COM` a scelta dell'installatore). La funzione si sceglie da UI:

| Funzione | Comportamento |
|---|---|
| **Manuale** | Il relè si commuta con un ingresso con azione AUX, o con lo switch "AUX" di Home Assistant. Non dipende dal cancello. Lo stato non è salvato: dopo un riavvio è spento |
| **Luce di cortesia** | Si accende a ogni comando e si spegne `aux_hold_s` dopo l'ultimo. Un ingresso con azione AUX riavvia il timer |
| **Elettroserratura** | Impulso di `aux_pulse_s` all'inizio di ogni apertura, prima della partenza del motore. Un ingresso con azione AUX dà l'impulso anche a cancello fermo |

Con un carico induttivo (serratura a 12/24 V) servono un diodo di ricircolo sul carico o uno snubber.

### 5.7 Lampeggiante

Acceso dal pre-lampeggio fino a motore fermo. Con `blink_ms` > 0 lampeggia con quel semiperiodo (pilotato dal firmware); con 0 resta fisso, per lampeggianti con intermittenza interna.

### 5.8 Cablaggio motore (scheda Tipologia e Cablaggio)

- **Ingressi finecorsa:** "Ingresso 1 = Apertura, Ingresso 2 = Chiusura" oppure il contrario.
- **Uscite DIR:** "DIR1 apre, DIR2 chiude" oppure "DIR1 chiude, DIR2 apre". È l'inversione del relè direzione. Default: relè eccitato = apre.

Entrambe si cambiano **solo a cancello fermo**; altrimenti la UI mostra un errore. Dopo ogni modifica provare un movimento con i LED, senza motore collegato.

## 6. Configurazione

Due livelli:

1. **YAML** (`espgate.yaml`): pin, collegamenti e **valori di default**.
2. **UI web**: tutto ciò che si regola in installazione. I valori sono salvati in NVS e sono quelli che valgono dopo il primo salvataggio; il YAML serve solo al primo avvio (o se i dati salvati sono assenti o non validi).

### Parametri della UI

| Gruppo | Parametro | Valori |
|---|---|---|
| Tipo | Ante | 1 o 2 (2 è salvato ma non ancora pilotato, vedi 11) |
| Cablaggio | Ingressi finecorsa, Uscite DIR | vedi 5.8 |
| Tempi | Corsa apertura / chiusura | 1–120 s |
| | Margine timeout | 0–20 s |
| | Pre-lampeggio | 0–20 s |
| | Periodo lampeggio | 0–3000 ms (0 = fisso) |
| Autochiusura | Abilita, dopo, attivazione | 5–600 s; solo da aperto o sempre |
| Pedonale | Apertura, richiudi dopo | 1–60 s; 0–600 s (0 = no) |
| Fotocellule | Modalità per cella e direzione | Disabilitata / Blocca / Inverti |
| Pulsanti e RF | Azione di B1, B2, RF1–RF4; anti-ripetizione RF | vedi 5.3; 0–5 s |
| AUX | Funzione; spegni dopo; impulso | Manuale / Cortesia / Serratura; 1–3600 s; 0,2–5 s |
| Rete | Wi-Fi di casa; Telegram (token, chat); notifiche | vedi 7 e 8; avviso non chiuso: 1–1440 min |

I limiti sono controllati in due posti: nella pagina e nel firmware (`gate_settings.h`, funzione `validate()`), che rifiuta i valori fuori range con un messaggio. I valori non presenti in UI (`off_before_dir`, `dir_to_l_delay`, `l_to_n_delay`, `travel_margin` di default) restano nel YAML.

### Valori nel YAML (default)

Nel blocco `cover` di `espgate.yaml`: `open_duration`, `close_duration`, `preflash`, `lamp_blink`, `auto_close`, `travel_margin`, `off_before_dir` (min 2 s), `dir_to_l_delay`, `l_to_n_delay`, `photo1_closing`, `photo1_opening`, `photo2_closing`, `photo2_opening`, più i collegamenti a relè e ingressi (`pwr_output`, `dir_output`, `neutral_output`, `lamp_output`, `aux_output`, `limit_open`, `limit_close`, `photo1`, `photo2`, `button`, `button2`, `rf1`–`rf4`).

**Persistenza:** le impostazioni sono un blob in NVS (`gate_settings`). Se la struttura cambia con un aggiornamento del firmware, o i dati non sono validi, il blob viene scartato e tornano i default del YAML (c'è un avviso nei log). Lo stato del relè AUX manuale e i conti alla rovescia (autochiusura, richiusura pedonale, blocco del pedonale) non sono salvati.

## 7. UI web e API

La UI è la pagina `ui/config.html`, incorporata nel firmware. `gate_ui` risponde a **ogni GET** con la pagina (così funziona anche come captive portal sull'AP "ESPGate"), quindi il `web_server` di ESPHome non può convivere: non è nel YAML.

La pagina ha lo **Stato** con i pulsanti Apri / Stop / Chiudi, la **Diagnostica** (ingressi e uscite dal vivo, con il verso della marcia nel riquadro "Fase motore") e tre schede: **Tipologia e Cablaggio**, **Ingressi**, **Rete**. Un unico pulsante "Salva configurazione" salva tutto.

### API

| Rotta | Metodo | Uso |
|---|---|---|
| `/api/status` | GET | Stato, ingressi, uscite, Wi-Fi, versione (la pagina la legge ogni secondo) |
| `/api/config` | GET | Tutte le impostazioni (JSON) |
| `/api/config` | POST | JSON con le impostazioni. Le chiavi mancanti mantengono il valore attuale. Valori non validi: **HTTP 400** con il messaggio |
| `/api/cmd?c=open\|close\|stop` | POST | Comando al cancello |
| `/api/net?ssid=&psk=&tg_on=&tg_chat=&tg_token=` | POST | Wi-Fi di casa e Telegram (nella query: il web server espone solo quelle) |

Il salvataggio su NVS e i comandi passano dal ciclo principale di ESPHome, non dal thread HTTP. Il token Telegram non viene mai rimandato alla pagina.

Esempio:

```bash
curl http://IP/api/config
curl -X POST http://IP/api/config -H 'Content-Type: application/json' -d '{"open_s":10,"aux_mode":"lock"}'
curl -X POST 'http://IP/api/cmd?c=open'
```

### Anteprima su ESP32-C3

`ui-preview-c3.yaml` compila `gate_ui` senza il controller (nessun `controller_id`): le API sono simulate e nulla viene salvato. Serve a provare l'aspetto della pagina su una scheda nuda.

## 8. Home Assistant e Telegram

**Home Assistant** (API ESPHome cifrata):
- `cover` "Gate" (apri, chiudi, stop).
- `binary_sensor`: Photocell 1/2, Limit 1 (L1), Limit 2 (L2) (gli ingressi fisici, prima della rimappatura), Button 1/2, RF 1–4.
- `switch` "AUX": agisce solo con la funzione AUX "Manuale" e 1 anta; altrimenti ignora il comando e rimanda lo stato reale.

**Telegram:** si abilita dalla UI (scheda Rete) con la procedura guidata: crea il bot con BotFather, incolla il token, rileva la chat. Solo la chat indicata può comandare. Il bot usa un task dedicato e non blocca ESPHome; i comandi sono mappati nel blocco `on_command` di `espgate.yaml`.

Comandi:

| Comando | Effetto |
|---|---|
| `/apri`, `/chiudi`, `/stop` | Come i comandi omonimi della UI |
| `/pedonale` | Apertura pedonale (5.4). Risponde "Pedonale non accettato (stato: X)" se il cancello non è chiuso o il pedonale è già stato usato |
| `/stato` | Stato attuale del cancello |

I comandi sono diretti, senza conferma: li protegge la whitelist della chat.

**Risposte ai comandi.** Ogni comando risponde subito con l'esito, così non serve fare `/stato` in polling:

| Comando | Risposte possibili |
|---|---|
| `/apri` | "In apertura", "Già aperto", "Già in apertura", "Inversione: il cancello si ferma e poi si apre", "Apertura non accettata (stato: X)" |
| `/chiudi` | "In chiusura", "Già chiuso", "Già in chiusura", "Inversione: il cancello si ferma e poi si chiude", "Chiusura non accettata: fotocellula occupata" (o con lo stato) |
| `/stop` | "Fermato", "Il cancello è già fermo (X)" |
| `/pedonale` | "Pedonale avviato", "Pedonale non accettato (stato: X)" |
| `/stato` | "Cancello: X" |

Se il comando fa partire il cancello, a fine movimento arriva un secondo messaggio con lo stato raggiunto: "Aperto", "Chiuso", "Aperto pedonale" oppure "Fermo a metà corsa" (stop, fotocellula o timeout). Vale solo per i comandi dati da Telegram, anche con "Cambio di stato" disattivato; se quella notifica è attiva, il messaggio di fine movimento sostituisce quella generica, senza doppioni.

**Notifiche** (scheda Rete, visibili con il bot abilitato). Il firmware le raccoglie nel ciclo principale e le invia dal task di Telegram, senza chiamate di rete nel loop. Tra due notifiche dello stesso tipo passano almeno 10 s, ad eccezione dei cambi di stato. Ognuna si attiva da UI:

| Notifica | Quando | Default |
|---|---|---|
| Timeout di corsa | Il cancello si ferma senza raggiungere il finecorsa | attiva |
| Fotocellula intervenuta | Il cancello si ferma o inverte per una fotocellula | spenta |
| Cancello non chiuso | Lo stato non è `closed` (aperto, fermo a metà corsa, pedonale, ignoto) da più di `not_closed_alert_min` minuti (1–1440, default 10). Una sola notifica per ciclo: si riarma quando il cancello torna chiuso | attiva |
| Cambio di stato | Il cancello diventa aperto, chiuso o aperto pedonale | spenta |

Tutti i messaggi vanno alla chat configurata. Con il bot disabilitato i messaggi vengono scartati, per non accumularsi.

## 9. Sviluppo

### Setup e comandi

```bash
cd firmware
python3 -m venv .venv && source .venv/bin/activate   # serve Python >= 3.11
pip install esphome
esphome config espgate.yaml                        # valida
esphome compile espgate.yaml                       # compila
esphome run espgate.yaml --device /dev/ttyUSB0     # 1° flash via UART (FLASH + RESET per il bootloader)
esphome run espgate.yaml --device espgate.local    # dal 2° in poi: OTA
esphome logs espgate.yaml
```

`secrets.yaml` contiene solo `api_key` (chiave API per Home Assistant, es. `openssl rand -base64 32`) e `ap_password` (password dell'AP "ESPGate"). Wi-Fi di casa, token e chat Telegram si inseriscono dalla UI e restano in NVS. L'OTA non ha password: la protegge la password del Wi-Fi. Se l'OTA fallisce, si usa la UART (header J4).

**Dopo ogni modifica a `ui/config.html` o al C++ bisogna ricompilare e riflashare**: la pagina è incorporata nel binario.

### Regole di codice

- Mai `delay()` nel loop: le attese sono fasi della macchina a stati con timestamp.
- `gate_logic.*` e `gate_settings.h` restano senza dipendenze ESPHome, così si provano sul PC.
- Il salvataggio e i comandi da altri thread passano da `defer()`.

### Test sulla logica (senza hardware)

```bash
make -C test test
```

Il simulatore controlla ad ogni passo da 10 ms le invarianti dei relè e copre: ciclo apri/chiudi, interblocco DIR e inversione, fotocellule (reverse, block, indipendenza, reazione più forte), timeout di corsa, autochiusura e relativi ambiti, pedonale (a tempo, una volta sola, richiusura, stato `pedestrian`), le due azioni toggle, AUX nelle tre funzioni, validazione e conversione delle impostazioni.

### Test a banco (prima del motore)

1. Con LED o lampadine sui contatti dei relè (alimentazione a bassa tensione), senza motore.
2. Dalla Diagnostica verificare P1, P2, i due finecorsa, B1, B2 e gli RF premendoli uno alla volta.
3. Controllare la sequenza dei relè e il verso della marcia (riquadro "Fase motore").
4. Ripetere dopo ogni modifica al cablaggio (finecorsa, DIR).
5. Solo dopo, con rete 230 V: prima una lampadina in serie su `COM/OPEN/CLOSE`, poi il motore.

## 10. Prima del flash

- Compilare `secrets.yaml`.
- Verificare il verso del relè DIR (default: eccitato = apre) e quale finecorsa apre. Si regolano da UI.
- Verificare polarità e pin di B2 e RF (misurati a banco solo per B1/B2).

## 11. Stato e limiti noti

Implementato: macchina a stati con pre-lampeggio, interblocchi, finecorsa, timeout, fotocellule, azioni di pulsanti/RF, pedonale, autochiusura con ambito, AUX (manuale, cortesia, serratura), cablaggio configurabile, UI e API con persistenza in NVS, Telegram, switch AUX in Home Assistant.

**Non implementato:**
- **Due ante:** la UI e l'NVS salvano `leaves`, `delay_open` e `delay_close`, ma il firmware pilota solo l'anta 1 e tiene AUX spento (il neutro dell'anta 2). Da definire: finecorsa per anta, tempi per anta, regole di stop.
- Stato `FAULT` e watchdog del loop (previsti nel piano iniziale).
- Notifica Telegram all'avvio se le impostazioni sono state ripristinate ai default.
- Prove con motore reale e cicli di durata.
- Telegram non è mai stato provato su una scheda con un token reale.

Documenti di dettaglio: [docs/state-machine.md](docs/state-machine.md) (fasi e invarianti) e [docs/plan-inputs-aux.md](docs/plan-inputs-aux.md) (piano originale di ingressi, AUX e 2 ante).
