# Additional features

[Back to README](../README.en.md) | [日本語](features.md)

<a id="stackchan"></a>

## Using StackChan

The firmware in this repository also runs on the M5Stack StackChan (16 MB flash). Listening, replies, singing and stories work the same as on the ATOMS3R; StackChan adds the following.

- **Subtitles**: the sentence being spoken and the lyrics being sung appear on one line under the face. Turn speech and song subtitles on and off separately in 「字幕」 (subtitles) on the settings page.
- **Head movement**: it moves its head while speaking and in time with songs, and reacts when you touch its head. The 「サーボ」 (servo) switch on the Nonki-chan page stops the head.
- **Microphone sensitivity**: 「マイクの感度」 (microphone sensitivity) on the settings page sets the listening microphone sensitivity in 7 steps (+0 to +18.5 dB; default +14 dB). Higher makes quiet or distant voices easier to recognize, but too high makes loud voices clip and be misrecognized.

To flash, connect the StackChan to the flashing page (USB): the page recognizes the device and uses the StackChan set (`firmware/prebuilt-stackchan/`). It refuses to write an app built for another device (an app for another device does not boot on it). With esptool, run `esptool.py --chip esp32s3 -p <PORT> write_flash @flash_args` in `firmware/prebuilt-stackchan/`.

<a id="english"></a>

## Using it in English

A device carries one language, Japanese or English. The app is shared; the language is decided by the voice model and dictionary you flash.

- **Flashing**: in the guide on the flashing page (USB), choose English as the language, choose one of the eight English voices, and write. The English voice is written together with its matching English dictionary (a dictionary and reading rules). The Bluetooth page cannot write the English voice or the English dictionary (use the USB page).
- **Speaking**: it speaks replies, set phrases (fillers, trivia, reactions), the weather and time, the startup greeting and stories in English, and sings English songs.
- **The words you say to it stay Japanese** (the wake word "Nonki-chan" and words such as "mae" (forward) and "ohanashi").
- **Web pages**: every page switches to English with the switch at the top right (the browser remembers it). If you have not chosen, connecting to a device with the English voice switches the page to English on the spot.

<a id="dialect"></a>

## Standard Japanese and Kansai

On the [USB flashing page](setup.en.md#s12), pick Japanese, then Standard Japanese or Kansai, then the voice. A device flashed with the Kansai dictionary uses Kansai replies, stock phrases, and startup greetings by default. Trivia stays in Standard Japanese. In both dialects the device refers to itself as “わたし” (watashi).

In [Settings](setup.en.md#s15), choose Auto (follow the flashed dialect), Standard Japanese, or Kansai under “Reply set.” The choice takes effect after reboot. This selects the set of phrases. Use the flashing page to change the pronunciation dictionary.

<a id="talk-script"></a>

## Writing conversation scripts

To use [conversation between devices](../README.en.md#talk), open the USB flasher’s advanced options, select “Write talk pack,” and choose “Load the bundled scripts (Standard Japanese and Kansai).” You can also select a local .bin talk pack. Compare and write to update just the scripts without rebuilding the app. The bundled pack contains Standard Japanese and Kansai scripts. The device picks the script that matches the reply set when the conversation starts. Device conversations require a Japanese voice. The distributed scripts are MIT-licensed. [Script notice](../firmware/data/talk/NOTICE.md)

<a id="custom-speech"></a>

## Editing replies, stock phrases, and stories

Under the reply lines section in [Settings](setup.en.md#s15), select a phrase type and save individual replies or stock phrases for the current set. You can reset all phrases in that set to their defaults. Use the same reply lines section to edit and save each story’s title and text. Use the story preview section to hear the saved story.

Japanese speech reads “3,000円” as sanzen en and “-5” as mainasu go. Arithmetic expressions are read aloud with words for operators such as minus, divided by, times, and equals.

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
