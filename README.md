# Sequenze

Player multitraccia per suonare dal vivo, per Mac e Windows (JUCE, C++17).
Si trascina la cartella delle tracce nella finestra: griglia dal click, parti dalla guida, poi si suona, si salta e si ripete a tempo.

## Installare

L'ultima versione e' [qui](https://github.com/c18promax/sequenze/releases/latest).

- **Mac** (Apple Silicon e Intel, macOS 11 o piu' recente): apri il `.dmg` e trascina Sequenze in Applicazioni.
  La prima volta il Mac la blocca, perche' non e' registrata presso Apple: Impostazioni di Sistema, Privacy e sicurezza, in fondo, "Apri comunque".
- **Windows** 10 o 11: apri lo `.zip`. Se appare "PC protetto da Windows": Ulteriori informazioni, "Esegui comunque".

## Cominciare

1. Trascina la cartella di una canzone (WAV, AIFF, MP3, FLAC, M4A). Se c'e' una traccia click, la griglia si mette da sola.
2. Sotto ogni volume si sceglie l'uscita della scheda audio.
3. Spazio fa partire, un tocco su una parte ci salta a tempo, L la ripete.
4. Aggiungi le canzoni a una scaletta. Se stanno su un disco esterno vengono copiate sul computer, cosi' partono subito.

Pad in tutte le tonalita', click e voce guida inglese sono dentro l'app. In Impostazioni si possono usare i propri.

## Come e' fatto

- `core/` - la logica, senza JUCE, tutta con test: tempo e battute, parti e arrangiamenti, salti a battuta, click, pad, guida,
  griglia dal click, volume (LUFS), ricampionamento, LTC, comandi vocali (scelta del comando).
- `app/` - l'applicazione:
  - `Disk`: tutto cio' che si legge dal disco, pensato per un vecchio disco esterno: letture grandi, chi suona prima di tutti,
    copie della scaletta sul computer.
  - `AudioEngine`: prende le tracce da `Disk`, le manda alle uscite, salta con dissolvenza, passa da una canzone all'altra al campione.
  - `MainComponent`: la finestra. `SettingsView`: impostazioni e scheda della canzone.
  - `SectionBar`, `TimelineComponent`, `MixerComponent`, `SetlistPanel`: le quattro zone dello schermo.
  - `Controls`, `MapMode`: tasti e controlli MIDI assegnati a mano (Key e MIDI), la superficie MIDI scelta.
  - `Peaks`: forma d'onda e volume di ogni traccia, calcolati una volta e tenuti in "Onde" nella cartella dell'app.
  - `GuideAnalyzer`: riconosce le parti dalla guida (Whisper, sul computer). `MidiClock`: clock per MainStage e pedaliere.
- `tests/` - `test_main` (core), `engine_test` (il motore con una scheda finta), `ui_bench` (l'app intera: consumi, schermate, uso).
- `docs/comandi-vocali.md` - il progetto della versione a voce.

## Compilare

Servono CMake 3.22 e un compilatore C++17. La prima volta scarica JUCE, Rubber Band e whisper.cpp.

    cmake -B build -DPBC_BUILD_APP=ON -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release -j8
    ctest --test-dir build                                            # test del core
    tools/mac-dmg.sh 1.0.0                                            # Mac: il .dmg per Apple Silicon e Intel

    # motore, consumi e uso (sviluppo)
    cmake -B build -DPBC_BUILD_ENGINE_TEST=ON -DPBC_BUILD_BENCH=ON && cmake --build build -j8
    python3 tests/make_song.py /tmp/canzone 150 48000
    ./build/pbc_ui_bench_artefacts/Release/pbc_ui_bench /tmp/canzone

**Sequenze Libera** e' la stessa app con il motore delle tonalita' gratuito: `-DPBC_FREE_PITCH=ON`, oppure `tools/mac-dmg.sh 1.0.0 libera`.
Ha nome, libreria e impostazioni sue; il ramo `motore-gratuito` ne pubblica la Release (`libera-...`).

Ogni push su `main` pubblica una Release per Mac e Windows.

## Lavoro di altri

- [JUCE](https://juce.com) 8: AGPLv3 o licenza commerciale. [Rubber Band](https://breakfastquay.com/rubberband/) 4: GPL o licenza commerciale.
  Chi distribuisce l'app deve rispettarle: codice aperto, oppure le licenze commerciali (necessarie per l'App Store).
- [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) e Linear: MIT, in `third_party/signalsmith`, con correzioni nostre
  (l'intonazione dei bassi, gli accordi tenuti, il timbro delle voci). Solo in Sequenze Libera, che non contiene Rubber Band.
- Le voci guida di Sequenze Libera (`app/voci`) sono generate con [ElevenLabs](https://elevenlabs.io), piano gratuito: uso non commerciale, con citazione.
- [whisper.cpp](https://github.com/ggml-org/whisper.cpp): MIT. Caratteri Inter, Hanken Grotesk, Barlow, IBM Plex Mono: OFL (testi in `app/fonts`).
- Il pad (`core/BasePad`) e' sintetizzato dall'app: nessuna registrazione.
