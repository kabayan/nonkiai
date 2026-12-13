// 開発用: 録った窓（NONKIAI_DUMP_DIR の 16 kHz モノラル WAV）を、起動語のモデルにかけ直して確率を出す（音は出さない）。
//   kws_eval <倍率> <wav>...   倍率は、窓に掛ける大きさ（1 = そのまま）
// EQ（firmware の CONFIG_NONKIKWS_WAKEHUBERT_EQ と同じマイクの補正）あり・なしは、組むときの -DNONKIKWS_WH_EQ=1 で決める（zero/CMakeLists.txt の kws_eval / kws_eval_eq）
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

#include "nonkikws_backend.h"
#include "nonkikws_intents.h"

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: kws_eval <gain> <wav>...\n"); return 2; }
    const float gain = static_cast<float>(atof(argv[1]));
    const nonkikws_backend_t *be = nonkikws_backend_default();
    nonkikws_backend_config_t cfg{};
    cfg.weights_partition = "stt32w";
    cfg.weights_copy = NONKIKWS_WEIGHTS_COPY_ALL;
    if (be->init(&cfg) != ESP_OK) { fprintf(stderr, "init failed\n"); return 1; }
    const size_t nc = be->class_count();
    const nonkikws_semantic_id_t *ids = be->semantic_ids();
    std::vector<float> sc(nc);
    for (int a = 2; a < argc; ++a) {
        FILE *f = fopen(argv[a], "rb");
        if (!f) { perror(argv[a]); continue; }
        fseek(f, 44, SEEK_SET);   // shortcut: dump の WAV は 44 B のヘッダだけ
        std::vector<int16_t> pcm;
        int16_t b[4096];
        for (size_t k; (k = fread(b, 2, 4096, f)) > 0;) pcm.insert(pcm.end(), b, b + k);
        fclose(f);
        for (auto &x : pcm) x = static_cast<int16_t>(std::clamp(static_cast<int>(x * gain), -32768, 32767));
        const int r = be->infer(pcm.data(), pcm.size(), sc.data(), nc);
        if (r != 0) { printf("%-28s no speech (%d)\n", argv[a], r); continue; }
        std::vector<std::pair<float, int>> v;
        float wake = 0;
        for (size_t i = 0; i < nc; ++i) {
            v.push_back({sc[i], ids[i]});
            if (ids[i] == NONKIKWS_INTENT_NONKICHAN) wake = sc[i];
        }
        std::sort(v.rbegin(), v.rend());
        printf("%-28s wake %.3f | top %d:%.2f %d:%.2f %d:%.2f\n", argv[a], wake, v[0].second, v[0].first, v[1].second, v[1].first, v[2].second, v[2].first);
    }
    return 0;
}
