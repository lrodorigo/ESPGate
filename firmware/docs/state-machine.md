# Macchina a stati del cancello (1 o 2 ante)

Codice: [gate_logic.h](../components/gate_controller/gate_logic.h) e [gate_logic.cpp](../components/gate_controller/gate_logic.cpp), namespace `gate_fsm`.
È C++ puro, senza dipendenze da ESPHome o Arduino, quindi si testa sul Mac (`make -C firmware/test test`).
Il glue ESPHome ([gate_controller.cpp](../components/gate_controller/gate_controller.cpp)) legge gli ingressi, chiama `tick()` ad ogni `loop()` e applica le uscite ai relè.

## 1. Interfaccia

| Elemento | Descrizione |
|---|---|
| `command(cmd, now, in)` | Comandi: `OPEN`, `CLOSE`, `STOP`, `TOGGLE` (pulsante). |
| `tick(now, in)` | Va chiamata di continuo. Gestisce fotocellule, tempi, finecorsa, autochiusura. |
| `Inputs` | `photo1`, `photo2` (true = fascio interrotto), `limit_open`, `limit_close` (true = raggiunto), `leaf_end1`, `leaf_end2` (2 ante, un finecorsa per anta). |
| `Outputs` | `pwr` (relè L), `dir_open` (relè direzione), `n` (neutro anta 1), `n2` (neutro anta 2, relè AUX), `lamp`, `aux` (funzione AUX, solo 1 anta). |
| `state()` | Stato logico, visibile all'utente (sezione 2). |
| `phase()` | Fase del ciclo di movimento, interna (sezione 3). |
| `timeout_fault()` | True se l'ultima corsa è finita per timeout. |
| `leaf_pos(i)`, `leaf_pos_known(i)` | 2 ante: posizione stimata dell'anta (0 = chiusa, `kPosFull` = aperta) e se è nota. |

Il tempo è passato dall'esterno (`now_ms`), mai letto dentro la classe: per questo i test simulano il tempo a passi di 10 ms.
Le sottrazioni sono su `uint32_t`, quindi reggono il wrap-around di `millis()`.

## 2. Stato logico (`State`)

| Stato | Significato | Come ci si arriva |
|---|---|---|
| `UNKNOWN` | Posizione ignota (avvio senza finecorsa, oppure entrambi i finecorsa attivi). | Boot. |
| `CLOSED` | Solo `limit_close` attivo. | Finecorsa in idle, o corsa di chiusura completata. |
| `OPEN` | Solo `limit_open` attivo. | Finecorsa in idle, o corsa di apertura completata. |
| `OPENING` | In apertura (include pre-lampeggio e attese dei relè). | Avvio di una corsa verso l'apertura. |
| `CLOSING` | In chiusura (stesso criterio). | Avvio di una corsa verso la chiusura. |
| `STOPPED` | Fermo in posizione intermedia. | Stop, fotocellula `block`/`reverse`, timeout. |

In idle lo stato segue i finecorsa (`update_idle_state`). Se un finecorsa si rilascia (cancello mosso a mano), `OPEN`/`CLOSED` diventano `STOPPED`.

```mermaid
stateDiagram-v2
    [*] --> UNKNOWN
    UNKNOWN --> OPENING: OPEN / TOGGLE
    UNKNOWN --> CLOSING: CLOSE
    CLOSED --> OPENING: OPEN / TOGGLE
    OPEN --> CLOSING: CLOSE / TOGGLE / autochiusura
    STOPPED --> OPENING: OPEN / TOGGLE (se ultima = chiusura)
    STOPPED --> CLOSING: CLOSE / TOGGLE (se ultima = apertura)
    OPENING --> OPEN: finecorsa apertura
    CLOSING --> CLOSED: finecorsa chiusura
    OPENING --> STOPPED: STOP / TOGGLE / foto block / timeout
    CLOSING --> STOPPED: STOP / TOGGLE / foto block / timeout
    CLOSING --> OPENING: foto reverse oppure OPEN (via STOPPED)
    OPENING --> CLOSING: CLOSE (via STOPPED)
```

Le inversioni passano sempre per una fermata completa (sezione 5), non sono immediate.

## 3. Fasi di movimento (`Phase`)

Una corsa è una sequenza di fasi.

| Fase | Uscite | Esce quando | Prossima fase |
|---|---|---|---|
| `IDLE` | L, N aperti, lampada spenta | Arriva un comando di movimento valido | `PREFLASH` |
| `PREFLASH` | Lampada ON, relè invariati | `preflash_ms` (3 s) | `DIR_WAIT` |
| `DIR_WAIT` | L, N aperti | L e N aperti da almeno `off_before_dir_ms` (2 s) | `DIR_SETTLE` se DIR deve cambiare, altrimenti `START_L` |
| `DIR_SETTLE` | DIR spostato, L, N aperti | `dir_to_l_ms` (50 ms) | `START_L` |
| `START_L` | L chiuso (`pwr`), N ancora aperto | `l_to_n_ms` (50 ms) | `RUNNING` |
| `RUNNING` | L e N chiusi: motore alimentato | Finecorsa, timeout, stop, fotocellula | `STOP_N` |
| `STOP_N` | N aperto, L ancora chiuso | `l_to_n_ms` (50 ms) | `IDLE`, o nuovo `PREFLASH` se c'è `pending_` |

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> PREFLASH: comando valido
    PREFLASH --> DIR_WAIT: 3 s
    DIR_WAIT --> DIR_SETTLE: L,N aperti da >= 2 s, DIR da cambiare
    DIR_WAIT --> START_L: L,N aperti da >= 2 s, DIR già giusto
    DIR_SETTLE --> START_L: 50 ms
    START_L --> RUNNING: 50 ms (N si chiude)
    RUNNING --> STOP_N: stop / finecorsa / timeout / foto
    STOP_N --> IDLE: 50 ms (L si apre)
    STOP_N --> PREFLASH: se c'è pending_ (inversione)
    PREFLASH --> IDLE: stop
    DIR_WAIT --> IDLE: stop
    DIR_SETTLE --> IDLE: stop
    START_L --> IDLE: stop
```

### Sequenza dei relè (il neutro è l'unico protetto)

```
Avvio:   (pre-lampeggio) → [attesa 2 s con L,N aperti → DIR se serve → 50 ms] → L ON → 50 ms → N ON
Stop:    N OFF → 50 ms → L OFF
```

- **N si chiude per ultimo e si apre per primo**: è lui a prendere l'arco in entrambe le direzioni.
- **DIR si muove solo con L e N aperti da almeno 2 s** (`last_off_`). All'accensione `last_off_` vale "adesso", quindi anche dopo un reset DIR aspetta 2 s.
- **Stop durante `START_L`**: N è ancora aperto, si apre solo L (nulla da interrompere sotto carico).
- **Stop durante `PREFLASH`, `DIR_WAIT`, `DIR_SETTLE`**: L e N sono già aperti, si va subito a `IDLE`. Se il DIR si era già mosso, resta dov'è.
- `dir_open = true` significa apertura. Se il cablaggio è opposto si usa `inverted: true` nell'output ESPHome.

Il glue (`apply_outputs_`) applica le uscite con lo stesso ordine: N si apre prima di L e DIR, N si chiude dopo.

## 4. Comandi

| Comando | Effetto |
|---|---|
| `STOP` | Annulla qualsiasi `pending_` e ferma. Se è già fermo non fa nulla. |
| `OPEN` | Rifiutato se `limit_open` è attivo. Da fermo avvia l'apertura. Se si sta chiudendo: ferma e poi apre. |
| `CLOSE` | Rifiutato se `limit_close` è attivo, o se una fotocellula interrotta ha modalità ≠ `ignore` in chiusura (`close_blocked`). Se si sta aprendo: ferma e poi chiude. |
| `TOGGLE` (pulsante) | In movimento: ferma. `CLOSED` → apre. `OPEN` → chiude. `STOPPED`/`UNKNOWN`: inverte l'ultima direzione effettivamente percorsa (`last_dir_`), la prima volta apre. |

Ogni comando disarma l'autochiusura.

`pending_` è la corsa da avviare quando il motore è completamente fermo, e serve alle inversioni: `RUNNING` → `STOP_N` → `finish_stop` → nuovo `PREFLASH`, con la lampada che resta accesa.

## 5. Fermata e inversione

`begin_stop(next, now)` decide in base alla fase:

- `RUNNING`: apre N, passa a `STOP_N`.
- `STOP_N`: già in fermata, non fa nulla.
- `START_L`: apre L.
- altre fasi: i relè sono già aperti.

`finish_stop` apre N e L, aggiorna `last_off_` e imposta lo stato di arrivo (`stop_state_`: `STOPPED`, `OPEN` o `CLOSED`).
Se c'è `pending_`, avvia subito un nuovo pre-lampeggio nella direzione richiesta; altrimenti spegne la lampada.

Durante `STOP_N` un comando in direzione opposta aggiorna solo `pending_`, senza ripetere la fermata.

L'inversione completa è: `N OFF → 50 ms → L OFF → pre-lampeggio 3 s → attesa 2 s → DIR → 50 ms → L ON → 50 ms → N ON`.

## 6. Fotocellule

Due celle (P1, P2), ognuna con una reazione per direzione: 4 valori in tutto, `photo{1,2}_{closing,opening}`.

| Modalità | Effetto |
|---|---|
| `ignore` (Disabilitata) | Nessuna reazione, e non impedisce la chiusura. |
| `block` | Ferma il cancello (`STOPPED`). |
| `reverse` | Ferma e riapre (`pending_ = OPEN`). |
| `wait` | Ferma (`photo_wait_`), poi `OPEN` quando le celle che l'hanno causato (`wait_mask_`) sono libere da `kPhotoClearMs`. |

Regole:

- **In chiusura** reagiscono sul **livello**: se il fascio è occupato mentre si chiude, scatta.
- **In apertura** reagiscono solo sul **fronte di salita**. Così, dopo un `reverse` in chiusura, il cancello può aprirsi anche se il fascio è ancora occupato.
- **`reverse` in apertura** si comporta come `block`: non si inverte mai verso una chiusura.
- **Più celle insieme**: vince la reazione più forte (`wait` > `reverse` > `block` > `ignore`, `photo_rank`).
- **Pausa `wait`**: `finish_stop` lascia la fase `IDLE` con stato `OPENING`, lampada spenta. `update_idle_state` chiama solo `update_photo_wait` (niente autochiusura). Un comando, tranne `PEDESTRIAN` e `AUX`, annulla la pausa (`cancel_photo_wait`, stato `STOPPED`) e conta come "in movimento": `STOP`/`TOGGLE` fermano, `TOGGLE_REVERSE` chiude. Il pedonale in pausa riprende con il tempo residuo (`ped_ran_ms_`).
- **Agiscono solo con una corsa attiva** (`tracking`): non in `IDLE`, non in `STOP_N`, non con un `pending_` già in coda. `prev_photo_` viene aggiornato sempre, per non perdere i fronti.
- **In idle** una fotocellula occupata blocca solo il `CLOSE` e l'autochiusura (`close_blocked`).

Le fotocellule sono valutate in `tick()` prima dello `switch` delle fasi, quindi nello stesso ciclo hanno la precedenza sul finecorsa.

## 7. Timeout, finecorsa, autochiusura

- **Finecorsa**: in `RUNNING`, `limit_open` (apertura) o `limit_close` (chiusura) fermano la corsa con stato `OPEN` o `CLOSED`.
- **Timeout di corsa**: se `RUNNING` dura più di `open_ms`/`close_ms` + `travel_margin_ms`, si ferma in `STOPPED` e `timeout_fault()` diventa true. Il flag si azzera all'avvio della corsa successiva. Finché è attivo l'autochiusura non parte, con qualsiasi ambito e anche se un finecorsa passa poi ad "aperto". Il tempo parte da quando N si chiude, non dal comando.
- **Senza finecorsa** la corsa finisce quindi sempre per timeout, con stato `STOPPED` e flag attivo: il solo tempo non basta a dichiarare "aperto".
- **Autochiusura** (`auto_close_ms`, 0 = disabilitata), valutata in `IDLE` con stato `OPEN`:
  1. si arma al primo ciclo con stato `OPEN`;
  2. finché una fotocellula con modalità ≠ `ignore` in chiusura è occupata, il conteggio ricomincia;
  3. scaduto il tempo, richiede `CLOSE` (con il normale pre-lampeggio);
  4. qualsiasi comando la disarma. Si riarma quando lo stato torna `OPEN`.

## 8. Due ante

`Config::leaves = 2`. Le fasi sono le stesse; cambia solo `RUNNING`, che gestisce le ante con `plan_run()` e `run_leaves()`:

- All'ingresso in `RUNNING` (fine di `START_L`) ogni anta riceve un ritardo di partenza e un tempo massimo con il neutro chiuso (`budget`). Un'anta già a fine corsa nel verso richiesto non viene mossa.
- **Ordine:** in apertura l'anta 1 parte subito e l'anta 2 dopo `delay_open_ms`; in chiusura l'anta 2 parte subito e l'anta 1 dopo `delay_close_ms`. Se quella che deve partire per prima non ha nulla da fare, l'altra parte subito. Il pedonale pianifica solo l'anta 1.
- **Partenza di un'anta:** si chiude il suo neutro (L è già chiuso). **Arrivo:** si apre il suo neutro; L resta chiuso finché c'è un'altra anta in marcia o in attesa. Quando non resta nessuna anta, `begin_stop` passa a `STOP_N` e poi L si apre: la sequenza di fermata resta uguale a quella della 1 anta.
- **Stop, fotocellula, inversione:** `begin_stop` apre tutti i neutri insieme e aggiorna la stima della posizione delle ante che erano in marcia.

### Stima della posizione

`pos_[i]` va da 0 (chiusa) a `kPosFull` (aperta), come frazione della corsa. Si aggiorna quando il neutro dell'anta si apre: `±tempo_acceso / corsa` nel verso di marcia. Il tempo che manca è `(kPosFull − pos) · open` in apertura e `pos · close` in chiusura; con posizione ignota si usa la corsa intera.

### Finecorsa (`LimitMode`)

| Modalità | `budget` dell'anta | Arrivo |
|---|---|---|
| `NONE` | posizione nota: `min(manca + margine, corsa)`; ignota: `corsa` | allo scadere del budget: posizione = fine corsa, senza timeout |
| `SHARED` | `manca + margine` | `limit_open`/`limit_close`, come con 1 anta: ferma tutte le ante. Budget scaduto su tutte: timeout |
| `PER_LEAF` | `manca + margine` | `leaf_end(i)` che si riattiva dopo essersi rilasciato; con posizione ignota anche "mai rilasciato per `kLeafReleaseMs`" (era già lì). Budget scaduto: timeout per quell'anta |

Un timeout rende ignota la posizione dell'anta, così la corsa dopo usa il tempo intero.

**Stato a fine corsa:** `OPEN`/`CLOSED` se nessuna anta è andata in timeout, altrimenti `STOPPED` con `timeout_fault()`. In idle:
- `SHARED`: lo stato segue i finecorsa come con 1 anta, e un finecorsa attivo rende note le posizioni.
- `NONE`: nessun sensore, lo stato cambia solo con un movimento. Uno stop prima di muovere un'anta lascia `OPEN`/`CLOSED` se le due posizioni note coincidono a fine corsa.
- `PER_LEAF`: se un contatto si rilascia (anta mossa a mano), la posizione di quell'anta diventa ignota e lo stato `STOPPED`.

Il pedonale si riarma su un nuovo `limit_close` (1 anta, `SHARED`) o su un nuovo stato `CLOSED` (`NONE`, `PER_LEAF`).

**AUX:** con 2 ante il relè AUX è N2. `Cmd::AUX`, cortesia e serratura sono ignorati, e `set_config` spegne l'AUX manuale. Cambiare `leaves` o `limit_mode` rende ignote le posizioni e riporta lo stato a `UNKNOWN`.

## 9. Invarianti verificati dai test

Il simulatore dei test ([test_gate_logic.cpp](../test/test_gate_logic.cpp)) controlla ad ogni passo da 10 ms:

1. N1 e N2 sono chiusi solo se L è chiuso.
2. Quando N1 o N2 si apre, L è ancora chiuso.
3. Quando L si apre, N1 e N2 sono già aperti (e lo erano anche nel passo precedente).
4. Quando DIR cambia, L, N1 e N2 sono aperti da almeno `off_before_dir_ms` (2 s).
5. Con 2 ante l'uscita `aux` resta spenta: il relè AUX è pilotato solo tramite `n2`.

Casi coperti (vedi anche le 2 ante nel README del firmware): ciclo apri/chiudi, inversione con interblocco DIR, TOGGLE senza finecorsa, fotocellule (reverse in chiusura, block in apertura, indipendenza, reazione più forte, disabilitata), timeout, autochiusura, boot e stop durante il pre-lampeggio.

## 10. Limiti noti

- 2 ante: la posizione è solo stimata a tempo, senza encoder. Va ricalibrata con una corsa completa (nota solo dopo un arrivo).
- Nessun watchdog sul loop: se `loop()` si blocca con N chiuso, i relè restano come sono.
- Nessuna persistenza della posizione: dopo un reset senza finecorsa lo stato è `UNKNOWN`.
- La `cover` pubblica solo aperto/chiuso/in movimento, senza posizione in percentuale.
