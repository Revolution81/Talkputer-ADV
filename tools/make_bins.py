# PlatformIO post-build step: writes Launcher-ready firmware into dist/
#   dist/Talkputer-Cardputer-ADV.bin         app image  -> copy to SD, install with M5Launcher
#   dist/Talkputer-Cardputer-ADV-merged.bin  full image -> flash over USB at 0x0 (web flasher / esptool)
Import("env")
import os, shutil

def make_bins(source, target, env):
    build = env.subst("$BUILD_DIR")
    dist = os.path.join(env.subst("$PROJECT_DIR"), "dist")
    os.makedirs(dist, exist_ok=True)
    app = os.path.join(build, env.subst("${PROGNAME}.bin"))
    shutil.copyfile(app, os.path.join(dist, "Talkputer-Cardputer-ADV.bin"))

    merged = os.path.join(dist, "Talkputer-Cardputer-ADV-merged.bin")
    images = []
    for offset, path in env.get("FLASH_EXTRA_IMAGES", []):
        images += [env.subst(offset), env.subst(path)]
    images += [env.subst("$ESP32_APP_OFFSET"), app]
    # Newer PlatformIO ships esptool as a native program; older ones as a Python script.
    tool = env.subst("$OBJCOPY")
    with open(tool, "rb") as f:
        is_script = not f.read(4).startswith(b"\x7fELF")
    runner = ['"$PYTHONEXE"', '"%s"' % tool] if is_script or tool.endswith(".py") else ['"%s"' % tool]
    cmd = " ".join(runner + ["--chip", "esp32s3", "merge_bin",
                             "-o", '"%s"' % merged, "--flash_mode", "dio", "--flash_size", "8MB"]
                   + ['"%s"' % i for i in images])
    if env.Execute(env.subst(cmd)) or not os.path.isfile(merged):
        env.Exit(1)   # don't let a missing merged image slip through
    print("\n  Launcher file:  dist/Talkputer-Cardputer-ADV.bin\n  USB flash file: dist/Talkputer-Cardputer-ADV-merged.bin (write at 0x0)\n")

env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", make_bins)
