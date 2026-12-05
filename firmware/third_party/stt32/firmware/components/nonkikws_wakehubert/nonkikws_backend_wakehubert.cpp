/*
 * nonkikws_backend_t over the wakehubert core. The exported output order
 * matches the stable nonkikws_intent_t semantic IDs (DLS-240, DLS-1109).
 */
#include "nonkikws_intents.h"
#include "nonkikws_backend.h"
#include "nonkikws_wakehubert.h"

/* Output position i is semantic ID i. The application's masks select which IDs it handles. */
static_assert(NONKIKWS_INTENT_NONKICHAN == 17, "the wake word must be output 17");
static_assert(NONKIKWS_INTENT_SING == 18, "intents are only appended: 歌って stays output 18 so existing images keep their IDs");
static_assert((int)NONKIKWS_INTENT_COUNT <= NONKIKWS_WH_MAX_CLASSES, "public IDs must fit in the semantic mask");

struct SemanticIds {
    nonkikws_semantic_id_t v[NONKIKWS_WH_MAX_CLASSES];
    constexpr SemanticIds() : v() {
        for (int i = 0; i < NONKIKWS_WH_MAX_CLASSES; i++) v[i] = (nonkikws_semantic_id_t)i;
    }
};
static constexpr SemanticIds kSemanticIds{};

static const nonkikws_semantic_id_t *wh_semantic_ids(void) {
    return nonkikws_wakehubert_class_count() ? kSemanticIds.v : nullptr;
}
static int wh_infer(const int16_t *pcm, size_t n, float *scores, size_t count) {
    return nonkikws_wakehubert_infer(pcm, n, scores, count, nullptr);
}

static const nonkikws_backend_t kBackend = {
    nonkikws_wakehubert_init, nonkikws_wakehubert_deinit, nonkikws_wakehubert_class_count, wh_semantic_ids, wh_infer,
};

extern "C" const nonkikws_backend_t *nonkikws_backend_default(void) { return &kBackend; }
