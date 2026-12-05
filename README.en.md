# nonkiai

English | [日本語](README.md)

nonkiai (Nonki-chan AI) is firmware that lets you play with plush toys and other toys by voice, using only an M5Stack ATOMS3R (ESP32-S3) and a Voice Base. Call it "Nonki-chan" or tap the body, and it works out the intent of what you said and answers in a voice. Both speech recognition and speech synthesis run on the microcontroller; it does not connect to the internet.

This repository is a snapshot synced from the development repository. It does not carry that history.

## What's new

- 2026-12-05 [Recognizes "arigato" (thank you); BLE device name is now nonkiai](#features): plush mode now replies to "arigato" (20 outputs), the Bluetooth device name is now `nonkiai`, and one app can swap recognition models with different output counts (19-21 outputs)
- 2026-12-03 [It can sing now](#sing): call "Nonki-chan", then say "utatte" (sing), and it sings one song in its current voice. Three songs are built in, and you can add more from the settings page
- 2026-12-02 [Moving a servo (Nakayoshi! Robokko kit)](#servo): the settings page can now try servo angles and stop the blink motion so the horn can be attached (calibration)
- 2026-12-01 [SG90 servo option](#servo): the servo swings slowly while speaking and moves a little with each blink when idle
- 2026-12-01 [v5 pf voices by default](#features): the default voice models are now female2pf and man2pf

## Contents

- [What it solves](#s1)
- [Main features](#features)
- [Technology and requirements](#s3)
- [Demo video](#s4)
- [Using the public site](#s5)
- [Build](#s6)
- [Flashing the device](#s7)
  - [Flash without building (easiest)](#s8)
  - [Where the files are](#s9)
  - [Flashing over USB (first time)](#s10)
    - [User dictionary (optional)](#s11)
  - [Flashing from the browser](#s12)
    - [Flashing over Bluetooth](#s13)
    - [Write the whole image (the same set as idf.py flash)](#s14)
- [Opening the settings page](#s15)
- [Singing](#sing)
- [Moving a servo (Nakayoshi! Robokko kit)](#servo)
- [License](#s17)

<a id="s1"></a>

## What it solves

It is for people who want to add AI features to their toys. If you want a plush toy to answer when you talk to it, or a toy to move when you give a voice command, most approaches need a cloud service or a smartphone. nonkiai does wake-up detection, intent recognition and spoken replies on the microcontroller, with only an ATOMS3R and a Voice Base (parts cost under 5,000 yen).

<a id="features"></a>

## Main features

- Two ways to start listening: tap the body, or call "Nonki-chan".
- It does not transcribe what you say; it recognizes what you want (the intent). There are 19 intents: forward, backward, right, left, name, weather, time, energy, praise, yes, no, good morning, good night, up, down, stop, start, sing, thank you.
- Two recognition modes. Plush mode is for conversation; toy mode sends forward, backward, right and left by infrared.
- Replies are spoken by on-device speech synthesis. Two voices are included: the female voice female2pf and the male voice man2pf (the v5 pf voices; the default is female2pf). A voice model can be made from about 10 seconds of recorded voice (the training code is not in this repository). Generation speed: measured on 2026-11-13 on an ATOMS3R (the speech synthesis work area is in PSRAM) with the v5 female2 (a pre-pf voice; not re-measured with the pf voices included here), the steady-state xRT was 0.65-0.71 over 45 Japanese utterances 0.98-7.0 seconds long (the median time to generate 92.88 ms of audio divided by 92.88 ms; below 1 means it is generated faster than it is spoken). There were no playback underruns (the sound never broke up because synthesis fell behind). Audio is played back while it is being generated.
- Say "utatte" (sing) and it sings in its current voice. Three songs are built in (Jingle Bells, Donguri Korokoro, Haru yo Koi), and up to three more can be added from the settings page ([Singing](#sing)).
- The infrared output can be the built-in IR LED or an external IR unit on the Grove port.
- An SG90 servo on the Grove port can swing slowly while the device is speaking ([Moving a servo](#servo)).
- Two web pages (Chrome / Edge on a PC). The settings page (Web Bluetooth) sets the name, volume, recognition mode and IR test sends, and sends the time and the Tokyo weather to the device. The flashing page rewrites things over USB (Web Serial: the app, voice model, dictionary, user dictionary and wake word; it can also move a device with an old partition table to the new one, and write the whole image) or over Bluetooth (Web Bluetooth: the voice model and the dictionary). You choose the route with the switch at the top of the same page. Both pages open as they are, with no clone and no Python, at the public site https://kabayan.github.io/nonkiai/ (GitHub Pages; see "Using the public site" below).

All models together take about 6 MB (recognition about 1.6 MB, speech synthesis about 1.6 MB, reading dictionary about 3.0 MB; all INT8). They live in the microcontroller's flash memory.

<a id="s3"></a>

## Technology and requirements

| Item | Details |
|---|---|
| Hardware | M5Stack ATOMS3R (ESP32-S3), Atomic Voice Base, USB-C cable |
| Firmware | ESP-IDF 5.4.4 (`firmware/dependencies.lock`), M5Unified, esp-dsp |
| Speech recognition | nonkiKWS (formerly stt32; source copy in `firmware/third_party/stt32` and weights in `firmware/data/stt32` included) |
| Speech synthesis | A copy of sanoTTS-jp (`firmware/third_party/sanoTTS-jp`) and a kanji dictionary (derived from NAIST-JDIC) |
| Web pages | HTML / JavaScript (Web Bluetooth, Web Serial, esptool-js) |
| Relay server | Python 3 (`tools/model_flasher_server.py`) |
| Public site | GitHub Pages (`docs/`: the pages, and `api/`, the relay server's responses written out as static files) |
| Browser | Chrome / Edge |

The weather is fetched from [Open-Meteo](https://open-meteo.com/) by the browser that opens the page. No API key is needed.

<a id="s4"></a>

## Demo video

Coming soon.

<a id="s5"></a>

## Using the public site

With Chrome / Edge on a PC you can set up and flash the ATOMS3R from the public site (GitHub Pages), with no clone and no Python.

| Page | URL | Connects over |
|---|---|---|
| Settings page | https://kabayan.github.io/nonkiai/ | Bluetooth (Web Bluetooth) |
| Flashing page | https://kabayan.github.io/nonkiai/model-flasher.html | USB (Web Serial) or Bluetooth (the switch at the top of the page) |

- The flashing page can write what is included in this repository: the v5 pf voices (female2pf and man2pf), the common dictionary, the user dictionary, the prebuilt app, the wake-word weights (just one: 「のんきちゃん」) and the whole image. They are the same bytes the local relay server (see "Flashing from the browser" below) returns, placed as static files. Where a button or a sentence says 「中継サーバ」 (relay server), on the public site it means these bundled files served together with the page.
- The public site holds the commit that was last synced (the app is the prebuilt one in `firmware/prebuilt/`, whose source commit is in `build-info.json`). `docs/` is rebuilt at every sync, so it is not edited by hand.
- The steps (USB, Bluetooth, writing the whole image) and the fact that the current contents cannot be restored are the same as in "Flashing the device" and "Flashing from the browser" below.

<a id="s6"></a>

## Build

You need:

- M5Stack ATOMS3R, Atomic Voice Base and a USB-C cable
- ESP-IDF 5.4.4 (the version is pinned in `firmware/dependencies.lock`)

Run in a shell where ESP-IDF's `export.sh` has been sourced:

```sh
cd firmware
idf.py set-target esp32s3
idf.py build
```

The sources and weights are in the repository. The only things fetched from the network at build time are ESP-IDF's dependency components.

<a id="s7"></a>

## Flashing the device

<a id="s8"></a>

### Flash without building (easiest)

Even without ESP-IDF, you can flash the prebuilt set (`firmware/prebuilt/`) as it is. It holds the same things `idf.py flash` writes (bootloader at 0x0, partition table at 0x8000, app at 0x10000, the female2pf voice model at 0x187000 (the v5 pf voice; it has no voice value record), the dictionary at 0x321000 and the speech recognition weights at 0x601000). The user dictionary (0x795000) is not included (`idf.py flash` does not write it either; see "User dictionary" below). `firmware/prebuilt/build-info.json` records which source commit it was built from.

Either method overwrites what is on the ATOMS3R now, and it cannot be restored.

**From the public site** (only Chrome / Edge; no clone, no Python)

1. Open https://kabayan.github.io/nonkiai/model-flasher.html.
2. Click 「端末に USB で接続」 (connect over USB) and pick the ATOMS3R's port.
3. Under 「全体を書く（idf.py flash と同じ）」 (write the whole image), click 「中継サーバの一式を取得」 (fetch the set; on the public site it is the prebuilt set placed there), then 「全体を書く」 (write all).

**From the browser** (only Python 3 and Chrome / Edge; the page is served locally)

1. In the repository root, run `python3 tools/model_flasher_server.py` and open http://localhost:8095/.
2. Click 「端末に USB で接続」 (connect over USB) and pick the ATOMS3R's port.
3. Under 「全体を書く（idf.py flash と同じ）」 (write the whole image), click 「中継サーバの一式を取得」 (fetch the set from the relay server), then 「全体を書く」 (write all).

See "Flashing from the browser" below for details.

**With esptool** (one command)

```sh
pip install esptool
cd firmware/prebuilt
esptool.py --chip esp32s3 -p <PORT> write_flash @flash_args
```

`<PORT>` is the ATOMS3R's serial port (`/dev/ttyACM0` on Linux, `COM3` etc. on Windows). With esptool v5 you can also write `esptool --chip esp32s3 -p <PORT> write-flash @flash_args`. The ATOMS3R restarts when writing finishes.

<a id="s9"></a>

### Where the files are

The files to flash are at these places in the repository.

| File | Contents | Used by |
|---|---|---|
| `firmware/data/sanotts/v5/female2pf-v5-int8.bin` | Voice model female2pf (the v5 pf female voice; the default; no voice value record) | `idf.py flash`, flash without building, browser (listed in the voice list) |
| `firmware/data/sanotts/v5/man2pf-v5-int8.bin` | Voice model man2pf (the v5 pf male voice) | `idf.py flash` (set with `-DNK_MODEL_BIN`), browser (listed in the voice list) |
| `firmware/data/sanotts/v5/userdict_v5_20261129d_region.bin` | Region image of the user dictionary (v5-20261129d, paired with the pf voices, with English words; 438,272 B) | Written separately (at 0x795000; neither `idf.py flash` nor the prebuilt set writes it), or from the browser over USB (「手元のユーザー辞書の領域イメージ」, the local region image picker) |
| `firmware/data/sanotts/v5/userdict_region.bin` | Region image of the old 5-word user dictionary (64 KB; no English words) | Browser over USB (a spare: choose it with 「手元のユーザー辞書の領域イメージ」; the relay server serves it only in the partition-table migration set). It fits both the current and the previous partition table |
| `firmware/data/sanotts/k1_dict_4mb.bin` | Kanji dictionary | `idf.py flash`, browser |
| `firmware/data/stt32/sing/weights_partition.bin` | Speech recognition weights (20 outputs; the "sing" and "thank you" commands work; WKH3 format) | `idf.py flash`, browser (the "のんきちゃん" entry of the wake-word list). The weights the prebuilt set (`firmware/prebuilt/`) writes are also this file, the one its `flash_args` points to |
| `firmware/build/nonkiact2_sampler.bin` | App (created by a build) | `idf.py flash`, browser |
| `firmware/prebuilt/` | Prebuilt bootloader, partition table and app, plus the list of write addresses (`flash_args`, `flasher_args.json`) | Flash without building |

<a id="s10"></a>

### Flashing over USB (first time)

```sh
idf.py -p <PORT> flash
```

`<PORT>` is the ATOMS3R's serial port (`/dev/ttyACM0` etc. on Linux). The first time, this writes the app, the voice model (the default is the v5 pf female voice, female2pf; v5 has no voice value record), the dictionary and the speech recognition weights together. Later, when only the app has changed, `idf.py -p <PORT> app-flash` is enough. An update that changes the partition table, the voice or the format of the speech recognition weights (for example, moving to the pf voice, or moving to the WKH3 wake-word weights, which also moves the partition table) is the exception: `app-flash` is not enough and you need a full write (`idf.py -p <PORT> flash`). The speech recognition weights must pair with the app's quantization layout; otherwise the app refuses them at start-up and listening never begins (the current app can swap WKH3 weights of 17-21 outputs that fit the current `stt32w` partition without rebuilding the app; moving from an earlier fixed-output app or one that reads only up to WKH2 requires updating both app and weights, and when only the app is written, the browser's USB page also checks the pair with the weights left on the device, and stops without writing if they do not pair). If only the app is written to a device with an old partition table, the voice and the app's flags disagree, the boot log shows an error line ("声とアプリのフラグが食い違っている"), and the voice changes silently (the browser page refuses to write the app that way). A device whose partition table is not the current generation (the old one, the previous one, the DLS-234 one or the DLS-247 one) is moved to the current table by writing the whole image again (`idf.py flash`, or 「全体を書く」 on the browser's USB page). On the old, the previous and the DLS-234 generations the user dictionary that was already written does not survive that (its address changes), so write it again afterwards. From the DLS-247 generation to the current one, the user dictionary partition stays at the same position and size (0x795000, 0x6B000 = 438,272 B), so the user dictionary already written is kept and need not be written again (when the browser page writes to a device that had other firmware, it empties the regions not in the set, so that case is different; see 「全体を書く」 below).

When you move an older build directory to the pf v5 voice, spell out the voice model and the flags with `-D` (the model path and the three flags); that is the sure way. An existing build directory keeps the model (`NK_MODEL_BIN`) of its previous configure in the cache, and that value wins over the default. The pre-pf voices are not in this repository, so without `-D` the configure stops with "model image is missing: ..." (pass the pf voice with `-D`, or recreate the build directory).

```sh
idf.py -DNK_MODEL_BIN="$PWD/data/sanotts/v5/female2pf-v5-int8.bin" \
    -DNONKI_PHRASE_RULE_SBV2=0 -DNONKI_TAIL_PAUSE=0 -DNONKI_S_V=1.04f build
idf.py -p <PORT> flash
```

If you build without `-D` and the cache of an older build directory still holds exactly the old defaults (the path of the removed v2-excite voice with PHRASE=1 / TAIL=1 / S_V=1.0f), the build moves them to the new defaults (v5) and prints a warning (the v2-excite voice is no longer shipped, so there is no setting to keep using it).

To use the male voice (man2pf), specify its weights at build time (the v5 pf male voice).

```sh
idf.py -DNK_MODEL_BIN="$PWD/data/sanotts/v5/man2pf-v5-int8.bin" \
    -DNONKI_PHRASE_RULE_SBV2=0 -DNONKI_TAIL_PAUSE=0 -DNONKI_S_V=1.04f build
idf.py -p <PORT> flash
```

The previous v2-excite voices (female2 / man2) are no longer shipped (their weights, bundles and voice value records were removed). The current copy (`firmware/third_party/sanoTTS-jp`, nonkiTTS-dev 8085c1e) does not implement the SBV2 phrase-boundary rule (PHRASE_RULE_SBV2) that the v2-excite voices used, so configure stops on `-DNONKI_PHRASE_RULE_SBV2=1` (DLS-231). The build checks the voice and the flags against each other and stops with the fix if they disagree.

<a id="s11"></a>

#### User dictionary (optional)

Neither `idf.py flash` nor the prebuilt set writes the user dictionary (v5-20261129d, paired with the pf voices: a common word table plus English words; AI, どこから, 寒がり, 在り and 在る are in it too). To use it, write it separately (the partition is 438,272 B at 0x795000). It is 437,441 B with its SUD1 header, so it fits neither the 128 KB partition (0x7E0000) of the DLS-234 partition table nor the 64 KB partition (0x620000) of the previous one. The path of the file depends on where you run the command.

If you built and wrote with `idf.py flash`, run it in the `firmware` directory (in a shell where ESP-IDF's `export.sh` has been sourced).

```sh
cd firmware
python -m esptool --chip esp32s3 -p <PORT> write_flash 0x795000 data/sanotts/v5/userdict_v5_20261129d_region.bin
```

If you wrote the prebuilt set (`firmware/prebuilt/`), run it in the `firmware/prebuilt` directory (an environment with `pip install esptool`).

```sh
cd firmware/prebuilt
esptool.py --chip esp32s3 -p <PORT> write_flash 0x795000 ../data/sanotts/v5/userdict_v5_20261129d_region.bin
```

<a id="s12"></a>

### Flashing from the browser

You can flash the ATOMS3R from Chrome / Edge on a PC, over USB (Web Serial) or Bluetooth (Web Bluetooth); choose the route with the switch at the top of the page. No other server or online service is needed (only esptool-js, which the USB page loads, comes from the network). Over USB you can write the app, voice model, dictionary, user dictionary and wake word, and for an ATOMS3R that has never been flashed with this firmware (factory firmware or other firmware) or one with an earlier partition table you use 「全体を書く」 (write the whole image). Over Bluetooth you can write only the voice model and the dictionary (not the app, the partition table, the user dictionary or the wake word). The steps below are for USB; Bluetooth is described at the end, under "Flashing over Bluetooth".

1. In the repository root, run the following and open http://localhost:8095/. Web Serial only works on HTTPS or localhost, so the page is served locally (if you do not want to clone, use "Using the public site" above).

   ```sh
   python3 tools/model_flasher_server.py
   ```

2. Click 「端末に USB で接続」 and pick the ATOMS3R's port. If other firmware is on it, the page shows 「端末に nonkiact2 のパーティション表がありません」 (the device has no nonkiact2 partition table), but stays connected. Go on to "Write the whole image" below.
3. Choose what to write.
   - Voice model (v5): click 「声の一覧を取得」 (get the voice list). The v5 pf voices in the repository (female2pf and man2pf in `firmware/data/sanotts/v5/`, shown as `female2pf-v5` / `man2pf-v5`) come first in the list. Choose one and click 「選んだ重みを取得」 (fetch the chosen weights). Before writing, the page checks that the flags match the weights' vocabulary (v5 weights have 58 vocabulary rows) and the flags of the app on the device (`512,1,0,0,1`). It also writes the voice value record (for v5, k=1 with no shaping and vnoise 0.03, which sounds the same as having no record), and the name shown on the device is `female2pf-v5` / `man2pf-v5`.
   - Voice model bundle ZIP: choose it with 「手元のモデル bundle（.zip）を選択」 (choose a local model bundle). A bare `.bin` cannot be chosen. If you need a v5 bundle as a ZIP (to choose with 「手元のモデル bundle」 or to hand to another PC), build it from the weights with `python3 tools/local_bundles.py <output directory>` (no ZIP is kept in the repository; the same weights always give the same bytes). The previous v2-excite bundles are no longer shipped.
   - Common dictionary (the main dictionary, 「共通辞書（本辞書）」): `firmware/data/sanotts/k1_dict_4mb.bin`
   - User dictionary (per voice): when you choose a v5 voice from the repository, its paired user dictionary (v5-20261129d, with English words; for the current partition table) is chosen too, in the 「ユーザー辞書（声ごと）」 box. It is written only when the check confirms that the common dictionary on the device is the one it was built with. To use one that is not paired with the voice, choose `firmware/data/sanotts/v5/userdict_v5_20261129d_region.bin` with 「手元のユーザー辞書の領域イメージ」 (the local region image picker; a spare route). It is not written if the device already has the same one.
   - App: `firmware/build/nonkiact2_sampler.bin` (if you built it)
4. Click 「照合」 (compare) to see what differs, then 「書き込む」 (write).

If writing is cut off, reconnect and start again from 「照合」. If the app no longer starts, you can rewrite it with "Write the whole image" below or with `idf.py -p <PORT> flash`.

<a id="s13"></a>

#### Flashing over Bluetooth

Choose 「Bluetooth（Web Bluetooth）」 with the switch at the top of the page (or open `http://localhost:8095/#ble`), click 「端末を探して接続」 (find and connect to the device), choose a voice from the voice list (the same list as over USB, with the v5 voices first) or a dictionary, then click 「端末の中身と照合」 (compare) and 「このモデルを書き込む」 (write this model). No USB cable is needed, but note the following.

- You can write the voice model (with its voice value record) or the dictionary, one at a time. You cannot write the app, the partition table or the user dictionary (the device's write port has only the voice model and dictionary regions). Write the user dictionary that goes with the v5 voice over USB.
- A device with an old partition table has no room for the v5 voice. Bluetooth cannot write the partition table, so the page refuses and says why. Use 「全体を書く」 on the USB page to move to the current table.
- There is one report of a device that stayed silent after a Bluetooth write, and the cause is not known yet. After writing, unplug and replug USB and power-cycle the device.

<a id="s14"></a>

#### Write the whole image (the same set as `idf.py flash`)

The page writes the files listed in `firmware/build/flasher_args.json` to the same addresses as `idf.py flash`. If you have not built (there is no `firmware/build/`), it uses the prebuilt `firmware/prebuilt/flasher_args.json`.

1. After connecting, click 「中継サーバの一式を取得」 under 「全体を書く（idf.py flash と同じ）」. The bootloader, partition table, app, voice model (v5 has no voice value record), dictionary and speech recognition weights appear in the list.
2. Click 「全体を書く」 and confirm with OK. It is about 8 MB in all, so it takes a few minutes. After writing, the page compares each region with the device, then resets the device.

The current contents are not saved, so you cannot go back to the original firmware. On an ATOMS3R that had other firmware, the settings regions not in the set (nvs, phy_init, userdict) are also erased. On an ATOMS3R that has had nonkiai (formerly nonkiact2) before, the settings (nvs) are kept. The user dictionary (userdict) is kept on a device with the current partition table or the DLS-247 one (same position and size), and is not kept on one with the old, the previous or the DLS-234 table (its address changes, so write it again afterwards).

<a id="s15"></a>

## Opening the settings page

On the public site, open https://kabayan.github.io/nonkiai/ in Chrome / Edge, click 「つなぐ」 (connect) and pick the ATOMS3R (device name `nonkiai`; earlier versions appear as `nonkiact2`, and a PC or phone that connected before may still show the cached old name) (Bluetooth). To serve it locally instead:

1. In the repository root, run `python3 tools/model_flasher_server.py`.
2. Open http://localhost:8095/index.html in Chrome / Edge, click 「つなぐ」 (connect) and pick the ATOMS3R (`nonkiai`) (Bluetooth).

<a id="sing"></a>

## Singing

Call "Nonki-chan", wait for the cue sound, then say "utatte" (sing). It sings one song in its current voice. No PC is needed.

- **Which song**: it picks from the three built-in songs (Jingle Bells, Donguri Korokoro, Haru yo Koi) and the songs you added. Ask again and it sings a different one.
- **Stopping**: press the screen button on the device while it is singing. It does not answer the wake word while singing.
- **Choosing, adding and removing songs**: use the 「歌」 (songs) section of the settings page (https://kabayan.github.io/nonkiai/settings.html ).
  - Pick a song in the list to have it sung.
  - Paste a song text (lyrics, pitch and length written note by note), try it, then save it to the device. Up to three songs can be added, and they survive power-off.
  - The same section shows a prompt you can copy to have a chat AI write a song text. Do not put in lyrics or melodies that are still under copyright.
  - Songs can be removed. A built-in song is only marked as "do not sing" and can be restored later. The last singable song cannot be removed.
- **Flashing**: "utatte" is recognized by recognition models with 19 or more outputs (the bundled WKH3 model has 20 outputs, including "arigato"). When updating from an earlier version, write the wake word (recognition model) together with the app (on a device with an earlier partition table, use 「全体を書く」 over USB to update everything together). The flashing page stops and tells you when the combination does not match.

<a id="servo"></a>

## Moving a servo (Nakayoshi! Robokko kit)

An SG90 servo on the Grove port can swing slowly left and right while the device is speaking. The range of motion and the horn position were taken from a study of the [Nakayoshi! Robokko kit](https://github.com/hayakawagomichan/robokko) (a palm-sized robot kit that shows a face on the ATOM S3R and moves with an SG90 servo; its program, build guide and 3D-print data are public). No Robokko source code or firmware is used; nonkiai's servo control is its own.

- **Wiring**: the same as section 5 of the Robokko kit (Grove yellow = G2 is the signal, red = 5V, black = GND; white = G1 is unused). SG90 wire colors differ between products, so check the spec of the one you bought.
- **Enabling**: turn on 「サーボ（SG90）」 on the main page (https://kabayan.github.io/nonkiai/ ). It is off by default, and while off nothing is output on the Grove port. It shares the port (G2) with the external IR unit, so only one of the two can be used.
- **Motion**: at power-on it moves to the initial position (65°), swings slowly between 20° and 65° only while speaking, and stops where it is when speech ends. When idle it moves 8° with each blink of the face.
- **Attaching the horn / calibration**: on the settings page (https://kabayan.github.io/nonkiai/settings.html ), in the servo card, uncheck 「何もしていないとき瞬きに合わせて動く」 (move with the blink when idle), send an angle (20–65°) and attach the horn while it holds still. The Robokko kit attaches the horn at 20° (the position the kit moves to on a double click). Check the box again when done.

nonkiai stacks the Atomic Voice Base under the ATOMS3R. The stacked unit, Voice Base included, fits the kit's 3D-printed parts (a hole was made in the part for USB power).

<a id="s17"></a>

## License

The root `LICENSE` (MIT) covers only the original code in this repository. Bundled material follows its own license.

| What | License |
|---|---|
| Original code | MIT (`LICENSE`) |
| v5 pf voices female2pf / man2pf (`firmware/data/sanotts/v5/*pf-v5-int8.bin`) | MIT (`firmware/data/sanotts/v5/LICENSE`, same as the nonkiTTS public release v5-20261130-01). Attribution and use restrictions are in `firmware/data/sanotts/v5/NOTICE.md` |
| User dictionary v5-20261129d (`firmware/data/sanotts/v5/userdict_v5_20261129d*.bin`) | Word lists built with CEFR-J Wordlist 1.5 (attribution required), kanalizer (MIT) and the CMU Pronouncing Dictionary (BSD-style). See `firmware/data/sanotts/v5/NOTICE.md` |
| Copy of the nonkiKWS (formerly stt32) speech recognition source and its weights (`firmware/third_party/stt32`, `firmware/data/stt32`) | Apache-2.0 (Copyright 2026 adlib ltd.). Third-party notices are in `firmware/third_party/stt32/firmware/components/nonkikws_wakehubert/NOTICE` and `firmware/third_party/stt32/firmware/components/nonkikws/NOTICE` |
| Kanji dictionary `k1_dict_4mb.bin` | Derived from NAIST-JDIC (modified BSD, `firmware/data/sanotts/COPYING.naist-jdic`) |
| Copy of the sanoTTS-jp source | `LICENSE` / `NOTICE.md` in `firmware/third_party/sanoTTS-jp` |
| Copy of the x-io Fusion orientation filter | MIT (`firmware/third_party/Fusion/LICENSE.md`) |
| Code derived from Open JTalk | Each `COPYING` / `LICENSE.open_jtalk` |

The v5 pf voices female2pf / man2pf are the same weights as the nonkiTTS public release (https://github.com/kabayan/nonkiTTS, `release.json` v5-20261130-01).

1. The training audio was generated with Irodori-TTS v4.1 Small (Aratako/Irodori-TTS-v4.1-Small, MIT). No recordings of real people were used. The sentences come from ROHAN4600 (CC0-1.0), the ITA corpus (public domain / Unlicense), the AICA corpus (CC0-1.0) and the COEIROINK corpus (public domain / Unlicense).
2. From that audio only, the voice models were trained with the nonkiTTS v5 pipeline, rebuilt with sanoTTS-jp as a reference. No teacher data, labels or weights derived from the Tsukuyomi-chan corpus were used.
3. Following the Ethical Restrictions in the Irodori-TTS model card, users of these voices are asked not to impersonate anyone's voice without their explicit consent, and not to use the speech to mislead others or spread misinformation (full text in `firmware/data/sanotts/v5/NOTICE.md`).
