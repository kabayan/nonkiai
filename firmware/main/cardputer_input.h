// Cardputer のビルド（CONFIG_NK_BOARD_CARDPUTER）だけ: キーボードのローマ字入力 → ひらがな → 画面に表示、Enter でしゃべる（cardputer_input.cpp）
#pragma once

void nk_cardputer_input_init(void);
void nk_cardputer_input_poll(void);   // main のループから 10 ms ごとに呼ぶ（キーを読み、変わったら描き直す）

namespace nk {
constexpr int kCardputerFaceHeight = 74;   // 画面（240×135）の上の顔の帯の高さ。その下が、しゃべった内容と入力欄
}
