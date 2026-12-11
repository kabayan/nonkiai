/* DLS-320: 英語の歌詞の曲を端末の上で音素の譜にする（nk_en_lyrics.h）。nonkiTTS-dev bb2cd78 の tools/sing/meta/en_score.py（build・parse_source・
 * words_of・g2p_words）と sing_en.c（cut・to_symbols）を C に移した。同じ曲から同じ記号の歌詞を書く（tools/test_en_lyrics.py が上流の譜と照らす）。 */
#include "nk_en_lyrics.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "en_front.h"
#include "mora_f0.h"

#define MAX_NOTES   640      /* nk_sing.h の NK_SING_MAX_UNITS と同じ */
#define MAX_PHRASES 96       /* NK_SING_MAX_PHRASES */
#define MAX_IDS     1024
#define MAX_TEXT    512      /* 1 句の英文 */
#define SEG_BYTES   48       /* 1 音節の記号（. でつないだもの） */

typedef struct {
    const char *lyric;   /* 歌詞の頭（score の中） */
    int lyric_n;         /* 歌詞の長さ（- を含む） */
    int syl_n;           /* 音節の字（- を除く。句読点を含む） */
    int cont;            /* 次の音符へ語が続く（歌詞の終わりの -） */
    int line;            /* 1 起点 */
} note_t;

typedef struct {
    note_t note[MAX_NOTES];
    int n_notes;
    int first[MAX_PHRASES + 1];   /* 句 p の音符は first[p]..first[p+1]-1 */
    int n_phrases;
    int lang_en;
} lyr_t;

static void ferr(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) return;
    va_list ap; va_start(ap, fmt); vsnprintf(err, n, fmt, ap); va_end(ap);
}

static int is_punct(char c) { return c == ',' || c == ';' || c == '.' || c == '!' || c == '?'; }
static int is_alpha(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

/* # 以降を除いた行の終わり（行の頭か空白の後の # だけ。C#4 の # は音名）。nk_sing_parse と同じ */
static const char *body_end(const char *a, const char *e) {
    for (const char *p = a; p < e; ++p)
        if (*p == '#' && (p == a || p[-1] == ' ' || p[-1] == '\t')) return p;
    return e;
}

static int is_header(const char *s, const char *e) {
    static const char *const kHead[] = {"bpm=", "BPM=", "transpose=", "title=", "key=", "hold=", "lang="};
    for (size_t i = 0; i < sizeof kHead / sizeof kHead[0]; ++i) {
        const size_t n = strlen(kHead[i]);
        if ((size_t)(e - s) >= n && strncmp(s, kHead[i], n) == 0) return 1;
    }
    return 0;
}

/* 曲を音符と句に分ける（en_score.py の parse_source）。英字の歌詞でない音符（音素の記号）は words = 0 のとき数えるだけ */
typedef int (*note_cb)(lyr_t *g, const char *lyric, int lyric_n, int line, char *err, size_t err_n);

static int walk(const char *score, lyr_t *g, int check, char *err, size_t err_n) {
    memset(g, 0, sizeof *g);
    int line = 0, open = 0;
    for (const char *a = score; *a;) {
        const char *e = a; while (*e && *e != '\n') ++e;
        ++line;
        const char *be = body_end(a, e);
        const char *s = a; while (s < be && (*s == ' ' || *s == '\t' || *s == '\r')) ++s;
        const char *t = be; while (t > s && (t[-1] == ' ' || t[-1] == '\t' || t[-1] == '\r')) --t;
        if (s < t) {
            if (is_header(s, t)) {
                if (t - s >= 5 && strncmp(s, "lang=", 5) == 0) {
                    const char *v = s + 5; while (v < t && *v == ' ') ++v;
                    g->lang_en = (t - v == 2 && strncmp(v, "en", 2) == 0);
                }
            } else {
                for (const char *q = s; q < t;) {
                    while (q < t && (*q == ' ' || *q == '\t' || *q == '\r')) ++q;
                    if (q >= t) break;
                    const char *te = q; while (te < t && *te != ' ' && *te != '\t' && *te != '\r') ++te;
                    const char *c1 = q; while (c1 < te && *c1 != ':') ++c1;
                    const char *c2 = c1 < te ? c1 + 1 : te; while (c2 < te && *c2 != ':') ++c2;
                    int colons = 0; for (const char *x = q; x < te; ++x) colons += *x == ':';
                    if (colons != 2) {
                        if (check) { ferr(err, err_n, "%d 行目: 歌詞:音名:拍 の形で書いてください", line); return -1; }
                        q = te; continue;
                    }
                    const int rest = (c1 - q == 1 && q[0] == '-') || (c2 - c1 - 1 == 1 && (c1[1] == 'R' || c1[1] == 'r'));
                    if (rest) {
                        if (open) {
                            if (check && g->note[g->n_notes - 1].cont) { ferr(err, err_n, "%d 行目: 語が休符をまたいでいます", line); return -1; }
                            if (g->n_phrases >= MAX_PHRASES) { ferr(err, err_n, "句が多すぎます（%d 句まで）", MAX_PHRASES); return -1; }
                            g->first[++g->n_phrases] = g->n_notes; open = 0;
                        }
                        q = te; continue;
                    }
                    if (g->n_notes >= MAX_NOTES) { ferr(err, err_n, "音符が多すぎます（%d 個まで）", MAX_NOTES); return -1; }
                    note_t *n = &g->note[g->n_notes];
                    n->lyric = q; n->lyric_n = (int)(c1 - q); n->line = line;
                    n->cont = n->lyric_n > 1 && q[n->lyric_n - 1] == '-';
                    n->syl_n = n->lyric_n - n->cont;
                    if (check) {   /* 英字と '、句読点は終わりにだけ、英字が 1 つ以上（en_score.py の LYRIC_OK） */
                        int i = 0, letter = 0;
                        while (i < n->syl_n && (is_alpha(q[i]) || q[i] == '\'')) letter |= is_alpha(q[i++]);
                        while (i < n->syl_n && is_punct(q[i])) ++i;
                        if (i != n->syl_n || !letter) {
                            ferr(err, err_n, "%d 行目: 英語の歌詞は英字と ' で書いてください（句読点 , ; . ! ? は音節の終わりにだけ）: %.*s", line, n->lyric_n, q);
                            return -1;
                        }
                    }
                    if (!open) { g->first[g->n_phrases] = g->n_notes; open = 1; }
                    ++g->n_notes;
                    q = te;
                }
            }
        }
        a = *e ? e + 1 : e;
    }
    if (open) {
        if (check && g->note[g->n_notes - 1].cont) { ferr(err, err_n, "曲の終わりで語が続いています"); return -1; }
        if (g->n_phrases >= MAX_PHRASES) { ferr(err, err_n, "句が多すぎます（%d 句まで）", MAX_PHRASES); return -1; }
        g->first[++g->n_phrases] = g->n_notes;
    }
    return 0;
}

int nk_en_lyrics_needed(const char *score) {
    if (!score) return 0;
    lyr_t *g = malloc(sizeof *g);
    if (!g) return 0;
    int words = 0;
    if (walk(score, g, 0, NULL, 0) == 0 && g->lang_en) {
        for (int i = 0; i < g->n_notes && !words; ++i) {
            int digit = 0;
            for (int k = 0; k < g->note[i].lyric_n; ++k) digit |= g->note[i].lyric[k] >= '0' && g->note[i].lyric[k] <= '9';
            words = !digit;     /* 音素の記号の音符には母音の強勢の数字がちょうど 1 つある。英字の歌詞には数字が無い */
        }
    }
    free(g);
    return words;
}

/* ids → 記号（sing_en.c の to_symbols）。sym_pos[i] = 記号 i の頭のトークンの位置 */
static int to_symbols(const int32_t *ids, int n, int *sym_pos, char (*names)[8], int cap) {
    int ns = 0;
    for (int p = 1; p < n; ++p) {
        const int32_t v = ids[p];
        if (ns >= cap) return -1;
        if (v == 2 || v == 1) continue;
        if (v == 0) {
            if (ids[p - 1] == 0) { sym_pos[ns] = p; strcpy(names[ns++], "_"); }
            continue;
        }
        if (v == EN_FRONT_WB) { sym_pos[ns] = p; strcpy(names[ns++], "|"); continue; }
        if (v == 3) { sym_pos[ns] = p; strcpy(names[ns++], "?"); continue; }
        if (v == EN_FRONT_STRESS1 || v == EN_FRONT_STRESS2) {
            int q = p + 1; while (q < n && ids[q] == 0) ++q;
            const char *nm = q < n ? en_id_symbol(ids[q]) : NULL;
            if (!nm || ids[q] < 67) return -1;
            sym_pos[ns] = p; snprintf(names[ns++], 8, "%s%d", nm, v == EN_FRONT_STRESS1 ? 1 : 2);
            p = q; continue;
        }
        const char *nm = en_id_symbol(v);
        if (!nm) return -1;
        sym_pos[ns] = p;
        if (v >= 67) snprintf(names[ns++], 8, "%s0", nm); else snprintf(names[ns++], 8, "%s", nm);
    }
    return ns;
}

typedef struct {
    int32_t ids[MAX_IDS];
    nonki_mora mo[MAX_IDS];
    int sym_pos[MAX_IDS];
    char names[MAX_IDS][8];
    int syl_of[MAX_IDS];          /* 記号 i の音節 */
    char text[MAX_TEXT];
    char seg[MAX_NOTES][SEG_BYTES];
} work_t;

/* 句の英文（語をつなぎ、句読点を除く。en_score.py の words_of）。語の数を返す */
static int phrase_text(const lyr_t *g, int p, char *out, size_t cap) {
    size_t n = 0; int words = 0, in_word = 0;
    for (int i = g->first[p]; i < g->first[p + 1]; ++i) {
        const note_t *nt = &g->note[i];
        if (!in_word && words > 0) { if (n + 1 >= cap) return -1; out[n++] = ' '; }
        for (int k = 0; k < nt->syl_n; ++k) {
            if (is_punct(nt->lyric[k])) continue;
            if (n + 1 >= cap) return -1;
            out[n++] = nt->lyric[k];
        }
        if (!in_word) ++words;
        in_word = nt->cont;
    }
    out[n] = '\0';
    return words;
}

int nk_en_lyrics_convert(const char *score, char *out, size_t out_n, nk_en_ids_fn to_ids, void *ctx, char *err, size_t err_n) {
    if (err && err_n) err[0] = '\0';
    lyr_t *g = malloc(sizeof *g);
    work_t *w = malloc(sizeof *w);
    int ret = -1;
    if (!g || !w) { ferr(err, err_n, "英語の歌詞の作業領域を確保できません"); goto done; }
    if (walk(score, g, 1, err, err_n) != 0) goto done;
    if (!g->lang_en) { ferr(err, err_n, "英語の曲には lang=en の行を書いてください"); goto done; }
    if (g->n_notes == 0) { ferr(err, err_n, "楽譜が空です"); goto done; }
    for (int p = 0; p < g->n_phrases; ++p) {
        const int first = g->first[p], count = g->first[p + 1] - first, line = g->note[first].line;
        const int n_words = phrase_text(g, p, w->text, sizeof w->text);
        if (n_words < 0) { ferr(err, err_n, "%d 行目: 句が長すぎます", line); goto done; }
        int32_t n_ids = 0;
        if (to_ids(ctx, w->text, strlen(w->text), w->ids, MAX_IDS, &n_ids) != 0) { ferr(err, err_n, "%d 行目: 英語の前処理が失敗しました（%s）", line, w->text); goto done; }
        int anom = 0;
        const int M = nonki_build_syllables_en(w->ids, (int)n_ids, w->mo, MAX_IDS, &anom);
        const int ns = to_symbols(w->ids, (int)n_ids, w->sym_pos, w->names, MAX_IDS);
        if (M < 0 || ns < 0) { ferr(err, err_n, "%d 行目: 音節を数えられません（%s）", line, w->text); goto done; }
        /* 記号を音節に配る（sing_en.c の cut。音節の頭は次の音節の a） */
        int k = 0;
        for (int i = 0; i < ns; ++i) {
            if (i > 0 && k + 1 < M && w->sym_pos[i] >= w->mo[k + 1].a) ++k;
            w->syl_of[i] = k;
        }
        const int n_segs = ns > 0 ? w->syl_of[ns - 1] + 1 : 0;
        /* 語ごとの母音の数（g2p_words: | と _ で語を区切り、? は除く）と、書いた語の音符の数を照らす */
        int wi = 0, vow = 0, has = 0, ni = first;
        for (int i = 0; i <= ns; ++i) {
            const int sep = i == ns || strcmp(w->names[i], "|") == 0 || strcmp(w->names[i], "_") == 0;
            if (!sep) {
                if (strcmp(w->names[i], "?") != 0) {
                    has = 1;
                    const size_t l = strlen(w->names[i]);
                    vow += w->names[i][l - 1] >= '0' && w->names[i][l - 1] <= '9';
                }
                continue;
            }
            if (!has) continue;
            if (wi >= n_words) { ferr(err, err_n, "%d 行目の句「%s」: 語の数が合いません（書いた語 %d）", line, w->text, n_words); goto done; }
            int notes = 0, start = ni;
            while (ni < first + count) { const int c = g->note[ni++].cont; ++notes; if (!c) break; }
            if (vow != notes) {
                char word[64]; size_t wl = 0;
                for (int j = start; j < start + notes; ++j)
                    for (int c = 0; c < g->note[j].syl_n && wl + 1 < sizeof word; ++c)
                        if (!is_punct(g->note[j].lyric[c])) word[wl++] = g->note[j].lyric[c];
                word[wl] = '\0';
                ferr(err, err_n, "%d 行目: 「%s」は %d 音節、書いた音符は %d です（音節ごとに - で区切って音符を合わせるか、語を替えてください）",
                     g->note[start].line, word, vow, notes);
                goto done;
            }
            ++wi; vow = 0; has = 0;
        }
        if (wi != n_words) { ferr(err, err_n, "%d 行目の句「%s」: 語の数が合いません（書いた語 %d、前処理の語 %d）", line, w->text, n_words, wi); goto done; }
        if (anom) { ferr(err, err_n, "%d 行目の句「%s」: 母音の無い語が %d 個あります", line, w->text, anom); goto done; }
        if (M != count || n_segs != count) { ferr(err, err_n, "%d 行目の句「%s」: 音節 %d、音符 %d", line, w->text, M, count); goto done; }
        for (int s = 0; s < count; ++s) w->seg[first + s][0] = '\0';
        for (int i = 0; i < ns; ++i) {
            char *sg = w->seg[first + w->syl_of[i]];
            const size_t l = strlen(sg);
            if (l + strlen(w->names[i]) + 2 > SEG_BYTES) { ferr(err, err_n, "%d 行目: 音節が長すぎます", line); goto done; }
            if (l) sg[l] = '.', sg[l + 1] = '\0';
            strcat(sg, w->names[i]);
        }
    }
    /* 書き出す: 行ごとにコメントを除き、音符の歌詞だけを記号に置き換える（音名・拍・見出し・休符はそのまま） */
    {
        size_t o = 0; int ni = 0;
#define PUT(src, len) do { const size_t L_ = (size_t)(len); if (o + L_ + 1 > out_n) { ferr(err, err_n, "音素の譜が大きすぎます（%u B まで）", (unsigned)out_n); goto done; } memcpy(out + o, (src), L_); o += L_; } while (0)
        for (const char *a = score; *a;) {
            const char *e = a; while (*e && *e != '\n') ++e;
            const char *be = body_end(a, e);
            const char *t = be; while (t > a && (t[-1] == ' ' || t[-1] == '\t' || t[-1] == '\r')) --t;
            const char *q = a;
            while (ni < g->n_notes && g->note[ni].lyric >= a && g->note[ni].lyric < t) {
                const note_t *nt = &g->note[ni];
                PUT(q, nt->lyric - q);
                PUT(w->seg[ni], strlen(w->seg[ni]));
                q = nt->lyric + nt->lyric_n;
                ++ni;
            }
            PUT(q, t - q);
            if (*e) PUT("\n", 1);      /* 行の数を変えない（解析器の「N 行目」が元の曲の行を指す） */
            a = *e ? e + 1 : e;
        }
#undef PUT
        out[o] = '\0';
    }
    ret = 0;
done:
    free(g);
    free(w);
    return ret;
}

int nk_en_lyrics_check(const char *score, char *err, size_t err_n) {
    if (err && err_n) err[0] = '\0';
    lyr_t *g = malloc(sizeof *g);
    if (!g) { ferr(err, err_n, "英語の歌詞の作業領域を確保できません"); return -1; }
    int r = walk(score, g, 1, err, err_n);
    if (r == 0 && !g->lang_en) { ferr(err, err_n, "英語の曲には lang=en の行を書いてください"); r = -1; }
    if (r == 0 && g->n_notes == 0) { ferr(err, err_n, "楽譜が空です"); r = -1; }
    free(g);
    return r;
}

int nk_en_lyrics_display(const char *score, char *out, size_t out_n) {
    lyr_t *g = malloc(sizeof *g);
    if (!g || !out || out_n == 0) { free(g); return -1; }
    int ret = -1;
    if (walk(score, g, 0, NULL, 0) == 0) {
        size_t o = 0;
        ret = g->n_phrases;
        for (int p = 0; p < g->n_phrases && ret >= 0; ++p) {
            if (p > 0) { if (o + 2 > out_n) { ret = -1; break; } out[o++] = '\n'; }
            for (int i = g->first[p]; i < g->first[p + 1]; ++i) {
                const note_t *nt = &g->note[i];
                const int space = !nt->cont && i + 1 < g->first[p + 1];
                if (o + (size_t)nt->syl_n + 2 > out_n) { ret = -1; break; }
                memcpy(out + o, nt->lyric, (size_t)nt->syl_n); o += (size_t)nt->syl_n;
                if (space) out[o++] = ' ';
            }
        }
        out[ret >= 0 ? o : 0] = '\0';
    }
    free(g);
    return ret;
}
