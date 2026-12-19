#define _POSIX_C_SOURCE 200809L
#include "gramma.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void usage(void)
{
    fputs("usage: gramma [-k dir] [-l lang] [-R] [-o who] [sentence ...]\n"
          "                                                   decode and answer (stdin if no sentence);\n"
          "                                                   -R writes down what it is told, -o says by whom;\n"
          "                                                   ':memory' lists it, ':why <sentence>' says where it comes\n"
          "                                                   from, ':forget <sentence>' takes one out\n"
          "       gramma [-k dir] [-l lang] -T lang [sentence ...]   say it again in another language\n"
          "       gramma [-k dir] -t                          check the tests kept in the knowledge\n"
          "       gramma [-k dir] [-l lang] [-S] -c file      run the circuit over a corpus;\n"
          "                                                   -S lets it make hypotheses alone\n"
          "       gramma [-k dir] -l lang [-o who] [-s sentence] -a 'w ...'\n"
          "                                                   learn a line: w l r p d i c s; ? = hypothesis, ! = restatement\n"
          "       gramma [-k dir] -l lang [-o who] -C sentence [-m meaning]\n"
          "                                                   confirm how a sentence is decoded;\n"
          "                                                   -m picks one of the readings it sees\n"
          "       gramma [-k dir] -l lang -r 'w ...'          take a learned line back\n"
          "  who defaults to pump, dir to $GRAMMA_KNOW or ./know\n", stderr);
    exit(2);
}

/* A text is a sequence of sentences: each is decoded on its own. */
/* Is the word that ends at this dot an abbreviation some language knows? */
static int abbreviation(const char *text, const char *dot, const Lang *forced)
{
    static char raw[MAX_LINE + 2], norm[MAX_LINE + 2];
    const char *b = dot;
    while (b > text && !strchr(" \t", b[-1])) b--;
    size_t n = (size_t)(dot + 1 - b);
    if (n > MAX_LINE) return 0;
    memcpy(raw, b, n);
    raw[n] = 0;
    normalize(raw, norm);
    for (const Lang *l = forced ? forced : langs; l; l = forced ? NULL : l->next)
        if (lang_lookup(l, norm, strlen(norm))) return 1;
    return 0;
}

static const Lang *target;      /* -T: say every sentence again in this language */
static int remember;            /* -R: write what it is told to <lang>.memory.txt */
static const char *speaker = "user";    /* -o: who is talking */

static void decode_one(char *piece, const Lang *forced)
{
    static Decoded d;
    static char said[MAX_LINE];
    decode(piece, forced, stdout, &d);
    if (d.toolong) {            /* too long for one analysis: piece by piece */
        static char rest[MAX_LINE + 1];
        normalize(piece, piece);                /* in place: it never grows; the cut is counted on this */
        char *comma = piece + strcspn(piece, ",;:");
        if (d.cut && d.cut_end <= strlen(piece)) {  /* at a word the language says joins clauses */
            snprintf(rest, sizeof rest, "%s", piece + d.cut_end);   /* the joining word goes */
            piece[d.cut] = 0;
        } else if (*comma) {
            snprintf(rest, sizeof rest, "%s", comma + 1);
            *comma = 0;
        } else { fputs("? sentence too long\n", stdout); return; }
        char *tail = strdup(rest);              /* the first half may need cutting again */
        decode_one(piece, forced);
        memmove(piece, tail, strlen(tail) + 1);
        free(tail);
        decode_one(piece, forced);
        return;
    }
    if (target && d.status == 1 && d.mean) {
        Mean *m = resolve(&d, stdout);
        int left = generate(target, m, said, sizeof said);
        mean_free(m);
        printf(left < 0 ? "%s\n" : "» %s\n", said);
        if (left > 0) printf("? left out %d part%s of the meaning %s has no place for\n", left, left == 1 ? "" : "s", target->name);
        if (left >= 0 && gen_note()) printf("%s\n", gen_note());
    } else if (!target) talk(&d, piece, speaker, remember, stdout);
}

static void decode_text(const char *text, const Lang *forced)
{
    if (!strcmp(text, ":memory")) { recall(stdout); return; }
    if (!strncmp(text, ":why ", 5)) { why(text + 5, forced, stdout); return; }
    if (!strncmp(text, ":forget ", 8)) { forget(text + 8, forced, remember, stdout); return; }
    static char piece[MAX_LINE + 1];
    static const uint32_t stops[] = { '.', '!', '?', 0x3002, 0xFF01, 0xFF1F, 0x2026, 0 };
    const char *start = text;
    for (const char *p = text;; ) {
        uint32_t cp = 0;
        size_t len = *p ? utf8_decode(p, &cp) : 0;
        int stop = 0;
        for (const uint32_t *s = stops; len && *s; s++) stop |= *s == cp;
        /* a dot inside a word (3.14) or closing a known abbreviation ends nothing */
        if (cp == '.' && ((p[1] && !strchr(" \t.!?", p[1])) || abbreviation(text, p, forced))) stop = 0;
        p += len;
        if (stop) {                        /* take the run of closing marks with it */
            for (;;) {
                uint32_t nx = 0;
                size_t l2 = *p ? utf8_decode(p, &nx) : 0;
                int again = 0;
                for (const uint32_t *s = stops; l2 && *s; s++) again |= *s == nx;
                if (!again) break;
                p += l2;
            }
        }
        if (stop || !len) {
            size_t sz = (size_t)(p - start);
            if (sz > MAX_LINE) fputs("? sentence too long\n", stdout);
            else if (sz) {
                memcpy(piece, start, sz);
                piece[sz] = 0;
                if (piece[strspn(piece, " \t")]) decode_one(piece, forced);
            }
            start = p;
        }
        if (!len) break;
    }
}

int main(int argc, char **argv)
{
    const char *dir = getenv("GRAMMA_KNOW"), *langname = NULL, *corpus = NULL;
    const char *add = NULL, *rev = NULL, *conf = NULL, *want = NULL, *to = NULL, *who = NULL, *sentence = NULL;
    int opt, tests = 0, self = 0;
    while ((opt = getopt(argc, argv, "k:l:c:a:r:C:m:o:s:T:tSRh")) != -1) {
        switch (opt) {
        case 'k': dir = optarg; break;
        case 'l': langname = optarg; break;
        case 'c': corpus = optarg; break;
        case 'a': add = optarg; break;
        case 'r': rev = optarg; break;
        case 'C': conf = optarg; break;
        case 'm': want = optarg; break;
        case 'o': who = optarg; break;
        case 's': sentence = optarg; break;
        case 't': tests = 1; break;
        case 'T': to = optarg; break;
        case 'R': remember = 1; break;
        case 'S': self = 1; break;
        default: usage();
        }
    }
    if (who) speaker = who; else who = "pump";
    if (know_load_dir(dir ? dir : "know") <= 0) {
        fprintf(stderr, "gramma: no usable knowledge file in '%s'\n", know_dir);
        return 1;
    }
    if (langname && !lang_find(langname)) {
        fprintf(stderr, "gramma: unknown language '%s'\n", langname);
        return 1;
    }

    if (tests) {
        int total, moved, snaps, failed = run_tests(stdout, &total, &moved, &snaps);
        printf("confirmed: %d hold, %d failed; snapshots: %d hold, %d moved\n",
               total - failed, failed, snaps - moved, moved);
        return failed != 0;
    }
    if (add) {
        if (!langname) usage();
        return learn(langname, who, sentence, add, stdout) != 0;
    }
    if (conf) {
        if (!langname) usage();
        return confirm(langname, who, conf, want, stdout) != 0;
    }
    if (rev) {
        if (!langname) usage();
        return unlearn(langname, rev, stdout) != 0;
    }
    if (corpus) return run_corpus(corpus, langname, self, stdout) < 0;

    const Lang *forced = langname ? lang_find(langname) : NULL;
    if (to && !(target = lang_find(to))) {
        fprintf(stderr, "gramma: unknown language '%s'\n", to);
        return 1;
    }
    talk_init();
    if (optind < argc) {
        char buf[MAX_LINE + 2] = "";
        for (int i = optind; i < argc; i++) {
            if (strlen(buf) + strlen(argv[i]) + 1 > MAX_LINE) { fputs("gramma: sentence too long\n", stderr); return 1; }
            if (i > optind) strcat(buf, " ");
            strcat(buf, argv[i]);
        }
        decode_text(buf, forced);
        return 0;
    }

    int tty = isatty(STDIN_FILENO);
    char *line = NULL;
    size_t cap = 0;
    for (;;) {
        if (tty) { fputs("> ", stdout); fflush(stdout); }
        if (getline(&line, &cap, stdin) < 0) break;
        line[strcspn(line, "\r\n")] = 0;
        if (!strcmp(line, ":q")) break;
        if (!line[strspn(line, " \t")]) continue;
        decode_text(line, forced);
        fflush(stdout);
    }
    free(line);
    return 0;
}
