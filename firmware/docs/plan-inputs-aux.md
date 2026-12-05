# Piano: ingressi RF, pulsanti B1/B2, AUX, modalità 1/2 ante

Da implementare a tappe, una per volta, ognuna con test host e compilazione verde. Stato: tappe 1–8 implementate (2 ante: vedi `state-machine.md` sezione 8); manca la 9, le prove a banco.

## 1. Azioni comuni

Pulsanti e canali RF usano lo stesso elenco di azioni. Ognuna si traduce in un `Cmd` della macchina a stati, quindi interblocchi, fotocellule e pre-lampeggio non cambiano.

| Azione | Effetto |
|---|---|
| `disabled` | Ingresso ignorato. |
| `open` | Solo apre. Se è già aperto o in apertura non fa nulla. |
| `close` | Solo chiude (rispetta le fotocellule). |
| `toggle` | Passo-passo: in movimento ferma, da fermo inverte l'ultima direzione (come `Cmd::TOGGLE`). |
| `stop` | Ferma. |
| `pedestrian` | Apertura parziale (vedi tappa 5). |
| `aux` | Commuta/impulso sull'uscita AUX (solo con 1 anta, vedi sezione 3). |

Default: B1 = `toggle`, B2 = `close`, RF1..RF4 = `toggle`, `open`, `close`, `disabled`. Tutti modificabili da UI e YAML.

## 2. Ingressi

| Ingresso | GPIO | Note |
|---|---|---|
| B1 | 38 | già letto dal firmware, oggi fisso su `toggle`. |
| B2 | 39 | da collegare. |
| RF1..RF4 | 14, 21, 40, 41 | canali indipendenti già decodificati dal ricevitore. Pull-up esterno, attivi LOW (da verificare in banco). |

- **Anti-ripetizione RF:** dopo ogni attivazione il canale resta bloccato circa 1 s, per non leggere come due pressioni gli impulsi ravvicinati del telecomando. Valore configurabile (`rf_lockout`).
- **B1/B2:** nessun lockout, bastano i filtri `delayed_on_off` già presenti.
- **Home Assistant:** ogni ingresso è anche un `binary_sensor`, per usarlo come trigger nelle automazioni. Il comando sul cancello lo esegue il firmware, senza passare da HA.
- Un'azione si applica sul **fronte di attivazione**, mai sul livello.

## 3. Uscita AUX (GPIO5)

`AUX` è un relè a **contatto libero**: il suo comune non è collegato a nulla dalla scheda. L'uso dipende dal cablaggio fatto dall'installatore:

| Modalità cancello | Ruolo di AUX |
|---|---|
| **2 ante** | Neutro dell'anta 2 (N2): l'installatore collega a mano `AUX COM` a `N`. Per il firmware la funzione di AUX è fissa `n2`. |
| **1 anta** | Uscita ausiliaria libera, con funzione scelta da configurazione. |

Il firmware non può sapere come è cablato `AUX COM`: la modalità 1/2 ante decide cosa fa il relè, e il cablaggio è responsabilità di chi installa (da scrivere nella guida e nella UI accanto al selettore).

Funzioni di AUX con 1 anta (una sola attiva):

| Funzione | Comportamento |
|---|---|
| `ha` | Entità libera: `switch` per Home Assistant e/o azione `aux` di pulsanti e RF. Nessuna logica del cancello. |
| `courtesy` | Luce di cortesia: si accende ad ogni comando e si spegne `aux_hold` dopo l'**ultimo comando** (ogni nuovo comando riavvia il timer). |
| `lock` | Elettroserratura: impulso di `aux_pulse` (default 1 s) all'inizio del pre-lampeggio, prima di muovere il motore. Solo in apertura. |

Note di sicurezza:
- Con 1 anta AUX non commuta il motore, quindi non serve la protezione del neutro. Se `lock` è un solenoide a 12/24 V, i suoi contatti vanno protetti (diodo di ricircolo lato carico), da verificare in banco.
- Il pulsante e l'RF possono comandare `aux` solo con 1 anta. In 2 ante la configurazione viene rifiutata, perché AUX è il neutro dell'anta 2.
- Il comando `lock` non deve mai ritardare il movimento oltre il pre-lampeggio già previsto.

## 4. Modalità 1 anta / 2 ante

- Con **1 anta** (oggi): si usa solo N1 (GPIO15). AUX è libero (sezione 3). Il comportamento attuale non cambia.
- Con **2 ante**: due neutri (N1 GPIO15, N2 = relè AUX su GPIO5 con `AUX COM` cablato a mano su `N`), L e DIR in comune. Le ante vanno sempre nello stesso verso fisico, deciso dal cablaggio.
- Parametri nuovi: ritardo di partenza dell'anta 2 in apertura e in chiusura, tempi di corsa per anta.
- Regole:
  - **Stop di un'anta:** apre solo il suo neutro; L resta chiuso finché l'altra è in marcia.
  - **Stop finale:** si aprono prima tutti i neutri, poi L.
  - **Cambio DIR:** L e tutti i neutri aperti da almeno `off_before_dir`.
  - **Finecorsa:** da definire (un finecorsa per anta o uno solo).
- Il selettore 1/2 ante è già nella UI ma è solo grafica.

## 5. Pedonale

Apertura parziale a tempo, solo anta 1 (con 1 anta è l'unica).
- `pedestrian_s`: dopo questo tempo dalla chiusura di N la corsa si ferma con la sequenza normale (N, poi L). Stato `STOPPED`.
- `pedestrian_close_s`: richiusura automatica dopo il pedonale (0 = disabilitata). L'autochiusura normale non parte, perché lo stato non è `OPEN`.
- La chiusura da lì è un normale `close`. Un `open` durante il pedonale prosegue fino in fondo (da confermare).
- Non è precisa: dipende da carico e temperatura, senza posizione misurata.
- Nella UI i due campi sono sempre visibili, con l'avviso di collegare un pulsante/telecomando all'apertura pedonale.

## 6. Tappe

| # | Tappa | Verifica |
|---|---|---|
| 1 | Modello azioni (`InputAction`) e mappatura ingresso → `Cmd` nel glue; B1 configurabile. Test host dell'azione. | `make -C test test` |
| 2 | B2 su GPIO39 con azione configurabile. | compile `espgate.yaml` |
| 3 | RF1..RF4 con azione per canale, `rf_lockout` e `binary_sensor` per HA. | compile + test lockout |
| 4 | AUX con 1 anta: funzioni `courtesy_light`, `lock`, `open_indicator`, `remote` (`switch` HA). Azione `aux`. | test host timing AUX |
| 5 | UI: sezioni Ingressi (B1, B2, RF1..4) e AUX, con regole di coerenza 1/2 ante. API ancora finte. | prova sul C3 |
| 6 | Collegare UI ↔ `gate_controller` (JSON reale, NVS, validazione). | prova sul C3 e sull'S3 |
| 7 | Modalità 2 ante (N2, ritardi, tempi per anta), con nuovi invarianti nei test. | `make -C test test` |
| 8 | Pedonale. | test host + banco |
| 9 | Prove in banco con lampadine, poi col motore. | manuale |

## 7. Domande aperte

1. B2 di default: `close` (come da README) o `pedestrian`?
2. L'azione `toggle` da RF deve fermare un movimento in corso, o ignorare gli impulsi durante la corsa?
3. AUX: ti servono tutte le funzioni, o solo luce di cortesia ed elettroserratura?
4. Polarità e pull-up dei canali RF: da verificare sulla scheda reale.
