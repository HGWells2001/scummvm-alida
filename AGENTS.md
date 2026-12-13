# Istruzioni per il motore Alida

Queste istruzioni riguardano il motore Alida, separato dal processo di contribuzione al progetto ScummVM. L'obiettivo è la compatibilità della versione DVD Windows di Alida fino al finale. Il supporto deve leggere i dati originali direttamente. Il lavoro eseguito qui con Codex è dichiarato come tale. Non presentare questo ramo come contributo upstream.

- Sorgenti in `D:\scummvm-alida`, gioco in `D:\Giochi scumm\alida`. Non scrivere nella directory del gioco. Per il confronto con l'eseguibile originale usare una copia locale di lavoro.
- Il motore opt-in risiede in `engines/alida`. Rispettare le convenzioni ScummVM per i plug-in e riusare i componenti comuni.
- Compilare in MSYS2 MINGW64 con GCC, SDL2, libjpeg e libpng. Per questa installazione MinGW, gli strumenti binutils hanno nomi senza prefisso. Eseguire i comandi seguenti dalla radice del fork.
  ```sh
  ./configure --host=x86_64-w64-mingw32 --disable-all-engines --enable-engine=alida --disable-detection-full --disable-debug
  make -j8 AR="ar cr" RANLIB=ranlib STRIP=strip WINDRES=windres
  make -j6 AR="ar cr" RANLIB=ranlib STRIP=strip WINDRES=windres test
  ```
- Usare `scummvm.exe --detect --path="D:\Giochi scumm\alida"` e `--add` con un file di configurazione di prova. Per provare i decoder, eseguire il target rilevato con `--debuglevel=1 --debugflags=verifydata`. Con driver SDL dummy, impostare `SDL_RENDER_DRIVER=software` e passare `--gfx-mode=surfacesdl`. Impostare `enable_unsupported_game_warning=false` solo nel file di configurazione della prova.
- Per ripetere la verifica di integrazione su Windows, eseguire `pwsh -File devtools/alida/verify_dvd.ps1 -ScummVM ./scummvm.exe -GameRoot "D:\Giochi scumm\alida" -OutputDirectory <dir-prove>`. La cartella delle prove deve essere esterna alla radice del gioco.
- Salvare le regressioni sintetiche in `test/engines/alida`. Escludere dagli staging tutti i file originali del gioco, gli estratti, i salvataggi privati e le credenziali.
- Committare gli incrementi verificabili nel checkout locale. Pubblicare soltanto sorgenti, test e documentazione del motore dal checkout separato su `origin/codex/alida`. Verificare il commit con `git ls-remote --heads origin refs/heads/codex/alida`. Evitare riscritture e force push.
- Consultare `PROGRESS.md`, `TODO.md` e `REVERSE_ENGINEERING.md` a ogni ripresa. Aggiornare verifica, limiti e prossima operazione prima di lasciare il checkout. Se è disponibile una percentuale di budget, usare il 5% residuo per consolidare e circa l'1% per consegnare il checkpoint. Quando la percentuale non è disponibile, conservare checkpoint frequenti.
