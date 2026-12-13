# Appunti sul formato della versione DVD Windows

## Struttura dei file

L'inventario ricorsivo include i file con attributo nascosto. Il campione comprende 6.213 file per circa 4,33 GiB. La radice contiene installatori, `Alida Game` e `Alida V`. L'eseguibile è `Alida Game/Alida.exe`. `Alida Game/M` contiene risorse comuni, inclusi i sottotitoli come JPEG. `Alida V` contiene le risorse degli ambienti e gli extra. I 45 `Thumbs.db` hanno l'intestazione OLE Compound File. I due `FINDER.DAT` hanno record con nomi dei file e rimangono da interpretare. Le 72 voci con estensione MOV nella cartella `RESOURCE.FRK` hanno lunghezza zero in questa copia.

La tecnologia è MetaCard 2.4, distribuita in un proiettore Revolution per Windows. Le evidenze locali includono la stringa di versione nello stack accodato e il percorso PDB del runtime nel record CodeView. L'eseguibile contiene riferimenti a QuickTime e QuickTime VR. Nessuna traccia panoramica QuickTime VR è comparsa nelle tabelle `hdlr` analizzate. La presenza dei riferimenti nel runtime non determina la tecnica di navigazione del gioco.

## Proiettore e stack

| Offset del campione | Osservazione |
| --- | --- |
| `0x181000` | Fine dei dati delle sezioni PE32 x86. Inizia il record CodeView NB10 seguito dallo stack. |
| `0x181045` | Intestazione dello stack MetaCard 2.4. Area di intestazione di 255 byte. |
| `0x181144` | Charset, tipo standalone e campo stringa legacy. Segue il tag stack non cifrato `0x03`. |
| `0x181149` | ID radice in big-endian, nome a lunghezza prefissata e flag del record oggetto. Seguono font, colori e rettangolo 640 × 440. |
| `0x18117c` | Insieme di proprietà senza nome. Il conteggio è zero per questa radice. |
| `0x181180` | Lunghezza big-endian dello script lungo, incluso il terminatore NUL. |
| `0x181184` | Primo byte dello script della radice. L'indice trova 76 handler `on`. |
| `0x19e869` | Fine del record comune della radice. Seguono campi stack, tabella font e tre insiemi di proprietà con nome. |
| `0x19ebdc` | Primo record card. Tag `0x04` e ID 1002. Il suo script contiene un handler `openCard`. |
| `0x242d14` | Primo controllo, immagine tag `0x0e` e ID 1004. Seguono altri controlli, a partire da un pulsante tag `0x08` a `0x242da1`. |

Le 740 card costituiscono un blocco consecutivo. Il corpo di ogni card segue il record comune e comprende eventuali proprietà con nome, poi riferimenti in ordine. Il tag `0x07` precede ciascun ID big-endian a 32 bit. Sono stati letti 5.891 riferimenti complessivi, inclusi quelli condivisi fra più card.

La sezione dei controlli della radice termina a `0x5bd4a5`, dove inizia un sottostack con tag `0x03`. Sono riconosciuti 2.536 pulsanti, 968 immagini, 169 grafiche, 8 player, 6 campi e 5 gruppi. Il lettore risolve tutti i riferimenti di card sugli oggetti di primo livello. Le immagini comprendono 764 segnaposto senza bitmap, 108 riferimenti esterni, 50 PNG e 46 JPEG incorporati. I 96 flussi incorporati sono decodificati direttamente dall'eseguibile. I dati specifici del rendering e le proprietà non utilizzate dal lettore sono ancora da modellare.

I sette sottostack iniziano a `0x5bd4a5`, `0x5c10d2`, `0x5c99e3`, `0x5d1fc6`, `0x5d2ba7`, `0x5d8e0a` e `0x5deac9`. Hanno complessivamente sette card e 135 controlli. Il tag di fine stream `0x00` si trova a `0x5fa11b`, l’ultimo byte del file. La decodifica di tutte le immagini incorporate è stata verificata per la radice. Gli asset incorporati nei sottostack richiedono una verifica dedicata.

I record oggetto usano campi condizionali. I nomi legacy hanno una lunghezza a 16 bit big-endian, incluso il terminatore quando non vuoti. Gli script lunghi usano una lunghezza a 32 bit. Le proprietà legacy iniziano con conteggio e flag a 32 bit, chiavi con prefisso a 8 bit e valori con prefisso a 16 o 32 bit. Gli stati di salvataggio rimangono da ricostruire. La ricognizione ha usato il formato documentato dal runtime pubblico come riscontro e ha verificato gli offset sui byte della copia locale. [Sorgenti LiveCode di riferimento](https://github.com/livecode/livecode/tree/4606a10ea10b16d5071d0f9f263ccdd7ede8b31d/engine/src)

## Risorse multimediali

Eseguire `python devtools/alida/inspect_media.py "D:\Giochi scumm\alida"` dalla radice del fork. Lo strumento apre in sola lettura ogni file MOV e AIF e riporta il contenitore effettivo, i tipi di traccia e i codec. JPEG e PNG sono contati separatamente.

| Tipo | Conteggio o formato |
| --- | --- |
| QuickTime | 1.196 MOV e 19 file con estensione AIF |
| Tracce video QuickTime | 179 SVQ1, 460 Cinepak, 344 JPEG, 178 RPZA |
| Tracce audio QuickTime | 776 IMA4 e 18 PCM big-endian `twos` |
| Tracce di timecode | 18 `tmcd` |
| Contenitori IFF | 96 AIFF-C IMA4 e 32 AIFF PCM |
| Immagini | 4.697 JPEG, 38 PNG e 2 GIF |

Il motore riutilizza i decoder ScummVM per QuickTime, AIFF, JPEG e PNG. La riproduzione è integrata nella sequenza di apertura attraverso il decoder QuickTime e il mixer ScummVM. L’uscita audio e la sincronizzazione vanno ancora confrontate con il programma originale.
## Avvio MetaCard

Lo stack radice contiene `preOpenStack`. Durante la prima fase lo script legge `Alida Game/language.txt` attraverso le operazioni MetaCard sui file, applica la lingua con `subTitsMenus` al menu della card radice e a quello del sottostack di configurazione. Il lettore ora conserva il testo dei menu dei pulsanti. Gli script lo modificano per riga e per intervallo di caratteri. I player usati all’avvio sono raggiunti tramite i gruppi referenziati dalla card corrente, anche quando il riferimento nello script nomina solo il player.

L’avvio ha inizializzato i globali `dirctn` e `ambienceOff` con i valori osservati nella prova del DVD. `checkProcssr` contiene una costante, una lettura di un valore Windows, la decodifica esadecimale dell’intero e una scelta della velocità delle transizioni. Seguono i controlli delle versioni Windows e QuickTime, il controllo dell’associazione dei salvataggi e i primi cambi di card e sottostack. La verifica attraversa questi controlli usando un profilo ospite fisso con Windows 5.1, QuickTime 5.0 e una CPU di 1.500 MHz. Il valore della CPU equivale alla soglia osservata nel codice e alimenta la decodifica little-endian e la conversione di base. Le operazioni di registro sono isolate in memoria. I valori ospite sono parametri di compatibilità, separati dalle versioni e dalle impostazioni reali del computer. [Documentazione di binaryDecode](https://www.beta.docs.livecode.com/docs/LiveCode%20Script/Functions/binaryDecode/)

La card a `0x19ebdc` apre lo sfondo iniziale e imposta il cursore. La card `StartCard`, ID 6013 a `0x23cfc2`, assegna i cinque file JPEG localizzati ai controlli del menu tramite `openCard`. Il cursore iniziale è un PNG incorporato con hotspot (8, 2). La prova automatica aspetta la composizione effettiva di questi cinque livelli e la decodifica del cursore. La finestra del percorso normale è stata verificata separatamente. La tempistica degli effetti richiede ancora un confronto visivo.

## Dalla nuova partita al molo

Il controllo `NewGame` (6018) apre `opening black`, quindi il sottostack `Change CD` quando il primo percorso del volume di gioco non esiste. Il sottostack invia `isCDin` dopo 60 tick. Il motore interpreta `D:/` come radice DVD selezionata in ScummVM. Quando trova `Alida V`, lo script originale apre `Monitor & Sound` e il controllo `Done` avvia `startAlida`. Il profilo ospite seleziona `Alida Opening F.mov`. Il DVD in inglese percorre l'attesa sulla proprietà `paused` del player `tempMovie`. Il decoder fornisce 1.023 fotogrammi, poi lo script apre `wharfSouth` e il primo `cosIdle` attiva l’audio ambientale.

La card `wharfSouth` ha ID 2395 e inizia a `0x1c08f5`. I pulsanti `left`, `right` e `forward` iniziano rispettivamente a `0x323426`, `0x323c32` e `0x324087`. La rotazione del primo molo è descritta da script che sostituiscono immagini JPEG nel controllo `rct` e impostano il player sovrapposto `waterMovie`. Gli hotspot di avanti scelgono la card di destinazione in base alla vista attiva. La prova `verifyintro` percorre l’hotspot sinistro, osserva `spun=20` e l’avvio di `wharfSouthWater20.mov`, poi attiva `forward` e compone la prima immagine della galleria. La card `carriageTunnFirst` (3028) comincia a `0x1d501f` e il suo pulsante `forward` (3026) a `0x395a09`. Nella vista 10 il pulsante conduce a `carriageTunnSecond`, mentre dalla vista 11 torna a `wharfSouth`.

La prova prosegue attraverso `carriageTunnSecond` (3033, `0x1d5286`). Il controllo `left` (3030, `0x396188`) usa un `if` con l’istruzione `else` sulla riga successiva. Dopo la rotazione, `forward` (3032, `0x39692b`) consulta il tempo di riproduzione a 600 unità al secondo del player `ambience` e passa da `aWharfAmbience.aif` ad `aConalAmbience.aif`. La vista finale verificata è `carriageTunnThird` (3038, `0x1d54ee`) alla banchina del carrello. Il successivo `forward` (3037, `0x3978e0`) conduce a `onCarriageNorth` (3045, `0x1d5809`) quando `spun=2` e `carriage=0`. Il controllo `rodSwitch` (3044, `0x3993b6`) è sulla card a bordo e avvia il viaggio. La prova apre `onCarriageNorthArrival` (5957, `0x23b616`) con `carriage=1` e avvia `aCarriageCaveAmb.aif`. L’analisi QuickTime con `ffprobe` riporta 887 campioni nel metadato della traccia di `carriageFwd F.mov`. Il conteggio dei fotogrammi effettivamente decodificati è 884 sia in ScummVM sia con `ffprobe -count_frames`. I due filmati della leva producono rispettivamente 8 e 14 fotogrammi. L’uscita passa dal controllo `right` (5954, `0x57e07f`) al controllo `forward` (5955, `0x57e1fe`), che apre `pioneerCarriageCarriage`.


La prova segue il percorso di uscita dal carrello e attraversa `pioneerCarriageFirst` (3075, `0x1d67eb`) verso `P->CEntry` (3651, `0x1ee3a7`). In questa transizione inizia `aPioneerAmbience.aif`. Il percorso successivo conduce tramite `pioneerEntryPath` (3656, `0x1ee606`) a `pioneerHouse2Selctr` (3665, `0x1eea2e`). L’asset del selettore dipende dal secondo carattere della variabile `selectors`.

Gli script impostano `effectRate` e selezionano una delle velocità delle transizioni. Il motore compone due fotogrammi e applica lo spostamento o la dissolvenza durante `unlock screen`. La durata usa l’impostazione dello script e i fattori di velocità del riferimento LiveCode. La prova in memoria esercita `push left`, `push right` e `dissolve`. La resa e la tempistica su schermo richiedono ancora un confronto con il proiettore originale. [Proprietà effectRate](https://www.docs.livecode.com/docs/LiveCode%20Script/Properties/effectRate/) · [Temporizzazione nel sorgente LiveCode](https://github.com/livecode/livecode/blob/4606a10ea10b16d5071d0f9f263ccdd7ede8b31d/engine/src/stacke.cpp)

Il controllo `pickUpRod` (3673, `0x418397`) alterna `rod` fra 0 e 1, aggiornando l’immagine di sfondo. Il controllo `pos 1` (3675, `0x418bf9`) riproduce `selector21.mov` con 16 fotogrammi, scrive il carattere `2` nel secondo posto di `selectors`, nasconde sé stesso e rende disponibile `pos 2`. Il motore ha verificato il ciclo della casa 2, che riproduce cinque filmati RPZA di 16 fotogrammi ciascuno e torna alla posizione 1. La prova attraversa `pioneerMainPathSecond` e `pioneerMainPathFirst` con l’asta in mano e porta il selettore della casa 1 da 1 a 2. La stringa di stato risultante è `21113`. `insertRod` (4034, `0x453230`) imposta `rod=2` alla casa 5. Nella gola, l'handler `pos 0` (4564, `0x4c67f0`) verifica la sequenza `21435` dei selettori. La prova aziona tutti e cinque i selettori con gli hotspot originali, riproduce 62 fotogrammi di `boardThrow.mov` e 9 di `selector5rodInsert.mov`, osserva `selectors=21435` e `rod=2`, poi raggiunge `TunnP->GEntry` (4492, `0x20ba75`). La prova attraversa le otto card del tunnel e raggiunge `gorgeFourth` (4561, `0x20dc4a`). L’hotspot `pos 0` accetta la configurazione originale, riproduce 16 fotogrammi di `selectorMaster.mov` e 331 di `gorgeCab F.mov`, poi imposta `cab=1` e `spun=22`. Nello script, l’avanzamento da questa vista verifica `cab=1` e porta a `gorgeFifth`, da cui si accede a `G->BWEntry`. La prova attraversa questo passaggio, segue le otto card del tunnel `G->BW` e raggiunge `butteWalkEntry` (4637, `0x20ff86`) con `spun=22`. Il successivo `toPath` (4638, `0x4d1945`) apre `butteWalkFirst`. A `butteWalkThird` (4655, `0x210880`) la direzione verso `butteWalkFourth` è gestita dal controllo `forwardRight` (4656, `0x4d4cdc`).

## Forti marini e finale

La prova attraversa il sentiero dalla scogliera ai forti. Usa `forwardRight` alla biforcazione, orienta la vista verso la passerella e passa dal primo al secondo forte attraverso il tunnel. Nella card `seafortsSpherinInteract` (4963, `0x21aa98`) la maniglia `handle` (4964, `0x50b67e`) riproduce `spherinSeaFort ani F.mov`. Il decoder ha prodotto 281 fotogrammi e lo script ha ricomposto la vista originale.

Il controllo diagnostico `verifyroute` può usare il tasto Alt previsto dagli script originali per saltare il filmato di apertura e il viaggio in carrello. Il salvataggio iniziale di `verifysave` segue invece l’apertura completa. Il test `verifyintro` percorre le stesse interazioni e verifica anche quei due filmati. Il verificatore Windows conserva l’output del processo e il log del backend sotto la directory di prova.

La card `CreditsCard` (6025, `0x23d72d`) è raggiungibile da più esiti. `strummerInteract` (3644, `0x1edd5f`) può aprirla dopo l’esito legato a `Luke=11`. L’handler `mouseUp` del controllo 5983 (`0x583231`) sulla card `playPrisSeat` (5988) passa ai titoli dopo il percorso segnalato da `beenToDoor`. Per verificare il finale occorre osservare anche il ramo che precede i titoli.

Il ramo `verifyroute` con lo slot dei forti segue `seafortsTunnel3First` fino a `fortPrisVDoorInteract` (4906, `0x2188d6`). La maniglia (4905, `0x502987`) riproduce `vaultDoorFlip.mov` come traccia audio e attende il raggiungimento di 170 unità temporali prima di mostrare l’immagine sostitutiva. A `fortPrisFourth` (4912, `0x218bf5`), la rotazione alla vista 21 invia `flashLamp` al controllo che ha ricevuto il clic. Il motore segue il percorso dei messaggi fino allo script della card e verifica che `Lcycle` attraversi l’intera serie di impulsi e pause fino a 14. Lo script usa impulsi lunghi ai passi 3, 7 e 10, e due pause per separare i gruppi. La card `lightPuzz interact` (3462, `0x1e6a06`) richiede che `LiteL`, `LiteM` e `LiteR` valgano rispettivamente 2, 9 e 6 prima di avviare `lightSuccess`. La prova usa i tre pulsanti per raggiungere quei valori. Ogni pulsante apre la sequenza del colore quando cambia il selettore attivo e incrementa il valore nelle pressioni successive. Dopo la soluzione lo script arresta il loop luminoso, riproduce `TRunnerMove&spin F.mov` e `TRunnerHatchOpen F.mov`, poi imposta `lightPuzz=out` e `spun=20`. Nello stesso tratto `cosIdle` parte da `musCurrent=0` e interpreta l’elemento zero come vuoto, avviando `mP6.aif`.

Dopo la soluzione, tre avanzamenti portano a `lightTRunnerSeat`. Il controllo `TRunnerActivator` (3479) riproduce l’attivatore, la chiusura del portello, il viaggio, l’apertura del portello e il secondo attivatore. La prova verifica rispettivamente 25, 186, 750, 202 e 25 fotogrammi. La card di arrivo è `planetTRunnerSeat` (3484, `0x1e7e47`), da cui il controllo di avanzamento imposta `spun=11` e apre `planetTrunner` (1901, `0x1b176e`).

Dall’arrivo, la prova attraversa `planetCentre` e visita `planetSwitch interactE` (1941) e `planetSwitch interactW` (1949). I due sportelli impostano `switchDoor=1` dopo i 61 fotogrammi di apertura. Il pulsante di ogni camera riproduce gli 11 fotogrammi di accensione e attende che `tempSound` superi 130 unità prima di portare `liteSwitchEast` o `liteSwitchWest` a 1.

## Salvataggi originali

Il pulsante `File` (1037, `0x2664f0`) inoltra le voci di salvataggio e caricamento agli handler radice `sFileWrite` (`0x192881`) e `sFileLoad` (`0x195ddc`). Sono stati identificati 364 comandi di scrittura nello script, con una scrittura del valore e una del separatore per riga. L’intestazione è `tailpiece`. Seguono 181 valori, fra cui il numero progressivo della card, la vista `spun`, impostazioni audio e video, i percorsi dei volumi e lo stato globale della partita. L’handler `sReadGlobal` (`0x1927fb`) legge una riga e rimuove il terminatore. Il riposizionamento passa per `setToWhereWereWe` (`0x18a4df`), che usa la card salvata per ricostruire la vista e i player. Il motore esegue questi stessi handler su un flusso di salvataggio gestito da ScummVM. L’estensione ScummVM conserva la descrizione e i metadati dello slot. La prova verifica il ripristino in due regioni e l’avvio dal secondo slot con `selectors=21435`. L’importazione di un salvataggio prodotto dall’eseguibile originale resta da provare.

Da `planetCentre` (2175, `0x1b8c16`) la regressione raggiunge `TFlyerSeatPL->JA` (1913, `0x1b1d6f`). Il primo azionamento prepara i quattro selettori. Il codice iniziale non attiva il trasporto. I controlli A–D aggiornano i singoli caratteri di `TfPl` e la propria immagine tramite `filename of me`. Con `TfPl=2222` lo script imposta `TFlyerPLswitch=1`, riproduce il trasferimento e apre `TFlyerSeatJA->PL` (1935, `0x1b2239`). L’avanzamento da quel sedile apre `jackWalkFirst` (5491, `0x22bc31`).

Il passaggio alla vista abbassata della finestra nord-est di Jack usa `go cd`, l’abbreviazione di `go card`. Poi programma `flashNE` con 60 tick di ritardo per `jackNEwindow dn` (5634, `0x2305e0`). L’invio a una card nominata usa il relativo percorso card e stack. Il test iniziale verifica la consegna con la capanna inattiva. Sul sollevatore, il controllo 4142 riproduce il pulsante e i 348 fotogrammi di `Buttes jacklift down 0 F.mov`. L’uscita apre `mangrovesJackDoorSecond` (4133, `0x1fd11f`) e imposta `spun=11`.

I 150 controlli interattivi poligonali del DVD usano una seconda lista di vertici in coordinate assolute, con contorno chiuso. I 18 controlli ovali interattivi hanno angolo iniziale 0 e ampiezza 360. Il motore usa queste coordinate nel rilevamento dei clic e nella funzione `within` quando il destinatario è il controllo stesso.

La capanna nord-est ha il tavolo aperto sulla card `hut4SunTableOpen` (4486, `0x20b53d`). L’apertura avvia `driveNoise2` sulla card. Il controllo 4483 seleziona il pianeta 3 per `jackImagerSys1`. Lo switch 4485 imposta `NEHut=1` e riavvia l’animazione e il suono del tavolo. La dissolvenza del pianeta usa `repeat with ... down to ... step`. Nel DVD il passo è scritto come grandezza positiva e il motore lo applica in discesa. [Sintassi del costrutto](https://docs.livecode.com/docs/LiveCode%20Script/Control%20Structures/repeat/)

Le altre tre card dei tavoli aperti sono `hut3SunTableOpen` (4420, `0x205f84`), `hut2SunTableOpen` (4342, `0x2038ca`) e `hut1SunTableOpen` (4293, `0x201e65`). I quattro tavoli, in ordine di visita 4, 3, 2, 1, impostano i sistemi 1, 4, 3, 2 rispettivamente ai pianeti 3, 6, 12, 14. Gli switch attivano `NEHut`, `SEHut`, `SWHut` e `NWHut`. Il controllo finale di Jack legge i quattro valori di sistema separatamente.

Durante il ripristino del molo, `kickWaterOff` può inviare `mouseUp` a `cd btn "right"`. Il qualificatore indica un pulsante della card appena aperta dallo script di caricamento. La prova di ripristino osserva `wharfSouth` e l’avvio di `wharfSouthWater21.mov`. Gli invii a `me` mantengono l’identità del mittente.

Gli imager di Jack usano una scala QuickTime di 2.400 unità al secondo nel record `mvhd`. Lo script confronta `currentTime` dell’imager principale con 4.800, 9.600 e 14.400 per avviare gli altri tre. Il motore usa la scala del filmato per la posizione e per la ricerca temporale. Con i quattro pianeti corretti il comando 5651 imposta `observatory=1` e `jackPuzz=2`. Il T-Flyer raggiunge `observTFlyerSeat` dopo i 687 fotogrammi di `jackTFlyerUp S.mov`. L’uscita porta a `observFirst` (5665, `0x2325c0`). [Definizione di currentTime](https://www.beta.docs.livecode.com/docs/LiveCode%20Script/Properties/currentTime/)

Lo strumento della Luna, `moontone` (3542, `0x1e9ebb`), espone i tasti nella vista 21. I primi cinque tasti aggiornano `moonNumbers` alla sequenza 87523 e fanno scendere i tasti neri. Poi la sequenza 165a8b4dc3 porta `mTone` a `out` e `Arin` a 4. Dal sedile della Luna, il controllo 3569 riproduce il viaggio verso `switchTRunnerSeat` (3574, `0x1eb70c`). Il controllo di avanzamento apre `BchamberSecond`.

Il sedile `switchTFlyerSeat` (5106, `0x21ea0b`) usa `TfSw` e accetta 4651 sul DVD Windows. I quattro selettori condividono il ciclo da 1 a 6 osservato nel T-Flyer del Pianeta. Lo script imposta `TFlyerSwitch=1` e porta a `studyTFlyerSeat` (5177, `0x220de1`). Il salvataggio dal passaggio riparte da `studyTflyer` (5169, `0x2208ec`) con `spun=10`.

Il modello centrale del Conservatorio è sulla card `conservCentralPuzzle` (5422, `0x228de9`). I controlli 5420 e 5421 selezionano i cinque settori e aggiornano le rispettive posizioni. Il codice `70545` imposta `stone=1` e usa messaggi diretti ai due pulsanti per riportare i comandi alla posizione iniziale. Il filmato `ptrollerBall ani.mov` usa una scala di 15 unità al secondo e gli script selezionano intervalli di 15 unità per uno spostamento. La riuscita riproduce i 716 fotogrammi del Ballstone e i 133 dell’apertura della grata. La card `conservCentre` contiene inoltre un ramo `else` con un solo comando che termina il blocco senza `end if`.

Con `stone=1` lo Studio usa il filmato di ritorno `TFlyerCO-)SW 1 F.mov`, che produce 1.254 fotogrammi effettivi. Il pulsante della Camera A fa avanzare il tamburo fino a `drum=4`. La card `BchamberFirst` (4977) espone `up stairs` con `spun=22`, e il controllo 4985 di `landing` commuta la leva con il tamburo impostato. L’handler originale salva `drum`, `stone` e `ball`. Lo script usa `show … at x,y` per collocare un elemento della vista e una ripetizione contata per l’avviso della leva.

Il mobile dei tasti `fretPuzz interact` si usa a orientamento 21. Gli otto controlli partono da `13231422` e aggiornano una cifra ciascuno attraverso porzioni di filmato. La sequenza `12131214` porta `fretPuzz` a `out` e mostra il T-Runner. La prova inverte il tragitto dallo Switch alla Luna, decodifica 615 fotogrammi di quel viaggio e 891 da FChamber alla paletta, quindi salva e ripristina `GibsMill-trunner`.

Alla paletta i controlli 1748, 1710 e 1569 impostano `WPos`, `SPos` e `NPos` a 2. Il comando principale 1672 commuta l'alimentazione verso est dopo la regolazione a ovest. Il controllo 1895 cambia `rota` da nord a sud-ovest in tre passaggi senza modificare `NWPos` e `SWPos`.

Nel Conal, 2636 accende la sorgente UV. I controlli 2624 e 2626 misurano `mouseV` in direzioni opposte, mentre 2625 misura `mouseH`. L’interprete riceve gli eventi durante il polling del pulsante. Le posizioni `1,1,1` abbassano la scala. I pulsanti 2560 e 2561 inseriscono 0 e 1 nell’ordine `01101011`. La prova osserva `conalPrisStatus=1` e `vaultStatus=0`.

Gli script dei tavoli planetari usano `exit switch` per uscire dalla selezione del numero di lampi. Una regressione sintetica verifica che l’uscita termini solo lo `switch` e lasci proseguire il ciclo esterno.

Al gazebo i controlli 3432, 3439 e 3440 leggono la direzione dei trascinamenti con `abs` e una soglia di tre pixel. Le tre sequenze originali portano `turretPuzz` a `000` e impostano `sphereGate=1`. Il filmato del portello produce 238 fotogrammi. Il controllo 3142 del corridoio del caveau centrale attiva `MVaultDoor` senza cambiare lo stato di serratura `vaultStatus`. Il sollevatore originale riproduce 542 fotogrammi fino al plettro.

Nel piano dei potenziometri il comando di discesa in `0x2e6f08` attende 130 unità sul player d’ambiente mentre avvia `potLiftMechanics.mov`. Quando il player d’ambiente è fermo e sotto soglia, il motore usa il tempo dell’effetto meccanico già in riproduzione. La prova del Pianeta ha percorso una discesa completa dopo avere riprodotto il blocco con il solo effetto udibile.

Gli ascensori del Pianeta portano ai quattro tavoli NE, NW, SW e SE. Le selezioni finali `01,16,17,07` sono accettate dagli script del DVD e l’handler originale le conserva nello slot. Nello Studio i quadranti `Apos=21` e `Bpos=22` aprono la cella. Entrando si attiva il finale alternativo `playPrisSeat`.

I quattro pulsanti della barra in partita appartengono al gruppo `AlidaMenus` (1036). `cosIdle` ne controlla la visibilità mentre il puntatore attraversa il bordo superiore. Il lettore usa le etichette originali, i separatori e i segni di spunta, e consegna agli script `menuPick` con `menuHistory` dall’indice a base 1. I comandi Apri e Salva del pulsante File (1037) usano i dialoghi degli slot di ScummVM.

Il menu iniziale usa un file virtuale per `language.txt` quando viene scritta o riletta una preferenza salvata. ScummVM conserva la scelta per il target e, in assenza della preferenza, legge il valore disponibile nel DVD. Il comando iniziale `OpenGame` apre il selettore nativo degli slot.

Il plettro usa 803 fotogrammi per ogni colpo. Nel ramo positivo il primo porta `Luke` a 7 e abilita il caveau centrale. L’animazione del secondo colpo conduce a `Luke=13` dopo la chiusura del caveau di Kivas. Il ritorno alla balconata richiama `ArinBalconyTrim F.mov`, con 1.587 fotogrammi decodificati. Le otto pagine dei titoli e il ritorno al menu vengono osservati dal verificatore.

L’handler `driveSubsMovie` a `0x19e435` associa le immagini JPEG dei sottotitoli a soglie del clock degli script. Per la lingua inglese riproduce il filmato senza sottotitoli. Il motore segue le soglie originali e compone l’immagine sopra il filmato anche quando la card è bloccata. La prova italiana di `LevalPrison1.mov` ha registrato dodici immagini.

La card `mainVaultDoor interact` accetta la sequenza `01101011` sui pulsanti 3613 e 3614. Il ramo del plettro legge separatamente `vaultStatus` e `conalPrisStatus`. Con entrambe le serrature predisposte passa attraverso `Luke=11` e arriva a `Luke=13` nello stesso colpo. Con la sola serratura centrale predisposta si ferma a 11. Il messaggio `kivasEnd` passa ai titoli dopo 4.000 tick dall’ultimo filmato.

La scansione `verifylibrary` percorre le risorse esterne nelle directory `Alida Game/M` e `Alida V`. Alcuni file MOV hanno solo una traccia audio. I 72 file MOV a zero byte in `ConalPuzz/RESOURCE.FRK` sono segnaposto dei resource fork Macintosh. I rispettivi file dati vengono letti dalla directory superiore.

Gli slot nativi recenti usano `ALIS` con versione e lunghezza, salvando lo stato dinamico MetaCard. La card e l’orientamento vengono ripristinati direttamente. I riferimenti dei messaggi differiti vengono ricostruiti dalle posizioni degli oggetti nel proiettore. I clock degli script e la riproduzione dei player partono dalle posizioni salvate. Le stringhe binarie hanno una lunghezza esplicita per conservare i byte nulli presenti nelle impostazioni. Gli slot precedenti mantengono il ripristino regionale tramite `sFileLoad`.

I controlli del diario `LogbookOpen` richiamano `transPage R` e `transPage L` per lo scorrimento orizzontale. Il lettore mostra nove pagine. Il runtime usa maschere rettangolari anche per `iris open` di `transRocketDissolve`, riprendendo la geometria documentata dal sorgente discendente. [Implementazione di riferimento](https://github.com/livecode/livecode/blob/4606a10ea10b16d5071d0f9f263ccdd7ede8b31d/engine/src/stacke.cpp#L614)

Il comando 3495 di `fretPuzz interact` mostra la tavola del codice delle celle se i selettori valgono `22222222` e la pressione prosegue per 300 tick dopo la sequenza dei punti. La regressione esercita la durata tramite lo stato effettivo del pulsante nel backend e verifica l’immagine prima di rilasciare.

Il comando Bud è sulla card `underWalkContrllr interact`. Gli otto pulsanti aggiornano `rotoct1`–`rotoct8`; il comando principale accetta tutti e otto in posizione 2. Il filmato DVD `budUp F.mov` ha 1.061 fotogrammi. Lo script imposta `budUp=B` e torna a `underWalkContrllr`. Uno slot esatto conserva questo stato. Il portello si apre al primo clic sul comando sinistro 1474 e consente l’ingresso al secondo. Il comando 5951 percorre la discesa con i 718 fotogrammi di `budLiftDown.mov`. La diramazione prosegue fino al comando dello Spherin in `budSubAreaSpherinInteract`.

Sul tavolo `observTableInteract` gli oggetti 1–8 usano immagini comuni alle lingue. Gli oggetti 9–11 aggiungono il suffisso della lingua allo stesso schema di nome. Il comando 5738 in `observSpherinInteract` riproduce il filmato di 548 fotogrammi.
