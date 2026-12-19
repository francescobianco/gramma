#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "gramma.h"
#include <ctype.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>

#define STR(x) #x
#define XSTR(x) STR(x)
#define HEADER "#gramma v" XSTR(GRAMMA_VERSION)
#define SEP " \t\r\n"

Lang *langs;
Isa *isas;
Cons *conss;
Trust *trusts;
int suppose_min = 2, suppose_likely = 4;
int know_gen;
static Isa *said;                 /* learned in this session, kept across reloads */
char know_dir[4096];

/* All knowledge memory is chained so that a reload can drop it in one go. */
typedef struct Blk { struct Blk *next; max_align_t pad; } Blk;
static Blk *blks;

static void *xalloc(size_t n)
{
    Blk *b = calloc(1, sizeof *b + n);
    if (!b) { fputs("gramma: out of memory\n", stderr); exit(1); }
    b->next = blks;
    blks = b;
    return b + 1;
}

static char *xdup(const char *s)
{
    char *p = xalloc(strlen(s) + 1);
    strcpy(p, s);
    return p;
}

static size_t hash(const char *s, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ (unsigned char)s[i]) * 16777619u;
    return h % NBUCKETS;
}

Lang *lang_find(const char *name)
{
    for (Lang *l = langs; l; l = l->next)
        if (!strcmp(l->name, name)) return l;
    return NULL;
}

static Lang *lang_get(const char *name)
{
    Lang *l = lang_find(name), **tail = &langs;
    if (l) return l;
    l = xalloc(sizeof *l);
    l->name = xdup(name);
    l->buckets = xalloc(NBUCKETS * sizeof *l->buckets);
    while (*tail) tail = &(*tail)->next;
    return *tail = l;
}

Word *lang_lookup(const Lang *l, const char *s, size_t n)
{
    for (Word *w = l->buckets[hash(s, n)]; w; w = w->next)
        if (w->len == n && !memcmp(w->form, s, n)) return w;
    return NULL;
}

static const char *credit(Lang *l, const char *origin)
{
    Origin *o = l->origins;
    while (o && strcmp(o->name, origin)) o = o->next;
    if (!o) {
        Origin **tail = &l->origins;
        o = xalloc(sizeof *o);
        o->name = xdup(origin);
        while (*tail) tail = &(*tail)->next;
        *tail = o;
    }
    o->count++;
    return o->name;
}

const Para *para_find(const Lang *l, const char *name)
{
    for (const Para *p = l->paras; p; p = p->next)
        if (!strcmp(p->name, name)) return p;
    return NULL;
}

/* Which value of each declared dimension a feature string carries, -1 if none. */
void feat_vals(const Lang *l, const char *feats, signed char *vals)
{
    memset(vals, -1, MAX_DIMS);
    for (const char *p = feats; p && *p; ) {
        size_t n = strcspn(p, ",");
        const char *t = p;
        size_t tn = n;
        if (tn > 1 && t[0] == '(' && t[tn - 1] == ')') { t++; tn -= 2; }   /* silent: agrees, is not shown */
        for (int d = 0; d < l->ndims; d++)
            for (int v = 0; v < l->dims[d].nvals; v++)
                if (strlen(l->dims[d].vals[v]) == tn && !strncmp(l->dims[d].vals[v], t, tn)) vals[d] = (signed char)v;
        p += n + (p[n] == ',');
    }
}

void word_vals(const Lang *l, const char *cat, const char *feats, signed char *vals)
{
    feat_vals(l, feats, vals);
    for (const Def *df = l->defs; df; df = df->next)
        for (int d = 0; d < l->ndims && !strcmp(df->cat, cat); d++)
            if (vals[d] < 0) vals[d] = df->vals[d];
}

const char *shown(const char *feats, char *buf, size_t n)
{
    buf[0] = 0;
    for (const char *p = feats; p && *p; ) {
        size_t len = strcspn(p, ",");
        if (*p != '(') snprintf(buf + strlen(buf), n - strlen(buf), "%s%.*s", buf[0] ? "," : "", (int)len, p);
        p += len + (p[len] == ',');
    }
    return buf[0] ? buf : NULL;
}

void isa_say(const char *sub, const char *sup)
{
    Isa *is = calloc(1, sizeof *is);
    is->sub = strdup(sub);
    is->sup = strdup(sup);
    is->next = said;
    said = is;
}

static const char *wider(const char *sub)
{
    for (const Isa *i = isas; i; i = i->next) if (!strcmp(i->sub, sub)) return i->sup;
    for (const Isa *i = said; i; i = i->next) if (!strcmp(i->sub, sub)) return i->sup;
    return NULL;
}

const char *kind_near(const char *concept) { return wider(concept); }

const char *kind_of(const char *concept)
{
    const char *top = NULL, *w;
    for (int hops = 0; hops < 16 && (w = wider(concept)); hops++) top = concept = w;
    return top;
}

/* "<V>" in the starts of an "s" line stands for every member of the class. */
static const char *expand_sounds(const Lang *l, const char *starts)
{
    char out[2048] = "";
    for (const char *p = starts; *p; ) {
        size_t n = strcspn(p, "|");
        const char *lt = memchr(p, '<', n), *gt = lt ? memchr(lt, '>', (size_t)(p + n - lt)) : NULL;
        int c = -1;
        for (int i = 0; gt && i < l->nsnd; i++)
            if (strlen(l->snd_name[i]) == (size_t)(gt - lt - 1) && !strncmp(l->snd_name[i], lt + 1, (size_t)(gt - lt - 1))) c = i;
        if (c < 0) snprintf(out + strlen(out), sizeof out - strlen(out), "%s%.*s", out[0] ? "|" : "", (int)n, p);
        else for (const char *m = l->snd_set[c]; *m; ) {
            size_t mn = strcspn(m, "|");
            snprintf(out + strlen(out), sizeof out - strlen(out), "%s%.*s%.*s%.*s", out[0] ? "|" : "",
                     (int)(lt - p), p, (int)mn, m, (int)(p + n - gt - 1), gt + 1);
            m += mn + (m[mn] == '|');
        }
        p += n + (p[n] == '|');
    }
    return xdup(out);
}

int is_a(const char *sub, const char *sup)
{
    const char *seen[16];
    int n = 0;
    while (n < 16) {                    /* climbs one parent at a time */
        if (!strcmp(sub, sup)) return 1;
        seen[n++] = sub;
        if (!(sub = wider(sub))) return 0;
        for (int k = 0; k < n; k++) if (!strcmp(seen[k], sub)) return 0;
    }
    return 0;
}

static unsigned dim_mask(const Lang *l, const char *names)
{
    unsigned mask = 0;
    for (const char *p = names; p && *p; ) {
        size_t n = strcspn(p, ",");
        int d = 0;
        while (d < l->ndims && (strlen(l->dims[d].name) != n || strncmp(l->dims[d].name, p, n))) d++;
        if (d < l->ndims) mask |= 1u << d;
        else fprintf(stderr, "gramma: %s: no '@feat %.*s', agreement on it is ignored\n", l->name, (int)n, p);
        p += n + (p[n] == ',');
    }
    return mask;
}

/* Once everything is loaded: names used by rules become dimensions. */
static void know_link(void)
{
    for (Lang *l = langs; l; l = l->next)
        for (Rule *r = l->rules; r; r = r->next) {
            unsigned all = dim_mask(l, r->agree);
            for (int i = 0; i < r->nitems; i++) r->items[i].mask = all | dim_mask(l, r->items[i].agree);
            feat_vals(l, r->set, r->setv);
        }
    for (Lang *l = langs; l; l = l->next)
        for (Def *d = l->defs; d; d = d->next) feat_vals(l, d->feats, d->vals);
}

static char *norm_dup(const char *raw)
{
    char *form = xalloc(strlen(raw) + 1);
    normalize(raw, form);
    return form;
}

/* "w!" and "l!" restate a word: what was known about the form is dropped. */
static void clear_word(Lang *l, const char *rawform)
{
    char *form = norm_dup(rawform);
    Word *w = lang_lookup(l, form, strlen(form));
    if (w) w->readings = NULL;
}

static void add_word(Lang *l, const char *rawform, const char *cat, const char *concept,
                     const char *feats, const char *origin, int guess, const char *src, int cost)
{
    char *form = norm_dup(rawform);
    size_t n = strlen(form);
    Word *w = lang_lookup(l, form, n);
    if (!w) {
        size_t h = hash(form, n);
        w = xalloc(sizeof *w);
        w->form = form;
        w->len = n;
        w->next = l->buckets[h];
        l->buckets[h] = w;
        if (l->last) l->last->seq = w; else l->first = w;
        l->last = w;
        l->nwords++;
        if (n > l->maxform) l->maxform = n;
    }
    Reading *r = xalloc(sizeof *r), **tail = &w->readings;
    r->cat = xdup(cat);
    r->concept = xdup(concept ? concept : "-");
    r->feats = feats && strcmp(feats, "-") ? xdup(feats) : NULL;
    r->origin = origin;
    r->guess = guess;
    r->cost = cost;
    r->src = src;
    while (*tail) tail = &(*tail)->next;
    *tail = r;
}

/* item syntax: [role:]CAT[!][?|*|+][~dim,dim] */
static int parse_item(char *tok, Item *it)
{
    memset(it, 0, sizeof *it);
    char *tilde = strchr(tok, '~');
    if (tilde) { *tilde = 0; it->agree = xdup(tilde + 1); }
    size_t n = strlen(tok);
    if (n && strchr("?*+", tok[n - 1])) { it->quant = tok[n - 1]; tok[--n] = 0; }
    if (n && tok[n - 1] == '!') { it->head = 1; tok[--n] = 0; }
    char *colon = strchr(tok, ':');
    if (colon) {
        *colon = 0;
        if (!*tok) return -1;
        it->role = xdup(tok);
        tok = colon + 1;
    }
    char *slash = strchr(tok, '/');
    if (slash) {
        *slash = 0;
        if (!slash[1]) return -1;
        it->concept = xdup(slash + 1);
    }
    if (!*tok || strpbrk(tok, ":!?*+~")) return -1;
    it->cat = xdup(tok);
    return 0;
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

/* Parses one file. With commit == 0 it only validates, so that a file with
 * errors is refused as a whole instead of being half loaded. */
static int load_file(const char *path, int commit)
{
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); return -1; }
    char *line = NULL;
    size_t cap = 0;
    int ln = 1, errs = 0;
    Lang *lang = NULL;
    const char *langname = NULL, *origin = HAND;
    const char *pnames[256];        /* paradigms this file defines, for validation */
    int npnames = 0;

    if (getline(&line, &cap, f) < 0) { free(line); line = calloc(1, 1); cap = 1; }
    line[strcspn(line, "\r\n")] = 0;
    if (strcmp(line, HEADER)) {
        if (!strncmp(line, "#gramma v", 9))
            fprintf(stderr, "%s: is '%s' but this engine reads '" HEADER "': "
                            "the file is out of date and must be updated\n", path, line);
        else
            fprintf(stderr, "%s: missing '" HEADER "' on the first line\n", path);
        errs++;
    }
#define FAIL(msg) do { fprintf(stderr, "%s:%d: %s\n", path, ln, msg); errs++; goto next; } while (0)
    while (!errs || !commit) {
        if (getline(&line, &cap, f) < 0) break;
        ln++;
        char *p = trim(line);
        if (!*p || *p == '#') continue;

        /* lines whose tail is free text */
        if (p[0] == 't' && (isspace((unsigned char)p[1]) || (p[1] == '?' && isspace((unsigned char)p[2])))) {
            int snap = p[1] == '?';
            char *arrow = strstr(p, " => ");
            if (!langname) FAIL("'@lang <name>' must come first");
            if (!arrow) FAIL("expected: t[?] <sentence> => <meaning>");
            *arrow = 0;
            if (commit) {
                Test *t = xalloc(sizeof *t);
                t->sentence = xdup(trim(p + 2 + snap));
                t->snap = snap;
                t->expect = xdup(trim(arrow + 4));
                if (lang->tests_tail) lang->tests_tail->next = t; else lang->tests = t;
                lang->tests_tail = t;
            }
            continue;
        }
        if (p[0] == 'f' && isspace((unsigned char)p[1])) {
            if (!langname) FAIL("'@lang <name>' must come first");
            if (commit) {
                Fact *fa = xalloc(sizeof *fa);
                fa->sentence = xdup(trim(p + 2));
                fa->origin = origin;
                if (lang->facts_tail) lang->facts_tail->next = fa; else lang->facts = fa;
                lang->facts_tail = fa;
            }
            continue;
        }
        if (p[0] == 'c' && (isspace((unsigned char)p[1]) || (p[1] == '?' && isspace((unsigned char)p[2])))) {
            char *arrow = strstr(p, " => ");
            Mean *a = NULL, *a2 = NULL, *b = NULL;
            int guess = p[1] == '?';
            char *eq = strstr(p, " <=> ");
            if (eq) { arrow = eq; memcpy(eq, "  => ", 5); arrow = eq + 1; }      /* both ways: two consequences */
            char *amp = arrow ? strstr(p, " & ") : NULL;
            if (amp && amp > arrow) amp = NULL;
            if (arrow) {
                *arrow = 0;
                if (amp) { *amp = 0; a2 = mean_parse(amp + 3); }
                a = mean_parse(p + 2 + guess);
                b = mean_parse(arrow + 4);
            }
            if (amp && (!a2 || eq)) a = NULL;
            if (!langname) FAIL("'@lang <name>' must come first");
            if (!a || !b) FAIL("expected: c <meaning> [& <meaning>] => <meaning>, like eat(subj: $x) => alive(subj: $x)");
            if (commit) {
                Cons *c = xalloc(sizeof *c);
                c->when = a;
                c->when2 = a2;
                c->then = b;
                c->guess = guess;
                c->both = eq != NULL;
                c->next = conss;
                conss = c;
                if (eq) {
                    Cons *back = xalloc(sizeof *back);
                    back->when = b;
                    back->then = a;
                    back->guess = guess;
                    back->both = 2;
                    back->next = conss;
                    conss = back;
                }
                credit(lang, origin);
            }
            continue;
        }
        if (!strncmp(p, "@say", 4) && isspace((unsigned char)p[4])) {
            static const char *keys[SAY_N] = { "yes", "no", "unknown", "ok", "instead", "but", "maybe", "likely" };
            char *key = trim(p + 4), *text = key + strcspn(key, " \t");
            int k = 0;
            if (*text) *text++ = 0;
            while (k < SAY_N && strcmp(keys[k], key)) k++;
            if (!langname) FAIL("'@lang <name>' must come first");
            if (k == SAY_N || !*trim(text)) FAIL("expected: @say yes|no|unknown|ok|instead|but|maybe|likely <words>");
            if (commit) lang->say[k] = xdup(trim(text));
            continue;
        }
        if (!strncmp(p, "@origin", 7) && (!p[7] || isspace((unsigned char)p[7]))) {
            char *who = strtok(p + 7, SEP);   /* the rest is the sentence that caused it */
            if (!who) FAIL("expected: @origin <who> [sentence]");
            origin = xdup(who);
            continue;
        }

        char *t[64], *src = commit ? xdup(p) : NULL, mark;
        int nt = 0;
        for (p = strtok(p, SEP); p; p = strtok(NULL, SEP)) {
            if (nt == 64) FAIL("too many fields");
            t[nt++] = p;
        }
        if (!nt) continue;
        /* "?" hypothesis, "!" restatement: only on w and l (and "?" on r) */
        mark = strchr("wlr", t[0][0]) && t[0][1] && !t[0][2] && strchr("?!", t[0][1]) ? t[0][1] : 0;
        if (mark) t[0][1] = 0;
        int wcost = 0;                  /* "%N" closes a w or l line too */
        if (strchr("wl", t[0][0]) && !t[0][1] && nt > 3 && t[nt - 1][0] == '%') wcost = atoi(t[--nt] + 1);
        if (!strcmp(t[0], "@lang")) {
            if (nt != 2) FAIL("expected: @lang <name>");
            langname = xdup(t[1]);
            if (commit) lang = lang_get(langname);
        } else if (!langname) {
            FAIL("'@lang <name>' must come first");
        } else if (!strcmp(t[0], "@segment")) {
            if (commit) lang->segment = 1;
        } else if (!strcmp(t[0], "@root")) {
            if (nt < 2) FAIL("expected: @root <CAT> ...");
            for (int i = 1; commit && i < nt; i++) {
                Rule *r = xalloc(sizeof *r);
                r->lhs = xdup(t[i]);
                r->next = lang->roots;
                lang->roots = r;
            }
        } else if (!strcmp(t[0], "i")) {
            if (nt != 3) FAIL("expected: i <concept> <wider concept>");
            if (commit) {
                Isa *is = xalloc(sizeof *is);
                is->sub = xdup(t[1]);
                is->sup = xdup(t[2]);
                is->next = isas;
                isas = is;
                credit(lang, origin);
            }
        } else if (!strcmp(t[0], "@default")) {
            if (nt != 3) FAIL("expected: @default <CAT> <features>");
            if (commit) {
                Def *d = xalloc(sizeof *d);
                d->cat = xdup(t[1]);
                d->feats = xdup(t[2]);
                d->next = lang->defs;
                lang->defs = d;
            }
        } else if (!strcmp(t[0], "@ask") || !strcmp(t[0], "@not")) {
            if (nt != 2) FAIL("expected: @ask <role>  or  @not <role>");
            if (commit) *(t[0][1] == 'a' ? &lang->ask : &lang->neg) = xdup(t[1]);
        } else if (!strcmp(t[0], "@if") || !strcmp(t[0], "@because") || !strcmp(t[0], "@any")) {
            if (nt != 2) FAIL("expected: @if <role>, @because <role> or @any <concept>");
            if (commit && t[0][1] == 'i') lang->if_role = xdup(t[1]);
            if (commit && t[0][1] == 'b') lang->bec_role = xdup(t[1]);
            if (commit && t[0][1] == 'a') lang->any = xdup(t[1]);
        } else if (!strcmp(t[0], "@drop")) {
            if (nt < 2 || nt > 5) FAIL("expected: @drop <role> ... (at most 4)");
            for (int i = 1; commit && i < nt; i++) lang->drop_role[lang->ndrop++ % 4] = xdup(t[i]);
        } else if (!strcmp(t[0], "@suppose")) {
            if (nt != 3 || atoi(t[1]) < 2 || atoi(t[2]) < atoi(t[1])) FAIL("expected: @suppose <examples for a maybe, 2 or more> <examples for a likely>");
            if (commit) { suppose_min = atoi(t[1]); suppose_likely = atoi(t[2]); }
        } else if (!strcmp(t[0], "@refers")) {
            if (nt < 2 || nt > 9) FAIL("expected: @refers <concept> ... (at most 8)");
            for (int i = 1; commit && i < nt; i++) lang->refers[lang->nrefers++ % 8] = xdup(t[i]);
        } else if (!strcmp(t[0], "@empty")) {
            if (nt != 3) FAIL("expected: @empty <role> <concept>");
            if (commit && lang->nempty < 4) {
                lang->empty_role[lang->nempty] = xdup(t[1]);
                lang->empty_con[lang->nempty++] = xdup(t[2]);
            }
        } else if (!strcmp(t[0], "@sound")) {
            if (nt < 3) FAIL("expected: @sound <name> <sound> ...");
            if (commit && lang->nsnd < 8) {
                char set[1024] = "";
                for (int i = 2; i < nt; i++) snprintf(set + strlen(set), sizeof set - strlen(set), "%s%s", i > 2 ? "|" : "", t[i]);
                lang->snd_name[lang->nsnd] = norm_dup(t[1]);   /* as the "s" lines will be read */
                lang->snd_set[lang->nsnd++] = expand_sounds(lang, norm_dup(set));    /* a class may use the ones before it */
            }
        } else if (!strcmp(t[0], "@trust")) {
            if (nt < 3 || nt > 4) FAIL("expected: @trust <who> <number> [concept]");
            if (commit) {
                Trust *tr = xalloc(sizeof *tr);
                tr->who = xdup(t[1]);
                tr->n = atoi(t[2]);
                tr->topic = nt > 3 ? xdup(t[3]) : NULL;
                tr->next = trusts;
                trusts = tr;
            }
        } else if (!strcmp(t[0], "s")) {
            if (nt != 5 || strcmp(t[3], "=")) FAIL("expected: s <word> <start>|<start>... = <word>");
            if (commit) {
                Sandhi *sa = xalloc(sizeof *sa);
                sa->word = norm_dup(t[1]);
                sa->starts = expand_sounds(lang, norm_dup(t[2]));
                sa->repl = norm_dup(t[4]);
                if (lang->sandhi_tail) lang->sandhi_tail->next = sa; else lang->sandhi = sa;
                lang->sandhi_tail = sa;
                credit(lang, origin);
            }
        } else if (!strcmp(t[0], "@break")) {
            if (nt < 2 || nt > 9) FAIL("expected: @break <CAT> ... (at most 8)");
            for (int i = 1; commit && i < nt; i++) lang->brk[lang->nbrk++ % 8] = xdup(t[i]);
        } else if (!strcmp(t[0], "@implied")) {
            if (nt != 3) FAIL("expected: @implied <role> <CAT>");
            if (commit && lang->nimp < 4) {
                lang->imp_role[lang->nimp] = xdup(t[1]);
                lang->imp_cat[lang->nimp++] = xdup(t[2]);
            }
        } else if (!strcmp(t[0], "@isa")) {
            if (nt != 4) FAIL("expected: @isa <concept> <role of the narrower> <role of the wider>");
            if (commit) { lang->isa = xdup(t[1]); lang->isa_sub = xdup(t[2]); lang->isa_sup = xdup(t[3]); }
        } else if (!strcmp(t[0], "@wh")) {
            if (nt < 2 || nt > 9) FAIL("expected: @wh <concept> ... (at most 8)");
            for (int i = 1; commit && i < nt; i++) lang->wh[lang->nwh++ % 8] = xdup(t[i]);
        } else if (!strcmp(t[0], "d")) {
            size_t al = nt > 2 ? strlen(t[2]) : 0;
            if (nt < 5 || nt > 7 || strcmp(t[3], "=") || al < 2 || (t[2][0] == '-') == (t[2][al - 1] == '-'))
                FAIL("expected: d <CAT>[:features] -suffix|prefix- = <CAT> [tag [features]]");
            if (commit) {
                Deriv *dv = xalloc(sizeof *dv), **tail = &lang->derivs;
                char *colon = strchr(t[1], ':');
                if (colon) { *colon = 0; dv->need = xdup(colon + 1); }
                dv->from = xdup(t[1]);
                dv->prefix = t[2][al - 1] == '-';
                if (dv->prefix) t[2][al - 1] = 0;
                dv->affix = norm_dup(t[2] + !dv->prefix);
                dv->to = xdup(t[4]);
                dv->tag = nt > 5 && strcmp(t[5], "-") ? xdup(t[5]) : NULL;
                dv->feats = nt > 6 && strcmp(t[6], "-") ? xdup(t[6]) : NULL;
                while (*tail) tail = &(*tail)->next;
                *tail = dv;
                credit(lang, origin);
            }
        } else if (!strcmp(t[0], "@feat")) {
            if (nt < 3 || nt > MAX_VALS + 2) FAIL("expected: @feat <name> <value> ... (at most 8 values)");
            if (commit) {
                if (lang->ndims == MAX_DIMS) FAIL("too many @feat");
                Dim *d = &lang->dims[lang->ndims++];
                d->name = xdup(t[1]);
                for (int i = 2; i < nt; i++) d->vals[d->nvals++] = xdup(t[i]);
            }
        } else if (!strcmp(t[0], "p")) {
            if (nt < 4 || strcmp(t[2], "=")) FAIL("expected: p <name> = [n][prefix_]<ending>[:features] ...  (0 = no ending, n = which stem)");
            if (npnames < 256) pnames[npnames++] = xdup(t[1]);
            if (commit) {
                Para *pa = xalloc(sizeof *pa);
                pa->name = xdup(t[1]);
                pa->end = xalloc((size_t)(nt - 3) * sizeof *pa->end);
                pa->pre = xalloc((size_t)(nt - 3) * sizeof *pa->pre);
                pa->stem = xalloc((size_t)(nt - 3) * sizeof *pa->stem);
                pa->feats = xalloc((size_t)(nt - 3) * sizeof *pa->feats);
                for (int i = 3; i < nt; i++) {
                    char *colon = strchr(t[i], ':');
                    if (t[i][0] >= '1' && t[i][0] <= '9') pa->stem[pa->n] = *t[i]++ - '1';
                    char *under = strchr(t[i], '_'), *end = under ? under + 1 : t[i];
                    if (colon) *colon++ = 0;
                    if (under) *under = 0;
                    pa->pre[pa->n] = norm_dup(under ? t[i] : "");
                    pa->end[pa->n] = norm_dup(strcmp(end, "0") ? end : "");
                    pa->feats[pa->n++] = colon && *colon ? xdup(colon) : NULL;
                }
                pa->next = lang->paras;
                lang->paras = pa;
                credit(lang, origin);
            }
        } else if (!strcmp(t[0], "l")) {
            if (nt < 5 || nt > 6) FAIL("expected: l[?|!] <stem>[|<stem>...] <CAT> <concept> <paradigm> [features]");
            int defined = 0;
            const Lang *seen = lang_find(langname);
            for (int i = 0; i < npnames; i++) defined |= !strcmp(pnames[i], t[4]);
            if (!defined && !(seen && para_find(seen, t[4]))) FAIL("paradigm not defined (a 'p' line must come before)");
            if (commit) {
                const Para *pa = para_find(lang, t[4]);
                const char *who = credit(lang, origin);
                Lemma *lm = xalloc(sizeof *lm);
                char *stems[9];
                int nstems = 0;
                for (char *q = t[1]; q && nstems < 9; ) {       /* esc|usc: the stem alternates */
                    char *bar = strchr(q, '|');
                    if (bar) *bar = 0;
                    stems[nstems++] = q;
                    q = bar ? bar + 1 : NULL;
                }
                lm->stem = norm_dup(t[1]);
                lm->cat = xdup(t[2]);
                lm->para = pa;
                lm->guess = mark == '?';
                lm->next = lang->lemmas;
                lang->lemmas = lm;
                for (int pass = mark == '!' ? 0 : 1; pass < 2; pass++)
                    for (int i = 0; i < pa->n; i++) {
                        if (pa->stem[i] >= nstems) continue;
                        const char *st = stems[pa->stem[i]];
                        const char *lf = nt > 5 && strcmp(t[5], "-") ? t[5] : NULL, *ef = pa->feats[i];
                        char *form = xalloc(strlen(pa->pre[i]) + strlen(st) + strlen(pa->end[i]) + 1);
                        char *feats = xalloc((lf ? strlen(lf) : 0) + (ef ? strlen(ef) : 0) + 2);
                        sprintf(form, "%s%s%s", pa->pre[i], st, pa->end[i]);
                        sprintf(feats, "%s%s%s", lf ? lf : "", lf && ef ? "," : "", ef ? ef : "");
                        if (!pass) clear_word(lang, form);
                        else add_word(lang, form, t[2], t[3], feats, who, mark == '?', src, wcost);
                    }
            }
        } else if (!strcmp(t[0], "w")) {
            if (nt < 3 || nt > 5) FAIL("expected: w[?|!] <form> <CAT> [concept [features]]");
            if (commit) {
                if (mark == '!') clear_word(lang, t[1]);
                add_word(lang, t[1], t[2], nt > 3 ? t[3] : NULL, nt > 4 ? t[4] : NULL,
                         credit(lang, origin), mark == '?', src, wcost);
            }
        } else if (!strcmp(t[0], "r")) {
            if (nt < 4 || strcmp(t[2], "=")) FAIL("expected: r[?] <CAT> = <item> ... [~dims] [=features] [%cost]");
            Rule *r = xalloc(sizeof *r);
            r->lhs = xdup(t[1]);
            r->guess = mark == '?';
            r->src = src;
            for (int i = 3; i < nt; i++) {
                if (t[i][0] == '%') r->cost = atoi(t[i] + 1);
                else if (t[i][0] == '~') r->agree = xdup(t[i] + 1);
                else if (t[i][0] == '=' && t[i][1]) r->set = xdup(t[i] + 1);
                else if (r->nitems == MAX_ITEMS) FAIL("too many items");
                else if (parse_item(t[i], &r->items[r->nitems++])) FAIL("bad item, expected [role:]CAT[!][?|*|+][~dims]");
            }
            if (!r->nitems) FAIL("a rule needs at least one item");
            if (commit) {
                Rule *old = NULL;       /* "r!" restates a rule already there: same shape, new terms */
                for (Rule *x = lang->rules; mark == '!' && x && !old; x = x->next) {
                    int eq = !strcmp(x->lhs, r->lhs) && x->nitems == r->nitems;
                    for (int i = 0; eq && i < r->nitems; i++) {
                        const Item *a = &x->items[i], *b = &r->items[i];
                        eq = !strcmp(a->cat, b->cat) && a->head == b->head && a->quant == b->quant &&
                             !a->role == !b->role && (!a->role || !strcmp(a->role, b->role));
                    }
                    if (eq) old = x;
                }
                if (old) {
                    r->next = old->next;
                    *old = *r;
                } else {
                    if (lang->rules_tail) lang->rules_tail->next = r; else lang->rules = r;
                    lang->rules_tail = r;
                }

                credit(lang, origin);
            }
        } else {
            FAIL("unknown line type");
        }
next:   ;
    }
#undef FAIL
    free(line);
    fclose(f);
    return errs ? -1 : 0;
}

int know_check_file(const char *path) { return load_file(path, 0); }

static int is_learned(const char *name) { return strstr(name, ".learned.txt") != NULL; }

static int is_txt(const struct dirent *e)
{
    size_t n = strlen(e->d_name);
    return n > 4 && !strcmp(e->d_name + n - 4, ".txt");
}

/* Hand-written files first, learned files last: what was learned never
 * takes priority over what was written on purpose. */
static int by_name(const struct dirent **a, const struct dirent **b)
{
    int la = is_learned((*a)->d_name), lb = is_learned((*b)->d_name);
    return la != lb ? la - lb : strcmp((*a)->d_name, (*b)->d_name);
}

int know_load_dir(const char *dir)
{
    struct dirent **list;
    if (dir != know_dir) snprintf(know_dir, sizeof know_dir, "%s", dir);
    int n = scandir(know_dir, &list, is_txt, by_name), loaded = 0;
    if (n < 0) { perror(know_dir); return -1; }
    for (int i = 0; i < n; i++) {
        char path[sizeof know_dir + 300];
        snprintf(path, sizeof path, "%s/%s", know_dir, list[i]->d_name);
        if (!load_file(path, 0) && !load_file(path, 1)) loaded++;
        else fprintf(stderr, "%s: skipped\n", path);
        free(list[i]);
    }
    free(list);
    know_link();
    know_gen++;
    return loaded;
}

int know_reload(void)
{
    while (blks) { Blk *b = blks; blks = b->next; free(b); }
    langs = NULL;
    isas = NULL;
    conss = NULL;
    trusts = NULL;
    suppose_min = 2;
    suppose_likely = 4;
    return know_load_dir(know_dir);
}
