# Sequenze

Player multitraccia per suonare dal vivo, per Mac e Windows (JUCE, C++17).
Si trascina la cartella delle tracce nella finestra: griglia dal click, parti dalla guida, poi si suona, si salta e si ripete a tempo.

Le versioni pronte sono nelle [Release](https://github.com/c18promax/sequenze/releases/latest).

## Come e' fatto

- `core/` - la logica, senza JUCE, tutta con test: tempo e battute, parti e arrangiamenti, salti a battuta, click, pad, guida,
  griglia dal click, volume (LUFS), ricampionamento, LTC, comandi vocali (scelta del comando).
- `app/` - l'applicazione:
  - `AudioEngine`: legge le tracce dal disco, le manda alle uscite, salta con dissolvenza, passa da una canzone all'altra al campione.
  - `MainComponent`: la finestra. `SettingsView`: impostazioni e scheda della canzone.
  - `SectionBar`, `TimelineComponent`, `MixerComponent`, `SetlistPanel`: le quattro zone dello schermo.
  - `Peaks`: forma d'onda e volume di ogni traccia, calcolati una volta e tenuti in "Onde" nella cartella dell'app.
  - `GuideAnalyzer`: riconosce le parti dalla guida (Whisper, sul computer). `MidiClock`: clock per MainStage e pedaliere.
- `tests/` - `test_main` (core), `engine_test` (il motore con una scheda finta), `ui_bench` (l'app intera: consumi, schermate, uso).
- `docs/comandi-vocali.md` - il progetto della versione a voce.

## Compilare

Servono CMake 3.22 e un compilatore C++17. La prima volta scarica JUCE, Rubber Band e whisper.cpp.

    cmake -B build -DPBC_BUILD_APP=ON -DCMAKE_BUILD_TYPE=Release     # Mac: aggiungi -DCMAKE_OSX_ARCHITECTURES=arm64
    cmake --build build --config Release -j8
    ctest --test-dir build                                            # test del core

    # motore, consumi e uso (sviluppo)
    cmake -B build -DPBC_BUILD_ENGINE_TEST=ON -DPBC_BUILD_BENCH=ON && cmake --build build -j8
    python3 tests/make_song.py /tmp/canzone 150 48000
    ./build/pbc_ui_bench_artefacts/Release/pbc_ui_bench /tmp/canzone

Ogni push su `main` pubblica una Release per Mac e Windows; un push su `bench/...` misura i consumi su un Mac (Actions, "Bench").

## Cose da sapere

- Rubber Band e' GPL e JUCE e' AGPL: per una versione su App Store servono le licenze commerciali.
- Il click e' mono su una sola uscita; il pad va su una coppia di uscite.
