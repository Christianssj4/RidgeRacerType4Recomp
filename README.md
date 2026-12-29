# Ridge Racer Type 4 (Europe) — Port PC Nativo v0.2.0 (SCES-01706)

Ricompilazione statica nativa per PC basata su `psxrecomp`, preconfigurata per un'esperienza moderna pronta all'uso su schermi **4:3, 16:9 (1080p/2K/4K), 21:9 (3440×1440) e 32:9 (3840×1080)**.

> **Nota legale:** questo repository e i rilasci **non includono** il disco commerciale del gioco né alcun BIOS Sony retail (`SCPH1001.BIN`). Al primo avvio viene utilizzato `OpenBIOS` (incluso) e ti verrà chiesto di selezionare la tua copia legale di *Ridge Racer Type 4 (Europe)* (`.cue` + `.bin` / `.iso` / `.chd`).

> **Versione classica `v0.1.5`:** la release precedente **`v0.1.5`** rimane sempre disponibile e scaricabile nella sezione **Releases** di GitHub per chi preferisce la versione precedente.

## Avvio rapido (`v0.2.0`)

1. Estrai l'archivio `RidgeRacerType4Recomp-v0.2.0-win64.zip` in una cartella a tua scelta.
2. Avvia **`R4_Launcher.exe`** (unico eseguibile nella cartella principale; il runtime si trova in `engine/`).
3. Il launcher è già preconfigurato in **italiano** con le impostazioni consigliate:
   - **Schermo**: Finestra senza bordi `1920×1080` (`16:9`), `4x` risoluzione interna, `FXAA` + `AMD FSR 1.0`, `xBR`, `texture_lod = off` (zero linee nere sulla strada), anisotropico `8x`, `FPS` su schermo attivi e `Message: Italian` automatico in gioco.
   - **Visuale e Orizzonte**: Telecamera 3ª persona **Ampia (`+22%`)** e Distanza visiva **Estesa ~2×**.
   - **Controlli**: `X` / `R2` Acceleratore e `Quadrato` / `L2` Freno in tutte le modalità (incluso Grand Prix), menu europei (`X` conferma, `Cerchio` indietro), supporto multi-controller **P1 + P2** per il 2P VS Battle.
4. Seleziona il tuo file `.cue` / `.iso` / `.bin` / `.chd` di *Ridge Racer Type 4* e premi **AVVIA R4 RECOMP**.

## Novità principali v0.2.0

- **Launcher Unificato (`R4_Launcher.exe`)**: interfaccia WebView2 moderna con temi scuderia (*PAC*, *SOLVALOU*, *MAPPY*, *DIG*), gestione completa delle impostazioni grafiche, audio, Memory Card (`saves/`), `keybinds.ini`, `input.ini` e ritorno diretto da `Esc -> Ritorna al launcher`.
- **Supporto Multi-Controller (P1 + P2)**: rilevamento simultaneo di DualSense, DualShock, Xbox/XInput e controller HID Bluetooth con assegnazione separata Porta 1 e Porta 2.
- **Culling Ultrawide (`21:9` e `32:9`)**: aggiunti tutti i siti di clipping laterale ed esteso il cono PVS laterale per eliminare artefatti e pareti mancanti ai bordi.
- **Stabilità 60 FPS in Grand Prix**: headroom CPU esteso durante il rendering dei chunk 3D e bilanciamento del carico con 8 auto in pista e specchietto retrovisore in 1ª persona.
