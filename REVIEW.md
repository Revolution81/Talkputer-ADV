# Talkputer ADV • storage and audio update

Based on Revolution81/Talkputer-ADV main at efde835. This is a source package. The original case, controls, platform version and library configuration are unchanged.

## What's different

- A second DEL applies only to the same selected tape. Moving or loading cancels confirmation. The browser reports failed removals.
- Saves check for a free number from 001 through 999 per suffix and stop if all are taken. The browser still lists only the first 40 eligible directory entries. Archive older tapes on a computer to keep new ones visible.
- Takes and effects are written to a .part file and checked for expected length after closing. Effect updates keep the previous file as .bak during replacement and attempt to restore it on failure. RAM ONLY means an edit is temporary.
- Shift+S reuses the random seed from the last playback pass. Leave the effect and speed unchanged for matching stutter timing and hiss. Live changes during playback are not recorded as automation.
- The WAV reader now checks physical chunk bounds and complete frames before replacing a take. It calculates the output length with integer arithmetic and detects truncation even when the last input frame has already been buffered. A read failure after decoding begins can still cost the unsaved RAM take because there is only one buffer.

## Recovery

A power interruption can leave .part or .bak files. Back up the card first. If NAME.fx is missing and NAME.fx.bak remains in Talkputer/effects, restore the backup by removing the .bak suffix. If both exist, check which version to keep. Move leftover .part and .bak files off the card before retrying that name. These checks cannot guarantee survival of a power loss or card failure.

## Verification

Run `python3 tests/run.py` from the project root on Linux with g++. This compiles sections of the sketch with mock SD and speaker interfaces, AddressSanitizer and UndefinedBehaviorSanitizer. The GitHub workflow runs this before PlatformIO. The test depends on named sketch sections and will fail if the markers change.

Build with `pio run`. For a hardware check, use a spare FAT32 card. Record a short phrase, save clean, play Stutter and save with Shift+S. Compare the repeats on a computer. Reopen the clean take. Arm delete, move to a different tape, press DEL once and verify a new prompt. Exit without deleting. Edit a preset twice, restart and verify the latest settings persist.

The existing workflow publishes on main. Test on a separate branch using workflow_dispatch before merging if you want to inspect binaries before release.

## Included test build

The dist folder contains the locally compiled ESP32-S3 images. Use Talkputer-Cardputer-ADV.bin in M5Launcher. For M5Burner or WebBurner use only Talkputer-Cardputer-ADV-merged.bin at 0x0. Direct flashing replaces M5Launcher.

Built using espressif32 6.12.0, Arduino 2.0.17, M5Unified 0.3.1, M5GFX 0.3.1 and the M5Stack M5Cardputer upstream archive at 3723771759bd9f329b12aa5a889cba6d36917683. The registry copy with the same 1.1.1 version lacked keyboard fields. A temporary local configuration pointed to that upstream archive and the installed esptool.py was linked locally for the build. The original platformio.ini is included unchanged. The binaries have not been run on hardware.
