# Additional features

[Back to README](../README.en.md) | [日本語](features.md)

<a id="stackchan"></a>

## Using StackChan

The firmware in this repository also runs on the M5Stack StackChan (16 MB flash). Listening, replies, singing and stories work the same as on the ATOMS3R; StackChan adds the following.

- **Subtitles**: the sentence being spoken and the lyrics being sung appear on one line under the face. Turn speech and song subtitles on and off separately in 「字幕」 (subtitles) on the settings page.
- **Head movement**: it moves its head while speaking and in time with songs, and reacts when you touch its head. The 「サーボ」 (servo) switch on the Nonki-chan page stops the head.
- **Microphone sensitivity**: 「マイクの感度」 (microphone sensitivity) on the settings page sets the listening microphone sensitivity in 7 steps (+0 to +18.5 dB; default +14 dB). Higher makes quiet or distant voices easier to recognize, but too high makes loud voices clip and be misrecognized.

To flash, connect the StackChan to the flashing page (USB): the page recognizes the device and uses the StackChan set (`firmware/prebuilt-stackchan/`). It refuses to write an app built for another device (an app for another device does not boot on it). With esptool, run `esptool.py --chip esp32s3 -p <PORT> write_flash @flash_args` in `firmware/prebuilt-stackchan/`.

<a id="cardputer"></a>

## Using Cardputer

The firmware in this repository also runs on the M5Stack Cardputer (original model: ESP32-S3, 8 MB flash, no PSRAM). Without PSRAM it has fewer features than the ATOMS3R.

- **What works**: it speaks the sentences you type on the keyboard. The face is at the top of the screen; the last sentence spoken and the input line are below it, with the battery level (%) at the right end of the first line. The volume is at maximum.
- **What does not**: the wake word (listening), Bluetooth (the settings and writer pages), songs, stories, IMU, infrared and servo. Listening and Bluetooth do not fit in the internal RAM.
- **Typing**: romaji becomes hiragana; Enter speaks it. BS deletes one character and the `` ` `` key at the top left clears everything. Type `nn` or `n'` for ん and double the consonant for small っ (`kitte`). `-` is ー, `,` is 、 and `.` is 。. One sentence holds up to 36 kana (long text is synthesized in pieces split at 。 and 、).
- **Writing**: the writer page recognises a Cardputer (8 MB flash and no PSRAM in the chip) and refuses an ATOMS3R app, which needs PSRAM. No Cardputer bundle is published yet, so build and write it with ESP-IDF 5.4.4 (as for the other boards). The partition table is the same as on the ATOMS3R.

  ```sh
  cd firmware
  idf.py -B build_cardputer -D SDKCONFIG=sdkconfig.cardputer -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.cardputer" build
  idf.py -B build_cardputer -D SDKCONFIG=sdkconfig.cardputer -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.cardputer" -p <PORT> flash
  ```

<a id="cardputer-zero"></a>

## Using Cardputer Zero

On the M5Stack Cardputer Zero (Raspberry Pi CM0, Debian), nonkiai runs as a Linux app (`zero/`) instead of firmware. Speech synthesis and wake-word listening use the same sources as the firmware. It appears in the launcher as "Nonkiai".

- **What works**: call "Nonki-chan", wait for the cue and speak; it replies (the [words](../README.en.md#features) and replies are the same). "歌って" sings a song and "おはなし" tells a story. It also speaks what you type (kanji included); typing `utatte` and Enter also sings. Hold ESC for 3 s to return to the launcher (as in the official apps; a short press stops speech). The battery level is shown at the top right.
- **What does not**: weather (it says it does not know), volume changes with 上 / 下, infrared, Bluetooth (the settings page) and saving settings.
- **Volume**: while it runs, the output volume is set to 100 % (restored when it exits).
- **Installing** (on the Cardputer Zero, in the directory holding this repository):

  ```sh
  sudo apt install cmake libpulse-dev libfreetype-dev python3-pil
  cmake -S zero -B build-zero -DCMAKE_BUILD_TYPE=Release && cmake --build build-zero -j4
  python3 zero/packaging/make_data.py ~/nonkiai-data
  sudo sh zero/packaging/install.sh ~/nonkiai-data
  systemctl --user restart APPLaunch   # if it does not appear in the launcher
  ```

- **Tuning listening**: the environment variable `NONKIAI_MIC_GAIN` (microphone gain, default 8) changes the sensitivity. Start it with `NONKIAI_DUMP_DIR=<dir>` to keep the audio given to recognition as WAV files. The design is in `zero/DESIGN.md`.

<a id="english"></a>

## Using it in English

A device carries one language, Japanese or English. The app is shared; the language is decided by the voice model and dictionary you flash.

- **Flashing**: in the guide on the flashing page (USB), choose English as the language, choose female2 (EN) or man2 (EN), and write. The English voice is written together with its matching English dictionary (a dictionary and reading rules). The Bluetooth page cannot write the English voice or the English dictionary (use the USB page).
- **Speaking**: it speaks replies, set phrases (fillers, trivia, reactions), the weather and time, the startup greeting and stories in English, and sings English songs.
- **The words you say to it stay Japanese** (the wake word "Nonki-chan" and words such as "mae" (forward) and "ohanashi").
- **Web pages**: every page switches to English with the switch at the top right (the browser remembers it). If you have not chosen, connecting to a device with the English voice switches the page to English on the spot.

<a id="servo"></a>

## Moving a servo (Nakayoshi! Robokko kit)

An SG90 servo on the Grove port can swing slowly left and right while the device is speaking. The range of motion and the horn position were taken from a study of the [Nakayoshi! Robokko kit](https://github.com/hayakawagomichan/robokko) (a palm-sized robot kit that shows a face on the ATOM S3R and moves with an SG90 servo; its program, build guide and 3D-print data are public). No Robokko source code or firmware is used; nonkiai's servo control is its own.

- **Wiring**: the same as section 5 of the Robokko kit (Grove yellow = G2 is the signal, red = 5V, black = GND; white = G1 is unused). SG90 wire colors differ between products, so check the spec of the one you bought.
- **Enabling**: turn on 「サーボ（SG90）」 on the main page (https://kabayan.github.io/nonkiai/ ). It is off by default, and while off nothing is output on the Grove port. It shares the port (G2) with the external IR unit, so only one of the two can be used.
- **Motion**: at power-on it moves to the initial position (65°), swings slowly between 20° and 65° only while speaking, and stops where it is when speech ends. When idle it moves 8° with each blink of the face.
- **Attaching the horn / calibration**: on the settings page (https://kabayan.github.io/nonkiai/settings.html ), in the servo card, uncheck 「何もしていないとき瞬きに合わせて動く」 (move with the blink when idle), send an angle (20–65°) and attach the horn while it holds still. The Robokko kit attaches the horn at 20° (the position the kit moves to on a double click). Check the box again when done.

nonkiai stacks the Atomic Voice Base under the ATOMS3R. The stacked unit, Voice Base included, fits the kit's 3D-printed parts (a hole was made in the part for USB power).

<a id="voicecmd"></a>

## Changing speed and pitch inside a sentence

At the start of a sentence you have the device speak (「好きな文を試しに話す」 on the settings page, the per-action speech texts, or `say` on the serial port), or at the start of a segment after 「。」, write `###<speed><pitch>`. From there to the end of the utterance, it speaks with that speed and pitch. The next utterance is back to normal.

| Marker | Meaning |
|---|---|
| Speed `F` / `N` / `S` | 1.2x / 1.0x / 0.8x the speed saved on the settings page |
| Pitch `H` / `N` / `L` | 3 semitones up / unchanged / 3 semitones down |

Example: `###FHやったね！###SLでも、つかれたなあ。` (the first half fast and high, the second half slow and low). Use capital letters only. A segment with a malformed `###…` is not spoken. It has no effect on singing. A voice without the value needed to convert pitch (the bundled voices and the English voice have it) speaks without changing pitch.
