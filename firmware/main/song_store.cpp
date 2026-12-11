#include "song_store.h"

#include <cstdlib>
#include <cstring>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"

#include "model_writer.h"
#include "nk_tts.h"
#include "song_check.h"
#include "voice_player.h"

// DLS-258: 本体に入っている 3 曲（firmware/data/songs。CMake の EMBED_TXTFILES が NUL 終端のテキストとして埋め込む）。ID 0〜2 の順。
// 名前は埋め込みの規則（ファイル名の英数字以外を _ に替えたもの）で、tools/test_song_store.py が、ファイルと CMakeLists.txt との対応を確かめる。
extern const char nk_song_text_jingle[] asm("_binary_S01_jingle_bells_ja_txt_start");
extern const char nk_song_text_donguri[] asm("_binary_S02_donguri_korokoro_txt_start");
extern const char nk_song_text_haru[] asm("_binary_S03_haru_yo_koi_txt_start");
// DLS-318: 英語の声の本体の 3 曲（nonkiTTS-dev bb2cd78 の tools/sing/songs/E01〜E03。lang=en の音素の譜）。英語の声の端末では ID 0〜2 がこちらを指す
extern const char nk_song_text_jingle_en[] asm("_binary_E01_jingle_bells_en_txt_start");
extern const char nk_song_text_twinkle_en[] asm("_binary_E02_twinkle_twinkle_en_txt_start");
extern const char nk_song_text_mary_en[] asm("_binary_E03_mary_had_a_little_lamb_en_txt_start");

namespace {

constexpr char kTag[] = "nk-song";
constexpr char kNvsNamespace[] = "nk_songs";
// 保存した曲は 1 曲 1 つの blob（曲のテキストそのまま。NUL は含まない）。キーの番号 = 足した曲の番号（1〜3 = 曲の ID 3〜5）。
constexpr const char *kNvsKey[NK_SONG_MAX_ADDED] = {"song1", "song2", "song3"};
// 本体の曲の「歌わない」印。u8 の bit i = 本体の曲 i（ID i）。印が 1 つも無いときはキーごと消す（NVS の項目を使わない）。
constexpr char kNvsKeyPresetOff[] = "preset_off";
// [0] = 日本語の声の 3 曲、[1] = 英語の声の 3 曲（DLS-318）。歌わない印（preset_off）は ID ごとで、2 つの組に同じ印が効く
const char *const kPreset[2][nk::kSongPresetCount] = {{nk_song_text_jingle, nk_song_text_donguri, nk_song_text_haru},
                                                      {nk_song_text_jingle_en, nk_song_text_twinkle_en, nk_song_text_mary_en}};
// 本体の曲の組: 声の言語（重みの語彙 85 = 英語）で選ぶ
inline unsigned preset_set() { return nk_tts_lang_en() ? 1u : 0u; }
constexpr TickType_t kLockWait = pdMS_TO_TICKS(1000);

struct Slot {
    bool used = false;               // NVS に blob がある
    bool ok = false;                 // 歌える（解析器で読めた）。読めない曲は一覧に残す（消せるように）が、「歌って」の候補にしない
    bool en = false;                 // 英語の曲（lang=en の行がある。DLS-314）
    uint16_t bytes = 0;
    char title[NK_SONG_TITLE_BYTES] = {};
};

SemaphoreHandle_t s_lock = nullptr;           // 下の状態と、歌の領域へ曲を移す一続きの操作（clear → append → sing）を、BLE・聞き取り・シリアルの間で直列にする
bool s_ready = false;
Slot s_slot[NK_SONG_MAX_ADDED];
uint8_t s_preset_off = 0;                     // 本体の曲の「歌わない」印（bit i = ID i。NVS の preset_off と同じ）
char s_preset_title[2][nk::kSongPresetCount][NK_SONG_TITLE_BYTES];   // 本体の曲の曲名（起動時に 1 回読む。[組][ID]）
uint16_t s_preset_bytes[2][nk::kSongPresetCount];                    // 本体の曲のテキストの大きさ
nk::SongStage s_stage;                        // 画面でためた曲
int s_previous = -1;                          // 前に歌った曲の ID（「歌って」と一覧から選んだ曲。再起動で忘れる）
char s_line[nk::kSongPlayerLineBytes];        // 歌の領域へ 1 行ずつ移すときの入れ物（スタックに置かない。BLE のホストタスクのスタックは 4 KB）

class Lock {
public:
    Lock() : held_(s_lock != nullptr && xSemaphoreTake(s_lock, kLockWait) == pdTRUE) {}
    ~Lock() { if (held_) xSemaphoreGive(s_lock); }
    Lock(const Lock &) = delete;
    Lock &operator=(const Lock &) = delete;
    bool held() const { return held_; }
private:
    bool held_;
};

// 解析器の作業領域（nk_sing_song、約 12 KB）。使う間だけ PSRAM に取る（常駐させない）。
nk_sing_song *work_alloc()
{
    void *p = heap_caps_malloc(sizeof(nk_sing_song), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return static_cast<nk_sing_song *>(p);
}

// 今の置き場の状態（s_lock を持って呼ぶ）。「歌って」の候補・消す・戻す・選んで歌うの判定（song_core.h）が見る。
nk::SongState state_locked()
{
    nk::SongState state;
    state.preset_off = s_preset_off;
    for (unsigned i = 0; i < NK_SONG_MAX_ADDED; ++i) {
        if (!s_slot[i].used) continue;
        state.added_used = static_cast<uint8_t>(state.added_used | (1u << i));
        if (s_slot[i].ok) state.added_ok = static_cast<uint8_t>(state.added_ok | (1u << i));
        if (s_slot[i].en) state.added_en = static_cast<uint8_t>(state.added_en | (1u << i));
    }
    state.voice_en = nk_tts_lang_en();
    return state;
}

// ID の曲名（本体の曲は起動時に読んだもの、保存した曲は覚えているもの）。ID は範囲内であること。
const char *title_of(unsigned id)
{
    return id < nk::kSongPresetCount ? s_preset_title[preset_set()][id] : s_slot[id - nk::kSongPresetCount].title;
}

uint16_t stage_bytes() { return static_cast<uint16_t>(s_stage.len); }

void set(nk_song_result_t *r, uint8_t reason, uint16_t line = 0, const char *message = nullptr)
{
    r->reason = reason;
    r->line = line;
    r->bytes = stage_bytes();
    r->message[0] = '\0';
    if (message) {
        const size_t n = nk::song_utf8_fit(message, sizeof(r->message) - 1);
        std::memcpy(r->message, message, n);
        r->message[n] = '\0';
    }
}

// 画面の命令が使えない間: 歌っている（歌の命令が待っている間を含む）
bool singing() { return voice_player_is_singing() || voice_player_speech_waiting(); }

// NVS（フラッシュ）を書く命令が使えない間: 歌っている・話している・モデルを書いている（NK_CTRL_VOICE_F0K と同じ）
bool flash_blocked() { return singing() || voice_player_is_playing() || nk_model_writer_busy(); }

uint8_t map_say(nk_say_result_t r)
{
    switch (r) {
    case NK_SAY_OK: return NK_SONG_OK;
    case NK_SAY_EMPTY: return NK_SONG_ERR_EMPTY;
    case NK_SAY_BUSY: case NK_SAY_LISTENING: case NK_SAY_MODEL_WRITE: return NK_SONG_ERR_BUSY;
    default: return NK_SONG_ERR_START;     // 声が使えない・待ち行列がいっぱい・移調が範囲外
    }
}

// text[0..len) を歌の領域（voice_player の song）へ 1 行ずつ移して歌い出す。s_lock を持って呼ぶ。
nk_say_result_t start_locked(const char *text, size_t len)
{
    if (!voice_player_song_clear()) return NK_SAY_BUSY;      // 歌っている最中・歌の命令が待っている間は書き換えない
    size_t pos = 0, n = 0;
    const char *line = nullptr;
    while (nk::song_next_line(text, len, &pos, &line, &n)) {
        if (n >= sizeof(s_line)) { voice_player_song_clear(); return NK_SAY_TOO_LONG; }
        std::memcpy(s_line, line, n);
        s_line[n] = '\0';
        if (!voice_player_song_append(s_line)) { voice_player_song_clear(); return NK_SAY_BUSY; }
    }
    return voice_player_sing(false, nk::kSongDefaultKey);
}

// 保存した曲 slot0（0 起点）を読む。成功したら確保した領域（free で返す）に NUL 終端で入れ、長さを *len に書く。
char *read_slot(unsigned slot0, size_t *len)
{
    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) != ESP_OK) return nullptr;
    char *buffer = nullptr;
    size_t size = 0;
    if (nvs_get_blob(handle, kNvsKey[slot0], nullptr, &size) == ESP_OK && size > 0 && size <= NK_SONG_MAX_BYTES) {
        buffer = static_cast<char *>(std::malloc(size + 1));
        if (buffer != nullptr && nvs_get_blob(handle, kNvsKey[slot0], buffer, &size) == ESP_OK) {
            buffer[size] = '\0';
            *len = size;
        } else {
            std::free(buffer);
            buffer = nullptr;
        }
    }
    nvs_close(handle);
    return buffer;
}

esp_err_t write_slot(unsigned slot0, const char *text, size_t len)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(handle, kNvsKey[slot0], text, len);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

esp_err_t erase_slot(unsigned slot0)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = nvs_erase_key(handle, kNvsKey[slot0]);
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

// 本体の曲の「歌わない」印を読む（無い・読めないときは印なし。本体の曲の bit 以外は捨てる）。
uint8_t read_preset_off()
{
    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) != ESP_OK) return 0;
    uint8_t value = 0;
    if (nvs_get_u8(handle, kNvsKeyPresetOff, &value) != ESP_OK) value = 0;
    nvs_close(handle);
    return static_cast<uint8_t>(value & nk::kSongPresetMask);
}

// 印を保存する。印が 1 つも無いときはキーごと消す（NVS の項目を使わず、印を付ける前と同じ状態に戻る）。
esp_err_t write_preset_off(uint8_t mask)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = mask != 0 ? nvs_set_u8(handle, kNvsKeyPresetOff, mask) : nvs_erase_key(handle, kNvsKeyPresetOff);
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

// 読んだ曲 text を解析器で確かめて、キャッシュの slot0 に曲名・大きさ・歌えるかを書く。work が無ければ確かめず歌えるとみなす（保存の前に確かめてある曲だけが NVS にある）。
void remember(unsigned slot0, const char *text, size_t len, nk_sing_song *work)
{
    Slot &slot = s_slot[slot0];
    slot.used = true;
    slot.bytes = static_cast<uint16_t>(len);
    slot.title[0] = '\0';
    nk_sing_title(text, slot.title, sizeof(slot.title));
    slot.en = nk::song_text_lang_en(text, len);
    slot.ok = work == nullptr || nk::song_check(text, len, work).reason == NK_SONG_OK;
}

void forget(unsigned slot0) { s_slot[slot0] = Slot{}; }

} // namespace

esp_err_t nk_song_store_init(void)
{
    if (s_lock == nullptr) s_lock = xSemaphoreCreateMutex();      // 2 回目（試験の再起動）は同じ mutex を使う
    if (s_lock == nullptr) return ESP_ERR_NO_MEM;
    s_ready = false;
    nk::song_stage_clear(&s_stage);
    s_previous = -1;
    for (unsigned i = 0; i < NK_SONG_MAX_ADDED; ++i) forget(i);
    s_preset_off = read_preset_off();
    unsigned off_count = 0;
    for (unsigned i = 0; i < nk::kSongPresetCount; ++i) {
        for (unsigned set = 0; set < 2; ++set) {
            s_preset_title[set][i][0] = '\0';
            nk_sing_title(kPreset[set][i], s_preset_title[set][i], sizeof(s_preset_title[set][i]));
            s_preset_bytes[set][i] = static_cast<uint16_t>(std::strlen(kPreset[set][i]));
        }
        const bool off = ((s_preset_off >> i) & 1u) != 0;
        if (off) ++off_count;
        ESP_LOGI(kTag, "本体の曲 ID %u: 「%s」 %u B / 英語の声「%s」 %u B%s", i, s_preset_title[0][i], static_cast<unsigned>(s_preset_bytes[0][i]),
                 s_preset_title[1][i], static_cast<unsigned>(s_preset_bytes[1][i]), off ? "（歌わない印あり）" : "");
    }
    nk::song_en_convert() = nk_tts_sing_en_score;   // DLS-320: 英語の声なら英字の歌詞を音素にして確かめる（起動の途中は前処理の要らない検査だけ）
    nk::song_en_release() = nk_tts_sing_en_free;
    nk_sing_song *work = work_alloc();      // 取れなければ確かめずに読む（下の remember が歌えるとみなす）
    unsigned found = 0;
    for (unsigned i = 0; i < NK_SONG_MAX_ADDED; ++i) {
        size_t len = 0;
        char *text = read_slot(i, &len);
        if (text == nullptr) continue;
        remember(i, text, len, work);
        ++found;
        ESP_LOGI(kTag, "保存した曲 %u: 「%s」 %u B%s", i + 1, s_slot[i].title, static_cast<unsigned>(len), s_slot[i].ok ? "" : "（歌えない曲: 候補にしません。消せます）");
        std::free(text);
    }
    heap_caps_free(work);
    s_ready = true;
    ESP_LOGI(kTag, "歌: 本体の曲 %u 曲（うち歌わない印 %u 曲）+ 保存した曲 %u 曲（上限 %u 曲・1 曲 %u B）/ 歌える曲 %u 曲", nk::kSongPresetCount, off_count, found,
             NK_SONG_MAX_ADDED, NK_SONG_MAX_BYTES, static_cast<unsigned>(__builtin_popcount(nk::song_singable_mask(state_locked()))));
    return ESP_OK;
}

bool nk_song_sing_random(void)
{
    Lock lock;
    if (!lock.held() || !s_ready) { ESP_LOGW(kTag, "[SONG] 歌えません: 置き場が使えません"); return false; }
    // 保存した曲を NVS から読めなかったら、その曲は候補から外して選び直す（1 回だけ。本体の曲は読み取り専用のデータなので必ず読める）
    for (int attempt = 0; attempt < 2; ++attempt) {
        const nk::SongState state = state_locked();
        const uint8_t mask = nk::song_sing_mask(state);       // 印の無い本体の曲 + 歌える保存した曲のうち、声の言語の曲（DLS-314）
        const int id = nk::song_choose(mask, esp_random(), s_previous);
        if (id < 0) {
            if (nk::song_singable_mask(state) != 0)
                ESP_LOGW(kTag, "[SONG] 歌えません: 声の言語（%s）の曲がありません（ほかの言語の曲は歌いません）", state.voice_en ? "英語" : "日本語");
            else
                ESP_LOGW(kTag, "[SONG] 歌えません: 歌える曲がありません（本体の曲は全部「歌わない」印つきで、保存した曲も無いか読めません。「戻す」で戻せます）");
            return false;
        }
        const unsigned slot = nk::song_slot_of_id(id);
        const char *text = nullptr;
        size_t len = 0;
        char *heap = nullptr;
        if (slot == 0) {
            text = kPreset[preset_set()][id];
            len = std::strlen(text);
        } else {
            heap = read_slot(slot - 1, &len);
            if (heap == nullptr) {
                ESP_LOGW(kTag, "[SONG] 保存した曲 %u を読めません: 候補から外します", slot);
                s_slot[slot - 1].ok = false;
                continue;
            }
            text = heap;
        }
        const nk_say_result_t r = start_locked(text, len);
        std::free(heap);
        if (r != NK_SAY_OK) {
            ESP_LOGW(kTag, "[SONG] 歌い出せません: %s", r == NK_SAY_EMPTY ? "曲が空です" : voice_player_say_result_text(r));
            return false;
        }
        ESP_LOGI(kTag, "[SONG] 歌います: %s 「%s」（候補 %u 曲、前の曲 ID %d → 今の曲 ID %d）", slot == 0 ? "本体の曲" : "保存した曲", title_of(static_cast<unsigned>(id)),
                 static_cast<unsigned>(__builtin_popcount(mask)), s_previous, id);
        s_previous = id;
        return true;
    }
    return false;
}

bool nk_song_voice_language_missing(void)
{
    Lock lock;
    if (!lock.held() || !s_ready) return false;
    const nk::SongState state = state_locked();
    return nk::song_singable_mask(state) != 0 && nk::song_sing_mask(state) == 0;
}

void nk_song_clear(nk_song_result_t *result)
{
    Lock lock;
    if (!lock.held() || !s_ready) { set(result, NK_SONG_ERR_STORAGE); return; }
    if (singing()) { set(result, NK_SONG_ERR_BUSY); return; }
    nk::song_stage_clear(&s_stage);
    set(result, NK_SONG_OK);
}

void nk_song_add(const uint8_t *line, size_t n, nk_song_result_t *result)
{
    Lock lock;
    if (!lock.held() || !s_ready) { set(result, NK_SONG_ERR_STORAGE); return; }
    if (singing()) { set(result, NK_SONG_ERR_BUSY); return; }
    const uint8_t reason = nk::song_stage_add(&s_stage, line, n);
    if (reason == NK_SONG_ERR_BAD_SONG) set(result, reason, static_cast<uint16_t>(s_stage.lines + 1), "1 行に NUL・改行は入れられません");
    else set(result, reason);
}

void nk_song_try(nk_song_result_t *result)
{
    Lock lock;
    if (!lock.held() || !s_ready) { set(result, NK_SONG_ERR_STORAGE); return; }
    if (singing()) { set(result, NK_SONG_ERR_BUSY); return; }
    if (s_stage.len == 0) { set(result, NK_SONG_ERR_EMPTY); return; }
    nk_sing_song *work = work_alloc();
    if (work == nullptr) { set(result, NK_SONG_ERR_STORAGE, 0, "メモリが足りません"); return; }
    const nk::SongCheck check = nk::song_check(s_stage.text, s_stage.len, work);
    heap_caps_free(work);
    if (check.reason != NK_SONG_OK) { set(result, check.reason, check.line, check.message); return; }
    const nk_say_result_t r = start_locked(s_stage.text, s_stage.len);
    set(result, map_say(r));
    ESP_LOGI(kTag, "[SONG] 試しに歌う: %s（ためた曲 %u B・%u 行）/ BLE ホストタスクのスタックの最小の空き %u B", r == NK_SAY_OK ? "受け付けました" : voice_player_say_result_text(r),
             static_cast<unsigned>(s_stage.len), s_stage.lines, static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
}

void nk_song_stop(nk_song_result_t *result)
{
    Lock lock;
    if (!lock.held() || !s_ready) { set(result, NK_SONG_ERR_STORAGE); return; }
    set(result, voice_player_sing_stop() ? NK_SONG_OK : NK_SONG_ERR_NOT_SINGING);
}

void nk_song_save(nk_song_result_t *result)
{
    Lock lock;
    if (!lock.held() || !s_ready) { set(result, NK_SONG_ERR_STORAGE); return; }
    if (flash_blocked()) { set(result, NK_SONG_ERR_BUSY); return; }
    if (s_stage.len == 0) { set(result, NK_SONG_ERR_EMPTY); return; }
    nk_sing_song *work = work_alloc();
    if (work == nullptr) { set(result, NK_SONG_ERR_STORAGE, 0, "メモリが足りません"); return; }
    const nk::SongCheck check = nk::song_check(s_stage.text, s_stage.len, work);
    heap_caps_free(work);                    // 確かめ終わり。以降は解析器を通さない（remember も nullptr で呼ぶ。BLE ホストタスクのスタックは 4 KB で、入れ子を 1 段浅くする）
    if (check.reason != NK_SONG_OK) { set(result, check.reason, check.line, check.message); return; }
    bool used[NK_SONG_MAX_ADDED];
    for (unsigned i = 0; i < NK_SONG_MAX_ADDED; ++i) used[i] = s_slot[i].used;
    const unsigned slot = nk::song_free_slot(used);
    if (slot == 0) { set(result, NK_SONG_ERR_FULL); return; }
    const esp_err_t err = write_slot(slot - 1, s_stage.text, s_stage.len);
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "[SONG] 保存できません: %s", esp_err_to_name(err));
        set(result, NK_SONG_ERR_STORAGE);
        return;
    }
    remember(slot - 1, s_stage.text, s_stage.len, nullptr);    // 保存したのは今確かめた曲そのもの
    ESP_LOGI(kTag, "[SONG] 保存しました: 番号 %u 「%s」 %u B / BLE ホストタスクのスタックの最小の空き %u B", slot, s_slot[slot - 1].title,
             static_cast<unsigned>(s_stage.len), static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    nk::song_stage_clear(&s_stage);      // 保存したら空にする（もう一度押しても同じ曲を重ねて保存しない）
    set(result, NK_SONG_OK);
}

void nk_song_play(uint8_t id, nk_song_result_t *result)
{
    Lock lock;
    if (!lock.held() || !s_ready) { set(result, NK_SONG_ERR_STORAGE); return; }
    if (singing()) { set(result, NK_SONG_ERR_BUSY); return; }
    const uint8_t verdict = nk::song_play_check(state_locked(), id);
    if (verdict != NK_SONG_OK) {
        // 読めない保存した曲は、解析器をもう一度通さず固定の文で返す（起動時に読めなかった曲。理由を示しても画面は直せない。消せる）
        set(result, verdict, 0, verdict == NK_SONG_ERR_BAD_SONG ? "保存した曲を読めません" : nullptr);
        ESP_LOGI(kTag, "[SONG] 選んで歌えません: ID %u は%s", static_cast<unsigned>(id), verdict == NK_SONG_ERR_BAD_SONG ? "読めない曲です"
                 : verdict == NK_SONG_ERR_OTHER_LANG ? "声と言語の違う曲です" : "歌える状態にありません（空・消してある）");
        return;
    }
    const char *text = nullptr;
    size_t len = 0;
    char *heap = nullptr;
    if (id < nk::kSongPresetCount) {
        text = kPreset[preset_set()][id];
        len = std::strlen(text);
    } else {
        heap = read_slot(id - nk::kSongPresetCount, &len);
        if (heap == nullptr) {
            ESP_LOGW(kTag, "[SONG] 保存した曲 %u を読めません", id - nk::kSongPresetCount + 1u);
            set(result, NK_SONG_ERR_STORAGE);
            return;
        }
        text = heap;
    }
    const nk_say_result_t r = start_locked(text, len);
    std::free(heap);
    const uint8_t reason = map_say(r);
    if (reason == NK_SONG_OK) s_previous = static_cast<int>(id);      // 次の「歌って」は、この曲を選ばない
    set(result, reason);
    ESP_LOGI(kTag, "[SONG] 選んで歌う: ID %u %s 「%s」: %s", static_cast<unsigned>(id), id < nk::kSongPresetCount ? "本体の曲" : "保存した曲", title_of(id),
             r == NK_SAY_OK ? "受け付けました" : voice_player_say_result_text(r));
}

void nk_song_delete(uint8_t id, nk_song_result_t *result)
{
    Lock lock;
    if (!lock.held() || !s_ready) { set(result, NK_SONG_ERR_STORAGE); return; }
    if (flash_blocked()) { set(result, NK_SONG_ERR_BUSY); return; }
    const uint8_t verdict = nk::song_delete_check(state_locked(), id);
    if (verdict != NK_SONG_OK) {
        if (verdict == NK_SONG_ERR_LAST_SONG) ESP_LOGI(kTag, "[SONG] 消せません: ID %u 「%s」は歌える最後の 1 曲です", static_cast<unsigned>(id), title_of(id));
        set(result, verdict);
        return;
    }
    if (id < nk::kSongPresetCount) {
        // 本体の曲: 曲そのものは読み取り専用のデータなので消さず、「歌わない」印を保存する。保存できなければ印は付けない
        const uint8_t next = static_cast<uint8_t>(s_preset_off | (1u << id));
        const esp_err_t err = write_preset_off(next);
        if (err != ESP_OK) {
            ESP_LOGW(kTag, "[SONG] 印を保存できません: %s", esp_err_to_name(err));
            set(result, NK_SONG_ERR_STORAGE);
            return;
        }
        s_preset_off = next;
        ESP_LOGI(kTag, "[SONG] 本体の曲を歌わない曲にしました: ID %u 「%s」（印 0x%02X）", static_cast<unsigned>(id), s_preset_title[preset_set()][id], static_cast<unsigned>(s_preset_off));
    } else {
        const unsigned slot0 = id - nk::kSongPresetCount;
        const esp_err_t err = erase_slot(slot0);
        if (err != ESP_OK) {
            ESP_LOGW(kTag, "[SONG] 消せません: %s", esp_err_to_name(err));
            set(result, NK_SONG_ERR_STORAGE);
            return;
        }
        ESP_LOGI(kTag, "[SONG] 消しました: 番号 %u 「%s」", slot0 + 1u, s_slot[slot0].title);
        forget(slot0);
    }
    if (s_previous == static_cast<int>(id)) s_previous = -1;      // 消した曲を「前に歌った曲」として残さない
    set(result, NK_SONG_OK);
}

void nk_song_restore(uint8_t id, nk_song_result_t *result)
{
    Lock lock;
    if (!lock.held() || !s_ready) { set(result, NK_SONG_ERR_STORAGE); return; }
    if (flash_blocked()) { set(result, NK_SONG_ERR_BUSY); return; }
    const uint8_t verdict = nk::song_restore_check(state_locked(), id);
    if (verdict != NK_SONG_OK) { set(result, verdict); return; }
    const uint8_t next = static_cast<uint8_t>(s_preset_off & ~(1u << id));
    const esp_err_t err = write_preset_off(next);
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "[SONG] 印を外せません: %s", esp_err_to_name(err));
        set(result, NK_SONG_ERR_STORAGE);
        return;
    }
    s_preset_off = next;
    ESP_LOGI(kTag, "[SONG] 本体の曲を戻しました: ID %u 「%s」（印 0x%02X）", static_cast<unsigned>(id), s_preset_title[preset_set()][id], static_cast<unsigned>(s_preset_off));
    set(result, NK_SONG_OK);
}

size_t nk_song_list(nk_song_info_t *out, size_t cap)
{
    Lock lock;
    if (!lock.held() || !s_ready) return 0;
    size_t total = 0;
    for (unsigned id = 0; id < nk::kSongIdCount; ++id) {
        const bool preset = id < nk::kSongPresetCount;
        const unsigned slot0 = preset ? 0 : id - nk::kSongPresetCount;
        if (!preset && !s_slot[slot0].used) continue;      // 空の番号は載せない（本体の曲は、消してあっても載せる）
        if (total < cap) {
            nk_song_info_t &item = out[total];
            item.id = static_cast<uint8_t>(id);
            item.flags = static_cast<uint8_t>(preset ? (((s_preset_off >> id) & 1u) != 0 ? NK_SONG_ITEM_DELETED : 0) : (s_slot[slot0].ok ? 0 : NK_SONG_ITEM_UNREADABLE));
            item.bytes = preset ? s_preset_bytes[preset_set()][id] : s_slot[slot0].bytes;
            std::memcpy(item.title, title_of(id), sizeof(item.title));
        }
        ++total;
    }
    return total < cap ? total : cap;      // 書いた件数
}

void nk_song_log_nvs(void)
{
    nvs_stats_t stats = {};
    const esp_err_t err = nvs_get_stats(nullptr, &stats);
    if (err == ESP_OK) {
        ESP_LOGI(kTag, "[NVS] エントリ: 使用 %u / 空き %u（うち使える %u）/ 全体 %u、名前空間 %u 個", static_cast<unsigned>(stats.used_entries),
                 static_cast<unsigned>(stats.free_entries), static_cast<unsigned>(stats.available_entries), static_cast<unsigned>(stats.total_entries),
                 static_cast<unsigned>(stats.namespace_count));
    } else {
        ESP_LOGW(kTag, "[NVS] 使用量を読めません: %s", esp_err_to_name(err));
    }
    Lock lock;
    if (!lock.held() || !s_ready) { ESP_LOGW(kTag, "[NVS] 曲の置き場が使えません"); return; }
    unsigned off_count = 0;
    for (unsigned i = 0; i < nk::kSongPresetCount; ++i) {
        const bool off = ((s_preset_off >> i) & 1u) != 0;
        if (off) ++off_count;
        ESP_LOGI(kTag, "[NVS]   本体の曲 ID %u: 「%s」%s", i, s_preset_title[preset_set()][i], off ? "（歌わない印あり）" : "");
    }
    unsigned count = 0, bytes = 0;
    for (unsigned i = 0; i < NK_SONG_MAX_ADDED; ++i) {
        if (!s_slot[i].used) continue;
        ++count;
        bytes += s_slot[i].bytes;
        ESP_LOGI(kTag, "[NVS]   保存した曲 %u: %u B 「%s」%s", i + 1, static_cast<unsigned>(s_slot[i].bytes), s_slot[i].title, s_slot[i].ok ? "" : "（歌えない曲）");
    }
    ESP_LOGI(kTag, "[NVS] 本体の曲の印 %u/%u 曲（preset_off=0x%02X）、保存した曲 %u/%u 曲（合計 %u B）。ためた曲 %u B・%u 行", off_count, nk::kSongPresetCount,
             static_cast<unsigned>(s_preset_off), count, NK_SONG_MAX_ADDED, bytes, static_cast<unsigned>(s_stage.len), s_stage.lines);
}
