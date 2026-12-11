# 本体に入れる歌の曲（DLS-258）

起動語の「歌って」（19 出力以上のモデル。現行の既定は「ありがとう」入りの 20 出力。18 出力の組は 2026-12-04 に使わないと決めて消した）で歌う、本体に最初から入っている 3 曲。`firmware/main/CMakeLists.txt` の `EMBED_TXTFILES` でアプリに埋め込む（LittleFS・別パーティションは使わない）。

| ファイル | 曲 | 由来 |
|---|---|---|
| `S01_jingle_bells_ja.txt` | ジングルベル | 旋律はパブリックドメイン（James Lord Pierpont, 1857）。日本語歌詞はこのプロジェクトのために書いたオリジナル |
| `S02_donguri_korokoro.txt` | どんぐりころころ | 作詞 青木存義・作曲 梁田貞。著作権の保護期間は満了 |
| `S03_haru_yo_koi.txt` | 春よ来い | 童謡。作詞 相馬御風・作曲 弘田龍太郎。著作権の保護期間は満了 |

3 ファイルとも、姉妹プロジェクト sing32（`~/workspace/sing32`）の `server/songs/` の同名ファイルを、コミット `6f4ab53` からそのまま（バイト単位で同一に）写したもの。**中身を変えるときは sing32 側と揃える**（`key=` / `hold=` は曲の中に書いてある。基準の声 female2pf で歌うときの値として読まれ、別の声（man6qx など）で歌うときは、その声の既定の移調（声の記録の NKVS の値。NKVS の無い声は female2pf と同じ値で、何も変わらない）との差が足され、止める位置 3 はその声の止める位置に替わる。DLS-290 / DLS-291。`nk_sing.h` の `nk_sing_adapt_voice`）。

## 英語の声の 3 曲（DLS-318）

英語の声（重みの語彙 85）の端末では、本体の曲 ID 0〜2 が次の 3 曲になる（日本語の 3 曲は歌わない。「歌わない」印は ID ごとで両方の組に効く）。

| ファイル | 曲 | 由来 |
|---|---|---|
| `E01_jingle_bells_en.txt` | Jingle Bells | 詞・旋律 James Lord Pierpont（1857）。パブリックドメイン |
| `E02_twinkle_twinkle_en.txt` | Twinkle Twinkle Little Star | 詞 Jane Taylor（1806）・旋律 フランスの古謡。パブリックドメイン |
| `E03_mary_had_a_little_lamb_en.txt` | Mary Had a Little Lamb | 詞 Sarah Josepha Hale（1830）・旋律 Lowell Mason。パブリックドメイン |

3 ファイルとも nonkiTTS-dev の `tools/sing/songs/en_src/` の書き手の曲（`E01_jingle_bells.txt` など、`_en` の無い名前）を、コミット `bb2cd78` からそのまま（バイト単位で同一に）写した（DLS-320）。`lang=en` の英字の歌詞の曲（1 音符に 1 音節。語を音節で区切るときは続く音節がある音符の歌詞の終わりに `-`、例 `Twin-:G3:1 kle,:G3:1`）で、端末が歌う前に音素の譜にする（`firmware/components/sanotts_embed/nk_en_lyrics.c`。PC の前処理 nonkiTTS-dev の `tools/sing/meta/en_score.py` と同じ規則で、同じ記号になることを `tools/test_en_lyrics.py` が `tools/fixtures/en_phoneme_scores/`〔PC の前処理が書いた音素の譜〕と照らす）。字幕には書いた語を出す。音素の譜（PC の前処理が書いたもの）も、そのまま歌える（字幕は出さない）。

## 書式（`firmware/components/sanotts_embed/nk_sing.h` が解釈する）

- 1 行に `かな:音名:拍` をスペースで並べる。休符は `-:R:拍`。1 つの音符の歌詞は 1 かなが基本で、複数かなは前のかなが主・後ろは短くなる
- 見出し: `title=曲名`（歌う前の「<曲名>を歌うね。」に使う）/ `bpm=` / `key=`（移調。-24〜24。音符より前に書く）/ `hold=`（1〜32）
- `#` から行末まではコメント（行の頭か空白の後の `#` だけ。`C#4` の `#` は音名）

追加した曲（設定の画面から送って NVS に保存する曲）も同じ書式で、1 曲 1,536 B まで・最大 3 曲。
