# Ridge Racer Type 4 (Europe) — Port PC Nativo (SCES-01706)

Ricompilazione statica nativa per PC basata su `psxrecomp`, preconfigurata per un'esperienza moderna pronta all'uso su schermi **4:3, 16:9 (1080p/2K/4K), 21:9 (3440×1440) e 32:9 (3840×1080)**.

> **Nota legale:** questo repository e i rilasci **non includono** il disco commerciale del gioco né alcun BIOS Sony retail (`SCPH1001.BIN`). Al primo avvio viene utilizzato `OpenBIOS` (incluso) e ti verrà chiesto di selezionare la tua copia legale di *Ridge Racer Type 4 (Europe)* (`.cue` + `.bin`).

## Avvio rapido

1. Estrai l'archivio di rilascio in una cartella a tua scelta.
2. Avvia `Ridge_Racer_Type_4__Europe_.exe`.
3. Al primo avvio il launcher è già in **italiano**, in **finestra senza bordi 1920×1080**, con **massimo numero di FPS consentiti (`immediate` / zero input lag)** e tutti i miglioramenti attivi.
4. Seleziona il tuo file `.cue` di *Ridge Racer Type 4 (Europe)* (`SCES-01706`) e premi **Gioca**.

## Miglioramenti inclusi e preattivati

- **Widescreen adattivo nativo (4:3 – 32:9)** senza stiramento (`Adatta allo schermo` di default; selezionabili anche `16:9`, `21:9`, `32:9` e `4:3`).
- **Pacchetto Texture, Font e HUD HD 4× integrato (zero-thrash)**: texture, font e HUD ricostruiti in 4× con anti-bleeding RGB e ricostruzione netta dei contorni, ripulito dai ritagli parziali/sovrapposti per eliminare ogni scatto su griglia di partenza e traffico AI.
- **Distanza Visiva Doppia (~2× originale PS1, massima)**: espande i chunk PVS visibili frontali (`max 72`, raggio `6`, cutoff LOD `12000`) per ridurre il pop-in restando pienamente stabile (`Doppia` o `Leggera`).
- **Telecamera Terza Persona regolabile**: allontanata leggermente di default (`+12%`, con opzioni `+22%`, `-10%` e `Originale PS1`) senza toccare la visuale in prima persona.
- **Comandi Menu Europei**: `X` conferma e `Cerchio` torna indietro in tutti i menu e nella pausa in gara, mantenendo **`X` = Acceleratore** durante la guida attiva.
- **Menu di gioco moderno (`Esc`)**: premi `Esc` in qualsiasi momento per riprendere, tornare al launcher o uscire senza usare `Alt+F4`.
- **Chiarezza HUD e PGXP**: post-processing `FXAA` disattivato di default per testi ultra-nitidi, filtro `xBR`, `mipmap` + anisotropico `8x`, `dithering` fine, `texture_window_batching` attivo e supporto nativo `neGcon` / `JogCon`.
- **Ottimizzazione e stabilità v0.1.3**: compilazione statica AOT nativa di tutti i 9 overlay front-end/menu/FMV estratti da `R4.BIN` (`0x80114878`), pacchetto texture HD 4× senza ritagli sovrapposti né parziali sulle scocche auto (elimina il calo a 3 FPS pre-gara e i cali vicino all'IA), `idle_skip` verificato sul loop `VSync` di `SCES_017.06`, cache O(1) per l'espansione frontale PVS (~2× originale come valore massimo) e `render_thread = false` su OpenGL Windows.

## Consigli per PC di generazione precedente

Le impostazioni predefinite sono già pensate per girare fluidamente anche su CPU di 3ª generazione (`i5/i7`) e GPU da **4 GB VRAM** (es. GTX 970 / RX 470):

- Se noti cali di frame in 4K/ultrawide, nel launcher imposta **Estensione Orizzonte** su *Leggera* e **Risoluzione Interna** su `4x` o `2x`.
- Su GPU più recenti puoi salire a `8x` o `Auto` mantenendo `Distanza Visiva: Doppia (~2x Originale)`.

## Compilazione da sorgente

```powershell
python psxrecomp/tools/title.py build --project-root . --mode release --disc <percorso-disco.cue> --bios <percorso-SCPH1001.BIN> --cmake-arg=-DRECOMP_UI_LANGUAGE=it
```

Creazione pacchetto di rilascio verificato:

```powershell
python psxrecomp/tools/package_title_release.py --root . --channel public --platform windows
```
