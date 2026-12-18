"""Compile sections of the actual sketch with desktop SD and speaker substitutes."""
from pathlib import Path
import subprocess, tempfile

root = Path(__file__).resolve().parents[1]
src = (root/'Talkputer/Talkputer.ino').read_text()
def section(start, end):
    i = src.index(start)
    return src[i:src.index(end, i)]
def function(start):
    return section(start, '\n}') + '\n}\n'

pieces = [
    section('static constexpr uint32_t SR', 'static M5Canvas'),
    section('static int16_t* recBuf', 'static void bubble('),
    section('static uint32_t playbackSeed', 'static void startPlayback('), function('static bool genSample('),
    function('static void pumpPlayback('),
    section('enum Screen', 'static void sdInit'),
    section('static void wavHeader', 'static void scanTapes'),
    function('static bool writeCustomEffect('), function('static void filesInput(')
]
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)
    (path/'sketch.inc').write_text('\n'.join(pieces))
    subprocess.run(['g++','-std=c++11','-O1','-fsanitize=undefined,address',
                    '-fno-sanitize-recover=all','-no-pie','-I',tmp,'-I',root/'Talkputer',
                    root/'tests/storage.cpp','-o',path/'check'],check=True)
    subprocess.run([path/'check'],check=True,timeout=30)
