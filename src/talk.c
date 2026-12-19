/* The chatbot: it remembers what it understood, draws what follows from it,
 * and answers. Concepts are language-neutral, so what was said in one
 * language answers a question asked in another, in the language of the
 * question. */
#define _POSIX_C_SOURCE 200809L
#include "gramma.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef struct { Mean *mean; char *lang, *who; int id, from, from2, maybe, back; } Known;   /* maybe: 1 supposed, 2 likely; back: how many others said so too */
static Known *facts;
static int nfacts, next_id = 1;

/* ---- meanings ---- */

static Mean *node(const char *label, size_t n, const char *role)
{
    Mean *m = calloc(1, sizeof *m);
    m->label = malloc(n + 1);
    memcpy(m->label, label, n);
    m->label[n] = 0;
    m->role = role ? strdup(role) : NULL;
    m->text = strdup("");
    return m;
}

static void drop(Mean *m)
{
    if (!m) return;
    for (int k = 0; k < m->nkids; k++) drop(m->kid[k]);
    free(m->label); free(m->role); free(m->text); free(m->feats); free(m->cat); free(m->kid); free(m);
}

void mean_free(Mean *m) { drop(m); }

static Mean *copy(const Mean *m, const char *role)
{
    Mean *c = node(m->label, strlen(m->label), role ? role : m->role);
    free(c->text);
    c->text = strdup(m->text);
    c->feats = m->feats ? strdup(m->feats) : NULL;
    c->cat = m->cat ? strdup(m->cat) : NULL;
    c->kid = calloc((size_t)m->nkids + 1, sizeof *c->kid);
    for (c->nkids = 0; c->nkids < m->nkids; c->nkids++) c->kid[c->nkids] = copy(m->kid[c->nkids], NULL);
    return c;
}

static Mean *parse(const char **p, const char *role)
{
    while (isspace((unsigned char)**p)) (*p)++;
    size_t n = strcspn(*p, "[(),: \t");
    if (!n) return NULL;
    Mean *m = node(*p, n, role);
    *p += n;
    if (**p == '[') { *p += strcspn(*p, "]"); if (**p) (*p)++; }    /* features do not count here */
    while (isspace((unsigned char)**p)) (*p)++;
    if (**p != '(') return m;
    do {
        char r[128];
        (*p)++;
        while (isspace((unsigned char)**p)) (*p)++;
        size_t rn = strcspn(*p, ":,() \t");
        if (!rn || rn >= sizeof r || (*p)[rn] != ':') { drop(m); return NULL; }
        memcpy(r, *p, rn);
        r[rn] = 0;
        *p += rn + 1;
        Mean *k = parse(p, r);
        if (!k) { drop(m); return NULL; }
        m->kid = realloc(m->kid, (size_t)(m->nkids + 1) * sizeof *m->kid);
        m->kid[m->nkids++] = k;
        while (isspace((unsigned char)**p)) (*p)++;
    } while (**p == ',');
    if (**p != ')') { drop(m); return NULL; }
    (*p)++;
    return m;
}

Mean *mean_parse(const char *s)
{
    Mean *m = parse(&s, NULL);
    while (m && isspace((unsigned char)*s)) s++;
    if (m && *s) { drop(m); return NULL; }
    return m;
}

static int is_wh(const Lang *l, const char *label)
{
    for (int i = 0; i < l->nwh && i < 8; i++)
        if (!strcmp(l->wh[i], label)) return 1;
    return 0;
}

static const Mean *part(const Mean *m, const char *role)
{
    for (int k = 0; role && k < m->nkids; k++)
        if (!strcmp(m->kid[k]->role, role)) return m->kid[k];
    return NULL;
}

static int asks(const Lang *l, const Mean *m)
{
    if (is_wh(l, m->label)) return 1;
    for (int k = 0; k < m->nkids; k++)
        if (asks(l, m->kid[k])) return 1;
    return 0;
}

/* Does the fact say what the question asks? What stands in the place of a
 * @wh concept is the answer. A fact may say more than the question, and may
 * be about something narrower ("i cat animal": a cat answers for an animal). */
static int match(const Lang *l, const Mean *q, const Mean *f, const Mean **answer)
{
    if (is_wh(l, q->label)) { *answer = f; return 1; }
    if (!is_a(f->label, q->label)) return 0;
    for (int k = 0; k < q->nkids; k++) {
        const Mean *qk = q->kid[k];
        int found = 0;
        if ((l->ask && !strcmp(qk->role, l->ask)) || (l->neg && !strcmp(qk->role, l->neg))) continue;
        for (int j = 0; j < f->nkids && !found; j++)
            found = !strcmp(f->kid[j]->role, qk->role) && match(l, qk, f->kid[j], answer);
        if (!found) return 0;
    }
    return 1;
}

static int same(const Lang *l, const Mean *a, const Mean *b)
{
    const Mean *x = NULL;
    return match(l, a, b, &x) && match(l, b, a, &x);
}

/* ---- memory ---- */

static void forget_at(int i)        /* with everything that was drawn from it */
{
    int id = facts[i].id;
    drop(facts[i].mean); free(facts[i].lang); free(facts[i].who);
    memmove(facts + i, facts + i + 1, (size_t)(--nfacts - i) * sizeof *facts);
    for (int k = nfacts - 1; k >= 0; k--)
        if (k < nfacts && (facts[k].from == id || facts[k].from2 == id)) forget_at(k);
}

/* "$x" in a pattern stands for any part; the same "$x" again, for the same part. */
static int pmatch(const Lang *l, const Mean *p, const Mean *f, const char **var, const Mean **val, int *nv)
{
    if (p->label[0] == '$') {
        for (int i = 0; i < *nv; i++)
            if (!strcmp(var[i], p->label)) return !strcmp(val[i]->label, f->label);
        if (*nv == 8) return 0;
        var[*nv] = p->label;
        val[(*nv)++] = f;
        return 1;
    }
    if (!is_a(f->label, p->label)) return 0;
    if (l->neg && part(f, l->neg) && !part(p, l->neg)) return 0;   /* what is denied proves nothing */
    for (int k = 0; k < p->nkids; k++) {
        int found = 0;
        for (int j = 0; j < f->nkids && !found; j++)
            found = !strcmp(f->kid[j]->role, p->kid[k]->role) && pmatch(l, p->kid[k], f->kid[j], var, val, nv);
        if (!found) return 0;
    }
    return 1;
}

static Mean *build(const Mean *t, const char *role, const char **var, const Mean **val, int nv)
{
    for (int i = 0; t->label[0] == '$' && i < nv; i++)
        if (!strcmp(var[i], t->label)) return copy(val[i], role ? role : "");
    Mean *m = node(t->label, strlen(t->label), role);
    m->kid = calloc((size_t)t->nkids + 1, sizeof *m->kid);
    for (m->nkids = 0; m->nkids < t->nkids; m->nkids++)
        m->kid[m->nkids] = build(t->kid[m->nkids], t->kid[m->nkids]->role, var, val, nv);
    return m;
}

static int about(const Mean *m, const char *topic)
{
    if (is_a(m->label, topic)) return 1;
    for (int k = 0; k < m->nkids; k++) if (about(m->kid[k], topic)) return 1;
    return 0;
}

/* How much a speaker counts when speaking of this: what was said for the
 * topic wins over what was said in general, the latest line over the earlier
 * ones; and who was proved wrong in this talk counts less. */
static struct { char *who, *topic; int d; } *swings;
static int nswings;

static int *swing(const char *who, const char *topic)
{
    for (int i = 0; i < nswings; i++)
        if (!strcmp(swings[i].who, who) && !strcmp(swings[i].topic, topic)) return &swings[i].d;
    swings = realloc(swings, (size_t)(nswings + 1) * sizeof *swings);
    swings[nswings].who = strdup(who);
    swings[nswings].topic = strdup(topic);
    swings[nswings].d = 0;
    return &swings[nswings++].d;
}

static int trust_of(const char *who, const Mean *m)
{
    int n = 1, general = 0, special = 0;
    for (const Trust *t = trusts; t; t = t->next) {
        if (strcmp(t->who, who)) continue;
        if (t->topic && m && about(m, t->topic)) { if (!special) n = t->n; special = 1; }
        else if (!t->topic && !special && !general) { n = t->n; general = 1; }
    }
    for (int i = 0; i < nswings; i++)
        if (!strcmp(swings[i].who, who) && (!swings[i].topic[0] || (m && about(m, swings[i].topic)))) n += swings[i].d;
    return n;
}

/* What a fact is about, for trust: the kind of thing its subject is. */
static void topic_of(const Lang *l, const Mean *m, char *buf, size_t n)
{
    buf[0] = 0;
    for (int x = 0; x < l->nimp && !buf[0]; x++) {
        const Mean *k = part(m, l->imp_role[x]);
        const char *kind = k ? kind_near(k->label) : NULL;
        if (kind) snprintf(buf, n, "%s", kind);
    }
}

static int root_of(int i)           /* the told fact a consequence comes from */
{
    for (int hops = 0; facts[i].from && hops < 8; hops++) {
        int j = 0;
        while (j < nfacts && facts[j].id != facts[i].from) j++;
        if (j == nfacts) break;
        i = j;
    }
    return i;
}

static Mean *build(const Mean *t, const char *role, const char **var, const Mean **val, int nv);

/* Would keeping this, with all that follows from it, go against something
 * said by someone who counts more? Then that fact is returned, and nothing
 * is touched. */
static int stronger(const Lang *l, const Mean *m, const char *who, int depth)
{
    for (int i = nfacts - 1; i >= 0; i--) {
        int r = root_of(i);
        if (!facts[i].maybe && same(l, m, facts[i].mean) && !part(m, l->neg) != !part(facts[i].mean, l->neg) &&
            trust_of(facts[r].who, facts[r].mean) > trust_of(who, m)) return r;
    }
    for (const Cons *c = conss; c && depth < 3; c = c->next)
        for (int o = 0; !c->guess && o < (c->when2 ? 2 : 1); o++) {
            const Mean *p1 = o ? c->when2 : c->when, *p2 = o ? c->when : c->when2;
            const char *var[8];
            const Mean *val[8];
            int nv = 0, r = -1;
            if (!pmatch(l, p1, m, var, val, &nv)) continue;
            for (int j = p2 ? 0 : -1; j < nfacts && r < 0; j++) {   /* the other condition: something known */
                int nv2 = nv;
                if (j >= 0 && (facts[j].maybe || !pmatch(l, p2, facts[j].mean, var, val, &nv2))) continue;
                Mean *then = build(c->then, NULL, var, val, nv2);
                r = stronger(l, then, who, depth + 1);
                drop(then);
                if (j < 0) break;
            }
            if (r >= 0) return r;
        }
    return -1;
}

/* Keeps a fact. One that says the contrary of what was known takes its
 * place, and so does one whose consequences deny it: what falls is the told
 * fact the contrary came from, with all that followed. Its text is returned
 * (to free). Then draws the consequences ("c" lines), remembered as
 * following from this fact. */
static char fell_who[256], fell_topic[128];     /* whose fact the last contrary took the place of, and about what */
static char rose_who[256], rose_topic[128];     /* whose fact someone else just said too */
static char *keep(const Mean *m, const char *lang, const char *who, int from, int from2, int depth, int maybe);
static int told(const Lang *l, const char *pred, const char *role, const char *x, int neg);
static int together(const Lang *l, const char *p, const char *r1, const char *q, const char *r2);

/* How sure is what a consequence gives: as sure as what it came from, and a
 * supposed one no surer than its examples make it (likely from four on). */
static int level(const Lang *l, const Cons *c, int maybe)
{
    int own = 0;
    if (c->guess) {
        own = 1;
        if (!c->when2 && c->when->nkids == 1 && c->then->nkids == 1 &&
            together(l, c->when->label, c->when->kid[0]->role, c->then->label, c->then->kid[0]->role) >= suppose_likely) own = 2;
    }
    if (!maybe) return own;
    if (!own) return maybe;
    return maybe < own ? maybe : own;
}

/* What follows from fact `id` (meaning m) by one consequence. With two
 * conditions, the other must be something already known. */
static char *derive(const Lang *l, const Cons *c, const Mean *m, int id, const char *lang, const char *who, int depth, int maybe)
{
    char *replaced = NULL;
    for (int o = 0; o < (c->when2 ? 2 : 1); o++) {
        const Mean *p1 = o ? c->when2 : c->when, *p2 = o ? c->when : c->when2;
        const char *var[8];
        const Mean *val[8];
        int nv = 0;
        if (!pmatch(l, p1, m, var, val, &nv)) continue;
        if (!p2) {
            Mean *then = build(c->then, NULL, var, val, nv);
            char *fell = keep(then, lang, who, id, 0, depth + 1, level(l, c, maybe));
            if (!replaced) replaced = fell; else free(fell);
            drop(then);
            continue;
        }
        for (int j = 0; j < nfacts; j++) {
            int nv2 = nv, lv;
            if (facts[j].id == id || !pmatch(l, p2, facts[j].mean, var, val, &nv2)) continue;
            Mean *then = build(c->then, NULL, var, val, nv2);
            lv = level(l, c, maybe);
            if (facts[j].maybe && (!lv || facts[j].maybe < lv)) lv = facts[j].maybe;
            char *fell = keep(then, lang, who, id, facts[j].id, depth + 1, lv);
            if (!replaced) replaced = fell; else free(fell);
            drop(then);
        }
    }
    return replaced;
}

static char *keep(const Mean *m, const char *lang, const char *who, int from, int from2, int depth, int maybe)
{
    const Lang *l = lang_find(lang);
    char *replaced = NULL;
    if (!l) return NULL;
    for (int i = nfacts - 1; i >= 0; i--) {
        if (!same(l, m, facts[i].mean)) continue;
        if (!part(m, l->neg) == !part(facts[i].mean, l->neg)) {
            if (facts[i].maybe && !maybe) { forget_at(i); i = nfacts; continue; }   /* now it is known */
            if (!from && !facts[i].from && strcmp(facts[i].who, who)) {     /* said by one more */
                facts[i].back++;
                snprintf(rose_who, sizeof rose_who, "%s", facts[i].who);
                topic_of(l, facts[i].mean, rose_topic, sizeof rose_topic);
            }
            if (maybe > facts[i].maybe && facts[i].maybe) facts[i].maybe = maybe;       /* more examples by now */
            return NULL;                    /* already known */
        }
        if (maybe && !facts[i].maybe) return NULL;      /* a supposition does not move a fact */
        if (facts[i].maybe) { forget_at(i); i = nfacts; continue; }     /* and a fact sweeps it away */
        int r = root_of(i);
        if (!replaced) {
            replaced = strdup(facts[r].mean->text);
            snprintf(fell_who, sizeof fell_who, "%s", facts[r].who);
            topic_of(l, facts[r].mean, fell_topic, sizeof fell_topic);
        }
        forget_at(r);
        i = nfacts;
    }
    int id = next_id++;
    facts = realloc(facts, (size_t)(nfacts + 1) * sizeof *facts);
    facts[nfacts].mean = copy(m, NULL);
    facts[nfacts].lang = strdup(lang);
    facts[nfacts].who = strdup(who);
    facts[nfacts].id = id;
    facts[nfacts].maybe = maybe;
    facts[nfacts].back = 0;
    facts[nfacts].from2 = from2;
    facts[nfacts++].from = from;
    for (const Cons *c = conss; c && depth < 3; c = c->next) {
        char *fell = derive(l, c, m, id, lang, who, depth, maybe);
        if (!replaced) replaced = fell; else free(fell);
    }
    return replaced;
}

static void say_mean(const Known *k, const Lang *l, FILE *out)    /* in words: its own, or made now */
{
    char said[MAX_LINE];
    if ((!k->mean->text[0] || strcmp(k->lang, l->name)) && generate(l, k->mean, said, sizeof said) >= 0) fputs(said, out);
    else if (k->mean->text[0]) fputs(k->mean->text, out);
    else fputs(k->mean->label, out);
}

/* What the knowledge was told to remember ("f" lines) is understood again
 * at every start: memory is sentences, their meaning follows the knowledge. */
void talk_init(void)
{
    static Decoded d;
    for (const Lang *l = langs; l; l = l->next)
        for (const Fact *f = l->facts; f; f = f->next)
            if (decode(f->sentence, l, NULL, &d) == 1 && d.mean) free(keep(d.mean, l->name, f->origin, 0, 0, 0, 0));
}

void recall(FILE *out)
{
    for (int i = 0; i < nfacts; i++) {
        const Lang *l = lang_find(facts[i].lang);
        fprintf(out, "%s%s%s: ", facts[i].from ? (facts[i].maybe ? "  ?> " : "  => ") : "", facts[i].who,
                facts[i].back ? " +" : "");
        if (l) say_mean(&facts[i], l, out);
        fputc('\n', out);
    }
}

/* ---- who is meant ---- */

typedef struct { Mean *mean; int times, last; } Mention;   /* how often it was named, and when last */
static Mention *mentions;
static int nmentions, turn;

static int refers(const Lang *l, const char *label)
{
    for (int i = 0; i < l->nrefers && i < 8; i++)
        if (!strcmp(l->refers[i], label)) return 1;
    return 0;
}

static int implied_role(const Lang *l, const char *role)
{
    for (int x = 0; x < l->nimp; x++) if (!strcmp(l->imp_role[x], role)) return 1;
    return 0;
}

/* What the talk is about, among the things that could be what `c` stands
 * for (no feature says otherwise: a "she" is not "the cat"): the one named
 * most often and most recently; who held the role a language leaves unsaid
 * counts a little more. Of two alike, the later. */
static const Mean *named(const Lang *l, const Mean *c, const char *role, const char *prefer, const char *avoid)
{
    signed char a[MAX_DIMS], b[MAX_DIMS];
    const Mean *best = NULL;
    int bs = 0;
    word_vals(l, c->cat ? c->cat : "", c->feats, a);
    for (int i = nmentions - 1; i >= 0; i--) {
        const Mean *e = mentions[i].mean;
        int clash = 0, sc = 2 * mentions[i].times - 3 * (turn - mentions[i].last) + implied_role(l, e->role) +
                             2 * (prefer && !strcmp(e->role, prefer)) -
                             3 * (avoid && !strcmp(e->role, avoid));   /* "lo" is rather who was an object */
        if (role && strcmp(e->role, role)) continue;
        word_vals(l, e->cat ? e->cat : "", e->feats, b);
        for (int d = 0; d < l->ndims; d++) clash |= a[d] >= 0 && b[d] >= 0 && a[d] != b[d];
        if (!clash && (!best || sc > bs)) { best = e; bs = sc; }
    }
    return best;
}

static void mention(const Mean *e)
{
    int i = 0;
    while (i < nmentions && strcmp(mentions[i].mean->label, e->label)) i++;
    if (i == nmentions) {
        mentions = realloc(mentions, (size_t)(nmentions + 1) * sizeof *mentions);
        mentions[nmentions++] = (Mention){ NULL, 0, 0 };
    }
    Mention me = mentions[i];           /* moved to the end: the latest */
    memmove(mentions + i, mentions + i + 1, (size_t)(nmentions - 1 - i) * sizeof *mentions);
    drop(me.mean);
    me.mean = copy(e, NULL);
    me.times++;
    me.last = turn;
    mentions[nmentions - 1] = me;
}

/* Makes "she" who was named that a "she" can be, and a role the language
 * leaves unsaid who had it. A sentence looks at itself first: what its
 * first clause names is there for the clauses joined to it. */
static void resolve_in(const Lang *l, Mean *m, FILE *out)
{
    char never[140];
    for (int k = 0; k < m->nkids; k++) {
        if (!refers(l, m->kid[k]->label)) continue;
        snprintf(never, sizeof never, "(-%.128s)", m->kid[k]->role);
        if (m->feats && strstr(m->feats, never)) {      /* "it rains": nobody is meant */
            drop(m->kid[k]);
            memmove(m->kid + k, m->kid + k + 1, (size_t)(--m->nkids - k) * sizeof *m->kid);
            k--;
            continue;
        }
        int said = 0;       /* a pronoun said where it could go unsaid: not who had that role */
        for (int x = 0; x < l->ndrop && x < 4; x++) said |= !strcmp(l->drop_role[x], m->kid[k]->role);
        const Mean *e = named(l, m->kid[k], NULL, said ? NULL : m->kid[k]->role, said ? m->kid[k]->role : NULL);
        if (!e) continue;
        Mean *n = copy(e, m->kid[k]->role);
        drop(m->kid[k]);
        m->kid[k] = n;
        if (out) fprintf(out, "& %s: %s\n", n->role, n->text);
    }
    for (int x = 0; x < l->nimp; x++) {
        snprintf(never, sizeof never, "(-%.128s)", l->imp_role[x]);     /* "(-subj)" on a word: it never has one */
        const Mean *e = part(m, l->imp_role[x]) || (m->feats && strstr(m->feats, never)) ? NULL : named(l, m, l->imp_role[x], NULL, NULL);
        if (!e) continue;
        m->kid = realloc(m->kid, (size_t)(m->nkids + 1) * sizeof *m->kid);
        m->kid[m->nkids++] = copy(e, NULL);
        if (out) fprintf(out, "& %s: %s\n", e->role, e->text);
    }
#define CLAUSE(e) ((((e)->cat && m->cat && !strcmp((e)->cat, m->cat)) || (l->if_role && !strcmp((e)->role, l->if_role)) || \
                    (l->bec_role && !strcmp((e)->role, l->bec_role))) && !implied_role(l, (e)->role))
    for (int k = 0; k < m->nkids; k++) {
        const Mean *e = m->kid[k];
        if ((l->ask && !strcmp(e->role, l->ask)) || (l->neg && !strcmp(e->role, l->neg))) continue;
        if (is_wh(l, e->label) || refers(l, e->label) || CLAUSE(e)) continue;
        mention(e);
    }
    for (int k = 0; k < m->nkids; k++)
        if (CLAUSE(m->kid[k])) resolve_in(l, m->kid[k], out);
#undef CLAUSE
}

Mean *resolve(const Decoded *d, FILE *out)
{
    if (d->status != 1 || !d->mean) return NULL;
    Mean *m = copy(d->mean, NULL);
    turn++;
    resolve_in(d->lang, m, out);
    return m;
}

static void memory_path(char *path, size_t n, const char *lang)
{
    snprintf(path, n, "%s/%s.memory.txt", know_dir, lang);
}

/* ---- induction: what it sees happen together, it supposes goes together ---- */

static int told(const Lang *l, const char *pred, const char *role, const char *x, int neg)
{
    for (int i = 0; i < nfacts; i++) {
        const Mean *k = part(facts[i].mean, role);
        if (!facts[i].from && !facts[i].maybe && !strcmp(facts[i].mean->label, pred) && k && !strcmp(k->label, x) &&
            !part(facts[i].mean, l->neg) == !neg) return 1;
    }
    return 0;
}

static Cons *rule_for(const char *p, const char *r1, const char *q, const char *r2)
{
    for (Cons *c = conss; c; c = c->next)
        if (!c->when2 && !strcmp(c->when->label, p) && !strcmp(c->then->label, q) && c->when->nkids == 1 &&
            c->then->nkids == 1 && !strcmp(c->when->kid[0]->role, r1) && !strcmp(c->then->kid[0]->role, r2)) return c;
    return NULL;
}

/* How many things are known to be both P (in role r1) and Q (in role r2);
 * -1 if one is P and is known not to be Q. */
static int together(const Lang *l, const char *p, const char *r1, const char *q, const char *r2)
{
    int n = 0;
    for (int i = 0; i < nfacts; i++) {
        const Mean *k = part(facts[i].mean, r1);
        int first = 1;
        if (facts[i].from || facts[i].maybe || strcmp(facts[i].mean->label, p) || !k || part(facts[i].mean, l->neg)) continue;
        for (int j = 0; j < i; j++) {
            const Mean *kj = part(facts[j].mean, r1);
            first &= !(!facts[j].from && !strcmp(facts[j].mean->label, p) && kj && !strcmp(kj->label, k->label));
        }
        if (!first) continue;
        if (told(l, q, r2, k->label, 1)) return -1;
        n += told(l, q, r2, k->label, 0);
    }
    return n;
}

/* A supposition met a case against it: is there something all its examples
 * are, and the case against is not? Then it holds with that as well. */
static const char *refine(const Lang *l, const char *p, const char *r1, const char *q, const char *r2)
{
    for (int i = 0; i < nfacts; i++) {
        const char *r = facts[i].mean->label;
        int ok = 1, n = 0;
        if (facts[i].from || facts[i].maybe || !part(facts[i].mean, r1) || part(facts[i].mean, l->neg) || !strcmp(r, p) || !strcmp(r, q)) continue;
        for (int j = 0; j < nfacts && ok; j++) {
            const Mean *k = part(facts[j].mean, r1);
            if (facts[j].from || facts[j].maybe || strcmp(facts[j].mean->label, p) || !k || part(facts[j].mean, l->neg)) continue;
            if (told(l, q, r2, k->label, 0)) { if (told(l, r, r1, k->label, 0)) n++; else ok = 0; }
            else if (told(l, q, r2, k->label, 1) && told(l, r, r1, k->label, 0)) ok = 0;
        }
        if (ok && n >= suppose_min) return r;
    }
    return NULL;
}

static int against2(const Lang *l, const Cons *c)    /* P and R, and yet not Q */
{
    const char *r1 = c->when->kid[0]->role;
    for (int j = 0; j < nfacts; j++) {
        const Mean *k = part(facts[j].mean, r1);
        if (facts[j].from || facts[j].maybe || strcmp(facts[j].mean->label, c->when->label) || !k || part(facts[j].mean, l->neg)) continue;
        if (told(l, c->when2->label, r1, k->label, 0) && told(l, c->then->label, c->then->kid[0]->role, k->label, 1)) return 1;
    }
    return 0;
}

/* Every fact again through every consequence: for the ones just supposed. */
static void redraw(void)
{
    for (int i = 0; i < nfacts; i++) {
        const Lang *l = lang_find(facts[i].lang);
        char lang[256], who[256];
        int id = facts[i].id, maybe = facts[i].maybe;
        Mean *m = l ? copy(facts[i].mean, NULL) : NULL;     /* keeping may move the facts */
        snprintf(lang, sizeof lang, "%s", facts[i].lang);
        snprintf(who, sizeof who, "%s", facts[i].who);
        for (const Cons *c = conss; l && c; c = c->next)
            free(derive(l, c, m, id, lang, who, 1, maybe));
        drop(m);
    }
}

/* Two things told of at least two, and never one without the other: a "c?"
 * line, supposed by gramma itself. A supposed line that a fact goes against
 * falls, with all that was drawn from it. Returns whether the knowledge was
 * reloaded (then every pointer into it is gone). */
static int induce(const Lang *l, const char *who, const char *sentence, int remember, FILE *out)
{
    char lang[256], line[700];
    int reloaded = 0, changed = 0, rounds = 0;
    FILE *quiet = fopen("/dev/null", "w");
    snprintf(lang, sizeof lang, "%s", l->name);
    (void)who;
again:
    l = ++rounds > 16 ? NULL : lang_find(lang);     /* a line that is refused must not be tried for ever */
    for (Cons **pc = &conss; l && *pc; pc = &(*pc)->next) {
        Cons *c = *pc;
        char with[160] = "", better[700] = "";
        const char *more = NULL;
        if (!c->guess || c->when->nkids != 1 || c->then->nkids != 1) continue;
        const char *p = c->when->label, *r1 = c->when->kid[0]->role, *q = c->then->label, *r2 = c->then->kid[0]->role;
        if (c->when2) {
            if (c->when2->nkids != 1 || !against2(l, c)) continue;
            snprintf(with, sizeof with, " & %.100s(%.20s: $x)", c->when2->label, r1);
        } else {
            if (together(l, p, r1, q, r2) >= 0) continue;
            more = refine(l, p, r1, q, r2);
        }
        if (c->both == 2) snprintf(line, sizeof line, "c? %s(%s: $x) <=> %s(%s: $x)", q, r2, p, r1);
        else snprintf(line, sizeof line, "c? %s(%s: $x)%s %s %s(%s: $x)", p, r1, with, c->both ? "<=>" : "=>", q, r2);
        for (Cons *o = conss; c->both && o; o = o->next)        /* the other way stands alone now */
            if (o != c && o->both && !o->when2 && !strcmp(o->when->label, q) && !strcmp(o->then->label, p)) o->both = 0;
        if (more) snprintf(better, sizeof better, "c? %s(%s: $x) & %s(%s: $x) => %s(%s: $x)", p, r1, more, r1, q, r2);
        fprintf(out, "& no longer supposed: %s\n", line + 3);
        if (more) fprintf(out, "& supposed instead: %s\n", better + 3);
        *pc = c->next;
        for (int i = nfacts - 1; i >= 0; i--) if (i < nfacts && facts[i].maybe) forget_at(i);
        changed = 1;
        if (remember && quiet) {
            unlearn(lang, line, quiet);
            if (more) learn(lang, "self", sentence, better, quiet);
            reloaded = 1;
        } else if (more) {
            Cons *n = calloc(1, sizeof *n);     /* for this talk only */
            char *arrow = strstr(better, " => "), *amp = strstr(better, " & ");
            *arrow = *amp = 0;
            n->when = mean_parse(better + 3);
            n->when2 = mean_parse(amp + 3);
            n->then = mean_parse(arrow + 4);
            n->guess = 1;
            n->next = conss;
            conss = n;
        }
        goto again;
    }
    for (int i = 0; l && i < nfacts; i++)
        for (int j = 0; j < nfacts; j++) {
            const Mean *a = facts[i].mean, *b = facts[j].mean;
            if (i == j || facts[i].from || facts[j].from || !strcmp(a->label, b->label) || part(a, l->neg) || part(b, l->neg)) continue;
            for (int k = 0; k < a->nkids; k++)
            for (int k2 = 0; k2 < b->nkids; k2++) {     /* the same thing, whatever its role in each */
                const char *r1 = a->kid[k]->role, *r2 = b->kid[k2]->role;
                if (strcmp(b->kid[k2]->label, a->kid[k]->label) || (l->ask && (!strcmp(r1, l->ask) || !strcmp(r2, l->ask)))) continue;
                if (rule_for(a->label, r1, b->label, r2) || together(l, a->label, r1, b->label, r2) < suppose_min) continue;
                int both = !rule_for(b->label, r2, a->label, r1) && together(l, b->label, r2, a->label, r1) >= suppose_min;
                snprintf(line, sizeof line, "c? %s(%s: $x) %s %s(%s: $x)", a->label, r1, both ? "<=>" : "=>", b->label, r2);
                fprintf(out, "& supposed: %s\n", line + 3);
                if (remember && quiet) { learn(lang, "self", sentence, line, quiet); reloaded = 1; goto again; }
                Cons *c = calloc(1, sizeof *c);     /* for this talk only */
                snprintf(line, sizeof line, "%s(%s: $x)", a->label, r1);
                c->when = mean_parse(line);
                snprintf(line, sizeof line, "%s(%s: $x)", b->label, r2);
                c->then = mean_parse(line);
                c->guess = 1;
                c->both = both;
                c->next = conss;
                conss = c;
                if (both) {
                    Cons *back = calloc(1, sizeof *back);
                    back->when = c->then;
                    back->then = c->when;
                    back->guess = 1;
                    back->both = 2;
                    back->next = conss;
                    conss = back;
                }
                goto again;
            }
        }
    if (quiet) fclose(quiet);
    (void)changed;
    redraw();       /* also for what has more examples by now, and for two conditions met late */
    return reloaded;
}

static void talk_one(const Lang *l, Mean *m, const char *sentence, const char *who, int remember, int first, FILE *out)
{
    static const char *plain[SAY_N] = { "yes", "no", "?", "ok", "no longer:", "but", "maybe", "likely" };
#define SAY(k) (l->say[k] ? l->say[k] : plain[k])

    if (!part(m, l->ask) && !asks(l, m)) {
        char lang[256], line[600] = "";
        const Mean *sub = l->isa && !strcmp(m->label, l->isa) && !part(m, l->neg) ? part(m, l->isa_sub) : NULL;
        const Mean *sup = sub ? part(m, l->isa_sup) : NULL;
        snprintf(lang, sizeof lang, "%s", l->name);
        if (sup) {                          /* "a cat is an animal" teaches an "i" */
            isa_say(sub->label, sup->label);
            snprintf(line, sizeof line, "i %s %s", sub->label, sup->label);
        }
        int st = stronger(l, m, who, 0);
        if (st >= 0) {                      /* someone who counts more said otherwise, or more than one did */
            fprintf(out, "» %s %s (%s%s)\n", SAY(SAY_BUT), facts[st].mean->text, facts[st].who, facts[st].back ? " +" : "");
            drop(m);
            return;
        }
        char trust[600] = "", whose[256] = "", topic[128] = "";
        rose_who[0] = 0;
        char *old = keep(m, lang, who, 0, 0, 0, 0);
        if (old) fprintf(out, "» %s, %s %s\n", SAY(SAY_OK), SAY(SAY_INSTEAD), old);
        else fprintf(out, "» %s\n", SAY(SAY_OK));
        if (old && strcmp(fell_who, who)) {     /* who was proved wrong counts less from now on, on that */
            snprintf(whose, sizeof whose, "%s", fell_who);
            snprintf(topic, sizeof topic, "%s", fell_topic);
            --*swing(whose, topic);
        } else if (!old && rose_who[0]) {       /* and who was said right by another, more */
            snprintf(whose, sizeof whose, "%s", rose_who);
            snprintf(topic, sizeof topic, "%s", rose_topic);
            ++*swing(whose, topic);
        }
        if (whose[0]) {
            Mean *on = topic[0] ? mean_parse(topic) : NULL;
            int n = trust_of(whose, on);
            drop(on);
            snprintf(trust, sizeof trust, "@trust %s %d%s%s", whose, n, topic[0] ? " " : "", topic);
            fprintf(out, "& trust: %s\n", trust + 7);
        }
        free(old);
        induce(l, who, sentence, remember, out);    /* from here on `d` and `l` may be gone */
        if (remember) {                     /* written down, to be understood again next time */
            char path[sizeof know_dir + 300];
            memory_path(path, sizeof path, lang);
            FILE *probe = fopen(path, "r"), *f = fopen(path, "a");
            if (f && !probe) fprintf(f, "#gramma v%d\n# What gramma was told, in the words it was told, and by whom.\n@lang %s\n", GRAMMA_VERSION, lang);
            if (f && first) fprintf(f, "@origin %s\nf %s\n", who, sentence + strspn(sentence, " \t"));
            if (f) fclose(f);
            if (probe) fclose(probe);
            FILE *quiet = fopen("/dev/null", "w");
            if (line[0]) learn(lang, who, sentence, line, quiet ? quiet : out);    /* `d` and `l` are gone: learning reloads */
            if (trust[0] && learn(lang, "self", sentence, trust, quiet ? quiet : out) == 0) *swing(whose, topic) = 0;
            if (quiet) fclose(quiet);
        }
        drop(m);
        return;
    }
    for (int pass = 0; pass < 2; pass++)    /* what it knows first, then what it supposes */
    for (int i = nfacts - 1; i >= 0; i--) {
        const Mean *answer = NULL;
        if (!facts[i].maybe != !pass || !match(l, m, facts[i].mean, &answer)) continue;
        const char *sure = pass ? SAY(facts[i].maybe > 1 ? SAY_LIKELY : SAY_MAYBE) : "";
        int differ = !part(m, l->neg) != !part(facts[i].mean, l->neg);
        if (answer && differ) continue;     /* "who does not eat?" is not answered by who eats */
        if (!answer) fprintf(out, "» %s%s%s\n", sure, pass ? " " : "", SAY(differ ? SAY_NO : SAY_YES));
        else {
            Known k = facts[i];
            k.mean = (Mean *)answer;
            fprintf(out, "» %s%s", sure, pass ? " " : "");
            say_mean(&k, l, out);
            fputc('\n', out);
        }
        drop(m);
        return;
    }
    fprintf(out, "» %s\n", SAY(SAY_UNKNOWN));
    drop(m);
}

/* What a sentence says with "and" is as many things said: each half is a
 * fact, or a question, of its own. */
static void split(const Lang *l, Mean *m, Mean **parts, int *n)
{
    char *rest = NULL;
    if (*n == 16) { drop(m); return; }
    parts[(*n)++] = m;
    for (int k = 0; k < m->nkids && !part(m, l->ask); k++) {    /* a question mark at the end asks the whole */
        const Mean *q = part(m->kid[k], l->ask);
        if (!q || !part(m->kid[k], l->imp_role[0])) continue;
        m->kid = realloc(m->kid, (size_t)(m->nkids + 1) * sizeof *m->kid);
        m->kid[m->nkids++] = copy(q, NULL);
    }
    for (int k = 0; k < m->nkids; k++) {
        Mean *e = m->kid[k];
        int clause = 0;
        for (int x = 0; x < l->nimp; x++) clause |= part(e, l->imp_role[x]) != NULL && !implied_role(l, e->role);
        if (!clause || *n == 16) continue;
        memmove(m->kid + k, m->kid + k + 1, (size_t)(--m->nkids - k) * sizeof *m->kid);
        k--;
        size_t tl = strlen(m->text), el = strlen(e->text);
        free(rest);
        rest = strdup("");
        if (el && tl > el && !strcmp(m->text + tl - el, e->text)) {     /* its own words: all but the half, and the joining word */
            free(rest);
            rest = strdup(m->text);
            rest[tl - el] = 0;
            for (int w = 0; w < 2; w++) {
                size_t rl = strlen(rest);
                while (rl && (rest[rl - 1] == ' ') == !w) rl--;
                rest[rl] = 0;
            }
        }
        if (part(m, l->ask) && !part(e, l->ask)) {      /* the question mark is for all of it */
            e->kid = realloc(e->kid, (size_t)(e->nkids + 1) * sizeof *e->kid);
            e->kid[e->nkids++] = copy(part(m, l->ask), NULL);
        }
        split(l, e, parts, n);
    }
    if (rest) { free(m->text); m->text = rest; }         /* its words were the whole sentence's */
}

/* A meaning as the pattern of a "c" line. Something said with the
 * determiner that means "whichever", on both sides, is a variable. */
static void pattern(const Lang *l, const Mean *m, const char *any, FILE *o)
{
    int first = 1;
    if (any && !strcmp(m->label, any)) { fputs("$x", o); return; }
    fputs(m->label, o);
    for (int k = 0; k < m->nkids; k++) {
        if (l->ask && !strcmp(m->kid[k]->role, l->ask)) continue;
        fprintf(o, "%s%s: ", first ? "(" : ", ", m->kid[k]->role);
        pattern(l, m->kid[k], any, o);
        first = 0;
    }
    if (!first) fputc(')', o);
}

static const char *whichever(const Lang *l, const Mean *m)     /* the thing said with "a": un animale */
{
    for (int k = 0; l->any && k < m->nkids; k++)
        for (int j = 0; j < m->kid[k]->nkids; j++)
            if (!strcmp(m->kid[k]->kid[j]->label, l->any)) return m->kid[k]->label;
    return NULL;
}

static int names(const Mean *m, const char *label)
{
    for (int k = 0; k < m->nkids; k++) if (!strcmp(m->kid[k]->label, label)) return 1;
    return 0;
}

/* "B if A" is not a fact: it is a consequence, taught by talking. "B
 * because A" is that and two facts. Returns 1 if nothing is left to say. */
static int teach(const Lang *l, Mean *m, const char *sentence, const char *who, int remember, FILE *out)
{
    const char *role = part(m, l->if_role) ? l->if_role : part(m, l->bec_role) ? l->bec_role : NULL;
    static const char *plain = "ok";
    if (!role || part(m, l->ask) || asks(l, m)) return 0;
    int k = 0, cond = !strcmp(role, l->if_role ? l->if_role : "");
    while (strcmp(m->kid[k]->role, role)) k++;
    Mean *a = m->kid[k];
    char *buf = NULL, lang[256], ok[256];
    size_t len = 0;
    if (cond) memmove(m->kid + k, m->kid + k + 1, (size_t)(--m->nkids - k) * sizeof *m->kid);
    else m->kid[k] = NULL;
    const char *any = whichever(l, a);
    if (!any || !names(m, any)) any = whichever(l, m);
    if (any && !(names(m, any) && names(a, any))) any = NULL;
    FILE *o = open_memstream(&buf, &len);
    fputs("c ", o);
    if (!cond) { m->nkids--; memmove(m->kid + k, m->kid + k + 1, (size_t)(m->nkids - k) * sizeof *m->kid); }
    pattern(l, a, any, o);
    fputs(" => ", o);
    pattern(l, m, any, o);
    fclose(o);
    if (!cond) {        /* the reason goes back in, to be split off as a fact */
        m->kid = realloc(m->kid, (size_t)(m->nkids + 1) * sizeof *m->kid);
        m->kid[m->nkids++] = a;
    } else drop(a);
    snprintf(lang, sizeof lang, "%s", l->name);
    snprintf(ok, sizeof ok, "%s", l->say[SAY_OK] ? l->say[SAY_OK] : plain);
    fprintf(out, "& rule: %s\n", buf + 2);
    if (remember) {
        FILE *quiet = fopen("/dev/null", "w");
        if (quiet) { learn(lang, who, sentence, buf, quiet); fclose(quiet); }
    } else {
        char *arrow = strstr(buf, " => ");
        Cons *c = calloc(1, sizeof *c);     /* for this talk only */
        *arrow = 0;
        c->when = mean_parse(buf + 2);
        c->then = mean_parse(arrow + 4);
        c->next = conss;
        if (c->when && c->then) conss = c;
    }
    free(buf);
    if (cond) { fprintf(out, "» %s\n", ok); redraw(); }
    return cond;
}

void talk(const Decoded *d, const char *sentence, const char *who, int remember, FILE *out)
{
    Mean *m = resolve(d, out), *parts[16];
    char lang[256];
    int n = 0;
    if (!m) return;                         /* not understood: the holes are the reply */
    snprintf(lang, sizeof lang, "%s", d->lang->name);
    if (teach(d->lang, m, sentence, who, remember, out)) { drop(m); return; }
    if (!lang_find(lang)) { drop(m); return; }
    split(lang_find(lang), m, parts, &n);
    for (int i = 0; i < n; i++) {           /* learning reloads: the language is looked up again */
        const Lang *l = lang_find(lang);
        if (l) talk_one(l, parts[i], sentence, who, remember, i == 0, out); else drop(parts[i]);
    }
}

/* Says where something it knows comes from: who said it, or what it follows from. */
void why(const char *sentence, const Lang *forced, FILE *out)
{
    static Decoded d;
    if (decode(sentence, forced, NULL, &d) != 1 || !d.mean) { fprintf(out, "%s", d.holes); return; }
    const Lang *l = d.lang;
    for (int i = nfacts - 1; i >= 0; i--) {
        if (!same(l, d.mean, facts[i].mean) && !(match(l, d.mean, facts[i].mean, &(const Mean *){ NULL }))) continue;
        if (!part(d.mean, l->neg) != !part(facts[i].mean, l->neg)) continue;
        fputs("» ", out);
        for (int hops = 0, also = 0; hops < 8; hops++) {
            int j = 0, k = 0;
            say_mean(&facts[i], l, out);
            while (also && k < nfacts && facts[k].id != also) k++;
            if (also && k < nfacts) { fputs(" & ", out); say_mean(&facts[k], l, out); }
            also = facts[i].from2;
            if (!facts[i].from) break;
            while (j < nfacts && facts[j].id != facts[i].from) j++;
            if (j == nfacts) break;
            fputs(facts[i].maybe && !facts[j].maybe ? " <=? " : " <= ", out);
            i = j;
        }
        fprintf(out, " (%s)\n", facts[i].who);
        return;
    }
    fprintf(out, "» %s\n", l->say[SAY_UNKNOWN] ? l->say[SAY_UNKNOWN] : "?");
}

/* Takes a fact out of memory, and out of the memory files if it was written. */
void forget(const char *sentence, const Lang *forced, int remember, FILE *out)
{
    static Decoded d;
    static const char *plain[SAY_N] = { "yes", "no", "?", "ok", "no longer:", "but", "maybe", "likely" };
    if (decode(sentence, forced, NULL, &d) != 1 || !d.mean) { fprintf(out, "%s", d.holes); return; }
    const Lang *l = d.lang;
    Mean *m = copy(d.mean, NULL);
    char lang[256], reply[256];
    int gone = 0;
    snprintf(lang, sizeof lang, "%s", l->name);
    for (int i = nfacts - 1; i >= 0; i--) {
        if (i >= nfacts) continue;
        if (!facts[i].from && same(l, m, facts[i].mean) && !part(m, l->neg) == !part(facts[i].mean, l->neg)) {
            forget_at(i);
            gone++;
        }
    }
    snprintf(reply, sizeof reply, "%s", SAY(gone ? SAY_OK : SAY_UNKNOWN));
#undef SAY
    for (const Lang *x = langs; remember && x; x = x->next) {
        char path[sizeof know_dir + 300], *buf = NULL, *line = NULL;
        size_t len = 0, cap = 0;
        memory_path(path, sizeof path, x->name);
        FILE *f = fopen(path, "r"), *o;
        if (!f) continue;
        o = open_memstream(&buf, &len);
        while (getline(&line, &cap, f) >= 0) {
            int hit = 0;
            if (!strncmp(line, "f ", 2)) {
                line[strcspn(line, "\r\n")] = 0;
                hit = decode(line + 2, x, NULL, &d) == 1 && d.mean && same(x, m, d.mean) &&
                      !part(m, x->neg) == !part(d.mean, x->neg);
                if (!hit) fprintf(o, "%s\n", line);
            } else fputs(line, o);
        }
        fclose(f);
        fclose(o);
        if ((f = fopen(path, "w"))) { fputs(buf, f); fclose(f); }
        free(buf);
        free(line);
    }
    drop(m);
    fprintf(out, "» %s\n", reply);
}
