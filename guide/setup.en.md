# Setup

[Back to README](../README.en.md) | [日本語](setup.md)

## Requirements

An M5Stack ATOMS3R with Atomic Voice Base or an M5Stack StackChan, a USB-C cable, and Chrome or Edge on a PC. To build locally, use ESP-IDF 5.4.4. To serve the pages locally, use Python 3.

<a id="s5"></a>

## Using the public site

With Chrome / Edge on a PC you can set up and flash the ATOMS3R from the public site (GitHub Pages), with no clone and no Python.

| Page | URL | Connects over |
|---|---|---|
| Settings page | https://kabayan.github.io/nonkiai/ | Bluetooth (Web Bluetooth) |
| Flashing page | https://kabayan.github.io/nonkiai/model-flasher.html | USB (Web Serial) or Bluetooth (the switch at the top of the page) |

- The public USB flasher offers nine Japanese voices, eight English voices, Standard Japanese and Kansai user dictionaries, English dictionaries, conversation scripts, the prebuilt app, the “のんきちゃん” wake word, and a full image. It uses the files for the connected board. “Relay server” refers to the bundled files served with the public page.
- The public site holds the commit that was last synced (the app is the prebuilt one in `firmware/prebuilt/`, whose source commit is in `build-info.json`). `docs/` is rebuilt at every sync, so it is not edited by hand.
- The steps (USB, Bluetooth, writing the whole image) and the fact that the current contents cannot be restored are the same as in "Flashing the device" and "Flashing from the browser" below.

<a id="s6"></a>

## Build

You need:

- M5Stack ATOMS3R and Atomic Voice Base (or an M5Stack StackChan), and a USB-C cable
- ESP-IDF 5.4.4 (the version is pinned in `firmware/dependencies.lock`). The distributed prebuilt images were built with ESP-IDF 5.5.

Run in a shell where ESP-IDF's `export.sh` has been sourced:

```sh
cd firmware
idf.py set-target esp32s3
idf.py build
```

For StackChan, build with a separate build directory and configuration (the partition table is the 16 MB `partitions_stackchan.csv`):

```sh
cd firmware
idf.py -B build_stackchan -D SDKCONFIG=sdkconfig.stackchan -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.stackchan" build
```

The sources and weights are in the repository. The only things fetched from the network at build time are ESP-IDF's dependency components.

<a id="s7"></a>

## Flashing the device

<a id="s8"></a>

### Flash without building (easiest)

Use `firmware/prebuilt/` for ATOMS3R and `firmware/prebuilt-stackchan/` for StackChan. Both sets write the bootloader (0x0), partition table (0x8000), app (0x10000), and the files below. Each set’s `build-info.json` records the source commit and included files. The USB flashing page can write the user dictionary and conversation scripts separately.

| File | ATOMS3R | StackChan |
|---|---|---|
| Default female2pf voice | 0x1D2000 | 0x1D7000 |
| Shared dictionary | 0x30C000 | 0x321000 |
| Speech recognition weights | 0x5EC000 | 0x601000 |
| Subtitle font | — | 0x800000 |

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
| `artifacts/tts-r256/female2pf-v5-r256-int8.bin` | Voice model female2pf (the v5 pf female voice, width 256; the default) | `idf.py flash`, flash without building, browser (listed in the voice list) |
| `artifacts/tts-r256/man6qx-v5-r256-int8.bin` | Voice model man6qx (the v5 pf male voice, width 256) | `idf.py flash` (set with `-DNK_MODEL_BIN`), browser (listed in the voice list) |
| `firmware/data/sanotts/v5/userdict_v5_20261129d_region.bin` | Shared Standard Japanese user dictionary region image | Write separately over USB |
| `firmware/data/sanotts/v5/userdict_man4_standard.bin` | Standard Japanese user dictionary for man4 | Write with the voice over USB |
| `firmware/data/sanotts/v5/userdict_kansai.bin` | Kansai user dictionary for all nine Japanese voices | Write with the voice over USB |
| `firmware/data/talk/` | Standard Japanese and Kansai conversation scripts | Use “Write talk pack” over USB |
| `firmware/data/sanotts/k1_dict_4mb.bin` | Kanji dictionary | `idf.py flash`, browser |
| `firmware/data/stt32/sing/weights_partition.bin` | Speech recognition weights (21 outputs; the "sing", "thank you" and "story" commands work; WKH3 format) | `idf.py flash`, browser (the "のんきちゃん" entry of the wake-word list). The weights the prebuilt set (`firmware/prebuilt/`) writes are also this file, the one its `flash_args` points to |
| `firmware/build/nonkiact2_sampler.bin` | App (created by a build) | `idf.py flash`, browser |
| `firmware/prebuilt/` | Prebuilt bootloader, partition table and app, plus the list of write addresses (`flash_args`, `flasher_args.json`) | Flash without building |
| `firmware/prebuilt-stackchan/` | The prebuilt set for StackChan (its `flash_args` also writes the subtitle font `firmware/data/fonts/japan_gothic_p_32.u8g2` at 0x800000) | Flash a StackChan without building; browser (when a StackChan is connected) |

<a id="s10"></a>

### Flashing over USB (first time)

```sh
idf.py -p <PORT> flash
```

`<PORT>` is the device’s serial port. When only the app changed and it matches the partition table, voice, and wake-word weights, update it with `idf.py -p <PORT> app-flash`. When upgrading from an older wake-word format, update the app and weights together.

The current table expands the user dictionary to 512 KiB and adds a script partition. For an older device, follow the USB flasher’s “Partition table migration” guidance or choose “Write everything.” Migration applies when only the app and model partitions change. To move from the previous table to the current one, use “Write everything,” then write the user dictionary and scripts.

When you move an older build directory to the width-256 pf v5 voice, spell out the voice model and the flags with `-D` (the model path, the decoder width `NONKI_DEC_HEAD` and the three flags; the firmware default for `NONKI_DEC_HEAD` is 256 and the bundled voices are width 256 too; configure stops if the widths do not match); that is the sure way. An existing build directory keeps the model (`NK_MODEL_BIN`) of its previous configure in the cache, and that value wins over the default. The older width-512 voices and the pre-pf voices are not in this repository, so without `-D` a build directory whose cache still holds one of them stops at configure with "model image is missing: ..." (pass a voice with `-D`, or recreate the build directory).

```sh
idf.py -DNK_MODEL_BIN="$PWD/../artifacts/tts-r256/female2pf-v5-r256-int8.bin" -DNONKI_DEC_HEAD=256 \
    -DNONKI_PHRASE_RULE_SBV2=0 -DNONKI_TAIL_PAUSE=0 -DNONKI_S_V=1.04f build
idf.py -p <PORT> flash
```

If you build without `-D` and the cache of an older build directory still holds exactly the old defaults (the path of the removed v2-excite voice with PHRASE=1 / TAIL=1 / S_V=1.0f), the build moves them to the new defaults (v5) and prints a warning (the v2-excite voice is no longer shipped, so there is no setting to keep using it).

To use the male voice (man6qx), specify its weights at build time (the v5 pf male voice, width 256).

```sh
idf.py -DNK_MODEL_BIN="$PWD/../artifacts/tts-r256/man6qx-v5-r256-int8.bin" \
    -DNONKI_PHRASE_RULE_SBV2=0 -DNONKI_TAIL_PAUSE=0 -DNONKI_S_V=1.04f build
idf.py -p <PORT> flash
```

The previous v2-excite voices (female2 / man2) are no longer shipped (their weights, bundles and voice value records were removed). The current copy (`firmware/third_party/sanoTTS-jp`, nonkiTTS-dev c14ec11) does not implement the SBV2 phrase-boundary rule (PHRASE_RULE_SBV2) that the v2-excite voices used, so configure stops on `-DNONKI_PHRASE_RULE_SBV2=1` (DLS-231). The build checks the voice and the flags against each other and stops with the fix if they disagree.

<a id="s11"></a>

#### User dictionary (optional)

Choose Japanese, a dialect, and a voice in the USB flasher to select the matching user dictionary. Standard Japanese has a dedicated dictionary for man4 and a shared dictionary for the other voices. All nine voices share the Kansai dictionary. The flasher blocks the Kansai dictionary on apps that lack mora pitch support. Update the app first.

The user dictionary is at 0x780000 on ATOMS3R and 0xA80000 on StackChan. The script partition starts at 0x1A6000 on ATOMS3R and 0x880000 on StackChan. Use the USB flasher to write them separately from the “Write everything” or `idf.py flash` image.

<a id="s12"></a>

### Flashing from the browser

Open the public flasher in Chrome or Edge. For local use, run `python3 tools/model_flasher_server.py` at the repository root and open http://localhost:8095/.

1. Plug in the device and pick the port under “Connect over USB.” The page shows the board and current voice.
2. Pick the language. For Japanese, choose Standard Japanese or Kansai before selecting a voice from the list. For English, the flasher selects the dictionaries paired with the voice.
3. Choose the wake word and select “Write.” The flasher checks compatibility across the app, dictionaries, voice, wake word, and scripts, and writes the files it needs.
4. To write individual files, open the advanced options. See [Writing scripts](features.en.md#talk-script) for script replacement. To use a local voice, select a model bundle (.zip). Run `python3 tools/local_bundles.py <output-dir>` to build bundles from the included weights.

If the connection drops, reconnect and run the comparison again. If the app fails to boot, recover with “Write everything” or `idf.py -p <PORT> flash`.

<a id="s13"></a>

#### Flashing over Bluetooth

Choose 「Bluetooth（Web Bluetooth）」 with the switch at the top of the page (or open `http://localhost:8095/#ble`), click 「端末を探して接続」 (find and connect to the device), choose a voice from the voice list (the same list as over USB, with the v5 voices first) or a dictionary, then click 「端末の中身と照合」 (compare) and 「このモデルを書き込む」 (write this model). No USB cable is needed, but note the following.

- Use USB for English voices, English dictionaries, and scripts.
- You can write the voice model (with its voice value record) or the dictionary, one at a time. You cannot write the app, the partition table or the user dictionary (the device's write port has only the voice model and dictionary regions). Write the user dictionary that goes with the v5 voice over USB.
- A device with an old partition table has no room for the v5 voice. Bluetooth cannot write the partition table, so the page refuses and says why. Use 「全体を書く」 on the USB page to move to the current table.
- There is one report of a device that stayed silent after a Bluetooth write, and the cause is not known yet. After writing, unplug and replug USB and power-cycle the device.

<a id="s14"></a>

#### Write the whole image (the same set as `idf.py flash`)

The page writes the files listed in `firmware/build/flasher_args.json` to the same addresses as `idf.py flash`. If you have not built (there is no `firmware/build/`), it uses the prebuilt `firmware/prebuilt/flasher_args.json`.

1. After connecting, click 「中継サーバの一式を取得」 under 「全体を書く（idf.py flash と同じ）」. The bootloader, partition table, app, voice model, dictionary and speech recognition weights appear in the list.
2. Click 「全体を書く」 and confirm with OK. It is about 7.58 MB on ATOMS3R in all, so it takes a few minutes. After writing, the page compares each region with the device, then resets the device.

“Write everything” does not back up the previous firmware. It clears settings partitions on devices running other firmware and preserves NVS settings when updating older nonkiai installations. The new table moves the user dictionary. Write the user dictionary and scripts after updating.

<a id="s15"></a>

## Opening the settings page

On the public site, open https://kabayan.github.io/nonkiai/ in Chrome / Edge, click 「つなぐ」 (connect) and pick the ATOMS3R (device name `nonkiai`; earlier versions appear as `nonkiact2`, and a PC or phone that connected before may still show the cached old name) (Bluetooth). To serve it locally instead:

1. In the repository root, run `python3 tools/model_flasher_server.py`.
2. Open http://localhost:8095/index.html in Chrome / Edge, click 「つなぐ」 (connect) and pick the ATOMS3R (`nonkiai`) (Bluetooth).
