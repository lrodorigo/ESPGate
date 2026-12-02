# Macchina a stati del cancello (scorrevole, singolo motore)

Codice: [gate_logic.h](../components/gate_controller/gate_logic.h) e [gate_logic.cpp](../components/gate_controller/gate_logic.cpp), namespace `gate_fsm`.
È C++ puro, senza dipendenze da ESPHome o Arduino, quindi si testa sul Mac (`make -C firmware/test test`).
Il glue ESPHome ([gate_controller.cpp](../components/gate_controller/gate_controller.cpp)) legge gli ingressi, chiama `tick()` ad ogni `loop()` e applica le uscite ai relè.

## 1. Interfaccia

| Elemento | Descrizione |
|---|---|
| `command(cmd, now, in)` | Comandi: `OPEN`, `CLOSE`, `STOP`, `TOGGLE` (pulsante). |
| `tick(now, in)` | Va chiamata di continuo. Gestisce fotocellule, tempi, finecorsa, autochiusura. |
| `Inputs` | `photo1`, `photo2` (true = fascio interrotto), `limit_open`, `limit_close` (true = raggiunto). |
| `Outputs` | `pwr` (relè L), `dir_open` (relè direzione), `n` (relè neutro), `lamp`. |
| `state()` | Stato logico, visibile all'utente (sezione 2). |
| `phase()` | Fase del ciclo di movimento, interna (sezione 3). |
| `timeout_fault()` | True se l'ultima corsa è finita per timeout. |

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
| `DIR_WAIT` | L, N aperti | L e N aperti da almeno `off_before_dir_ms` (500 ms) | `DIR_SETTLE` se DIR deve cambiare, altrimenti `START_L` |
| `DIR_SETTLE` | DIR spostato, L, N aperti | `dir_to_l_ms` (50 ms) | `START_L` |
| `START_L` | L chiuso (`pwr`), N ancora aperto | `l_to_n_ms` (50 ms) | `RUNNING` |
| `RUNNING` | L e N chiusi: motore alimentato | Finecorsa, timeout, stop, fotocellula | `STOP_N` |
| `STOP_N` | N aperto, L ancora chiuso | `l_to_n_ms` (50 ms) | `IDLE`, o nuovo `PREFLASH` se c'è `pending_` |

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> PREFLASH: comando valido
    PREFLASH --> DIR_WAIT: 3 s
    DIR_WAIT --> DIR_SETTLE: L,N aperti da >= 500 ms, DIR da cambiare
    DIR_WAIT --> START_L: L,N aperti da >= 500 ms, DIR già giusto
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
Avvio:   (pre-lampeggio) → [attesa 500 ms con L,N aperti → DIR se serve → 50 ms] → L ON → 50 ms → N ON
Stop:    N OFF → 50 ms → L OFF
```

- **N si chiude per ultimo e si apre per primo**: è lui a prendere l'arco in entrambe le direzioni.
- **DIR si muove solo con L e N aperti da almeno 500 ms** (`last_off_`). All'accensione `last_off_` vale "adesso", quindi anche dopo un reset DIR aspetta 500 ms.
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

L'inversione completa è: `N OFF → 50 ms → L OFF → pre-lampeggio 3 s → attesa 500 ms → DIR → 50 ms → L ON → 50 ms → N ON`.

## 6. Fotocellule

Due celle (P1, P2), ognuna con una reazione per direzione: 4 valori in tutto, `photo{1,2}_{closing,opening}`.

| Modalità | Effetto |
|---|---|
| `ignore` (Disabilitata) | Nessuna reazione, e non impedisce la chiusura. |
| `block` | Ferma il cancello (`STOPPED`). |
| `reverse` | Ferma e riapre (`pending_ = OPEN`). |

Regole:

- **In chiusura** reagiscono sul **livello**: se il fascio è occupato mentre si chiude, scatta.
- **In apertura** reagiscono solo sul **fronte di salita**. Così, dopo un `reverse` in chiusura, il cancello può aprirsi anche se il fascio è ancora occupato.
- **`reverse` in apertura** si comporta come `block`: non si inverte mai verso una chiusura.
- **Più celle insieme**: vince la reazione più forte (`reverse` > `block` > `ignore`).
- **Agiscono solo con una corsa attiva** (`tracking`): non in `IDLE`, non in `STOP_N`, non con un `pending_` già in coda. `prev_photo_` viene aggiornato sempre, per non perdere i fronti.
- **In idle** una fotocellula occupata blocca solo il `CLOSE` e l'autochiusura (`close_blocked`).

Le fotocellule sono valutate in `tick()` prima dello `switch` delle fasi, quindi nello stesso ciclo hanno la precedenza sul finecorsa.

## 7. Timeout, finecorsa, autochiusura

- **Finecorsa**: in `RUNNING`, `limit_open` (apertura) o `limit_close` (chiusura) fermano la corsa con stato `OPEN` o `CLOSED`.
- **Timeout di corsa**: se `RUNNING` dura più di `open_ms`/`close_ms` + `travel_margin_ms`, si ferma in `STOPPED` e `timeout_fault()` diventa true. Il flag si azzera all'avvio della corsa successiva. Il tempo parte da quando N si chiude, non dal comando.
- **Senza finecorsa** la corsa finisce quindi sempre per timeout, con stato `STOPPED` e flag attivo: il solo tempo non basta a dichiarare "aperto".
- **Autochiusura** (`auto_close_ms`, 0 = disabilitata), valutata in `IDLE` con stato `OPEN`:
  1. si arma al primo ciclo con stato `OPEN`;
  2. finché una fotocellula con modalità ≠ `ignore` in chiusura è occupata, il conteggio ricomincia;
  3. scaduto il tempo, richiede `CLOSE` (con il normale pre-lampeggio);
  4. qualsiasi comando la disarma. Si riarma quando lo stato torna `OPEN`.

## 8. Invarianti verificati dai test

Il simulatore dei test ([test_gate_logic.cpp](../test/test_gate_logic.cpp)) controlla ad ogni passo da 10 ms:

1. N è chiuso solo se L è chiuso.
2. Quando N si apre, L è ancora chiuso.
3. Quando L si apre, N è già aperto (e lo era anche nel passo precedente).
4. Quando DIR cambia, L e N sono aperti da almeno `off_before_dir_ms` (500 ms).

Casi coperti: ciclo apri/chiudi, inversione con interblocco DIR, TOGGLE senza finecorsa, fotocellule (reverse in chiusura, block in apertura, indipendenza, reazione più forte, disabilitata), timeout, autochiusura, boot e stop durante il pre-lampeggio.

## 9. Limiti noti

- Un solo motore e un solo neutro (N1). L'anta 2 con N2 (GPIO5) non è implementata.
- Nessun watchdog sul loop: se `loop()` si blocca con N chiuso, i relè restano come sono.
- Nessuna persistenza della posizione: dopo un reset senza finecorsa lo stato è `UNKNOWN`.
- La `cover` pubblica solo aperto/chiuso/in movimento, senza posizione in percentuale.
