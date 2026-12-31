"""Scratch: launch the recompiled game (no script) and drive the alias -> career path with real-time key taps.

Usage: python si_auto.py <workdir> [--with-save <src_workdir>] [--stop-before-career]
Writes progress to <workdir>/auto_drive.log. Assumes saved NAND copied by caller if desired.
"""
import ctypes
import os
import pathlib
import shutil
import subprocess
import sys
import time

user32 = ctypes.windll.user32
user32.FindWindowW.restype = ctypes.c_void_p
user32.PostMessageW.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_size_t, ctypes.c_long]
WM_KEYDOWN, WM_KEYUP = 0x0100, 0x0101
VK = {"A": 0x0D, "B": 0x08, "PLUS": 0x50, "DOWN": 0x28, "LEFT": 0x25, "RIGHT": 0x27}


def log(wd, msg):
    line = f"{time.strftime('%H:%M:%S')} {msg}"
    print(line, flush=True)
    with open(wd / "auto_drive.log", "a", encoding="utf-8") as f:
        f.write(line + "\n")


def hwnd():
    for _ in range(50):
        h = user32.FindWindowW("WiiNativeGameWindow", None)
        if h:
            return h
        time.sleep(0.2)
    raise SystemExit("window not found")


def post(h, msg, vk):
    sc = user32.MapVirtualKeyW(vk, 16)
    lp = 1 | (sc << 16) | (1 << 30) | ((1 << 31) if msg == WM_KEYUP else 0)
    user32.PostMessageW(h, msg, vk, lp)


def tap(h, name, hold=200, gap=350):
    vk = VK[name]
    post(h, WM_KEYDOWN, vk)
    time.sleep(hold / 1000.0)
    post(h, WM_KEYUP, vk)
    time.sleep(gap / 1000.0)


def main():
    wd = pathlib.Path(sys.argv[1])
    wd.mkdir(parents=True, exist_ok=True)
    with_save = None
    stop_before = "--stop-before-career" in sys.argv
    if "--with-save" in sys.argv:
        with_save = pathlib.Path(sys.argv[sys.argv.index("--with-save") + 1])
    for p in wd.glob("frame_*.bmp"):
        p.unlink()
    for name in ("native_runtime.log", "auto_drive.log"):
        q = wd / name
        if q.exists():
            q.unlink()
    if with_save and (with_save / "nand").exists():
        if (wd / "nand").exists():
            shutil.rmtree(wd / "nand")
        shutil.copytree(with_save / "nand", wd / "nand")
        log(wd, f"copiato nand da {with_save}")
    exe = r"C:\Users\Valerio\Desktop\make-wii-great-again\build\Release\Game_Native.exe"
    env = dict(os.environ)
    env["WII_GAME_PATH"] = r"D:\Wii\Need for Speed - Undercover (Europe) (Es,It).rvz"
    env["WII_GX_BACKEND"] = "d3d12"
    env["WII_EXIT_MS"] = "420000"
    env["WII_SCREENSHOT_DIR"] = str(wd)
    env["UC_DX_SPEC_SYNC"] = "1"
    env["WII_DIAG_PC"] = "1"
    for k in ("WII_INPUT_SCRIPT", "WII_RENDER_SCALE", "WII_DUMP_FRAME", "WII_QUIT_AFTER", "WII_PRESENT_DUMP", "WII_XFB_DUMP"):
        env.pop(k, None)
    p = subprocess.Popen([exe], cwd=str(wd), env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                         creationflags=0x00000008 | 0x00000200)
    log(wd, f"pid {p.pid} avviato")
    h = hwnd()
    user32.ShowWindow(h, 0)
    log(wd, f"hwnd {h:#x} nascosto")

    # Boot: intro movies + splash -> "Premi il pulsante A per continuare" intorno a ~50-70 s.
    # Tap A ogni 4 s da 44 s a 76 s per superare splash/avviso; poi si aspetta il menu.
    t0 = time.time()
    next_tap = 44.0
    while time.time() - t0 < 80.0:
        if time.time() - t0 >= next_tap:
            tap(h, "A", 220, 0)
            log(wd, f"boot A a {time.time() - t0:.0f}s")
            next_tap += 4.0
        time.sleep(0.1)
    # Dialogo 1 "Vuoi creare un nuovo ALIAS?" (No/Si): Down + A.
    time.sleep(14.0)
    log(wd, f"dialog1 Down+A a {time.time() - t0:.0f}s")
    tap(h, "DOWN", 150, 600)
    tap(h, "A", 220, 0)
    time.sleep(14.0)
    # Dialogo 2 creazione salvataggio (No/Si): Down + A.
    log(wd, f"dialog2 Down+A a {time.time() - t0:.0f}s")
    tap(h, "DOWN", 150, 600)
    tap(h, "A", 220, 0)
    time.sleep(16.0)
    # Tastiera nome: digita ACE (cursore iniziale su A).
    log(wd, f"nome ACE a {time.time() - t0:.0f}s")
    tap(h, "A", 180, 350)          # A
    tap(h, "RIGHT", 150, 350)
    tap(h, "RIGHT", 150, 350)
    tap(h, "A", 180, 350)          # C
    tap(h, "RIGHT", 150, 350)
    tap(h, "RIGHT", 150, 350)
    tap(h, "A", 180, 450)          # E
    tap(h, "PLUS", 220, 0)         # Fine
    time.sleep(15.0)
    # Dialogo 3 autosalvataggio (No/Si): Down + A.
    log(wd, f"dialog3 Down+A a {time.time() - t0:.0f}s")
    tap(h, "DOWN", 150, 600)
    tap(h, "A", 220, 0)
    time.sleep(16.0)
    # Menu principale: da MULTIGIOCATORE 4 LEFT -> CARRIERA.
    log(wd, f"menu LEFT x4 a {time.time() - t0:.0f}s")
    for _ in range(4):
        tap(h, "LEFT", 150, 500)
    time.sleep(2.0)
    if stop_before:
        log(wd, f"stop-before-career a {time.time() - t0:.0f}s; esco")
        return
    tap(h, "A", 220, 0)            # entra CARRIERA
    log(wd, f"carriera A a {time.time() - t0:.0f}s")
    time.sleep(2.5)
    tap(h, "A", 220, 0)            # INIZIA CARRIERA
    log(wd, f"inizia carriera A a {time.time() - t0:.0f}s")
    time.sleep(11.0)
    tap(h, "A", 220, 0)            # difficolta' Media
    log(wd, f"difficolta A a {time.time() - t0:.0f}s")
    # Attende il caricamento; il diag PC logga ogni 2 s.
    time.sleep(75.0)
    log(wd, f"fine attesa diag a {time.time() - t0:.0f}s")
    # Chiude il processo con F10 (WM_KEYDOWN VK_F10=0x79).
    post(h, WM_KEYDOWN, 0x79)
    time.sleep(1.0)


if __name__ == "__main__":
    main()
