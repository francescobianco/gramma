/* gramma - universal grammar engine. Knowledge lives in "#gramma vN" text files. */
#ifndef GRAMMA_H
#define GRAMMA_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Bump this whenever a rule of the knowledge format changes.
 * There is no backward compatibility: older files are refused until updated. */
#define GRAMMA_VERSION 11

#define MAX_LINE   4096   /* bytes of one input sentence */
#define MAX_LEAVES 256    /* tokens of one sentence */
#define MAX_ITEMS  16     /* items on the right side of a rule */
#define MAX_DIMS   8      /* feature dimensions of a language (@feat) */
#define MAX_VALS   8      /* values of one dimension */
#define NBUCKETS   16384  /* lexicon hash table size */
#define UNKNOWN_CAT "UNK" /* category given to words missing from the lexicon */
#define HAND "hand"       /* origin of lines no '@origin' claims */

typedef struct Reading {          /* one way to read a word form */
    const char *cat;              /* grammatical category, free name */
    const char *concept;          /* language-neutral concept, "-" if none */
    const char *feats;            /* free feature string, NULL if none */
    const char *origin;           /* who wrote the line */
    int guess;                    /* "w?", "l?": a hypothesis, not yet confirmed */
    int cost;                     /* "%N": higher is less preferred, reading and speaking */
    const char *src;              /* the line as written */
    struct Reading *next;
} Reading;

typedef struct Word {
    char *form;                   /* normalised surface form */
    size_t len;
    Reading *readings;            /* in file order: first is preferred */
    struct Word *next;            /* hash chain */
    struct Word *seq;             /* in the order the knowledge lists them */
} Word;

typedef struct Item {
    const char *cat;
    const char *role;             /* NULL if unlabelled */
    int head;                     /* this item gives the phrase its concept */
    char quant;                   /* 0 (exactly one), '?', '*', '+' */
    const char *concept;          /* "V/eat": only when its head word means this */
    const char *agree;            /* "~gen,num": dimensions this item must agree on */
    unsigned mask;                /* the same, resolved */
} Item;

typedef struct Rule {
    const char *lhs;
    Item items[MAX_ITEMS];
    int nitems;
    int guess;                    /* "r?" */
    int cost;                     /* "%N": higher is less preferred */
    const char *agree;            /* "~dims" for every item */
    const char *set;              /* "=feats" the phrase gets whatever its head says */
    signed char setv[MAX_DIMS];
    const char *src;              /* the rule as written */
    struct Rule *next;
} Rule;

typedef struct Test {             /* a sentence the knowledge must keep decoding */
    const char *sentence, *expect;
    int snap;                     /* "t?": a snapshot nobody confirmed */
    struct Test *next;
} Test;

typedef struct Origin {           /* how many w/r lines each author contributed */
    const char *name;
    int count;
    struct Origin *next;
} Origin;

typedef struct Dim {              /* @feat num s p */
    const char *name, *vals[MAX_VALS];
    int nvals;
} Dim;

typedef struct Para {             /* p are = o:pres,1,s i:pres,2,s ... */
    const char *name;
    int n;
    const char **pre, **end, **feats;  /* form = pre + stem + end */
    int *stem;                    /* which stem of the lemma each entry takes */
    struct Para *next;
} Para;

typedef struct Lemma {            /* l mangi V eat iare */
    const char *stem, *cat;
    const Para *para;
    int guess;
    struct Lemma *next;
} Lemma;

typedef struct Def {              /* @default N 3: assumed for agreement when a word is silent */
    const char *cat, *feats;
    signed char vals[MAX_DIMS];
    struct Def *next;
} Def;

typedef struct Deriv {            /* d ADJ:f,s -mente = ADV ly */
    const char *from, *need, *affix, *to, *tag, *feats;
    int prefix;
    struct Deriv *next;
} Deriv;

typedef struct Fact {             /* f <sentence>: something to remember */
    const char *sentence, *origin;
    struct Fact *next;
} Fact;

typedef struct Isa {              /* i cat animal: language-neutral, shared by all */
    const char *sub, *sup;
    struct Isa *next;
} Isa;

typedef struct Sandhi {           /* s a a|e|i|o|u = an: a word changes before certain sounds */
    const char *word, *starts, *repl;
    struct Sandhi *next;
} Sandhi;

typedef struct Trust {            /* @trust anna 2: how much a speaker counts, 1 if unsaid */
    const char *who, *topic;      /* topic: only for what is about this concept, NULL for all */
    int n;
    struct Trust *next;
} Trust;
extern Trust *trusts;
extern int suppose_min, suppose_likely;   /* @suppose 2 4: examples for a maybe, and for a likely */
extern int know_gen;              /* grows every time the knowledge is loaded */

enum { SAY_YES, SAY_NO, SAY_UNKNOWN, SAY_OK, SAY_INSTEAD, SAY_BUT, SAY_MAYBE, SAY_LIKELY, SAY_N };

typedef struct Lang {
    char *name;
    int segment;                  /* script without spaces: split by longest match */
    Word **buckets;
    size_t nwords, maxform;
    Rule *rules, *rules_tail;     /* unordered: every analysis is explored */
    Rule *roots;                  /* @root: categories that are a whole sentence (lhs only) */
    Test *tests, *tests_tail;
    Origin *origins;
    Dim dims[MAX_DIMS];
    int ndims;
    Para *paras;
    Lemma *lemmas;
    Def *defs;
    Word *first, *last;
    Fact *facts, *facts_tail;
    Deriv *derivs;
    const char *ask, *neg;        /* @ask, @not: roles that make a question, a denial */
    const char *wh[8];            /* @wh: concepts that stand for what is asked */
    int nwh;
    const char *say[SAY_N];       /* @say: the words to answer with */
    const char *brk[8];           /* @break: categories where a sentence too long may be cut */
    int nbrk;
    const char *imp_role[4], *imp_cat[4];   /* @implied subj PRON: who is meant when nobody is named */
    int nimp;
    const char *if_role, *bec_role;   /* @if if, @because because: a clause that is a condition, a reason */
    const char *any;              /* @any a: the determiner that means "whichever" */
    const char *drop_role[4];     /* @drop subj: may go unsaid, so a pronoun said there is a change */
    int ndrop;
    const char *empty_role[4], *empty_con[4];   /* @empty subj it: the pronoun that stands for nobody */
    int nempty;
    const char *snd_name[8], *snd_set[8];   /* @sound V a e i o u */
    int nsnd;
    const char *refers[8];        /* @refers she it: concepts that point back to what was named */
    int nrefers;
    Sandhi *sandhi, *sandhi_tail;
    const char *isa, *isa_sub, *isa_sup;    /* @isa be subj pred: the statement that teaches an "i" */
    struct Lang *next;
} Lang;

typedef struct Mean {             /* the meaning as a tree, with the words it came from */
    char *label, *role, *text, *feats, *cat;
    struct Mean **kid;
    int nkids;
} Mean;

typedef struct Decoded {
    const Lang *lang;
    int status;                   /* 1 a whole sentence, 0 fragments only, -1 nothing */
    char meaning[4096];
    char holes[2048];             /* "? ..." lines: what is missing, as questions */
    char notes[512];              /* "& ..." lines: what it settled by itself, and how */
    int guessed;                  /* hypotheses the chosen analysis rests on */
    int doubts;                   /* agreement violations it had to accept */
    int nalt;                     /* other readings that cost exactly the same */
    struct {
        char meaning[1024];
        const char *rule, *over;  /* the rule that would give it, the rule that won */
        int cost, over_cost;
        char head[128];           /* the concept of the word the reading hangs on */
    } alt[3];
    const Mean *mean;             /* valid until the next decode, NULL unless whole */
    int toolong;                  /* more words than one analysis can hold */
    size_t cut, cut_end;          /* then: the joining word of the normalised text to cut out, 0 if none */
    int nunknown;
    char unknown[256];            /* first unknown word */
    int nfits;                    /* with exactly one unknown word: the categories */
    char fit[512];                /* that would complete the sentence, comma separated */
} Decoded;

/* text.c */
size_t utf8_decode(const char *s, uint32_t *cp);
void   normalize(const char *src, char *dst);   /* dst holds strlen(src)+1 bytes */
int    is_space_cp(uint32_t cp);
int    is_punct_cp(uint32_t cp);

/* know.c */
extern Lang *langs;
extern char know_dir[4096];
int   know_load_dir(const char *dir);           /* number of files loaded, -1 on error */
int   know_reload(void);                        /* drops everything, reads know_dir again */
int   know_check_file(const char *path);        /* 0 if the file is valid */
Lang *lang_find(const char *name);
const Para *para_find(const Lang *l, const char *name);
void  feat_vals(const Lang *l, const char *feats, signed char *vals);
void  word_vals(const Lang *l, const char *cat, const char *feats, signed char *vals);  /* with @default */
const char *shown(const char *feats, char *buf, size_t n);  /* without the silent "(x)" ones */
typedef struct Cons {             /* c eat(subj: $x) => alive(subj: $x) */
    Mean *when, *when2, *then;    /* when2: a second condition ("c A & B => C"), or NULL */
    int guess;                    /* "c?": supposed, not stated */
    int both;                     /* from a "<=>" line: 1 as written, 2 the other way round */
    struct Cons *next;
} Cons;
extern Cons *conss;
Mean *mean_parse(const char *s);    /* "concept(role: ..., ...)", "$x" a variable; NULL if malformed */
void  isa_say(const char *sub, const char *sup);   /* an "i" for this session only */
extern Isa *isas;
int   is_a(const char *sub, const char *sup);
const char *kind_of(const char *concept);
const char *kind_near(const char *concept); /* the nearest thing it is a case of, NULL if none */   /* the widest thing it is a case of, NULL if none */
Word *lang_lookup(const Lang *l, const char *s, size_t n);

/* parse.c: prints to `out` and fills `d`; either may be NULL. Returns d->status. */
int decode(const char *sentence, const Lang *forced, FILE *out, Decoded *d);

/* learn.c: the circuit */
int run_tests(FILE *out, int *total, int *drift, int *snaps);  /* failing confirmed tests */
int confirm(const char *lang, const char *who, const char *sentence, const char *want, FILE *msg);

/* talk.c: remembers what was said and answers from it */
void talk_init(void);
Mean *resolve(const Decoded *d, FILE *out);     /* who is meant by "she", by nobody named; to free with mean_free */
void mean_free(Mean *m);
void why(const char *sentence, const Lang *forced, FILE *out);
void talk(const Decoded *d, const char *sentence, const char *who, int remember, FILE *out);
void forget(const char *sentence, const Lang *forced, int remember, FILE *out);
void recall(FILE *out);

/* gen.c: from a meaning back to words. Returns how many parts of the meaning
 * the language had no place for, or -1 if it cannot say it; then `out` holds
 * the hole, as a question. */
int generate(const Lang *l, const Mean *m, char *out, size_t n);
const char *gen_note(void);     /* after generate: "? coined ..." if it had to make a word up, else NULL */
int learn(const char *lang, const char *who, const char *sentence, const char *line, FILE *msg);
int unlearn(const char *lang, const char *line, FILE *msg);
int run_corpus(const char *path, const char *forced, int self, FILE *out);

#endif
