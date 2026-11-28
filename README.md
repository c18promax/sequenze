# Sequenze — scheletro v0.1

Player multitraccia live (JUCE, C++17) per Mac e Windows. Vedi la specifica per il quadro completo.

## Cosa c'è

- `core/` — libreria senza dipendenze, **con test automatici**:
  - `TempoMap`: battute ⇄ secondi ⇄ campioni, cambi di tempo, tempo in chiusura, primo battere, prossima battuta utile.
  - `Song`: sezioni in battute con dividi / unisci / sposta confine / rinomina (non tocca mai l'audio).
  - `Jump`: pianificazione del salto di sezione quantizzato alla battuta.
  - `Ltc`: generatore LTC (biphase mark, 24 / 25 / 29.97 DF / 30 fps), con salto di posizione.
  - `Click`: click sintetico (Accent, 1/4, 1/8, 1/16) che dipende solo dalla posizione: resta in tempo anche dopo i salti.
  - `Pad`: pad in loop con fade in/out e dissolvenza quando cambi pad (il thread audio non blocca e non libera memoria).
- `app/` — applicazione JUCE:
  - `AudioEngine`: streaming da disco delle tracce attive, routing su coppie di uscite (mono con pan, stereo con balance),
    salto di sezione con prefetch su richiesta e dissolvenza (128 campioni), LTC su un'uscita scelta che salta insieme alla posizione.
  - `MainComponent`: interfaccia minima (apri tracce, **canzone vuota** con titolo e BPM, play/stop, pulsanti sezione,
    click con 4 fader e uscita, pad con file e uscita, LTC, impostazioni audio).
- `app/TimelineComponent` — timeline stile Logic: righello con numeri di battuta, corsia delle sezioni colorate con il nome della parte
  (Intro, Strofa 1, Coro, Bridge, Finale...), forma d'onda dell'intero brano, playhead, scorrimento e zoom (Cmd + rotella),
  "Segui" per far scorrere la timeline durante la riproduzione.
  - Modalità normale: clic su una sezione = salto quantizzato alla battuta (da fermo sposta il playhead); clic su righello/forma d'onda da fermo sposta il playhead.
  - Modalità EDIT: trascina i confini (snap alla battuta); clic destro o doppio clic su una sezione = Dividi / Unisci / Parte / Nome personalizzato.
- `app/Peaks` — panoramica della forma d'onda calcolata una volta in background (poche decine di KB).
- `tests/` — test di core (TempoMap, Song, Jump, LTC con decodifica del segnale generato, Click, Pad).

## Compilare

Servono CMake ≥ 3.22 e un compilatore C++17.

    # Mac (Apple Silicon, nativo)
    cmake -B build -DPBC_BUILD_APP=ON -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64
    cmake --build build -j8
    ctest --test-dir build        # test del core

    # Windows (Visual Studio): stesso comando con -G "Visual Studio 17 2022"
    # ASIO: aggiungi -DPBC_ASIO_SDK_DIR=<cartella SDK Steinberg> (verifica la licenza)

La prima configurazione scarica JUCE 8.0.4 (serve internet).
Solo i test, senza JUCE: `cmake -B build && cmake --build build && ctest --test-dir build`.

## Stato

- Il core è testato (tutti i test passano).
- L'app **compila e si collega** (verificato su Linux), ma **non è ancora stata provata con una scheda audio reale**:
  il primo giro su Mac serve a controllare riproduzione, salti e LTC con l'oscilloscopio/ProPresenter.
- I file devono avere la stessa frequenza di campionamento della scheda (niente resampling a runtime).
- Struttura iniziale: l'app non ascolta il brano. Mette un count-in (se imposti "Inizio battuta 1"), poi blocchi da 8 battute con i nomi di un ordine tipico
  (Intro, Strofa, Coro, Strofa, Coro, Bridge, Coro, Finale): è solo un'ipotesi da correggere in EDIT. Il riconoscimento vero arriva con l'assistente di import.
- Il click è mono su una sola uscita; il pad va su una coppia di uscite.

## Prossimi passi (dalla specifica)

1. Prova su Mac: 10 tracce stereo, salti ripetuti, misura RAM/CPU.
2. Pad per tonalità (cartella di pad scelti dal tono) e salvataggio dei brani vuoti in scaletta.
3. Salvataggio dei brani e della scaletta (JSON): oggi le modifiche alla struttura si perdono chiudendo l'app.
4. Scaletta, routing per traccia nell'interfaccia, loop di sezione.
5. MIDI learn, cache cloud + FLAC, assistente di import, comandi vocali.

## Note note

- Disattivare App Nap su macOS durante l'uso (da fare: richiede codice Objective-C++).
- Un solo salto alla volta: una nuova richiesta mentre uno è in preparazione viene ignorata.
- Loop di sezione, arrangiamento (ripetere sezioni) e ritorno automatico non sono ancora implementati.

## Formati, frequenze e scheda audio

- **Formati**: WAV, AIFF, FLAC, **MP3** (e M4A su Mac). Sul Mac gli MP3 li decodifica CoreAudio; su Windows il decoder MP3 di JUCE (`JUCE_USE_MP3AUDIOFORMAT=1`, abilitato a proprio rischio secondo la nota di JUCE sui brevetti).
- **Nessun limite 44.1 / 48 kHz**: ogni file viene convertito al volo alla frequenza della scheda (resampler sinc, ~-90 dB di errore, zero latenza, posizioni delle sezioni identiche). Funziona anche con 88.2/96 kHz.
- **Scheda audio**: qualsiasi scheda, anche quella interna del Mac (2 uscite). Menu uscite del mixer e dell'LTC si adattano al numero di uscite reali. Una sola scheda alla volta: per usarne piu' di una, crea un "Dispositivo aggregato" in Configurazione Audio MIDI.

## Test
`cmake -S . -B build -DPBC_BUILD_ENGINE_TEST=ON && cmake --build build -j2` poi `pbc_tests` e `pbc_engine_test` (scheda finta: routing, mute/solo, click mono, LTC, salto sulla battuta, fade, file 44.1/96 kHz, MP3).

## Leveller LUFS (click e guida)

All'import ogni traccia riceve un tipo dal nome (Click, Guida, Batteria, Voci, Musica; si cambia cliccando sul nome nel mixer).
In background il programma misura i LUFS integrati (ITU-R BS.1770 / EBU R128) e il true peak di ogni traccia.
Le tracce **Click** e **Guida** ricevono un guadagno fisso per brano che le porta al target (default **-18 LUFS**, picco max **-1 dBTP**).
Il guadagno è statico, quindi niente "pompaggio", e non pesa sul processore. Si attiva e si regola in Impostazioni > Leveller.
Sotto il nome della traccia nel mixer compare il guadagno applicato (es. `CLICK +11.5`).

## Tonalità

- **File in altra tonalità**: Impostazioni > Tonalità > "Aggiungi file in altra tonalità...". I file vengono abbinati alle tracce per nome, ignorando la tonalità nel nome ("Bass - D" ↔ "Bass - Eb").
- **Versione preparata**: scegli i semitoni (-6...+6) e premi PREPARA. Il programma traspone in background con Rubber Band (offline, massima qualità) solo le tracce Musica e Voci; per le Voci conserva le formanti. Batteria, Click e Guida restano originali. Lunghezza e posizioni restano identiche, quindi sezioni e LTC non cambiano.
- Le versioni preparate sono FLAC nella cartella `PlaybackCustom/Trasposte` (su Mac in `~/Library/`). "Elimina versioni trasposte" libera lo spazio.
- La tonalità si cambia a riproduzione ferma.
- Licenza: Rubber Band è GPL v2. Va bene per uso personale o open source; per distribuire un'app chiusa serve la licenza commerciale.

## Libreria e scaletta

- Ogni multitraccia importato entra nella **libreria** e nella **scaletta** corrente. Importare una canzone nuova non cancella le altre.
- Colonna a sinistra:
  - **SCALETTA**: canzoni in ordine, con tonalità, BPM e durata. Clic per caricare; durante la riproduzione la canzone scelta resta "PROSSIMA" e parte quando fermi. Trascina per riordinare; tasto destro per spostare o togliere.
  - **LIBRERIA**: tutte le canzoni, con ricerca. "+" / ✓ aggiunge o toglie dalla scaletta.
  - Menu ☰ in alto: nuova scaletta, rinomina, duplica, elimina.
- Tasti PagGiù / PagSu: mette in coda la canzone successiva / precedente della scaletta.
- **Salvataggio automatico**, circa ogni secondo: titolo, tonalità, griglia, struttura, mixer (volumi, uscite), versioni di tonalità.
  I file stanno in `Documenti/PlaybackCustom` (`Canzoni/`, `Scalette/`, `impostazioni.json`). L'audio non viene copiato: le canzoni puntano ai file dove sono.

## Griglia dal click e allineamento libero

- All'import il programma ascolta la traccia **Click**: ricava BPM, cambi di tempo, metro (4/4, 3/4, 6/8) e la **battuta 1** dal colpo accentato. Se il click non ha accenti, la battuta 1 è il primo colpo (da verificare).
- In **EDIT** il righello (in alto, giallo) serve ad allineare:
  - **trascina il righello**: l'audio scorre sotto la griglia; la battuta 1 si aggancia ai colpi del click (**Alt** = senza aggancio);
  - **Shift + trascina**: cambia il BPM tenendo ferma la battuta 1;
  - **frecce ← →**: spostano la griglia di 10 ms (con Shift 1 ms).
- **+ PARTE** (in EDIT, accanto a "SEZIONI") o tasto **P**: nuova parte dalla battuta del cursore, scegliendo il tipo (Intro, Strofa, Coro...). Col tasto destro su una sezione: "Nuova parte dalla battuta N" nel punto cliccato.
- **Elimina sezione**: tasto destro sulla sezione > "Elimina sezione", oppure selezionala e premi **Canc/Backspace**. Le sue battute vanno alla sezione precedente.
- La bandierina verde segna la battuta 1. Le sezioni sono in battute, quindi seguono la griglia.

## Struttura dalla guida

- Se c'è una traccia **Guida**, il programma la trascrive offline con whisper.cpp (sul Mac, niente internet durante l'analisi). Le parole "Intro", "Verse", "Pre-Chorus", "Chorus", "Bridge", "Tag", "Outro"... (anche in italiano: Strofa, Pre-coro, Coro/Ritornello, Ponte, Finale) diventano sezioni, sulla prima battuta dopo la parola.
- Serve una volta il modello (57 MB): Menu ☰ > "Scarica modello per la guida". Lingua della guida: Menu ☰ > Lingua (Automatica / Inglese / Italiano).
- La struttura rimane modificabile. Dopo una tua modifica l'analisi non la sovrascrive più, salvo "Rianalizza" dal menu.

## Font

Barlow Semi Condensed e IBM Plex Mono, incorporati nell'app (licenza SIL OFL, file in `app/fonts`).

## Annulla / Ripeti

**Cmd+Z** annulla, **Cmd+Shift+Z** (o Cmd+Y) ripete; le stesse voci sono anche nel Menu ☰. Su Windows si usa Ctrl al posto di Cmd.
Vale per tutto quello che cambia la canzone: sezioni, parti, nomi, griglia, BPM, titolo, tonalità, mixer (volumi, uscite, tipi di traccia).
Modifiche fatte di seguito, come un fader trascinato, contano come un passo solo. La cronologia riparte quando cambi canzone.
Durante la riproduzione non si annullano le modifiche della griglia.

## Tonalità dal pulsante TONO

Il pulsante **TONO** nell'intestazione, accanto a PAD, apre un menu con la tonalità originale, le versioni pronte e la voce TRASPONI (+1...+6, -1...-6, ognuna con la tonalità risultante).
Una versione nuova si prepara in background e viene selezionata da sola quando è pronta. Se stai suonando, il cambio avviene quando fermi.
Il pulsante diventa giallo quando la canzone è trasposta (es. "C +2") e mostra la percentuale mentre prepara.

## Uscite mono

Il menu uscite di ogni traccia nel mixer elenca prima le **uscite singole** ("1", "2", "3"...) e poi le **coppie stereo** ("1-2", "3-4"...).
Su un'uscita singola la traccia stereo viene sommata in mono (L+R a -6 dB ciascuno), così la puoi pannare sul mixer di palco o di sala.
Menu ☰ > "Uscite: ogni traccia mono su un'uscita" assegna in un colpo traccia 1 → uscita 1, traccia 2 → uscita 2, e così via. L'instradamento viene salvato con la canzone.

## Arrangiamenti (cambiare la struttura senza toccare l'audio)

La riga dei blocchi sopra la timeline è l'**ordine in cui la canzone viene suonata**. Il pulsante a destra mostra l'arrangiamento attivo: "ORIGINALE" è l'ordine del file.
- **Tasto destro su un blocco**: Duplica (lo ripete subito dopo), Togli, Inserisci prima/dopo (qualsiasi sezione), Sposta a sinistra/destra.
- **Trascina** un blocco per spostarlo; il **+** in fondo aggiunge un blocco.
- La prima modifica fatta su "Originale" crea "Arrangiamento 1" e l'originale resta com'è. Dal pulsante a destra: scegli l'arrangiamento, creane uno nuovo (copia), rinominalo o eliminalo.
- Il programma salta da solo da un blocco all'altro **esattamente alla fine del blocco**, con una dissolvenza incrociata di 128 campioni. Alla fine dell'ultimo blocco si ferma.
- Il punto giallo tra due blocchi indica un salto, cioè che quel blocco non segue naturalmente il precedente nel file.
- L'**LTC segue la posizione nel file**: ogni Coro manda sempre lo stesso timecode a ProPresenter.
- Il conto alla rovescia in alto è calcolato sull'arrangiamento. La timeline sotto mostra il file, dove si modificano le sezioni: durante i salti il cursore si sposta lì.
- I tasti 1–9 e il clic sui blocchi saltano al blocco dell'arrangiamento.
- Si può modificare anche durante la riproduzione, per esempio aggiungere un coro mentre suoni. Si annulla con Cmd+Z ed è salvato con la canzone. In scaletta compare il nome dell'arrangiamento.

## Ripeti (tasto loop sul blocco)

Ogni blocco ha in alto a destra il **tasto ripeti**: grigio quando è spento, bianco e spesso quando è acceso.
- Se è acceso, alla fine del blocco il programma riparte **una volta** dall'inizio dello stesso blocco, esattamente sul confine e con la stessa dissolvenza dei salti. Poi il tasto si spegne da solo e l'arrangiamento prosegue. Per un altro giro, premilo di nuovo durante la ripetizione.
- Lo puoi attivare anche prima di partire, per esempio per far girare l'intro finché il pastore non ha finito, oppure durante la riproduzione.
- Tasto **L**: loop sul blocco in corso. La stessa voce è anche nel menu col tasto destro sul blocco.
- È un comando live: non viene salvato con la canzone e si azzera quando cambi canzone.

## Nomi delle parti

Le parti si chiamano: Count-in, Intro, Strofa, **Pre-coro**, **Coro**, Bridge, Interludio, Assolo, Finale, Tag, Vamp. Le canzoni salvate prima prendono i nomi nuovi da sole.

## Guida nei punti di giunzione

Negli arrangiamenti e nei loop, quando un blocco è seguito da qualcosa di diverso dal file, l'ultima battuta della **traccia Guida** viene sostituita con la battuta della guida che nel file precede il blocco di destinazione, cioè il punto in cui la guida annuncia proprio quella parte.
Esempio: dopo il Coro 1 metti un altro Coro. Al posto di "Verse" la guida dice "Chorus", preso dalla battuta prima del Coro nel file.
Se la destinazione è all'inizio del file e prima non c'è niente, quella battuta di guida resta muta.
La parte sostituita è almeno l'ultima battuta. Se l'annuncio (quello da nascondere o quello da far sentire) comincia prima, il programma lo trova da solo (cerca la voce fino a 0,4 s di silenzio) e sostituisce fino a 2 battute.

## Guida generata (canzoni vuote, o qualunque canzone)

1. Menu ☰ > **Kit voce guida...**: scegli una cartella con i tuoi annunci registrati, uno per file:
   `Intro`, `Strofa` (o `Verse`), `Strofa 2`..., `Pre-coro`, `Coro` (o `Chorus`), `Bridge`, `Interludio`, `Assolo`, `Finale`, `Tag`, `Vamp` e per il conteggio `1`, `2`, `3`, `4` (o `uno`, `due`... / `one`, `two`...). Formati WAV, MP3, AIFF, FLAC, massimo 10 secondi ciascuno.
   Il programma li porta tutti allo stesso volume. Se c'è `Strofa 2` lo usa per la seconda strofa, altrimenti usa `Strofa`.
2. In una **canzone vuota**, in EDIT, premi **+ PARTE**. La prima parte crea anche una battuta di **Count-in**; ogni parte successiva si aggiunge in fondo, lunga 8 battute (trascina i bordi per cambiarla). Gli arrangiamenti e i loop funzionano come per i multitraccia.
3. La guida dice il nome della parte successiva sul primo battito dell'ultima battuta di ogni blocco e conta "1, 2, 3, 4" nel count-in. Segue arrangiamento e loop: un coro in loop annuncia di nuovo "Coro".
4. Nel mixer compare la striscia **Guida** (uscita mono, volume, mute). Per le canzoni vuote è attiva di default; per le altre c'è Menu ☰ > "Guida generata in questa canzone".

## Fade della sequenza

Il tasto **fade** (quello a forma di curva) sfuma in 4 secondi solo la sequenza: tracce, loop e guida generata.
**Il click, il pad e l'LTC continuano**, così la band può andare avanti. Il tasto resta acceso (giallo) e il riquadro a sinistra mostra "SEQUENZA IN FADE".
- **Clicca un blocco**: la sequenza riparte da lì alla battuta successiva, a volume pieno.
- **Premi di nuovo fade**: la sequenza torna dove si trova in quel momento.
- **Shift + fade**: sfuma tutto e si ferma, come prima.

## Loop di percussioni (canzoni vuote)

Nelle canzoni vuote, in EDIT, sotto le sezioni c'è **+ LOOP**: aggiungi shaker, tamburello, percussioni (WAV, MP3, AIFF, FLAC; massimo 16 loop, fino a 60 s ciascuno).
- Il programma capisce quante battute è lungo il loop (oppure legge "96bpm" nel nome) e lo adatta al tempo della canzone senza cambiarne l'altezza (Rubber Band). Lo allinea alla battuta 1 e lo fa girare senza stacchi.
- Ogni loop ha una riga; **clicca le celle** delle sezioni per accenderlo o spegnerlo lì. Se la sezione si ripete negli arrangiamenti, il loop la segue.
- Tasto destro sul nome del loop: accendi in tutte le sezioni, spegni in tutte, rimuovi.
- Nel mixer ogni loop ha la sua striscia: volume, mute, uscita mono o stereo.
- Se cambi il BPM della canzone, i loop si riadattano da soli quando fermi. È tutto salvato con la canzone e si annulla con Cmd+Z.

## Novità (29 novembre)

- L'app si chiama **Sequenze**. Le canzoni, le scalette e le impostazioni salvate con il vecchio nome vengono spostate da sole al primo avvio (cartella `Documenti/Sequenze`).
- Interfaccia tutta in italiano. Parti: Count-in, Intro, Strofa, Pre-coro, Coro, Post-coro, Refrain, Bridge, Interludio, Strumentale, Breakdown, Turnaround, Assolo, Rap, A cappella, Esortazione, Tag, Vamp, Finale, Outro.
- **Guida incorporata**: voce femminile inglese, 44 annunci (Verse 1-6, Chorus 1-4, Pre-Chorus 1-4, Bridge 1-4, conteggio fino a 7 e tutte le parti). Si usa da sola al primo avvio; per sceglierne un'altra: Menu > "Kit voce guida...".
- **Arrangiamenti dei multitraccia**: con un arrangiamento attivo, la guida originale viene silenziata e ricostruita con gli annunci del kit nell'ordine dell'arrangiamento. In "Originale" torna la guida del multitraccia.
- **Ripeti** lampeggiante; **click 1/4 - 1/8 - 1/16** sulla striscia Click del mixer.
- Icona dell'app.

## Costruzione automatica (GitHub)

Il file `.github/workflows/build.yml` costruisce l'app su GitHub a ogni aggiornamento: per Mac un file `.dmg`, per Windows uno `.zip`.
Con un tag `vX.Y.Z` le mette in **Releases**, pronte da scaricare.
Sul Mac, la prima volta: tasto destro su Sequenze > Apri (l'app non è firmata con un account Apple Developer).

## Novità (29 novembre, notte)

- **"+" in fondo ai blocchi** (canzoni vuote): "Parte nuova" con tutti i tipi di parte (Strofa, Coro, Bridge…); ogni parte nuova è lunga 8 battute. Sotto ci sono le parti già fatte da ripetere. Lo stesso vale per "Inserisci prima/dopo" col tasto destro.
- **Guida sempre attiva nelle canzoni vuote**, anche in quelle create prima di questa versione.
- **Click: tasto "•••"** sulla striscia del mixer, con suono (Classico, Legnetto, Campanaccio, Bacchette, Hi-hat, Bip digitale), accento sul primo battito acceso o spento, suddivisione 1/4 - 1/8 - 1/16.
- **Mixer**: tutte le strisce sono allineate. Fader in stile console, con cappuccio alto, linea bianca, tacche e scala del meter 0…60.
