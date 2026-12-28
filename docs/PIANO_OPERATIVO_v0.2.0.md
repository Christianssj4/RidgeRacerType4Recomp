# Ridge Racer Type 4 PC Recomp — Piano Operativo v0.2.0 (Antigravity)

> **Documento tecnico operativo per Google Antigravity**
> Target: `RidgeRacerType4Recomp` **v0.2.0 (Major Update)**

---

## VINCOLO CRITICO DI SICUREZZA (NON SOVRASCRIVERE LA 0.1.5)

1. **La versione `0.1.5` è CONGELATA**: NON modificare, sovrascrivere o eliminare alcun file, binario o cartella nella directory attuale della `v0.1.5` (né sul branch `main` o tag `v0.1.5`).
2. **Cartella separata obbligatoria**: Prima di qualsiasi modifica, crea e lavora **esclusivamente** in una cartella locale separata chiamata:
   `RidgeRacerType4Recomp_v0.2.0`
   (copiando la base del progetto al suo interno) e genera lì tutti i file di build, output ed eseguibili della `0.2.0`.
3. **Isolamento Git**: Se la directory usa Git, assicurati di lavorare esclusivamente sul branch `dev-0.2.0` (`git checkout -b dev-0.2.0`). Non eseguire mai `git merge` su `main`, `git push --force`, né modifiche al tag `v0.1.5`.
4. **Conferma preliminare**: Prima di modificare il codice, conferma esplicitamente il percorso della nuova cartella `RidgeRacerType4Recomp_v0.2.0` (e l'eventuale branch attivo `dev-0.2.0`).

---

## Ordine delle Tappe (Priorità Definitive)

1. **Step 1 — Launcher Nativo PC (WebView2)** *(Priorità immediata — design bloccato)*
2. **Step 2 — Fix Critici: Renderer Nativo PC, Gameplay, Controlli & HUD** *(Priorità massima sul gioco)*
3. **Step 3 — Funzionalità Native Avanzate: Online & DualSense**
4. **Step 4 — Parco Auto Crossover (15 Auto + 100% Grand Prix)**
5. **Step 5 — Musica Pre-Gara & YouTube Streamer Mode**

*Esegui uno step alla volta, verifica la compilazione e fermati per il test prima di passare allo step successivo.*

---

## Step 1 — Launcher Nativo PC (Architettura WebView2)

### Vincolo Fondamentale di Design
- Usa il file **`r4_launcher_prototype.html`** (incluso in questo pacchetto) **esattamente così com'è** come interfaccia ufficiale del Launcher.
- **NON ridisegnare, semplificare o alterare CSS, layout, font, tagli diagonali (`.r4-cut`), animazioni, 5 schede o 4 temi scuderia.**
- Intervieni sul JavaScript solo per collegare i controlli al bridge nativo C++ ↔ WebView2.

### Implementazione Backend (C++ / Win32 / WebView2)
1. **Host Win32 + WebView2**: Crea una finestra borderless **1040×650** centrata sullo schermo che carichi `r4_launcher_prototype.html` (da risorsa locale o embedded).
2. **Controlli Finestra Nativi**: Collega l'area di trascinamento della topbar e i pulsanti Riduci a icona / Chiudi alle rispettive chiamate Win32.
3. **Bridge Bidirezionale JS ↔ C++**:
   - All'avvio leggi le configurazioni correnti da disco (`mods/cars_remap.json` e file di configurazione principale della recomp) e popolale nell'UI.
   - A ogni modifica dell'utente (toggle, slider, selezione auto, tema scuderia), salva su disco in tempo reale e restituisci conferma allo stato nel footer.
4. **Rilevamento Controller Dinamico**: Rileva il controller connesso via SDL/HID (es. *DualSense HID*, *XInput*, *Nessun controller*) per aggiornare la quick card nella scheda `01 Home`.
5. **Avvio Recomp (`AVVIA R4 RECOMP ▶`)**: Salva tutte le impostazioni correnti, lancia l'eseguibile della recomp `v0.2.0` con i parametri aggiornati e chiudi/minimizza il Launcher.

---

## Step 2 — Fix Critici: Renderer Nativo PC, Gameplay, Controlli & HUD

### 2A. Renderer Nativo PC *(Fix Prioritario)*
- **Contesto dai test**: È stato verificato che mantenendo la distanza di rendering originale lo split-screen non presenta artefatti/problemi, mentre estendendo il vecchio pipeline PS1 insorgono rotture e limiti strutturali.
- **Obiettivo**: Rendere il **rendering completamente nativo PC** invece di dipendere dai limiti del pipeline grafico PS1 originale:
  - **Perspective-Correct Texturing nativo**: Elimina completamente l'*affine texture warping* (linee e texture stradali "storte" o ondeggianti a distanza) e il *vertex jitter* tipici della PS1.
  - **Distanza di rendering nativa unificata**: Gestione nativa del frustum/Z-buffer su GPU moderna senza dover forzare hack manuali sulla distanza di rendering e senza rompere lo Split-Screen.
  - **Compatibilità Split-Screen garantita**: Verifica che entrambi i viewport 2P renderizzino correttamente geometria, texture e profondità.

### 2B. Fix Controlli & Input
- **Fix X / Cerchio nel Grand Prix**: Correggi il conflitto di conferma/annulla sui tasti Croce e Cerchio nei menu del Grand Prix (coerente con la regione NTSC/PAL).
- **Grilletti Analogici R2 / L2 in Parallelo**: Mappa acceleratore (R2) e freno (L2) in parallelo ai tasti classici senza sovrascriverli e **senza forzare il cambio manuale**.

### 2C. Fix HUD Ultrawide & Telecamera Split-Screen
- **Ultrawide HUD Anchor**: Ancora gli elementi dell'HUD ai bordi dello schermo in 21:9 / 32:9 senza stretching (`ultrawide_anchor`, margine configurabile `safe_margin_px`).
- **Telecamera Split-Screen**: Correggi distanza e FOV della telecamera in terza persona in Split-Screen affinché l'auto intera sia sempre ben visibile e non tagliata a metà.

### 2D. Core NTSC 60 FPS con Testi Italiani
- Mantieni l'esecuzione del core a **60 FPS (NTSC)** preservando la localizzazione dei testi in **Italiano**.

---

## Step 3 — Funzionalità Native Avanzate: Online & DualSense

### 3A. Supporto Online / Multiplayer
- Predisponi e implementa l'infrastruttura di rete per il gioco multiplayer online (sessioni/lobby dirette o P2P, sincronizzazione input/stato gara a bassa latenza).

### 3B. Grilletti Adattivi DualSense (Sperimentale)
- Integra il supporto HID nativo per PS5 DualSense:
  - Switch dedicato nel Launcher (`dualsense_adaptive_triggers`, **OFF di default**).
  - Feedback di resistenza dinamica su R2/L2 in frenata, accelerazione e perdita di aderenza in derapata.

---

## Step 4 — Parco Auto Crossover (15 Auto + 100% Grand Prix)

- **Configurazione centralizzata (`mods/cars_remap.json`)**:
  - Gestisce la sostituzione dei modelli 3D caricati da `mods/cars/`.
  - Copertura completa: sia gli **8 Preset** sia **il 100% degli slot del Grand Prix**, evitando che compaiano auto originali non mappate durante la carriera.
  - Supporto alla **tinta dinamica per scuderia** (*Pac Racing Club*, *Racing Team Solvalou*, *Micro Mouse Mappy*, *Dig Racing Team*).
  - Supporto a veicoli speciali senza ruote/fluttuanti (es. *Feisar*).
- **Roster previsto (15 Auto Crossover)** tra cui: *Toyota AE86*, *BMW M3 GTR*, *Quadra V-Tech*, *Hornet #41*, *Warthog*, *Feisar* e altri modelli configurabili via `cars_remap.json`.

---

## Step 5 — Selettore Musica Pre-Gara & YouTube Streamer Mode

- **Scansione dinamica (`mods/music/`)**:
  - Classificazione tracce con tag visibili nel Launcher e nel selettore pre-gara:
    - `[ORIGINALE R4]`
    - `[CROSSOVER - OST]`
    - `[CROSSOVER - COPYRIGHT]`
- **YouTube Streamer Mode**:
  - Flag `hide_copyright_tracks_in_streamer_mode` attivabile in un click dalla Home o dalla scheda `05 Musica & OST`.
  - Nasconde ed esclude automaticamente dalla rotazione tutte le tracce marcate `[CROSSOVER - COPYRIGHT]` per registrare/streammare senza Content ID.

---

## Struttura di Riferimento `mods/cars_remap.json`

```json
{
  "version": "0.2.0",
  "launcher_theme": "pac",
  "renderer": {
    "native_pc_renderer": true,
    "perspective_correct_textures": true,
    "ntsc_60fps_it_text": true,
    "ultrawide_anchor": true,
    "safe_margin_px": 32,
    "splitscreen_cam_distance": 1.15,
    "splitscreen_cam_fov": 68
  },
  "controls": {
    "fix_gp_cross_circle": true,
    "parallel_l2_r2_triggers": true,
    "dualsense_adaptive_triggers": false
  },
  "cars": {
    "crossover_pack_enabled": true,
    "apply_team_tint": true,
    "cover_full_grand_prix": true
  },
  "audio": {
    "pre_race_selector_enabled": true,
    "hide_copyright_tracks_in_streamer_mode": true
  }
}
```
