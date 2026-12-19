#define _POSIX_C_SOURCE 200809L
#include "gramma.h"
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

/* Per-sentence memory: everything is dropped at the next sentence. */
static _Alignas(16) char pool[32 << 20];
static size_t pool_used;

static void *palloc(size_t n)
{
    n = (n + 15) & ~(size_t)15;
    if (pool_used + n > sizeof pool) { fputs("gramma: sentence pool exhausted\n", stderr); exit(1); }
    void *p = pool + pool_used;
    pool_used += n;
    return memset(p, 0, n);
}

/* ---- tokens ---- */

typedef struct { const char *text, *at; const Word *w; } Tok;
typedef struct { Tok tok[MAX_LEAVES]; int n, known, over; } Sent;

static int has_feats(const char *feats, const char *need)
{
    for (const char *p = need; p && *p; ) {
        size_t n = strcspn(p, ",");
        int found = 0;
        for (const char *f = feats; f && *f && !found; ) {
            size_t fn = strcspn(f, ",");
            found = fn == n && !strncmp(f, p, n);
            f += fn + (f[fn] == ',');
        }
        if (!found) return 0;
        p += n + (p[n] == ',');
    }
    return 1;
}

/* A word the lexicon does not list may be a known word plus an affix (d lines). */
static const Word *derive(const Lang *l, const char *text, size_t n, int depth)
{
    for (const Deriv *dv = l->derivs; dv; dv = dv->next) {
        size_t al = strlen(dv->affix);
        if (al >= n || memcmp(dv->prefix ? text : text + n - al, dv->affix, al)) continue;
        const char *base = dv->prefix ? text + al : text;
        const Word *bw = lang_lookup(l, base, n - al);
        if (!bw && depth < 3) bw = derive(l, base, n - al, depth + 1);   /* an affix on an affix */
        Word *w = NULL;
        Reading **tail = NULL;
        for (const Reading *r = bw ? bw->readings : NULL; r; r = r->next) {
            if (strcmp(r->cat, dv->from) || !has_feats(r->feats, dv->need)) continue;
            if (!w) { w = palloc(sizeof *w); tail = &w->readings; }
            Reading *nr = palloc(sizeof *nr);
            const char *bc = strcmp(r->concept, "-") ? r->concept : bw->form ? bw->form : "?";
            *nr = *r;
            nr->next = NULL;
            nr->cat = dv->to;
            nr->feats = strcmp(dv->to, dv->from) ? dv->feats : r->feats;
            if (dv->tag) {
                char *c = palloc(strlen(bc) + strlen(dv->tag) + 2);
                sprintf(c, "%s+%s", bc, dv->tag);
                nr->concept = c;
            } else nr->concept = bc;
            *tail = nr;
            tail = &nr->next;
        }
        if (w) return w;
    }
    return NULL;
}

static void push(Sent *s, const Lang *l, const char *text, size_t n)
{
    if (!n) return;
    if (s->n == MAX_LEAVES) { s->over = 1; return; }
    char *t = palloc(n + 1);
    memcpy(t, text, n);
    s->tok[s->n].text = t;
    s->tok[s->n].at = text;
    s->tok[s->n].w = lang_lookup(l, text, n);
    if (!s->tok[s->n].w) s->tok[s->n].w = derive(l, text, n, 0);
    if (s->tok[s->n].w) s->known++;
    s->n++;
}

static int is_cont(char c) { return ((unsigned char)c & 0xC0) == 0x80; }

/* A chunk is a run of text between spaces and punctuation. */
static void add_chunk(Sent *s, const Lang *l, const char *c, size_t n, int punct)
{
    if (lang_lookup(l, c, n)) { push(s, l, c, n); return; }
    if (punct) return;                          /* punctuation the language gives no meaning to */
    if (l->segment) {                           /* greedy longest match, unknown runs kept whole */
        size_t i = 0, ustart = 0;
        while (i < n) {
            size_t len = n - i < l->maxform ? n - i : l->maxform, found = 0;
            for (; len && !found; len--)
                if ((i + len == n || !is_cont(c[i + len])) && lang_lookup(l, c + i, len)) found = len;
            if (found) {
                push(s, l, c + ustart, i - ustart);
                push(s, l, c + i, found);
                ustart = i += found;
            } else {
                uint32_t cp;
                i += utf8_decode(c + i, &cp);
            }
        }
        push(s, l, c + ustart, n - ustart);
        return;
    }
    if (memchr(c, '\'', n)) {                   /* elision: l'acqua -> l' + acqua, if both known */
        int pieces = 0, ok = 1;
        for (size_t i = 0, st = 0; i < n; i++)
            if (c[i] == '\'' || i == n - 1) {
                ok &= lang_lookup(l, c + st, i + 1 - st) != NULL;
                pieces++;
                st = i + 1;
            }
        if (ok && pieces > 1) {
            for (size_t i = 0, st = 0; i < n; i++)
                if (c[i] == '\'' || i == n - 1) { push(s, l, c + st, i + 1 - st); st = i + 1; }
            return;
        }
    }
    push(s, l, c, n);
}

static void tokenize(Sent *s, const Lang *l, const char *text)
{
    const char *start = NULL;
    s->n = s->known = s->over = 0;
    for (const char *p = text;; ) {
        uint32_t cp = 0;
        size_t n = *p ? utf8_decode(p, &cp) : 0;
        int punct = n && is_punct_cp(cp);
        if (cp == '.' && start && lang_lookup(l, start, (size_t)(p + n - start))) {
            push(s, l, start, (size_t)(p + n - start));     /* an abbreviation keeps its dot */
            start = NULL;
            p += n;
            continue;
        }
        if (!n || punct || is_space_cp(cp)) {
            if (start) add_chunk(s, l, start, (size_t)(p - start), 0);
            start = NULL;
            if (punct) add_chunk(s, l, p, n, 1);
            if (!n) break;
        } else if (!start) start = p;
        p += n;
    }
}

/* ---- chart: every analysis of every span ----
 *
 * Rules have no order. Each analysis has a cost, compared in this order:
 * hypotheses it rests on, agreement it violates, the cost its rules declare
 * (%N), its size. Nothing is forbidden, only more or less expensive. */

typedef struct Edge {
    const char *cat;
    int guesses, viol, cost, nodes;
    signed char vals[MAX_DIMS];   /* its value on each feature dimension, -1 if none */
    const char *concept;          /* of the word it hangs on, NULL if none */
    unsigned bad;                 /* dimensions on which its parts disagree */
    const Reading *rd;            /* leaf: the reading, NULL if the word is unknown */
    const char *text;             /* leaf: surface form */
    const Rule *rule;             /* phrase */
    int nkids;
    struct Edge **kids;
    const Item **items;           /* the rule item each kid filled */
    const Rule *alt_rule;         /* another way to build it at exactly the same cost */
    int alt_n;
    struct Edge **alt_kids;
    const Item **alt_items;
    struct Edge *next;            /* other edges over the same span */
} Edge;

static Edge **cell;
static int cn;                    /* tokens in the chart */
static const Lang *cl;
#define CELL(i, j) cell[(i) * (cn + 1) + (j)]

static Edge *same(const char *cat, const signed char *vals, int i, int j)
{
    for (Edge *e = CELL(i, j); e; e = e->next)
        if (!strcmp(e->cat, cat) && !memcmp(e->vals, vals, MAX_DIMS)) return e;
    return NULL;
}

static Edge *stk[MAX_LEAVES];
static const Item *stki[MAX_LEAVES];
static int span_i, changed;

static void commit(const Rule *r, int j, int depth, int guesses, int viol, int cost, int nodes)
{
    if (depth == 1 && !strcmp(stk[0]->cat, r->lhs)) return;
    signed char vals[MAX_DIMS];
    unsigned bad = 0;
    memset(vals, -1, sizeof vals);
    const char *concept = NULL;
    for (int k = 0; k < depth; k++)
        if (stki[k]->head) { memcpy(vals, stk[k]->vals, sizeof vals); concept = stk[k]->concept; break; }
    for (int d = 0; d < cl->ndims; d++) {       /* parts that must agree on d */
        int seen = -1, clash = 0;
        for (int k = 0; k < depth; k++) {
            int v = stk[k]->vals[d];
            if (!(stki[k]->mask >> d & 1) || v < 0) continue;
            if (seen < 0) seen = v; else clash |= seen != v;
        }
        if (clash) { bad |= 1u << d; viol++; }
        else if (seen >= 0 && vals[d] < 0) vals[d] = (signed char)seen;
        if (r->setv[d] >= 0) vals[d] = r->setv[d];
    }
    guesses += r->guess;
    cost += r->cost;
    nodes += 1;
    Edge *e = same(r->lhs, vals, span_i, j);
    if (e) {
        int c = guesses != e->guesses ? guesses - e->guesses : viol != e->viol ? viol - e->viol :
                cost != e->cost ? cost - e->cost : nodes - e->nodes;
        if (c > 0) return;
        if (c == 0) {                           /* a tie: remember it, to ask */
            int diff = e->rule != r || e->nkids != depth || memcmp(e->kids, stk, (size_t)depth * sizeof *stk);
            if (diff && !e->alt_rule) {
                e->alt_rule = r;
                e->alt_n = depth;
                e->alt_kids = palloc((size_t)depth * sizeof *e->kids);
                e->alt_items = palloc((size_t)depth * sizeof *e->items);
                memcpy(e->alt_kids, stk, (size_t)depth * sizeof *e->kids);
                memcpy(e->alt_items, stki, (size_t)depth * sizeof *e->items);
            }
            return;
        }
        e->alt_rule = NULL;
    } else {
        e = palloc(sizeof *e);
        e->cat = r->lhs;
        memcpy(e->vals, vals, sizeof vals);
        e->next = CELL(span_i, j);
        CELL(span_i, j) = e;
    }
    e->guesses = guesses;
    e->viol = viol;
    e->cost = cost;
    e->nodes = nodes;
    e->bad = bad;
    e->concept = concept;
    e->rule = r;
    e->nkids = depth;
    e->kids = palloc((size_t)depth * sizeof *e->kids);
    e->items = palloc((size_t)depth * sizeof *e->items);
    memcpy(e->kids, stk, (size_t)depth * sizeof *e->kids);
    memcpy(e->items, stki, (size_t)depth * sizeof *e->items);
    changed = 1;
}

/* Fills rule items from `ii` on with edges starting at `pos`, to end exactly at `j`. */
static void expand(const Rule *r, int ii, int taken, int pos, int j, int depth,
                   int guesses, int viol, int cost, int nodes)
{
    if (ii == r->nitems) {
        if (pos == j && depth) commit(r, j, depth, guesses, viol, cost, nodes);
        return;
    }
    const Item *it = &r->items[ii];
    int many = it->quant == '*' || it->quant == '+';
    if (pos < j && (!taken || many))
        for (int mid = j; mid > pos; mid--)
            for (Edge *e = CELL(pos, mid); e; e = e->next) {
                if (strcmp(e->cat, it->cat) || (pos == span_i && mid == j && e->rule == r)) continue;
                if (it->concept && (!e->concept || strcmp(e->concept, it->concept))) continue;
                stk[depth] = e;
                stki[depth] = it;
                expand(r, ii, taken + 1, mid, j, depth + 1, guesses + e->guesses, viol + e->viol,
                       cost + e->cost, nodes + e->nodes);
            }
    if (taken || it->quant == '?' || it->quant == '*')
        expand(r, ii + 1, 0, pos, j, depth, guesses, viol, cost, nodes);
}

/* `as`: category to try for unknown words, NULL to leave them unknown. */
static void build(const Lang *l, const Sent *s, const char *as)
{
    cl = l;
    cn = s->n;
    cell = palloc((size_t)(cn + 1) * (size_t)(cn + 1) * sizeof *cell);
    for (int k = 0; k < cn; k++) {
        const Reading *rd = s->tok[k].w ? s->tok[k].w->readings : NULL;
        do {
            const char *cat = rd ? rd->cat : as ? as : UNKNOWN_CAT;
            signed char vals[MAX_DIMS];
            word_vals(l, cat, rd ? rd->feats : NULL, vals);
            Edge *e = same(cat, vals, k, k + 1);
            if (!e || (rd && e->guesses > rd->guess)) {
                if (!e) {                       /* in file order: the first reading is preferred */
                    Edge **tail = &CELL(k, k + 1);
                    while (*tail) tail = &(*tail)->next;
                    *tail = e = palloc(sizeof *e);
                }
                e->cat = cat;
                e->rd = rd;
                e->text = s->tok[k].text;
                e->guesses = rd ? rd->guess : 0;
                e->cost = rd ? rd->cost : 0;
                e->concept = rd && strcmp(rd->concept, "-") ? rd->concept : s->tok[k].text;
                memcpy(e->vals, vals, sizeof vals);
            }
        } while (rd && (rd = rd->next));
    }
    for (int len = 1; len <= cn; len++)
        for (span_i = 0; span_i + len <= cn; span_i++)
            for (int round = 0; round < 8; round++) {   /* unary rules feed each other */
                changed = 0;
                for (const Rule *r = l->rules; r; r = r->next)
                    expand(r, 0, 0, span_i, span_i + len, 0, 0, 0, 0, 0);
                if (!changed) break;
            }
}

static int is_root(const Lang *l, const char *cat)
{
    if (!l->roots) return 1;
    for (const Rule *r = l->roots; r; r = r->next)
        if (!strcmp(r->lhs, cat)) return 1;
    return 0;
}

/* Best edge over a span: a whole sentence if there is one, then the
 * cheapest. Among fragments the most structured wins, among sentences the
 * smallest. */
static Edge *best_edge(const Lang *l, int i, int j, int roots_only)
{
    Edge *b = NULL;
    for (Edge *e = CELL(i, j); e; e = e->next) {
        int re = l->roots && is_root(l, e->cat), rb = b && l->roots && is_root(l, b->cat);
        if (roots_only && !is_root(l, e->cat)) continue;
        int c = !b ? -1 : re != rb ? rb - re : e->guesses != b->guesses ? e->guesses - b->guesses :
                e->viol != b->viol ? e->viol - b->viol : e->cost != b->cost ? e->cost - b->cost :
                roots_only ? e->nodes - b->nodes : b->nodes - e->nodes;
        if (c < 0) b = e;
    }
    return b;
}

/* Chooses the analysis: one root edge over everything, or else the cover
 * with the fewest fragments. Returns the number of fragments. */
static int choose(const Lang *l, Edge **top, int *full)
{
    static int cost[MAX_LEAVES + 1], gs[MAX_LEAVES + 1], from[MAX_LEAVES + 1];
    static Edge *via[MAX_LEAVES + 1];
    Edge *e = best_edge(l, 0, cn, 1);
    *full = e != NULL;
    if (e) { top[0] = e; return 1; }
    cost[0] = gs[0] = 0;
    for (int j = 1; j <= cn; j++) {
        cost[j] = -1;
        for (int i = 0; i < j; i++) {
            if (cost[i] < 0 || !(e = best_edge(l, i, j, 0))) continue;
            int c = cost[i] + 1, g = gs[i] + e->guesses * 1000 + e->viol;
            if (cost[j] < 0 || c < cost[j] || (c == cost[j] && g < gs[j])) {
                cost[j] = c; gs[j] = g; from[j] = i; via[j] = e;
            }
        }
    }
    int n = cost[cn];
    for (int j = cn, k = n; j > 0; j = from[j]) top[--k] = via[j];
    return n;
}

/* ---- output ---- */

static const Edge *head_of(const Edge *e)
{
    for (int k = 0; k < e->nkids; k++)
        if (e->items[k]->head) return e->kids[k];
    return NULL;
}

static void print_tree(FILE *o, const Edge *e, const char *role, int depth, int is_head)
{
    fprintf(o, "%*s", depth * 2 + 2, "");
    if (is_head) fputs("* ", o);
    else if (role) fprintf(o, "%s: ", role);
    fprintf(o, "%s%s", e->cat, (e->rd && e->rd->guess) || (e->rule && e->rule->guess) ? "?" : "");
    if (!e->nkids) {
        fprintf(o, " \"%s\"", e->text);
        if (e->rd && strcmp(e->rd->concept, "-")) fprintf(o, " = %s", e->rd->concept);
        char fb[256];
        if (e->rd && shown(e->rd->feats, fb, sizeof fb)) fprintf(o, " [%s]", fb);
        if (e->rd && strcmp(e->rd->origin, HAND)) fprintf(o, " <%s>", e->rd->origin);
    }
    fputc('\n', o);
    const Edge *h = head_of(e);
    for (int k = 0; k < e->nkids; k++)
        print_tree(o, e->kids[k], e->items[k]->role, depth + 1, e->kids[k] == h);
}

static void print_meaning(FILE *o, const Edge *e);

static void print_args(FILE *o, const Edge *e, int *first)
{
    const Edge *h = head_of(e);
    for (int k = 0; k < e->nkids; k++) {
        if (e->kids[k] == h) print_args(o, h, first);
        else if (e->items[k]->role) {
            fputs(*first ? "(" : ", ", o);
            *first = 0;
            fprintf(o, "%s: ", e->items[k]->role);
            print_meaning(o, e->kids[k]);
        }
    }
}

/* concept[features](role: ..., ...) following the chain of heads;
 * "?word" is an unknown word, "word?" a hypothesis. */
static void print_meaning(FILE *o, const Edge *e)
{
    const Edge *h = e;
    while (h && h->nkids) h = head_of(h);
    if (!h) fputs(e->cat, o);
    else if (!h->rd) fprintf(o, "?%s", h->text);
    else {
        fputs(strcmp(h->rd->concept, "-") ? h->rd->concept : h->text, o);
        if (h->rd->guess) fputc('?', o);
        char fb[256];
        if (shown(h->rd->feats, fb, sizeof fb)) fprintf(o, "[%s]", fb);
    }
    int first = 1;
    print_args(o, e, &first);
    if (!first) fputc(')', o);
}

/* ---- the meaning as a tree, for whoever has to answer ---- */

static void surface(const Edge *e, FILE *o, int *first)
{
    if (!e->nkids) { fprintf(o, "%s%s", *first || cl->segment ? "" : " ", e->text); *first = 0; }
    for (int k = 0; k < e->nkids; k++) surface(e->kids[k], o, first);
}

static void free_mean(Mean *m)
{
    if (!m) return;
    for (int k = 0; k < m->nkids; k++) free_mean(m->kid[k]);
    free(m->label); free(m->role); free(m->text); free(m->feats); free(m->cat); free(m->kid); free(m);
}

static Mean *mean_of(const Edge *e, const char *role);

static void mean_args(const Edge *e, Mean *m)
{
    const Edge *h = head_of(e);
    for (int k = 0; k < e->nkids; k++) {
        if (e->kids[k] == h) mean_args(h, m);
        else if (e->items[k]->role) {
            m->kid = realloc(m->kid, (size_t)(m->nkids + 1) * sizeof *m->kid);
            m->kid[m->nkids++] = mean_of(e->kids[k], e->items[k]->role);
        }
    }
}

static Mean *mean_of(const Edge *e, const char *role)
{
    Mean *m = calloc(1, sizeof *m);
    const Edge *h = e;
    size_t len = 0;
    int first = 1;
    while (h && h->nkids) h = head_of(h);
    m->label = strdup(!h ? e->cat : h->rd && strcmp(h->rd->concept, "-") ? h->rd->concept : h->text);
    m->role = role ? strdup(role) : NULL;
    m->feats = h && h->rd && h->rd->feats ? strdup(h->rd->feats) : NULL;
    m->cat = strdup(h ? h->cat : e->cat);
    FILE *o = open_memstream(&m->text, &len);
    surface(e, o, &first);
    fclose(o);
    mean_args(e, m);
    return m;
}

static char *meaning_str(const Edge *e)
{
    char *buf = NULL;
    size_t len = 0;
    FILE *m = open_memstream(&buf, &len);
    print_meaning(m, e);
    fclose(m);
    return buf;
}

/* Every tie inside the chosen analysis is tried the other way: if the
 * meaning changes, it is a reading gramma cannot choose alone. */
static void alternatives(Edge *top, Edge *e, Decoded *d, int settled)
{
    if (e->alt_rule && d->nalt < 3 && !(settled && e->alt_rule == e->rule)) {
        Edge keep = *e;
        e->rule = keep.alt_rule; e->nkids = keep.alt_n; e->kids = keep.alt_kids; e->items = keep.alt_items;
        char *m = meaning_str(top);
        e->rule = keep.rule; e->nkids = keep.nkids; e->kids = keep.kids; e->items = keep.items;
        int seen = !strcmp(m, d->meaning);
        for (int i = 0; i < d->nalt; i++) seen |= !strcmp(m, d->alt[i].meaning);
        if (!seen) {
            snprintf(d->alt[d->nalt].meaning, sizeof d->alt[0].meaning, "%s", m);
            d->alt[d->nalt].rule = keep.alt_rule->src;
            d->alt[d->nalt].cost = keep.alt_rule->cost;
            d->alt[d->nalt].over = keep.rule->src;
            d->alt[d->nalt].over_cost = keep.rule->cost;
            snprintf(d->alt[d->nalt].head, sizeof d->alt[0].head, "%s", e->concept ? e->concept : "");
            d->nalt++;
        }
        free(m);
    }
    for (int k = 0; k < e->nkids; k++) alternatives(top, e->kids[k], d, settled);
}

/* A confirmed sentence is its own preference: if it has several readings
 * at the same cost, the one that was confirmed is the one it has. */
static void swap_alt(Edge *e)
{
    Edge k = *e;
    e->rule = k.alt_rule; e->nkids = k.alt_n; e->kids = k.alt_kids; e->items = k.alt_items;
    e->alt_rule = k.rule; e->alt_n = k.nkids; e->alt_kids = k.kids; e->alt_items = k.items;
}

static int settle(Edge *top, Edge *e, const char *expect)
{
    if (e->alt_rule) {
        swap_alt(e);
        char *m = meaning_str(top);
        int ok = !strcmp(m, expect);
        free(m);
        if (ok) return 1;
        swap_alt(e);
    }
    for (int k = 0; k < e->nkids; k++)
        if (settle(top, e->kids[k], expect)) return 1;
    return 0;
}

/* ---- analogy: a sentence shaped like a confirmed one is read the same way ---- */

static void shape(const Edge *e, FILE *o)
{
    const char *kind = !e->nkids && e->rd && strcmp(e->rd->concept, "-") ? kind_of(e->rd->concept) : NULL;
    fputs(e->cat, o);
    if (kind) fprintf(o, "/%s", kind);      /* a dog is like a cat, not like a girl */
    for (int k = 0; k < e->nkids; k++) {
        fputc(k ? ' ' : '(', o);
        if (e->items[k]->role) fprintf(o, "%s:", e->items[k]->role);
        shape(e->kids[k], o);
    }
    if (e->nkids) fputc(')', o);
}

static char *shape_str(const Edge *e)
{
    char *buf = NULL;
    size_t len = 0;
    FILE *o = open_memstream(&buf, &len);
    shape(e, o);
    fclose(o);
    return buf;
}

static struct { const Lang *l; char *shape; const char *sentence; } *shapes;
static int nshapes, shapes_gen = -1;

static const char *shaped_like(const Lang *l, const Edge *e)
{
    char *sh = shape_str(e);
    const char *like = NULL;
    for (int i = 0; i < nshapes && !like; i++)
        if (shapes[i].l == l && !strcmp(shapes[i].shape, sh)) like = shapes[i].sentence;
    free(sh);
    return like;
}

/* Only ties inside one rule: where two rules compete, a rule can be taught. */
static int has_tie(const Edge *e)
{
    if (e->alt_rule == e->rule) return 1;
    for (int k = 0; k < e->nkids; k++) if (has_tie(e->kids[k])) return 1;
    return 0;
}

static const char *settle_like(const Lang *l, Edge *top, Edge *e)
{
    const char *like;
    if (e->alt_rule == e->rule) {
        swap_alt(e);
        if ((like = shaped_like(l, top))) return like;
        swap_alt(e);
    }
    for (int k = 0; k < e->nkids; k++)
        if ((like = settle_like(l, top, e->kids[k]))) return like;
    return NULL;
}

static const Test *confirmed(const Lang *l, const char *text)
{
    static char norm[MAX_LINE + 1];
    text += strspn(text, " \t");
    size_t n = strlen(text);
    while (n && strchr(" \t", text[n - 1])) n--;
    for (const Test *t = l->tests; t; t = t->next) {
        if (t->snap || strlen(t->sentence) > MAX_LINE) continue;
        normalize(t->sentence, norm);
        if (strlen(norm) == n && !strncmp(norm, text, n)) return t;
    }
    return NULL;
}

/* The shapes of the confirmed sentences, taken again whenever the knowledge changes. */
static void learn_shapes(void)
{
    static Sent s;
    static Edge *top[MAX_LEAVES];
    static char norm[MAX_LINE + 1];
    if (shapes_gen == know_gen) return;
    shapes_gen = know_gen;
    for (int i = 0; i < nshapes; i++) free(shapes[i].shape);
    nshapes = 0;
    for (const Lang *l = langs; l; l = l->next)
        for (const Test *t = l->tests; t; t = t->next) {
            int full;
            if (t->snap || strlen(t->sentence) > MAX_LINE) continue;
            normalize(t->sentence, norm);
            pool_used = 0;
            tokenize(&s, l, norm);
            if (!s.n || s.over) continue;
            build(l, &s, NULL);
            choose(l, top, &full);
            if (!full) continue;
            char *m = meaning_str(top[0]);
            if (strcmp(m, t->expect)) settle(top[0], top[0], t->expect);
            free(m);
            shapes = realloc(shapes, (size_t)(nshapes + 1) * sizeof *shapes);
            shapes[nshapes].l = l;
            shapes[nshapes].sentence = t->sentence;
            shapes[nshapes++].shape = shape_str(top[0]);
        }
}

/* ---- holes: what is missing, said precisely enough to be a question ---- */

static void say(char *buf, size_t n, const char *fmt, ...)
{
    size_t used = strlen(buf);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf + used, n - used, fmt, ap);
    va_end(ap);
}

static const Edge *leaves[MAX_LEAVES];
static int nleaves;

static const char *head_text(const Edge *e)
{
    while (e->nkids) { const Edge *h = head_of(e); e = h ? h : e->kids[0]; }
    return e->text;
}

static void ask(char *buf, size_t n, const char *src)   /* each question once */
{
    char line[1100];
    snprintf(line, sizeof line, "? confirm %s\n", src);
    if (!strstr(buf, line)) say(buf, n, "%s", line);
}

static void collect(const Edge *e, char *confirm, size_t n)
{
    if (e->rule && e->rule->guess) ask(confirm, n, e->rule->src);
    if (!e->nkids) {
        leaves[nleaves++] = e;
        if (e->rd && e->rd->guess) ask(confirm, n, e->rd->src);
    }
    for (int d = 0; d < cl->ndims; d++) {       /* the parts that should agree and do not */
        if (!(e->bad >> d & 1)) continue;
        say(confirm, n, "? agree %s", cl->dims[d].name);
        for (int k = 0; k < e->nkids; k++)
            if ((e->items[k]->mask >> d & 1) && e->kids[k]->vals[d] >= 0)
                say(confirm, n, " %s[%s]", head_text(e->kids[k]), cl->dims[d].vals[e->kids[k]->vals[d]]);
        say(confirm, n, "\n");
    }
    for (int k = 0; k < e->nkids; k++) collect(e->kids[k], confirm, n);
}

static const char *leaf_desc(const Edge *e, const char *edge, char *buf, size_t n)
{
    if (!e) return edge;
    char fb[100];
    if (e->rd && shown(e->rd->feats, fb, sizeof fb)) snprintf(buf, n, "%.40s[%s]", e->cat, fb);
    else snprintf(buf, n, "%s", e->cat);
    return buf;
}

static int by_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* With one unknown word: which known categories, given to it, make a whole sentence? */
static int try_fits(const Lang *l, const char *text, char *fit, size_t fitsz)
{
    static Sent s;
    const char *cats[256];
    int ncats = 0, nfits = 0;
    for (size_t b = 0; b < NBUCKETS; b++)
        for (const Word *w = l->buckets[b]; w; w = w->next)
            for (const Reading *r = w->readings; r; r = r->next) {
                int i = 0;
                while (i < ncats && strcmp(cats[i], r->cat)) i++;
                if (i == ncats && ncats < 256 && !r->guess) cats[ncats++] = r->cat;
            }
    qsort(cats, (size_t)ncats, sizeof *cats, by_str);
    fit[0] = 0;
    for (int c = 0; c < ncats; c++) {
        pool_used = 0;
        tokenize(&s, l, text);
        build(l, &s, cats[c]);
        if (!best_edge(l, 0, cn, 1)) continue;
        say(fit, fitsz, "%s%s", nfits++ ? "," : "", cats[c]);
    }
    return nfits;
}

int decode(const char *sentence, const Lang *forced, FILE *out, Decoded *d)
{
    static Sent s;
    static Edge *top[MAX_LEAVES];
    static char text[MAX_LINE + 1];
    static Decoded local;
    static Mean *mean;
    const Lang *best = forced;

    if (!d) d = &local;
    memset(d, 0, sizeof *d);
    d->status = -1;
    free_mean(mean);
    mean = NULL;
    learn_shapes();
    if (strlen(sentence) > MAX_LINE) { if (out) fputs("? sentence too long\n", out); return -1; }
    normalize(sentence, text);

    /* The language is the one whose lexicon explains most of the sentence. */
    if (!best) {
        int bk = 0, bn = 1;
        for (const Lang *l = langs; l; l = l->next) {
            pool_used = 0;
            tokenize(&s, l, text);
            if (s.known && (s.known * bn > bk * s.n || (s.known * bn == bk * s.n && s.known > bk))) {
                best = l; bk = s.known; bn = s.n;
            }
        }
        if (!best) { if (out) fputs("? no loaded language knows any of these words\n", out); return -1; }
    }
    pool_used = 0;
    tokenize(&s, best, text);
    if (!s.n) return -1;
    d->lang = best;
    if (s.over) {                           /* too long for one analysis: the caller splits it */
        d->toolong = 1;
        for (int i = s.n - 1; i > 0 && !d->cut; i--)        /* at the last word the language allows */
            for (const Reading *r = s.tok[i].w ? s.tok[i].w->readings : NULL; r && !d->cut; r = r->next)
                for (int b = 0; b < best->nbrk && b < 8; b++)
                    if (!strcmp(r->cat, best->brk[b])) {
                        d->cut = (size_t)(s.tok[i].at - text);
                        d->cut_end = d->cut + strlen(s.tok[i].text);
                    }
        return -1;
    }
    if (out) fprintf(out, "lang: %s (%d/%d words known)\n", best->name, s.known, s.n);

    int full;
    build(best, &s, NULL);
    int n = choose(best, top, &full);
    d->status = full;
    const Test *ct = full ? confirmed(best, text) : NULL;
    const char *like = NULL;
    if (ct) {
        char *m = meaning_str(top[0]);
        if (strcmp(m, ct->expect)) settle(top[0], top[0], ct->expect);
        free(m);
    } else if (full && has_tie(top[0]) && !(like = shaped_like(best, top[0])) &&
               (like = settle_like(best, top[0], top[0])))
        snprintf(d->notes, sizeof d->notes, "& like: %s\n", like);

    char *buf = NULL, words[1024] = "", rest[2048] = "";
    size_t len = 0;
    FILE *m = open_memstream(&buf, &len);
    nleaves = 0;
    for (int i = 0; i < n; i++) {
        if (out) print_tree(out, top[i], NULL, 0, 0);
        if (i) fputs(" | ", m);
        print_meaning(m, top[i]);
        d->guessed += top[i]->guesses;
        d->doubts += top[i]->viol;
        collect(top[i], rest, sizeof rest);
    }
    fclose(m);
    snprintf(d->meaning, sizeof d->meaning, "%s", buf);
    free(buf);

    for (int i = 0; i < nleaves; i++) {
        char lb[160], rb[160];
        if (leaves[i]->rd) continue;
        if (!d->nunknown++) snprintf(d->unknown, sizeof d->unknown, "%s", leaves[i]->text);
        say(words, sizeof words, "? word %s left=%s right=%s\n", leaves[i]->text,
            leaf_desc(i ? leaves[i - 1] : NULL, "^", lb, sizeof lb),
            leaf_desc(i + 1 < nleaves ? leaves[i + 1] : NULL, "$", rb, sizeof rb));
    }
    if (full) {
        d->mean = mean = mean_of(top[0], NULL);
        if (!ct || strcmp(d->meaning, ct->expect)) alternatives(top[0], top[0], d, like != NULL);
        for (int i = 0; i < d->nalt; i++) say(rest, sizeof rest, "? choose %s\n", d->alt[i].meaning);
    }
    if (!d->nunknown && !full) {            /* every word known, yet the pieces make no sentence */
        say(rest, sizeof rest, "? rule");
        for (int i = 0; i < n; i++) say(rest, sizeof rest, " %s", top[i]->cat);
        say(rest, sizeof rest, "\n");
    }
    if (d->nunknown == 1 && (d->nfits = try_fits(best, text, d->fit, sizeof d->fit))) {
        words[strcspn(words, "\n")] = 0;
        say(words, sizeof words, " fits=%s\n", d->fit);
    }
    snprintf(d->holes, sizeof d->holes, "%s%s", words, rest);

    /* '=' a whole sentence, '~' only fragments */
    if (out) fprintf(out, "%s %s\n%s%s", full ? "=" : "~", d->meaning, d->notes, d->holes);
    return d->status;
}
