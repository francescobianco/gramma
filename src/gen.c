/* Generation: the lexicon and the rules used backwards, from a meaning to
 * words. The same knowledge that decodes a language lets gramma speak it,
 * so a meaning decoded from one language can be said in another. */
#define _POSIX_C_SOURCE 200809L
#include "gramma.h"
#include <stdlib.h>
#include <string.h>

#define MAX_KIDS 32
#define MAX_DEPTH 12

static char missing[256];           /* the first thing it found no word for */
static char coined[256];            /* the first word it had to make up */

const char *gen_note(void) { return coined[0] ? coined : NULL; }

static int size(const Mean *m)
{
    int n = 1;
    for (int k = 0; k < m->nkids; k++) n += size(m->kid[k]);
    return n;
}

static int common(const char *a, const char *b)     /* feature names two words share */
{
    int n = 0;
    for (const char *p = a; p && *p; ) {
        size_t len = strcspn(p, ",");
        for (const char *q = b; q && *q; ) {
            size_t ql = strcspn(q, ",");
            n += ql == len && !strncmp(p, q, len);
            q += ql + (q[ql] == ',');
        }
        p += len + (p[len] == ',');
    }
    return n;
}

/* The word of category `cat` that means `label`; with no label, any word of
 * the category (a particle, a conjunction). Agreement first, then the form
 * whose features are closest to the ones the meaning came with. */
static const char *word_for(const Lang *l, const char *cat, const char *label, const char *feats,
                            const signed char *want, signed char *vals)
{
    const Word *best = NULL;
    int bs = -(1 << 30);
    signed char own[MAX_DIMS];
    feat_vals(l, feats, own);        /* what the meaning itself says: first person, plural... */
    for (const Word *w = l->first; w; w = w->seq)
        for (const Reading *r = w->readings; r; r = r->next) {
            signed char v[MAX_DIMS];
            int sc = 0;
            if (r->guess || strcmp(r->cat, cat)) continue;
            if (label && strcmp(strcmp(r->concept, "-") ? r->concept : w->form, label)) continue;
            word_vals(l, cat, r->feats, v);
            for (int d = 0; d < l->ndims; d++) {
                int need = want && want[d] >= 0 ? want[d] : own[d];
                if (need >= 0 && v[d] >= 0) sc += need == v[d] ? 10 : -100;
            }
            sc = (sc + common(r->feats, feats)) * 100 - r->cost * 10;
            for (const char *p = r->feats; !label && p && *p; p++) sc -= *p == ',';   /* the plainest one */
            if (sc > bs) { bs = sc; best = w; memcpy(vals, v, MAX_DIMS); }
        }
    return best ? best->form : NULL;
}

/* A concept made by an affix ("eat+again") is said the same way: the word
 * for the base, plus the affix this language uses for that tag. */
static char *derived_for(const Lang *l, const char *cat, const char *label, const char *feats,
                         const signed char *want, signed char *vals)
{
    const char *plus = label ? strrchr(label, '+') : NULL;
    if (!plus) return NULL;
    for (const Deriv *dv = l->derivs; dv; dv = dv->next) {
        char base[256], *bw = NULL;
        if (!dv->tag || strcmp(dv->tag, plus + 1) || strcmp(dv->to, cat)) continue;
        snprintf(base, sizeof base, "%.*s", (int)(plus - label), label);
        const char *w = word_for(l, dv->from, base, dv->need ? dv->need : feats, want, vals);
        if (!w && !(bw = derived_for(l, dv->from, base, feats, want, vals))) continue;
        char *out = malloc(strlen(w ? w : bw) + strlen(dv->affix) + 1);
        sprintf(out, "%s%s", dv->prefix ? dv->affix : w ? w : bw, dv->prefix ? w ? w : bw : dv->affix);
        free(bw);
        if (!coined[0]) snprintf(coined, sizeof coined, "? coined %s for %s in %s", out, label, l->name);
        return out;
    }
    return NULL;
}

static void add(char **out, const char *piece, const Lang *l)
{
    size_t a = *out ? strlen(*out) : 0, b = strlen(piece);
    *out = realloc(*out, a + b + 2);
    if (a && b && !l->segment) (*out)[a++] = ' ';
    memcpy(*out + a, piece, b + 1);
}

/* Says `label` with its `kids` as a phrase of category `cat`. Returns the
 * words (to free) or NULL; *dropped counts the parts of the meaning this
 * language had no place for. */
static char *gen(const Lang *l, const char *cat, const char *label, const char *feats,
                 const Mean *const *kids, int nk, const signed char *want, int depth,
                 int *dropped, signed char *vals)
{
    char *best = NULL;
    int bestd = 1 << 30, bestc = 0;
    signed char v[MAX_DIMS];

    const char *w = word_for(l, cat, label, feats, want, v);
    if (w) best = strdup(w); else best = derived_for(l, cat, label, feats, want, v);
    if (best) {
        bestd = 0;
        for (int k = 0; k < nk; k++) bestd += size(kids[k]);
        memcpy(vals, v, MAX_DIMS);
    }

    for (const Rule *r = l->rules; r && depth < MAX_DEPTH && nk <= MAX_KIDS; r = r->next) {
        const Mean *rest[MAX_KIDS];
        signed char none[MAX_DIMS], hv[MAX_DIMS], kv[MAX_DIMS], hw[MAX_DIMS];
        char *part[MAX_ITEMS] = { 0 }, *line = NULL;
        int item_of[MAX_KIDS], nrest = 0, hi = -1, d = 0, ok = 1, used = 0;

        if (r->guess || strcmp(r->lhs, cat)) continue;
        memset(none, -1, sizeof none);
        memset(hv, -1, sizeof hv);
        /* what the rule itself decides ("=p") is not asked of the head */
        for (int x = 0; x < MAX_DIMS; x++) hw[x] = want && r->setv[x] < 0 ? want[x] : -1;
        for (int i = 0; i < r->nitems && hi < 0; i++) if (r->items[i].head) hi = i;
        if (hi >= 0 && r->items[hi].concept && (!label || strcmp(r->items[hi].concept, label))) continue;

        /* which part of the meaning goes to which item: by role, if it can be said there */
        for (int k = 0; k < nk; k++) {
            item_of[k] = -1;
            for (int i = 0; i < r->nitems && item_of[k] < 0; i++) {
                const Item *it = &r->items[i];
                int taken = 0, dd;
                if (i == hi || !it->role || strcmp(it->role, kids[k]->role)) continue;
                for (int j = 0; j < k; j++) taken |= item_of[j] == i;
                if (taken && it->quant != '*' && it->quant != '+') continue;
                char *t = gen(l, it->cat, kids[k]->label, kids[k]->feats,
                              (const Mean *const *)kids[k]->kid, kids[k]->nkids, none, depth + 1, &dd, kv);
                if (t) {
                    item_of[k] = i;
                    used++;
                    /* what this part is (a plural subject) the head must agree with */
                    for (int x = 0; hi >= 0 && x < MAX_DIMS; x++)
                        if ((it->mask >> x & 1) && (r->items[hi].mask >> x & 1) && hw[x] < 0) hw[x] = kv[x];
                }
                free(t);
            }
            if (item_of[k] < 0) rest[nrest++] = kids[k];
        }
        if (hi >= 0 && !strcmp(r->items[hi].cat, cat) && !used) continue;   /* would go round in circles */

        /* the head carries the label, and whatever found no place here */
        if (hi >= 0) {
            int dd;
            part[hi] = gen(l, r->items[hi].cat, label, feats, rest, nrest, hw, depth + 1, &dd, hv);
            if (!part[hi]) continue;
            d += dd;
        } else for (int k = 0; k < nrest; k++) d += size(rest[k]);

        for (int i = 0; i < r->nitems && ok; i++) {
            const Item *it = &r->items[i];
            signed char wv[MAX_DIMS];
            int filled = i == hi;
            if (i == hi) continue;
            for (int x = 0; x < MAX_DIMS; x++)      /* agree with the head where the rule says so */
                wv[x] = hi >= 0 && (it->mask >> x & 1) && (r->items[hi].mask >> x & 1) ? hv[x] : -1;
            for (int k = 0; k < nk; k++) {
                int dd;
                if (item_of[k] != i) continue;
                char *t = gen(l, it->cat, kids[k]->label, kids[k]->feats,
                              (const Mean *const *)kids[k]->kid, kids[k]->nkids, wv, depth + 1, &dd, kv);
                if (!t) { ok = 0; break; }
                add(&part[i], t, l);
                free(t);
                d += dd;
                filled = 1;
            }
            if (!filled && (it->quant == 0 || it->quant == '+')) {
                const char *fw = NULL;
                if (!it->role) fw = word_for(l, it->cat, NULL, NULL, wv, kv);
                int named = 0;      /* named but unsayable is a missing word, not an implied one */
                for (int k = 0; k < nk; k++) named |= it->role && !strcmp(kids[k]->role, it->role);
                for (int x = 0; it->role && !named && x < l->nimp && !fw; x++) {
                    /* nobody is named for a role the language wants: the one the head implies */
                    signed char iv[MAX_DIMS];
                    char never[140];
                    if (strcmp(l->imp_role[x], it->role)) continue;
                    snprintf(never, sizeof never, "(-%.128s)", it->role);
                    if (feats && strstr(feats, never)) {    /* nobody at all: the pronoun the language keeps for that */
                        memset(iv, -1, sizeof iv);
                        for (int y = 0; y < l->nempty && !fw; y++)
                            if (!strcmp(l->empty_role[y], it->role)) fw = word_for(l, l->imp_cat[x], l->empty_con[y], NULL, iv, kv);
                        break;
                    }
                    feat_vals(l, feats, iv);
                    for (int y = 0; y < MAX_DIMS; y++) if (!(it->mask >> y & 1)) iv[y] = -1;
                    fw = word_for(l, l->imp_cat[x], NULL, NULL, iv, kv);
                }
                if (fw) part[i] = strdup(fw); else ok = 0;      /* a word the rule needs: a particle, a conjunction */
            }
        }
        for (int i = 0; i < r->nitems; i++) {
            if (ok && part[i]) add(&line, part[i], l);
            free(part[i]);
        }
        if (ok && line && (d < bestd || (d == bestd && best && r->cost < bestc))) {
            free(best);
            best = line;
            bestd = d;
            bestc = r->cost;
            memcpy(vals, hv, MAX_DIMS);
            for (int x = 0; x < MAX_DIMS; x++) if (r->setv[x] >= 0) vals[x] = r->setv[x];
        } else free(line);
    }
    *dropped = bestd;
    return best;
}

/* The first concept of the meaning the language has no word for at all. */
static void find_missing(const Lang *l, const Mean *m)
{
    int found = 0;
    for (const Word *w = l->first; w && !found; w = w->seq)
        for (const Reading *r = w->readings; r && !found; r = r->next)
            found = !r->guess && !strcmp(strcmp(r->concept, "-") ? r->concept : w->form, m->label);
    if (!found && !missing[0]) snprintf(missing, sizeof missing, "? word for %s in %s", m->label, l->name);
    for (int k = 0; k < m->nkids; k++) find_missing(l, m->kid[k]);
}

/* A word changes before certain sounds ("s" lines): a apple -> an apple. */
static char *sandhi(const Lang *l, char *text)
{
    char *out = NULL;
    if (!l->sandhi || l->segment) return text;
    for (char *p = text; *p; ) {
        size_t n = strcspn(p, " ");
        const char *next = p[n] ? p + n + 1 : "", *say = NULL;
        size_t longest = 0;             /* the longest start wins: "uni" over a vowel */
        for (const Sandhi *sa = l->sandhi; sa; sa = sa->next) {
            if (strlen(sa->word) != n || strncmp(sa->word, p, n)) continue;
            for (const char *st = sa->starts; *st; ) {
                size_t sn = strcspn(st, "|");
                size_t pn = sn && st[sn - 1] == '$' ? sn - 1 : sn;      /* "$": the word ends here */
                if (sn > longest && pn && !strncmp(next, st, pn) && (pn == sn || !next[pn] || next[pn] == ' ')) { say = sa->repl; longest = sn; }
                st += sn + (st[sn] == '|');
            }
        }
        char save = p[n];
        p[n] = 0;
        add(&out, say ? say : p, l);
        p[n] = save;
        p += n + (save != 0);
    }
    free(text);
    return out ? out : strdup("");
}

/* No space before closing punctuation, none after an elided article. */
static void tidy(char *s)
{
    char *o = s;
    for (char *p = s; *p; p++) {
        if (*p == ' ' && (strchr("?!.,;:", p[1]) || (p > s && p[-1] == '\''))) continue;
        *o++ = *p;
    }
    *o = 0;
}

int generate(const Lang *l, const Mean *m, char *out, size_t n)
{
    signed char none[MAX_DIMS], vals[MAX_DIMS];
    char *best = NULL;
    int bestd = 1 << 30;
    memset(none, -1, sizeof none);
    missing[0] = coined[0] = 0;

    /* as a whole sentence if the language has roots, else as any phrase that fits */
    for (int pass = 0; pass < 2 && !best; pass++)
        for (const Rule *r = pass ? l->rules : l->roots; r; r = r->next) {
            int d;
            char *t = gen(l, r->lhs, m->label, m->feats, (const Mean *const *)m->kid, m->nkids, none, 0, &d, vals);
            if (t && d < bestd) { free(best); best = t; bestd = d; } else free(t);
        }
    if (!best) {
        find_missing(l, m);
        if (missing[0]) snprintf(out, n, "%s", missing);
        else snprintf(out, n, "? rule to say it in %s", l->name);
        return -1;
    }
    best = sandhi(l, best);
    tidy(best);
    snprintf(out, n, "%s", best);
    free(best);
    return bestd;
}
