# Sequenze Voce: i comandi a voce

Versione alternativa di Sequenze: chi guida dice "vai al coro" e la sequenza ci va, a tempo.
Prima versione nell'app: Impostazioni, Voce. Spenta di base: finche' e' spenta non apre microfoni e non carica niente.

## Cosa abbiamo misurato

Prova di laboratorio: 2 voci sintetiche italiane, 2 o 3 velocita', modello Whisper piccolo, nessuna voce vera e nessuna band.

| Come si ascolta | Comandi giusti |
|---|---|
| "Che cosa ha detto?", parole singole ("coro", "strofa") | 23 su 104 (tiny); "coro" mai: diventa "cado", "Boro", "Cora" |
| "Quale di questi comandi e'?", parole singole | 39 su 52 (tiny), 41 su 52 (base) |
| "Quale di questi comandi e'?", frasi ("vai al coro") | 78 su 78 (tiny), 74 su 78 (base) |
| Lo stesso con rumore forte (10 dB sotto la voce) | 74 su 78 (tiny), 74 su 78 (base) |

Con la soglia di sicurezza (base, senza rumore; il distacco dal secondo comando non e' ancora misurato): 66 comandi su 78 eseguiti, 0 sbagliati, 0 partiti da
frasi normali ("alziamo le mani", "grazie a tutti") su 48. Con il rumore: 55 eseguiti, 2 sbagliati, 1 partito da solo.

Da qui le scelte:

1. **Frasi, non parole.** "Vai al coro", "vai alla seconda strofa", "ripeti la parte", "sfuma la musica", "ferma tutto", "prossima canzone".
2. **Lista chiusa.** Solo le parti della canzone caricata: se non c'e' un bridge, "bridge" non puo' essere capito.
3. **Nel dubbio, niente.** Un comando non capito si ripete; uno sbagliato rovina il momento.
4. **Ascolta solo quando glielo chiedi.** Un pedale o un tasto MIDI premuto mentre parli: chi predica o canta non comanda la sequenza.

## Nell'app, con il modello che scarica (base-q5_1), 17 comandi possibili

Stesse voci sintetiche, misurato con `pbc_voice_test`:

| | Eseguiti | Sbagliati | Partiti da frasi normali |
|---|---|---|---|
| Senza rumore | 60 su 78 | 1 | 0 su 48 |
| Rumore forte | 41 su 78 | 1 | 1 su 48 |

Gli altri: "Non capito", e non succede niente. Le voci vere sono ancora da misurare: "Salva le prove" le raccoglie.

## Come funziona

    pedale giu' -> microfono (scheda, canale scelto) -> pedale su
      -> parte del segnale con la voce -> Whisper sul computer (niente internet)
      -> punteggio di ogni comando della canzone -> soglia e distacco dal secondo
      -> stesso salto dei blocchi: a fine battuta, con il conto alla rovescia sullo schermo

- `core/VoiceCommands`: lista delle frasi per la canzone, scelta con soglia, "quale coro" (il prossimo che arriva, altrimenti l'ultimo passato).
- `app/VoiceInput`: un microfono suo (la scheda che suona non viene riaperta), pedale MIDI o tasto V, prove salvate.
- `app/VoiceRecognizer`: Whisper con il punteggio di ogni frase della lista.
- Da fare: annullare con lo stesso pedale, soglie regolate sulle voci vere.

## Prima di usarlo dal vivo

- Registrare 5 minuti di comandi con la voce vera, dal microfono vero, con la band in cuffia: e' la prova che conta.
- Se non basta: ogni persona registra i suoi comandi due volte e si confronta con quelli.
- Il pedale resta sempre: la voce e' un modo in piu', non l'unico.
