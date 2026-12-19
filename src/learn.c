/* The circuit: decode, describe the hole, take an answer, write it down,
 * check that nothing already understood got broken. */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "gramma.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Confirmed tests ("t") must hold; snapshots ("t?") only tell what moved.
 * Returns the confirmed tests that fail. */
int run_tests(FILE *out, int *total, int *drift, int *snaps)
{
    static Decoded d;
    int failed = 0, n = 0, moved = 0, ns = 0;
    for (const Lang *l = langs; l; l = l->next)
        for (const Test *t = l->tests; t; t = t->next) {
            int ok = decode(t->sentence, l, NULL, &d) == 1 && !strcmp(d.meaning, t->expect);
            if (t->snap) { ns++; moved += !ok; } else { n++; failed += !ok; }
            if (!ok && out)
                fprintf(out, "%s %s: %s\n  want: %s\n  got:  %s\n", t->snap ? "moved" : "FAIL",
                        l->name, t->sentence, t->expect, d.meaning);
        }
    if (total) *total = n;
    if (drift) *drift = moved;
    if (snaps) *snaps = ns;
    return failed;
}

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    char *buf = NULL;
    size_t len = 0, cap = 0;
    for (int c; (c = getc(f)) != EOF; ) {
        if (len + 2 > cap && !(buf = realloc(buf, cap = cap ? cap * 2 : 4096))) exit(1);
        buf[len++] = (char)c;
    }
    fclose(f);
    if (!buf && !(buf = malloc(1))) exit(1);
    buf[len] = 0;
    return buf;
}

static void spit(const char *path, const char *text)   /* NULL: the file did not exist */
{
    FILE *f;
    if (!text) unlink(path);
    else if ((f = fopen(path, "w"))) { fputs(text, f); fclose(f); }
    else perror(path);
}

/* Is this hypothesis line about a word that is now known for a fact? */
static int settled(const Lang *l, const char *kl)
{
    char type[4], a[256], cat[256], concept[256], para[256], form[600], norm[600];
    int n = sscanf(kl, "%3s %255s %255s %255s %255s", type, a, cat, concept, para);
    const Para *pa = n == 5 && !strcmp(type, "l?") ? para_find(l, para) : NULL;
    if (n < 2 || (strcmp(type, "w?") && !pa)) return 0;
    for (int i = 0; i < (pa ? pa->n : 1); i++) {
        snprintf(form, sizeof form, "%s%s%s", pa ? pa->pre[i] : "", a, pa ? pa->end[i] : "");
        normalize(form, norm);
        const Word *w = lang_lookup(l, norm, strlen(norm));
        for (const Reading *r = w ? w->readings : NULL; r; r = r->next)
            if (!r->guess) return 1;
    }
    return 0;
}

/* A learned file is a header followed by blocks: "@origin who sentence", a
 * line, then the snapshots it earned. Rewrites `text` in place without the
 * blocks whose line is `line`, or (with `l`) whose hypothesis is settled.
 * Returns how many blocks went away. */
static int drop_blocks(char *text, const char *line, const Lang *l)
{
    char *in = strstr(text, "\n@origin"), *out = in;
    int dropped = 0;
    while (in) {
        char *next = strstr(in + 1, "\n@origin");
        size_t len = next ? (size_t)(next - in) : strlen(in);
        const char *kl = strchr(in + 1, '\n');
        kl = kl ? kl + 1 : "";
        size_t kn = strcspn(kl, "\n");
        int hit = line && kn == strlen(line) && !strncmp(kl, line, kn);
        if (l && kl[0] && kl[1] == '?') hit |= settled(l, kl);
        if (hit) dropped++;
        else { memmove(out, in, len); out += len; }
        in = next;
    }
    if (out) *out = 0;
    return dropped;
}

static void learned_path(char *path, size_t n, const char *lang)
{
    snprintf(path, n, "%s/%s.learned.txt", know_dir, lang);
}

static FILE *open_learned(const char *path, const char *lang)
{
    FILE *probe = fopen(path, "r"), *f = fopen(path, "a");
    if (probe) fclose(probe);
    if (!f) { perror(path); return NULL; }
    if (!probe)
        fprintf(f, "#gramma v%d\n# Learned through the circuit. Each block says who answered and for which sentence.\n"
                   "# A '?' after the line type marks what nobody confirmed yet.\n@lang %s\n", GRAMMA_VERSION, lang);
    return f;
}

/* Snapshots follow the knowledge instead of holding it back: after a stated
 * line each "t?" is taken again, and dropped if its sentence reopened. */
static void resnap(const char *langname, FILE *msg)
{
    static Decoded d;
    char path[sizeof know_dir + 300];
    learned_path(path, sizeof path, langname);
    char *text = slurp(path), *buf = NULL;
    size_t len = 0;
    int moved = 0;
    if (!text) return;
    FILE *o = open_memstream(&buf, &len);
    for (char *p = text; *p; ) {
        size_t n = strcspn(p, "\n");
        char *arrow = NULL, save = p[n];
        p[n] = 0;
        if (!strncmp(p, "t? ", 3) && (arrow = strstr(p, " => "))) {
            *arrow = 0;
            if (decode(p + 3, lang_find(langname), NULL, &d) != 1) {
                fprintf(msg, "reopened: %s\n%s", p + 3, d.holes);
                moved++;
            } else {
                if (strcmp(d.meaning, arrow + 4)) {
                    fprintf(msg, "meaning moved: %s\n  was: %s\n  now: %s\n", p + 3, arrow + 4, d.meaning);
                    moved++;
                }
                fprintf(o, "t? %s => %s\n", p + 3, d.meaning);
            }
        } else fprintf(o, "%s%s", p, save ? "\n" : "");
        p += n + (save != 0);
    }
    fclose(o);
    if (moved) { spit(path, buf); know_reload(); }
    free(buf);
    free(text);
}

/* Takes back a learned line, together with the snapshots it earned. */
int unlearn(const char *langname, const char *line, FILE *msg)
{
    char path[sizeof know_dir + 300];
    learned_path(path, sizeof path, langname);
    char *text = slurp(path);
    int n = text ? drop_blocks(text, line, NULL) : 0;
    if (n) { spit(path, text); know_reload(); }
    fprintf(msg, "revoked %d line(s)\n", n);
    free(text);
    if (n) resnap(langname, msg);
    return n ? 0 : -1;
}

/* Adds one line to <lang>.learned.txt, signed with its origin.
 *
 * A line is stopped only by something at least as certain as itself:
 *   stated lines ("w", "r")       must not break a confirmed test ("t");
 *   hypotheses   ("w?", "r?")     must not move a snapshot ("t?") either.
 * A stated word replaces every hypothesis about that word. */
int learn(const char *langname, const char *who, const char *sentence, const char *line, FILE *msg)
{
    static Decoded d;
    char path[sizeof know_dir + 300];
    int mark = line[0] && strchr("?!", line[1]) ? line[1] : 0, hyp = mark == '?';
    int fail0, move0, fail1, move1;

    if (!sentence) sentence = "";
    if (!lang_find(langname)) { fprintf(msg, "rejected: unknown language '%s'\n", langname); return -1; }
    if (!*who || strpbrk(who, " \t\r\n") || strpbrk(line, "\r\n") || strpbrk(sentence, "\r\n")
        || !line[0] || (strncmp(line, "@trust ", 7) && strncmp(line, "@suppose ", 9) && (!strchr("wlrpdics", line[0]) || line[1 + (mark != 0)] != ' '))) {
        fputs("rejected: expected a single w, l, r, p, d, i, c or s line (with ? or ! where allowed) and an origin without spaces\n", msg);
        return -1;
    }
    fail0 = run_tests(NULL, NULL, &move0, NULL);

    learned_path(path, sizeof path, langname);
    char *snap = slurp(path);
    char *again = snap ? strstr(snap, line) : NULL;
    while (again && (again == snap || again[-1] != '\n' || !strchr("\n", again[strlen(line)])))
        again = strstr(again + 1, line);
    if (again) fprintf(msg, "already known: %s\n", line);
    else {
        FILE *f = open_learned(path, langname);
        if (!f) { free(snap); return -1; }
        fprintf(f, "\n@origin %s %s\n%s\n", who, sentence, line);
        fclose(f);

        const char *why = NULL;
        if (know_check_file(path)) why = "rejected: not a valid line\n";
        else {
            know_reload();
            fail1 = run_tests(NULL, NULL, &move1, NULL);
            if (fail1 > fail0) why = "rejected: it breaks what was confirmed:\n";
            else if (hyp && move1 > move0) why = "rejected: a hypothesis may not move what is already decoded:\n";
            if (why) run_tests(msg, NULL, NULL, NULL);
        }
        if (why) {
            fputs(why, msg);
            spit(path, snap);
            know_reload();
            free(snap);
            return -1;
        }
        fprintf(msg, "learned <%s> %s\n", who, line);
    }
    free(snap);
    if (!hyp) {         /* a fact settles the hypotheses about the same words */
        char *text = slurp(path), supposed[1300];
        int n = text ? drop_blocks(text, NULL, lang_find(langname)) : 0;
        snprintf(supposed, sizeof supposed, "c?%.1200s", line + 1);     /* and the same thing supposed */
        if (text && line[0] == 'c') n += drop_blocks(text, supposed, NULL);
        const char *arrow = strstr(line, " => ");
        if (text && line[0] == 'c' && arrow && strlen(line) < 600) {    /* or supposed both ways */
            snprintf(supposed, sizeof supposed, "c? %.*s <=> %s", (int)(arrow - line - 2), line + 2, arrow + 4);
            n += drop_blocks(text, supposed, NULL);
            snprintf(supposed, sizeof supposed, "c? %s <=> %.*s", arrow + 4, (int)(arrow - line - 2), line + 2);
            n += drop_blocks(text, supposed, NULL);
        }
        if (n) {
            spit(path, text);
            know_reload();
            fprintf(msg, "replaces %d hypothes%s\n", n, n == 1 ? "is" : "es");
        }
        free(text);
        resnap(langname, msg);
    }

    /* The sentence that caused the lesson is remembered as a snapshot. */
    if (*sentence && !strstr(sentence, " => ")) {
        const Lang *l = lang_find(langname);
        int known = 0;
        FILE *f;
        for (const Test *t = l->tests; t; t = t->next) known |= !strcmp(t->sentence, sentence);
        if (decode(sentence, l, NULL, &d) != 1) fprintf(msg, "still open: %s\n%s", sentence, d.holes);
        else if (!known && (f = fopen(path, "a"))) {
            fprintf(f, "t? %s => %s\n", sentence, d.meaning);
            fclose(f);
            know_reload();
            fprintf(msg, "snapshot: %s => %s\n", sentence, d.meaning);
        }
    }
    return 0;
}

/* The body of a rule line, without its mark and its cost. */
static void rule_body(const char *src, char *out, size_t n)
{
    src += strcspn(src, " ");
    out[0] = 0;
    while (*src) {
        src += strspn(src, " \t");
        size_t len = strcspn(src, " \t");
        if (len && *src != '%') snprintf(out + strlen(out), n - strlen(out), " %.*s", (int)len, src);
        src += len;
    }
}

/* Turns how a sentence is decoded into a confirmed test: from now on no
 * line may change it. Refused while the decoding rests on hypotheses or on
 * an agreement that does not hold.
 *
 * If gramma sees several readings at the same cost, confirming one of them
 * (`want`, or the one it shows) teaches the preference: the rule behind that
 * reading is restated one step cheaper. */
int confirm(const char *langname, const char *who, const char *sentence, const char *want, FILE *msg)
{
    static Decoded d;
    char path[sizeof know_dir + 300], line[1200], body[1100];
    const Lang *l = lang_find(langname);
    int example = 0;        /* the confirmed sentence itself is the preference */

    if (!l || strpbrk(sentence, "\r\n") || strstr(sentence, " => ")) { fputs("rejected\n", msg); return -1; }
    if (decode(sentence, l, NULL, &d) != 1 || d.guessed || d.doubts) {
        fprintf(msg, "cannot confirm, not settled yet: %s\n%s", sentence, d.holes);
        return -1;
    }
    if (d.nalt) {
        int pick = -1;      /* -1: the reading shown wins over the first other one */
        for (int i = 0; want && strcmp(want, d.meaning) && i < d.nalt; i++)
            if (!strcmp(want, d.alt[i].meaning)) pick = i;
        if (want && strcmp(want, d.meaning) && pick < 0) {
            fprintf(msg, "cannot confirm: gramma does not see that reading\n= %s\n%s", d.meaning, d.holes);
            return -1;
        }
        /* same rule both ways: no rule can tell them apart, the sentence will */
        example = !strcmp(d.alt[pick < 0 ? 0 : pick].rule, d.alt[pick < 0 ? 0 : pick].over);
        if (example && pick >= 0) snprintf(d.meaning, sizeof d.meaning, "%s", d.alt[pick].meaning);
    }
    if (d.nalt && !example) {
        int pick = -1;
        for (int i = 0; want && strcmp(want, d.meaning) && i < d.nalt; i++)
            if (!strcmp(want, d.alt[i].meaning)) pick = i;
        const char *src = pick < 0 ? d.alt[0].over : d.alt[pick].rule;
        int cost = (pick < 0 ? d.alt[0].over_cost : d.alt[pick].cost) - 1;
        /* The preference is tied to the word the reading hangs on: a rule of
         * its own, "V/eat!", that leaves every other sentence alone. */
        const char *head = d.alt[pick < 0 ? 0 : pick].head;
        char *bang;
        rule_body(src, body, sizeof body);
        if (*head && !strchr(body, '/') && (bang = strchr(body, '!')) && strlen(body) + strlen(head) + 2 < sizeof body) {
            memmove(bang + strlen(head) + 1, bang, strlen(bang) + 1);
            *bang = '/';
            memcpy(bang + 1, head, strlen(head));
            snprintf(line, sizeof line, "r%s %%%d", body, cost);
        } else snprintf(line, sizeof line, "r!%s %%%d", body, cost);
        if (learn(langname, who, sentence, line, msg)) return -1;
        l = lang_find(langname);
        decode(sentence, l, NULL, &d);
    }
    if (want && strcmp(want, d.meaning)) {
        fprintf(msg, "cannot confirm: it is decoded otherwise\n= %s\n", d.meaning);
        return -1;
    }
    for (const Test *t = l->tests; t; t = t->next)
        if (!t->snap && !strcmp(t->sentence, sentence)) { fprintf(msg, "already confirmed: %s\n", sentence); return 0; }

    learned_path(path, sizeof path, langname);
    char *text = slurp(path), key[MAX_LINE + 16];
    snprintf(key, sizeof key, "\nt? %s => ", sentence);
    for (char *p; text && (p = strstr(text, key)); ) {     /* the snapshot gives way */
        char *end = strchr(p + 1, '\n');
        memmove(p, end ? end : p + strlen(p), end ? strlen(end) + 1 : 1);
    }
    if (text) spit(path, text);
    free(text);
    FILE *f = open_learned(path, langname);
    if (!f) return -1;
    fprintf(f, "\n@origin %s %s\nt %s => %s\n", who, sentence, sentence, d.meaning);
    fclose(f);
    know_reload();
    fprintf(msg, "confirmed <%s> %s => %s\n", who, sentence, d.meaning);
    return 0;
}

/* One observed form is enough to suppose the whole word: if exactly one
 * paradigm used by known words of that category has an ending the form
 * ends with, the hypothesis is a lemma ("l?"), otherwise the bare form. */
static void suppose(const Lang *l, const char *word, const char *cat, char *out, size_t n)
{
    const Para *hit = NULL;
    size_t wl = strlen(word), hl = 0;
    int count = 0;
    for (const Para *p = l->paras; p; p = p->next) {
        size_t best = 0;
        int used = 0;
        for (const Lemma *m = l->lemmas; m; m = m->next) used |= m->para == p && !m->guess && !strcmp(m->cat, cat);
        for (int i = 0; used && i < p->n; i++) {
            size_t el = strlen(p->end[i]);
            if (!p->pre[i][0] && el && el < wl && el > best && !strcmp(word + wl - el, p->end[i])) best = el;
        }
        if (best) { count++; hit = p; hl = best; }
    }
    if (count == 1) snprintf(out, n, "l? %.*s %s - %s", (int)(wl - hl), word, cat, hit->name);
    else snprintf(out, n, "w? %s %s", word, cat);
}

/* Runs the circuit over a file of sentences, one per line, and reports how
 * often outside help (the pump) is still needed. With `self`, a single
 * unknown word is given, as hypotheses, the few categories that would make
 * the sentence whole. */
int run_corpus(const char *path, const char *forced, int self, FILE *out)
{
    static Decoded d;
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); return -1; }
    char *line = NULL;
    size_t cap = 0;
    int total = 0, sure = 0, guessed = 0, pump = 0;

    while (getline(&line, &cap, f) >= 0) {
        line[strcspn(line, "\r\n")] = 0;
        if (!line[strspn(line, " \t")] || line[0] == '#') continue;
        total++;
        int st = decode(line, forced ? lang_find(forced) : NULL, NULL, &d);
        if (st != 1 && self && d.lang && d.nunknown == 1 && d.nfits >= 1 && d.nfits <= 3) {
            char lang[256], word[256], fits[512], know[3][1024];
            int nk = 0;
            snprintf(lang, sizeof lang, "%s", d.lang->name);
            snprintf(word, sizeof word, "%s", d.unknown);
            snprintf(fits, sizeof fits, "%s", d.fit);
            fprintf(out, "self  %s\n", line);
            for (char *c = fits, *e; c; c = e) {    /* no strtok: loading files uses it */
                if ((e = strchr(c, ','))) *e++ = 0;
                suppose(d.lang, word, c, know[nk], sizeof know[nk]);
                nk++;
            }
            for (int i = 0; i < nk; i++) {          /* learning reloads: d.lang is gone */
                fputs("  ", out);
                learn(lang, "self", line, know[i], out);
            }
            st = decode(line, lang_find(lang), NULL, &d);
        }
        if (st == 1 && !d.guessed && !d.doubts && !d.nalt) sure++;
        else if (st == 1) { guessed++; fprintf(out, "check %s\n%s", line, d.holes); }
        else {
            pump++;
            fprintf(out, "pump  %s\n%s", line, st < 0 ? "? no loaded language knows any of these words\n" : d.holes);
        }
    }
    free(line);
    fclose(f);

    fprintf(out, "\ncorpus: %d sentences, %d decoded, %d decoded but to check, %d need the pump (%d%%)\n",
            total, sure, guessed, pump, total ? pump * 100 / total : 0);
    for (const Lang *l = langs; l; l = l->next) {
        fprintf(out, "knowledge %s:", l->name);
        for (const Origin *o = l->origins; o; o = o->next) fprintf(out, " %s %d", o->name, o->count);
        fputc('\n', out);
    }
    return pump;
}
