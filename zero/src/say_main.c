// nonkiai-say: Cardputer Zero の上で TTS を試す。nonkiai-say "こんにちは" [-o out.wav]
// -o が無ければ PulseAudio（PipeWire）で鳴らす。合成の速さ（xRT）を標準エラーに出す。
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <pulse/simple.h>

#include "esp_timer.h"
#include "nk_tts.h"

#define SR 22050

typedef struct { FILE *wav; pa_simple *pa; size_t n; } out_t;

static bool on_samples(const int16_t *s, size_t n, size_t total, void *u) {
    (void)total;
    out_t *o = (out_t *)u;
    if (o->wav) fwrite(s, sizeof *s, n, o->wav);
    if (o->pa && pa_simple_write(o->pa, s, n * sizeof *s, NULL) < 0) return false;
    o->n += n;
    return true;
}

static void wav_header(FILE *f, uint32_t samples) {
    const uint32_t data = samples * 2, riff = 36 + data, sr = SR, br = SR * 2, fmt_len = 16;
    const uint16_t pcm = 1, ch = 1, align = 2, bits = 16;
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&fmt_len, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f);
    fwrite(&br, 4, 1, f); fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
}

int main(int argc, char **argv) {
    const char *text = NULL, *wav_path = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) wav_path = argv[++i];
        else text = argv[i];
    }
    if (!text) { fprintf(stderr, "usage: nonkiai-say <文> [-o out.wav]\n"); return 2; }

    const int64_t t0 = esp_timer_get_time();
    if (nk_tts_init() != ESP_OK) { fprintf(stderr, "nk_tts_init failed\n"); return 1; }
    fprintf(stderr, "init %.1f ms\n", (esp_timer_get_time() - t0) / 1000.0);

    out_t o = {0};
    if (wav_path) {
        o.wav = fopen(wav_path, "wb");
        if (!o.wav) { perror(wav_path); return 1; }
        wav_header(o.wav, 0);
    } else {
        const pa_sample_spec ss = {PA_SAMPLE_S16LE, SR, 1};
        int err = 0;
        o.pa = pa_simple_new(NULL, "nonkiai", PA_STREAM_PLAYBACK, NULL, "voice", &ss, NULL, NULL, &err);
        if (!o.pa) { fprintf(stderr, "pa_simple_new failed: %d\n", err); return 1; }
    }
    const int64_t t1 = esp_timer_get_time();
    const esp_err_t r = nk_tts_synthesize_text_stream(text, on_samples, &o);
    const double synth_s = (esp_timer_get_time() - t1) / 1e6, audio_s = (double)o.n / SR;
    fprintf(stderr, "synth %s: %.3f s for %.3f s audio (xRT %.3f, playback included when playing)\n",
            r == ESP_OK ? "ok" : "FAILED", synth_s, audio_s, audio_s > 0 ? synth_s / audio_s : 0.0);
    int io_err = 0;
    if (o.wav) {   // 書けなかった（ディスクがいっぱいなど）ときは、途中までの WAV を成功として残さない
        wav_header(o.wav, (uint32_t)o.n);
        io_err = ferror(o.wav) != 0;
        if (fclose(o.wav) != 0) io_err = 1;
        if (io_err) fprintf(stderr, "%s: 書き込みに失敗\n", wav_path);
    }
    if (o.pa) {   // 鳴らし終わる前に音のサーバーが切れたら、最後まで鳴っていないので失敗にする
        int pa_err = 0;
        if (pa_simple_drain(o.pa, &pa_err) < 0) { fprintf(stderr, "再生に失敗: %d\n", pa_err); io_err = 1; }
        pa_simple_free(o.pa);
    }
    return r == ESP_OK && !io_err ? 0 : 1;
}
