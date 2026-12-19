# gramma

Motore in puro C per un chatbot con comprensione grammaticale universale:
data una frase in qualsiasi lingua, la decodifica usando la propria conoscenza
e ne restituisce la struttura e un significato indipendente dalla lingua.
Dove non riesce, dice che cosa gli manca in forma di domanda, e impara dalla
risposta. Cio che capisce lo ricorda, risponde alle domande, e lo sa ridire
in un'altra lingua: la stessa conoscenza che serve a capire serve a parlare.

```
$ make
$ ./gramma "Il gatto nero mangia il pesce."
lang: it (6/6 words known)
  S
    subj: NP
      det: DET "il" = the [def,m,s]
      * N "gatto" = cat [m,s]
      mod: ADJ "nero" = black [m,s]
    * V "mangia" = eat [pres,3,s]
    obj: NP
      det: DET "il" = the [def,m,s]
      * N "pesce" = fish [m,s]
= eat[pres,3,s](subj: cat[m,s](det: the[def,m,s], mod: black[m,s]), obj: fish[m,s](det: the[def,m,s]))

$ ./gramma "lo zorp dorme"
...
~ the[def,m,s] | ?zorp | sleep[pres,3,s]
? word zorp left=DET[def,m,s] right=V[pres,3,s] fits=N
```

```
$ ./gramma "Il gatto nero mangia il pesce. Chi mangia il pesce? Il cane dorme?"
...
» ho capito
...
» il gatto nero
...
» non lo so
```

```
$ ./gramma -T en "Il gatto nero mangia il pesce."
...
» the black cat eats the fish
```

Senza argomenti legge da stdin (`:q` per uscire). Un testo e una sequenza di
frasi: ognuna viene decodificata per conto suo.
`-k dir` sceglie la cartella della conoscenza (default `$GRAMMA_KNOW` o `./know`),
`-l lang` forza la lingua invece di riconoscerla, `-T lang` ridice ogni frase
in un'altra lingua, `-R` scrive su file cio che gli viene detto, `-o chi`
dice chi sta parlando.
`make test` esegue i test.

Come leggere il risultato:

| Segno | Significato |
|-------|-------------|
| `=` | la frase e decodificata per intero |
| `~` | sono rimasti frammenti |
| `?parola` | parola sconosciuta |
| `parola?` | parola letta attraverso un'ipotesi non confermata |
| `» ...` | la risposta di gramma |
| righe `& ...` | cio che ha deciso da solo, e come (`& subj: il gatto`, `& like: ...`) |
| righe `? ...` | cio che manca o non torna, come domanda (vedi *Il circuito*) |

## La conoscenza

La conoscenza sta in file `.txt` leggibili da un umano, pensati pero per il
lavoro che il motore deve farci, non per essere un formato stabile.

La prima riga e sempre `#gramma v10`. **Non c'e retrocompatibilita**: quando
cambia una regola del formato il numero sale (`GRAMMA_VERSION` in
`src/gramma.h`) e i file con un'altra versione vengono rifiutati per intero,
con un messaggio che dice che il file non e aggiornato e va aggiornato.

### Formato v10

Una voce per riga, campi separati da spazi o tab. Le righe che iniziano con
`#` sono commenti. Un file con anche un solo errore non viene caricato.

| Riga | Significato |
|------|-------------|
| `@lang <nome>` | lingua a cui appartiene cio che segue (piu file possono contribuire alla stessa lingua) |
| `@root <CAT> ...` | le categorie che sono una frase intera |
| `@segment` | scrittura senza spazi: le parole si separano per corrispondenza piu lunga col lessico |
| `@origin <chi> [frase]` | chi ha scritto le righe che seguono e per quale frase (senza, l'origine e `hand`) |
| `@feat <nome> <valore> ...` | una dimensione dei tratti e i suoi valori (`@feat num s p`): serve all'accordo |
| `@default <CAT> <tratti>` | cio che si assume, per l'accordo, quando una parola di quella categoria non lo dice (`@default N 3`) |
| `@ask <ruolo>`, `@not <ruolo>`, `@wh <concetto> ...`, `@say <chiave> <parole>`, `@isa <concetto> <ruolo> <ruolo>` | il dialogo (vedi *Il dialogo*) |
| `@refers <concetto> ...` | i concetti che rimandano a cio che e stato nominato (`@refers she it`) |
| `@trust <chi> <numero> [concetto]` | quanto conta chi parla (1 se non detto); con un concetto, solo quando parla di quello (`@trust anna 3 animal`) |
| `@drop <ruolo> ...` | i ruoli che si possono tacere (`@drop subj`): un pronome detto li segnala un cambio |
| `@suppose <n> <m>` | quanti esempi servono per un forse e per un probabilmente (senza: 2 e 4) |
| `@empty <ruolo> <concetto>` | il pronome che non sta per nessuno, dove un verbo non ha quel ruolo (`@empty subj it`: "it rains") |
| `@sound <nome> <suono> ...` | una classe di suoni (`@sound V a e i o u`); puo usare le classi gia definite (`@sound Z z gn ps s<C>`) |
| `@implied <ruolo> <CAT>` | chi si intende quando nessuno e nominato per un ruolo che la lingua vuole (`@implied subj PRON`) |
| `@break <CAT> ...` | le categorie davanti a cui una frase troppo lunga si puo tagliare (`@break CONJ`) |
| `w <forma> <CAT> [concetto [tratti]] [%costo]` | una lettura di una forma; `-` = nessun concetto. Piu righe per la stessa forma = forma ambigua |
| `p <nome> = [n][prefisso_]<desinenza>[:tratti] ...` | paradigma di flessione; `0` = nessuna desinenza, `n` = quale radice del lemma |
| `d <CAT>[:tratti] -suffisso\|prefisso- = <CAT> [etichetta [tratti]]` | derivazione: una parola nota piu un affisso |
| `l <radice>[\|<radice>] <CAT> <concetto> <paradigma> [tratti]` | lemma: genera una lettura per ogni desinenza del paradigma |
| `i <concetto> <concetto piu ampio>` | un concetto e un caso di un altro (`i cat animal`); vale per tutte le lingue |
| `f <frase>` | un fatto da ricordare, nelle parole in cui e stato detto |
| `c <significato> => <significato>` | una conseguenza: `c eat(subj: $x) => alive(subj: $x)`; vale per tutte le lingue. Due condizioni con `&`: `c eat(subj: $x) & sleep(subj: $x) => alive(subj: $x)`. `c?` = supposta: cio che ne segue e un forse |
| `s <parola> <inizio>\|<inizio>... = <parola>` | suoni: davanti a una parola che comincia cosi, la parola cambia (`s a a\|e\|i\|o\|u = an`); `<V>` sta per una classe di `@sound` (`s il <Z> = lo`). Fra piu righe vince l'inizio piu lungo, e `$` chiude la parola: `s a university$ = a` e un'eccezione a `s a <V> = an` |
| `r <CAT> = <elemento> ... [~dim] [=tratti] [%costo]` | regola: la sequenza di elementi forma un `<CAT>` |
| `t <frase> => <significato>` | prova: la frase deve continuare a essere decodificata cosi |

Un elemento e `[ruolo:]CAT[/concetto][!][?|*|+][~dim,dim]`: `!` segna la
testa (da concetto e tratti al sintagma), `ruolo:` etichetta l'elemento nel
significato, `?` `*` `+` sono zero-o-uno, zero-o-piu, uno-o-piu.
`/concetto` restringe l'elemento a una parola: `V/eat!` vale solo quando il
verbo e *mangiare*. Categorie, ruoli, concetti
e tratti sono nomi liberi: il motore non ne conosce nessuno, tranne `UNK` che
e la categoria delle parole fuori dal lessico (e puo essere usata nelle regole).

In coda a una regola:

- `~gen,num` gli elementi devono accordarsi su quelle dimensioni (scritto su
  un singolo elemento, `subj:NP~num,pers`, vale solo per quelli marcati). Chi
  non ha un valore su una dimensione e compatibile con tutti.
- `=p` i tratti che il sintagma assume, qualunque cosa dica la testa
  ("il cane e il gatto" e plurale).

Un tratto scritto fra parentesi e **tacito**: vale per l'accordo ma non
compare nel significato. `w gente N people f,s,(3)` dice che *gente* vuole il
verbo alla terza persona, per quella parola soltanto (`@default` lo dice per
una categoria intera).
- `%2` il costo della regola: a parita del resto vince l'analisi che costa
  meno. Puo essere negativo, per far preferire una regola.

Lo stesso `%N` in coda a una riga `w` o `l` e il costo di una parola. Fra
piu parole per lo stesso concetto, parlando gramma sceglie la meno cara:
`w micio N cat m,s %1` si capisce come *gatto*, ma si dice `gatto`.

### Morfologia

```
p are = o:pres,1,s i:pres,2,s a:pres,3,s iamo:pres,1,p ate:pres,2,p ano:pres,3,p
l salt V jump are
```

Una riga per parola invece di una per forma: `salto`, `salti`, `salta`,
`saltiamo`, `saltate`, `saltano`, ognuna con i suoi tratti. Le forme
irregolari si scrivono con `w`. Una voce del paradigma puo avere anche un
prefisso: `ge_t:pp` su `mach` da `gemacht`.

Se la radice cambia, il lemma ne elenca piu d'una e il paradigma dice quale
usare (`2` = la seconda):

```
p uscire = o:pres,1,s i:pres,2,s e:pres,3,s 2iamo:pres,1,p 2ite:pres,2,p ono:pres,3,p
l esc|usc V exit uscire
```

```
d ADJ:f,s -mente = ADV ly
d V       ri-    = V   again
```

La derivazione vale per le parole che il lessico **non** elenca: `neramente`
e l'aggettivo `nera` (femminile singolare) piu `-mente`, e il suo concetto
diventa `black+ly`; `rimangia` e `mangia` con `ri-`, concetto `eat+again`,
stessi tratti del verbo. Un affisso puo stare su un altro affisso.

### Il segno `?`: cio che non e confermato

Un `?` subito dopo il tipo di riga dice che nessuno l'ha ancora confermata:

| Riga | Che cos'e | Come si comporta |
|------|-----------|------------------|
| `w? <forma> <CAT>` | ipotesi su una forma | usata solo se nessuna analisi fatta di soli fatti regge; ce ne possono essere piu d'una per la stessa parola |
| `l? <radice> <CAT> - <paradigma>` | ipotesi su una parola intera | come sopra, per tutte le sue forme |
| `r? <CAT> = ...` | ipotesi su una regola | come sopra |
| `t? <frase> => <significato>` | istantanea: cosi gramma decodifica oggi | non blocca mai una risposta, la segue |

Una riga puo essere fermata **solo da qualcosa di almeno altrettanto certo**:

- una riga affermata (`w`, `r`) e rifiutata solo se rompe una prova confermata (`t`);
- un'ipotesi (`w?`, `r?`) e rifiutata anche se sposta un'istantanea (`t?`);
- un fatto su una parola sostituisce tutte le ipotesi su quella parola;
- `r!` riformula una regola gia presente (stessa forma): ne cambia costo,
  accordo e tratti;
- `w!` e `l!` **riformulano** una parola: cio che si sapeva delle sue forme,
  anche nei file scritti a mano, viene sostituito. Ritirata la riga, torna
  cio che c'era prima;
- dopo ogni riga affermata le istantanee vengono rifatte: se il significato e
  cambiato lo si dice (`meaning moved`), se la frase non regge piu torna
  aperta (`reopened`).

### Come decodifica

1. Normalizza la frase (minuscole per latino, greco, cirillico) e la divide in parole.
2. Sceglie la lingua il cui lessico spiega la quota maggiore di parole.
3. Esplora **tutte** le analisi possibili: le regole non hanno ordine, quindi
   una regola aggiunta dopo vale quanto una scritta prima.
4. Sceglie l'analisi migliore: una frase intera (`@root`) se esiste, poi
   quella che costa meno. Il costo si confronta in quest'ordine: ipotesi su
   cui poggia, accordi che viola, costo dichiarato dalle regole, dimensione.
   Niente e vietato, tutto costa: una frase con un accordo sbagliato viene
   decodificata lo stesso, e l'accordo sbagliato diventa una domanda.
5. Stampa l'albero, il significato `concetto[tratti](ruolo: ..., ...)` e i buchi.

## Il circuito

gramma non aspetta di sapere tutto: gira da subito su un circuito che si
completa da solo, aiutato da una **pompa** (chiunque sappia rispondere: una
risorsa, un modello linguistico, una persona) finche serve.

1. **Decodifica** la frase.
2. Dove non riesce descrive il **buco** come una domanda:
   - `? word zorp left=DET[def,m,s] right=V[pres,3,s] fits=N`: parola
     sconosciuta, il suo contesto e le categorie che ne farebbero una frase intera;
   - `? rule S CONJ S`: parole tutte note, ma i pezzi non fanno una frase;
   - `? confirm l? salt V - are`: la frase regge, ma su un'ipotesi da confermare;
   - `? agree num il[s] gatti[p]`: la frase regge, ma queste parole non si
     accordano (errore di chi scrive, o tratti sbagliati nella conoscenza);
   - `? choose eat(obj: apple)`: la frase ha un'altra lettura che costa
     esattamente uguale, e gramma non sa scegliere da solo.
3. Riceve una **risposta** e la scrive in `know/<lingua>.learned.txt`, firmata
   con `@origin`.
4. La frase che ha causato la lezione, se ora regge, viene ricordata come
   istantanea `t?`.
5. Quando qualcuno ha guardato il significato e lo ritiene giusto, lo
   **conferma**: l'istantanea diventa una prova `t`.
6. Se le letture erano piu d'una, confermarne una **insegna la preferenza**:
   gramma scrive da solo una regola un gradino meno cara legata alla parola
   su cui la lettura poggia (`r S = obj:NP V/eat! %-1`). Vale per quel verbo
   e lascia stare tutte le altre frasi. Se le due letture vengono dalla
   stessa regola nessuna regola puo distinguerle: allora e la frase
   confermata a fare da preferenza, e d'ora in poi si legge cosi. E per
   **analogia** si leggono cosi anche le frasi con la stessa forma (stesse
   categorie, stessi ruoli, stesso incastro, e parole dello stesso genere
   di cosa secondo le righe `i`: un cane sta al posto di un gatto, una
   bambina no): gramma lo dice con `& like:`.

```
gramma -t                                   # controlla prove e istantanee
gramma -l it -s "lo zorp dorme" -a "w zorp N zorp m,s"    # risposta: un fatto
gramma -l it -a "w? zorp N"                 # risposta: un'ipotesi
gramma -l it -a "l salt V jump are"         # risposta: una parola con tutte le sue forme
gramma -l it -a "w! zorp N zorp f,s"        # riformula: sostituisce cio che si sapeva
gramma -l it -C "lo zorp dorme"             # conferma come viene decodificata
gramma -l it -C "la mela mangia" -m "eat[pres,3,s](obj: apple[f,s](det: the[def,f,s]))"
                                            # conferma una delle letture che vede
gramma -l it -r "w zorp N zorp m,s"         # ritira una riga imparata
gramma -l it -c corpus/it.txt               # fa girare il circuito su un corpus
gramma -l it -S -c corpus/it.txt            # ...lasciandolo fare ipotesi da solo
```

Con `-S`, quando manca una sola parola e al massimo tre categorie ne farebbero
una frase intera, gramma scrive da solo le ipotesi, con origine `self`. Se la
parola finisce come una desinenza di un solo paradigma usato da parole note
di quella categoria, l'ipotesi e un lemma `l?` (da una forma vista suppone
tutte le altre); altrimenti e la forma sola, `w?`.

L'ultima riga di `-c` e il numero che conta: quante frasi sono decodificate
con certezza, quante sono da controllare (poggiano su ipotesi, hanno un
accordo che non torna o piu letture alla pari) e quante hanno
ancora bisogno della pompa. Quando l'ultimo numero scende sotto la soglia
voluta, la pompa si stacca.

## Il dialogo

Quando una frase e decodificata per intero, gramma risponde (`»`):

- un'**affermazione** viene ricordata, insieme a chi l'ha detta (`-o chi`);
  con `-R` viene anche scritta in `know/<lingua>.memory.txt` come riga `f`,
  e alla prossima partenza viene capita di nuovo (la memoria sono frasi: il
  loro significato segue la conoscenza);
- un'affermazione che dice **il contrario** di una ricordata ne prende il
  posto, e gramma lo dice: `» ho capito, non più: il cane dorme`. Il
  contrario puo anche essere una conseguenza: con
  `c sleep(subj: $x) => eat(subj: $x, neg: not)`, dire che il cane mangia fa
  cadere che il cane dorme;
- chi **conta meno** non sovrascrive chi conta di piu (`@trust anna 3`):
  `» ma il gatto dorme (anna)`. La fiducia puo valere per un argomento
  (`@trust anna 3 animal`), e cresce quando una cosa la dicono in piu:
  `» ma il cane dorme (ugo +)`. E si **impara**: chi viene smentito da un
  altro conta uno di meno, chi viene confermato da un altro uno di piu
  (`& trust: ugo 2`), e se il soggetto e un genere di cosa noto vale per
  quello (`& trust: ugo 0 animal`); con `-R` viene scritto. Chi conta di
  piu e protetto anche attraverso le conseguenze con due condizioni;
- cio che una frase dice con una congiunzione sono **piu cose dette**: ogni
  meta di "il gatto mangia e il cane dorme" e un fatto a se, e a una domanda
  cosi fatta gramma risponde una volta per meta;
- gramma **suppone da solo**: due cose dette di almeno due soggetti, e mai
  l'una senza l'altra, diventano una riga `c?` (`& supposed: eat(subj: $x)
  => alive(subj: $x)`; con `-R` viene scritta, origine `self`). La stessa
  cosa puo avere ruoli diversi nelle due: `bite(obj: $x) => sleep(subj: $x)`.
  Cio che ne segue e un forse, tanto piu forte quanti sono gli esempi
  (`» forse sì` con due, `» probabilmente sì` da quattro, o come dice
  `@suppose`; `@say likely`;
  `<=?` in `:why`, `?>` in `:memory`), non
  sposta mai un fatto, e cade al primo fatto contrario (`& no longer
  supposed: ...`). Scrivere la stessa riga senza `?` la conferma. Una supposizione
  smentita viene **raffinata**: se c'e qualcosa che tutti i suoi esempi sono
  e il caso contrario no, vale con quella condizione in piu (`& supposed
  instead: eat(subj: $x) & sleep(subj: $x) => alive(subj: $x)`);
- prima di tutto gramma stabilisce **di chi si parla**: un concetto di
  `@refers` ("lei", "la") e la cosa che puo esserlo nominata piu spesso e
  piu di recente (l'argomento del discorso), e un ruolo di `@implied`
  lasciato vuoto e chi lo aveva, con lo stesso criterio, se il verbo non
  dice altro. Lo dichiara: `& subj: il gatto`. Un verbo con il tratto
  `(-subj)` non ha mai un soggetto: `w piove V rain pres,3,s,(-subj)`, e
  un pronome in quel posto ("it rains") non e nessuno. Una frase guarda
  prima a **se stessa**: in "il gatto vede il cane e lo morde" chi morde e
  il gatto, e "lo" e il cane, perche un pronome e piuttosto chi aveva il
  suo stesso ruolo. Ma dove il ruolo si puo tacere (`@drop subj`) un
  pronome detto e qualcun altro: in "il gatto vede il cane e lui fugge"
  fugge il cane;
- da ogni fatto ricordato vengono tratte le **conseguenze** (righe `c`), che
  restano legate al fatto: se quello cade, cadono anche loro;
- un'affermazione della forma dichiarata da `@isa` **insegna** una riga `i`:
  dopo "il gatto è un animale", cio che si sa del gatto risponde per un animale;
- una **domanda** viene confrontata con cio che ricorda: se un fatto dice
  cio che la domanda chiede, risponde si; se lo dice negato, no; se nella
  domanda c'e un concetto interrogativo, risponde con cio che nel fatto sta
  al suo posto; altrimenti non lo sa;
- un fatto puo dire piu della domanda, e parlare di qualcosa di piu
  ristretto: con `i cat animal`, sapere che il gatto mangia il pesce risponde
  si a "un animale mangia il pesce?";
- una frase non capita non riceve risposta: i buchi sono la risposta.

Che cosa sia una domanda lo dice la conoscenza, non il motore:

```
@ask q                  # il ruolo che fa di una frase una domanda
@not neg                # il ruolo che la nega
@wh  who what           # i concetti che stanno per cio che si chiede
@say yes     sì
@say no      no
@say unknown non lo so
@say ok      ho capito
@say instead non più:
@isa be subj pred       # "X è un Y": il concetto, il ruolo di X, il ruolo di Y
```

Tre comandi, validi dove si scrive una frase: `:memory` elenca cio che
ricorda (chi l'ha detto, e con `=>` cio che ne ha tratto), `:why <frase>`
dice da dove viene una cosa che sa (`» il cane è vivo <= il cane mangia
(user)`), `:forget <frase>` toglie un fatto dalla memoria e, con `-R`, dal file.

```
$ gramma -l it -a 'c eat(subj: $x) => alive(subj: $x)'
$ gramma "Il gatto è un animale. Il gatto mangia il pesce. Un animale mangia il pesce? Chi è vivo?"
» ho capito
» ho capito
» sì
» il gatto
```

Il confronto avviene sui concetti, che non appartengono a nessuna lingua:
un fatto detto in italiano risponde a una domanda fatta in inglese, **nella
lingua della domanda** (`Il gatto mangia il pesce. Who eats the fish?` →
`» the cat`).

## Parlare

Generare e decodificare al contrario: dato un significato, gramma cerca le
regole che formano quella categoria, affida ogni parte del significato
all'elemento con lo stesso ruolo, e per ogni concetto sceglie la parola che
lo esprime. Non c'e una grammatica separata per parlare.

- **L'ordine e quello della lingua d'arrivo**: `the girl sees a red apple` →
  `la bambina vede una mela rossa`; `Il gatto nero mangia il pesce` →
  `黒い猫は魚を食べる`.
- **L'accordo si rifa**: la testa si accorda con le sue parti (`i gatti neri
  dormono` → `the black cats sleep`) e le parti con la testa (articolo e
  aggettivo prendono genere e numero del nome).
- **Le parole che la regola vuole e il significato non ha** (una particella,
  una congiunzione) le mette la lingua.
- **Chi non e nominato viene detto se la lingua lo vuole**: con
  `@implied subj PRON`, `mangio una mela` diventa `i eat an apple`: il
  pronome e quello che la persona del verbo implica.
- **I suoni si aggiustano alla fine** (righe `s`): `a apple` diventa
  `an apple`, `la acqua` diventa `l'acqua`.
- **Di chi si parla vale anche qui**: `La bambina mangia una mela. Dorme?`
  si dice `the girl sleeps?`.
- **Chi non c'e si dice come vuole la lingua**: `piove` diventa `it rains`
  perche l'inglese dichiara `@empty subj it`.
- **Una parola costruita da gramma viene segnalata**: `? coined reeats for
  eat+again in en`. Una riga `w` con quel concetto la sostituisce.
- **Un concetto fatto con un affisso si dice con un affisso**: `rimangia`
  (`eat+again`) diventa `reeats`, se l'altra lingua ha una riga `d` con la
  stessa etichetta.
- **Cio che la lingua non ha posto per dire viene lasciato**, e detto:
  `? left out 2 parts` (il giapponese del campione non ha articoli).
- **Cio che manca e una domanda**, come quando decodifica:
  `? word for we in en`, `? rule to say it in en`.
- Fra due regole che dicono tutto vince quella che costa meno: e cosi che
  l'italiano capisce `il nero gatto` ma dice `il gatto nero`.

### Limiti di v10

- Il raffinamento aggiunge una sola condizione, sullo stesso ruolo, e una
  volta: una supposizione a due condizioni smentita cade e basta.
- Le supposizioni nascono a coppie in tutte e due le direzioni (`eat =>
  alive` e `alive => eat`) e con pochi fatti sono molte: gramma non sa quale
  e causa e quale effetto, ne quali sono solo coincidenze.
- Le meta di una frase coordinata diventano fatti separati solo con "e":
  "o", "ma", "perche", "se" non hanno un significato proprio.
- Una meta separata dalla frase viene ridetta con parole generate, non con
  quelle con cui era stata detta.
- La fiducia per argomento guarda solo il genere del soggetto, e solo il
  piu largo.
- `@drop` e una regola secca: "lui" e sempre qualcun altro, anche quando
  serve solo a dare enfasi.
- Il genere di cosa per l'analogia viene solo dalle righe `i`.
- La conoscenza in `know/` e un campione minimo di italiano, inglese e giapponese.
