# Alida in ScummVM

## Stato al 13 dicembre 2026

Il fork indipendente si basa su ScummVM `4d9a80e6097f890f468715967203407a00a8757f`. Il motore sperimentale `alida` è opt-in. Riconosce la copia DVD Windows dalla radice con entrambe le cartelle originali e apre il proiettore senza eseguirlo. Legge il record radice dello stack MetaCard 2.4 e indicizza gli handler del suo script. Legge inoltre i record card consecutivi e i relativi riferimenti ai controlli.

La build MinGW-w64/SDL per Windows ha generato `scummvm.exe`. Il comando `--detect` ha riconosciuto `alida:alida` e `--add` ha creato il target `alida-win` in un file di configurazione di prova. Il test `verifydata` ha caricato lo stack originale 6257, letto 120.548 byte di script e indicizzato 76 handler. Ha letto 740 card e 5.891 riferimenti ai controlli. Ha decodificato il primo fotogramma, un blocco di campioni o un'immagine intera per ciascuna delle 11 verifiche multimediali. La suite CxxTest è passata con 440 test, di cui 10 per Alida. La verifica di integrazione `devtools/alida/verify_dvd.ps1` è passata e include anche un caso negativo con dati incompleti.

Il proiettore originale Windows è stato eseguito da una copia di lavoro. Il processo ha aperto una finestra `HeadPC`. Quella prova riguarda l'avvio del programma originale. La build ScummVM si ferma prima dell'esecuzione degli script. Partita completa, audiovisivi continui, salvataggi e finale rimangono da verificare.

Il repository privato e il ramo di sviluppo sono [scummvm-alida](https://github.com/HGWells2001/scummvm-alida/tree/codex/alida-engine). La [pagina dei commit](https://github.com/HGWells2001/scummvm-alida/commits/codex/alida-engine/) identifica l'ultimo commit remoto.

## Punto di ripresa

Usare la struttura registrata in [REVERSE_ENGINEERING.md](REVERSE_ENGINEERING.md) per leggere la sezione dei controlli, che inizia con un record immagine a `0x242d14` seguito da un pulsante a `0x242da1`. Verificare che gli ID dei riferimenti si risolvano in record reali prima di implementare l'invio di messaggi alla card e ai controlli. Riutilizzare i decoder già verificati quando il runtime eseguirà le operazioni media.
