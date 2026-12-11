# TALKPUTER for Cardputer ADV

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

## The screen

The whole screen is an animated cassette tape:
- **Recording:** the reels spin, tape winds from the left reel to the right, the REC light blinks and a VU meter bounces with your voice.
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

Every key shows a speech bubble saying what it just did, like "RECORDING", "4 - ROBOT", "SPEED 1.3x" or "LOOP ON", with a short hint underneath. That way anyone who picks it up can work it out.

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

### Option A: M5Launcher (from the SD card)
1. **Get the firmware file** `Talkputer-Cardputer-ADV.bin`, either way:
   - **Build it yourself:** install PlatformIO (the VS Code extension is easiest), open this folder and run `pio run`. The file appears in `dist/`.
   - **Let GitHub build it:** put this folder in a GitHub repository. The included workflow (`.github/workflows/build.yml`) builds it automatically on every push. Download it from the run's **Artifacts** on the repository's Actions tab.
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

The `shell/` folder has a printable 80s cassette-recorder shell for the Cardputer ADV. Its red REC key presses the Cardputer's G0 button. The folder holds the STL files, a build script and print and assembly notes.

![Shell preview](shell/previews/rec_hero.png)

## Notes
- The ADV has no PSRAM, so the clip is stored in internal RAM. The app takes the biggest free block at boot and shows the maximum length, usually around 5 seconds. That works for quick, fun clips.
- Each recording is cleaned up automatically: the app removes DC offset and rumble, trims the button click and normalizes the volume.
- It also runs on the original Cardputer.

![All screens](docs/screens_all.png)
