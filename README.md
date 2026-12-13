# Motore Alida per ScummVM

Motore sperimentale per la versione DVD Windows di Alida. Il rilevatore usa la radice DVD con le cartelle `Alida Game` e `Alida V`. Il motore legge il proiettore MetaCard e i file multimediali originali. La build esegue gli script originali dal menu alla conclusione del filmato di apertura e consente di raggiungere il pianerottolo del secondo forte dopo avere risolto i selettori di Pioneer, attraversato la gola e azionato lo Spherin. I salvataggi usano gli slot standard di ScummVM. Il caricamento dal launcher ripristina la regione e lo stato previsti dagli script originali. La navigazione nel resto del gioco è ancora in sviluppo.

## Compilazione e prove su Windows

Usare un checkout separato di ScummVM al commit `4d9a80e6097f890f468715967203407a00a8757f`. I comandi vanno eseguiti dalla sua radice in MSYS2 MINGW64. Servono GCC, Make, SDL2, libjpeg e libpng. [Revisione ScummVM verificata](https://github.com/scummvm/scummvm/commit/4d9a80e6097f890f468715967203407a00a8757f)

```sh
alida_source=/percorso/del/repository-alida
mkdir -p engines/alida test/engines/alida devtools/alida
cp "$alida_source"/engines/alida/* engines/alida/
cp "$alida_source"/test/engines/alida/* test/engines/alida/
cp "$alida_source"/devtools/alida/* devtools/alida/
git apply "$alida_source"/integration/scummvm-tests.patch
./configure --host=x86_64-w64-mingw32 --disable-all-engines --enable-engine=alida --disable-detection-full --disable-debug
make -j8 AR="ar cr" RANLIB=ranlib STRIP=strip WINDRES=windres
make -j6 AR="ar cr" RANLIB=ranlib STRIP=strip WINDRES=windres test
```

Per verificare il rilevamento, la registrazione nel launcher, la lettura delle risorse e la sequenza di apertura e il percorso dal molo alla caverna attraverso il viaggio in carrello, eseguire il comando seguente con PowerShell 7. Le DLL della build devono essere accessibili tramite `PATH`.

```powershell
pwsh -File devtools/alida/verify_dvd.ps1 -ScummVM ./scummvm.exe -GameRoot "D:\Giochi scumm\alida" -OutputDirectory ./prove-alida
```

Il codice è distribuito secondo i termini indicati nei sorgenti. I dati del gioco sono richiesti separatamente. [Stato](PROGRESS.md) · [Analisi del formato](REVERSE_ENGINEERING.md) · [Attività](TODO.md)
