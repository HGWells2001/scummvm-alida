# Alida in ScummVM

## Stato al 13 dicembre 2026

Il motore si integra nel checkout di ScummVM `4d9a80e6097f890f468715967203407a00a8757f`. Il motore sperimentale `alida` è opt-in. Riconosce la copia DVD Windows dalla radice con entrambe le cartelle originali e apre il proiettore senza eseguirlo. Legge il record radice dello stack MetaCard 2.4 e indicizza gli handler del suo script. Legge inoltre i record card consecutivi e i relativi riferimenti ai controlli.

La build MinGW-w64/SDL per Windows ha generato `scummvm.exe`. Il comando `--detect` ha riconosciuto `alida:alida` e `--add` ha creato il target `alida-win` in un file di configurazione di prova. Il test `verifydata` ha caricato lo stack originale 6257, letto 120.548 byte di script e indicizzato 76 handler. Ha letto 740 card, 3.692 controlli e 5.891 riferimenti, tutti risolti. Ha decodificato il primo fotogramma, un blocco di campioni o un'immagine intera per ciascuna delle 11 verifiche multimediali esterne, oltre a tutte le 96 immagini incorporate della radice. La suite CxxTest è passata con 441 test, di cui 11 per Alida. La verifica di integrazione `devtools/alida/verify_dvd.ps1` è passata e include anche un caso negativo con dati incompleti.

Il proiettore originale Windows è stato eseguito da una copia di lavoro. Il processo ha aperto una finestra `HeadPC`. Quella prova riguarda l'avvio del programma originale. La build ScummVM si ferma prima dell'esecuzione degli script. Partita completa, audiovisivi continui, salvataggi e finale rimangono da verificare.

Il repository privato e il ramo di sviluppo sono [scummvm-alida](https://github.com/HGWells2001/scummvm-alida/tree/codex/alida). La [pagina dei commit](https://github.com/HGWells2001/scummvm-alida/commits/codex/alida/) identifica l'ultimo commit remoto.

## Punto di ripresa

Il primo sottostack inizia a `0x5bd4a5`. Estendere il lettore ai sottostack, mantenere le proprietà dei controlli e collegare il dispatch degli eventi alla gerarchia di card e gruppi. Riferimenti e formati osservati sono in [REVERSE_ENGINEERING.md](REVERSE_ENGINEERING.md).
