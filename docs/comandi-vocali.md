# Sequenze Voce: i comandi a voce

Versione alternativa di Sequenze: chi guida dice "vai al coro" e la sequenza ci va, a tempo.
Questo e' il progetto e quello che abbiamo gia' provato. Il primo pezzo (`core/VoiceCommands`) e' nel codice, con i suoi test.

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

## Come funziona

    pedale giu' -> microfono (scheda, canale scelto) -> pedale su
      -> parte del segnale con la voce -> Whisper sul computer (niente internet)
      -> punteggio di ogni comando della canzone -> soglia e distacco dal secondo
      -> stesso salto dei blocchi: a fine battuta, con il conto alla rovescia sullo schermo

- `core/VoiceCommands`: lista delle frasi per la canzone, scelta con soglia, "quale coro" (il prossimo che arriva, altrimenti l'ultimo passato). Fatto e testato.
- `app/VoiceInput`: ingresso audio su un canale della scheda, buffer di 4 secondi, un thread suo. Da fare.
- `app/VoiceRecognizer`: Whisper con i punteggi della lista (`whisper_encode`, `whisper_decode`, `whisper_get_logits`). Il modello e' quello che l'app scarica gia' per la guida. Da fare.
- Sullo schermo: il comando capito al posto di "Prossima", 4 battute per annullare con lo stesso pedale. Da fare.

## Prima di usarlo dal vivo

- Registrare 5 minuti di comandi con la voce vera, dal microfono vero, con la band in cuffia: e' la prova che conta.
- Se non basta: ogni persona registra i suoi comandi due volte e si confronta con quelli.
- Il pedale resta sempre: la voce e' un modo in piu', non l'unico.
