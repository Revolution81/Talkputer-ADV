# TALKPUTER for Cardputer ADV

Created by [Revolution81](https://github.com/Revolution81), built with Claude.

![Recording screen](docs/screen_recording.png)

Hold a key, say something, play it back slowed down, sped up, robotic, backwards and more.

## Controls

| Key | Action |
|---|---|
| Hold **ENTER** (or the **G0** side button) | Record. A new recording replaces the last one. |
| **SPACE** | Play / stop |
| **1–9, 0** | Pick an effect and play it right away |
| **,** and **/** (left / right arrows) | Browse effects |
| **-** and **=** | Speed slider, 0.5x to 2.0x, stacks with any effect |
| **;** and **.** (up / down arrows) | Volume |
| **L** | Loop on / off |
| **S** | Save the take to the SD card |
| **Shift+S** | Save it with the current effect and speed baked in |
| **O** | Open a saved tape |
| **E** | Effect Maker: mix your own voice |

## Saving and loading tapes

- **Save:** press **S**. The take is saved to the SD card as `Talkputer/TAKE_001.wav`, `TAKE_002.wav` and so on. These are normal .wav files you can play on a computer.
- **Save with effect:** hold **Shift** (the **Aa** key) and press **S**. The take is saved exactly as it sounds with the current effect and speed, as a separate file such as `TAKE_001_MONSTER.wav`. Plain **S** keeps the clean voice, so you can still try any effect on it later.
- **Open:** press **O** for the tape list.
  - Move up and down with **;** and **.**, and press **Enter** to load a tape.
  - Press **DEL** twice to delete one, and **esc** (the ` key) to go back.
- **Your own sounds:** copy any .wav file into the `Talkputer` folder to play it through the effects. Mono or stereo, 8 or 16-bit, any rate from 4 to 48 kHz all work. Anything longer than the tape is cut at the end.

## Effect Maker

Press **E** to mix your own voice from these settings:

| Setting | What it does |
|---|---|
| Pitch | Higher and faster, or lower and slower (0.4x to 2x) |
| Echo | Repeats that fade out |
| Robot | A metallic, buzzy voice |
| Wobble | A warbling pitch |
| Radio | Walkie-talkie crunch and hiss |
| Grit | Growly distortion |
| Reverse | Plays the clip backwards |

1. Pick a setting with **;** and **.**, and change it with **,** and **/**.
2. Press **Space** to hear your current take with the settings. They change live while it plays.
3. Press **Enter** to name the effect and save it.

**Using your effects:**
- Saved effects appear after the ten built-in ones, labelled **C1** to **C8**. Browse to them with **,** and **/**.
- To change one, select it and press **E**. To delete it, press **DEL** twice in the Effect Maker.
- Effects are saved as small text files in `Talkputer/effects/` on the SD card.

## The screen

The whole screen is an animated cassette tape:
- **Recording:** the reels spin, tape winds from the left reel to the right, the REC light blinks and a VU meter bounces with your voice. The Cardputer's own RGB LED also glows red while you record.
- **Playback:** the label stripe changes colour for each effect and the reels run at the effect's speed. The tape counter shows where you are in the clip.
- **After a take:** the tape rewinds itself.
- **Effect animations:** each effect has its own:

| Effect | What the tape does |
|---|---|
| Chipmunk | Speed lines zip across the window |
| Slow-Mo | The reels crawl |
| Robot | The reel hubs turn into gears |
| Echo | Rings ripple out of the reels |
| Reverse | The tape runs backwards, with << arrows |
| Alien | The reels wobble |
| Walkie | Static fizzes in the window |
| Monster | The whole cassette shakes |
| Stutter | The reels jerk back and forth |

- **Dial:** the dial on the right shows the speed setting.
- **Bottom strip:** help scrolls past, with a volume meter on the right.
- **Power-on:** the cassette drops in with a clunk.

## Speech bubbles

A speech bubble only pops up when there's something worth knowing that the tape can't show:
- **Saving and loading:** a tape was saved, loaded or deleted, or an effect was saved in the Effect Maker.
- **Delete check:** "press DEL again" before anything is deleted.
- **Problems:** no SD card, tape full, too short, can't load a file, no tape recorded yet.
- **Crash recovery:** a note after a start that didn't finish.

Everything else shows on the cassette itself: the effect name on the label, the spinning reels, the speed dial and the volume bars.

## Effects

1. Normal
2. Chipmunk (fast and high)
3. Slow-Mo (slow and deep)
4. Robot (ring modulator plus a metallic comb filter)
5. Echo
6. Reverse
7. Alien (wobbly pitch)
8. Walkie (radio band-pass, crunch, hiss and a "kssht" at the start and end)
9. Monster (slow, distorted and cavernous)
0. Stutter (random d-d-d-DJ repeats)

## Install

**M5Burner and WebBurner require Talkputer-Cardputer-ADV-merged.bin at 0x0.** The smaller app-only file will not boot at that address. To recover, hold G0 while connecting USB and reflash the merged image.

### Option A: M5Launcher (from the SD card)
1. **Get the firmware file** `Talkputer-Cardputer-ADV.bin`, either way:
   - **Build it yourself:** install PlatformIO (the VS Code extension is easiest), open this folder and run `pio run`. The file appears in `dist/`.
   - **Download it:** every push to `main` builds the firmware automatically and publishes it on this repository's **Releases** page, under **Talkputer firmware (latest build)**.
2. **Copy it to the SD card.** Use a FAT32-formatted SDHC card, 32 GB or smaller.
3. **Install it.** Put the card in the Cardputer and start M5Launcher. Choose **SD**, pick `Talkputer-Cardputer-ADV.bin` and choose **Install**.
4. **Next time:** after installing, Talkputer starts whenever you turn the Cardputer on, unless you press a key to stay in Launcher.

### Option B: flash directly over USB
- **PlatformIO:** run `pio run -t upload`. If it won't connect, hold **G0** while plugging in USB.
- **Arduino IDE:**
  1. Boards Manager: install **M5Stack** (3.2.2 or newer) and select **M5Cardputer**.
  2. Library Manager: install **M5Cardputer** (1.1.0 or newer) with its dependencies.
  3. Open `Talkputer/Talkputer.ino` and upload.
- **Web flasher or esptool:** write `dist/Talkputer-Cardputer-ADV-merged.bin` at address **0x0**. This replaces M5Launcher.

## 3D-printed shell

The `shell/` folder has a printable 80s cassette-recorder shell for the Cardputer ADV, tested on a real device:
- The **red REC key** is a real button: a plunger presses G0, and the shell stops it so G0 is never pushed too far.
- The Cardputer sits on **LEGO pegs** and is held by six **6 × 2 mm magnets** sealed in the floor (pause the print at 3.2 mm to drop them in). No screws, no snap lips.
- There's a finger slot for the power switch, an opening for the microSD slot, and a wrist-strap loop.
- Four parts, no supports: the body, red key, plunger and key bar.

The folder holds the STL files, the build script, and [print and assembly notes](shell/README.md).

![Shell preview](shell/previews/rec_hero.png)

## Notes
- The ADV has no PSRAM, so the clip is stored in internal RAM. The app takes the biggest free block at boot and shows the maximum length, usually around 5 seconds. That works for quick, fun clips.
- Each recording is cleaned up automatically: the app removes DC offset and rumble, trims the button click and normalizes the volume.
- It also runs on the original Cardputer.

![All screens](docs/screens_all.png)

## License

MIT. See [LICENSE](LICENSE). The 3D-printed shell files are covered by the same license.
