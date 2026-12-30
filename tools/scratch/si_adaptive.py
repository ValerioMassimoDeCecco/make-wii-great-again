"""Scratch: drive Game_Native alias -> career path reacting to reuc_*.bmp screenshots.

Usage: python si_adaptive.py <workdir> [--with-save <src_workdir>]
Templates: tools/scratch/si_adaptive_templates/*.png (96x54 RGB, class_name.png).
Writes progress to <workdir>/auto_drive.log.
"""
import ctypes
import os
import pathlib
import re
import shutil
import subprocess
import sys
import time

from PIL import Image, ImageChops, ImageStat

user32 = ctypes.windll.user32
user32.FindWindowW.restype = ctypes.c_void_p
user32.PostMessageW.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_size_t, ctypes.c_long]
WM_KEYDOWN, WM_KEYUP = 0x0100, 0x0101
VK = {"A": 0x0D, "B": 0x08, "PLUS": 0x50, "DOWN": 0x28, "UP": 0x26, "LEFT": 0x25, "RIGHT": 0x27}
MAX_DIST = 5.0
RELAXED = {"menu": 12.0, "carriera": 12.0}
HUD_BOX = (1300, 560, 1780, 980)
HUD_SIZE = (96, 84)
HUD_DIST = 20.0
SHOT_DIR = pathlib.Path(__file__).resolve().parent / "si_adaptive_templates"
TEMPLATES = []
MLABEL_TEMPLATES = {}
RACEHUD_TEMPLATES = []
for p in sorted(SHOT_DIR.glob("*.png")):
    if p.name.startswith("mlabel_"):
        MLABEL_TEMPLATES[p.stem[len("mlabel_"):]] = Image.open(p).convert("RGB")
        continue
    if p.name.startswith("racehud_"):
        RACEHUD_TEMPLATES.append(Image.open(p).convert("RGB"))
        continue
    cls = p.stem.rsplit("_", 1)[0]
    TEMPLATES.append((cls, p.name, Image.open(p).convert("RGB")))


def _hud_bright(rgb):
    r, g, b = rgb
    return (r + g + b) / 3.0 >= 160 or (r > 150 and g > 110 and b < 90)


# Pixel del quadrante/indicatore comuni a tutti i template: overlay invariante, sfondo ignorato.
HUD_MASK = [(x, y) for y in range(HUD_SIZE[1]) for x in range(HUD_SIZE[0])
            if all(_hud_bright(t.load()[x, y]) for t in RACEHUD_TEMPLATES)]
if len(HUD_MASK) < 20:
    raise SystemExit(f"maschera racehud troppo piccola: {len(HUD_MASK)} pixel")


def race_hud_score(path):
    im = Image.open(path).convert("RGB")
    if im.size != (1904, 1041):
        return 999.0
    im = im.crop(HUD_BOX).resize(HUD_SIZE, Image.BOX)
    best = 999.0
    for tpl in RACEHUD_TEMPLATES:
        pa, pb = im.load(), tpl.load()
        tot = 0
        for x, y in HUD_MASK:
            a, b = pa[x, y], pb[x, y]
            tot += abs(a[0] - b[0]) + abs(a[1] - b[1]) + abs(a[2] - b[2])
        best = min(best, tot / (len(HUD_MASK) * 3.0))
    return best


def log(wd, msg):
    line = f"{time.strftime('%H:%M:%S')} {msg}"
    print(line, flush=True)
    with open(wd / "auto_drive.log", "a", encoding="utf-8") as f:
        f.write(line + "\n")


def hwnd():
    for _ in range(80):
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
    if gap:
        time.sleep(gap / 1000.0)


def classify(path):
    im = Image.open(path).convert("RGB").resize((96, 54), Image.BOX)
    mean = sum(ImageStat.Stat(im).mean) / 3.0
    rows = []
    for cls, name, tpl in TEMPLATES:
        d = sum(ImageStat.Stat(ImageChops.difference(im, tpl)).mean) / 3.0
        rows.append((d, cls, name))
    rows.sort()
    d0, c0, n0 = rows[0]
    d1, c1, n1 = rows[1]
    cls = c0 if (d0 <= MAX_DIST or (c0 in RELAXED and d0 <= RELAXED[c0])) else "unknown"
    return cls, d0, f"{c0}:{n0}", d1, f"{c1}:{n1}", mean


def classify_menu_label(path):
    im = Image.open(path).convert("RGB").crop((820, 146, 1400, 192)).resize((290, 23), Image.BOX)
    best = None
    for name, tpl in MLABEL_TEMPLATES.items():
        d = sum(ImageStat.Stat(ImageChops.difference(im, tpl)).mean) / 3.0
        if best is None or d < best[0]:
            best = (d, name)
    d, name = best
    return (name if d <= 10.0 else None), d


def shot_num(p):
    try:
        return int(p.stem.split("_")[1])
    except (ValueError, IndexError):
        return -1


def latest_num(wd):
    mx = -1
    for p in wd.glob("reuc_*.bmp"):
        mx = max(mx, shot_num(p))
    return mx


def read_stats_key(wd):
    p = wd / "native_runtime.log"
    if not p.exists():
        return None
    try:
        with open(p, "r", encoding="utf-8", errors="replace") as f:
            lines = f.readlines()[-120:]
    except OSError:
        return None
    for line in reversed(lines):
        if line.startswith("[reuc] stats"):
            m = re.search(r"draws=(\d+).*?presents=(\d+).*?pending=(\d+)", line)
            g = re.search(r"gpu presents=(\d+)", line)
            if m:
                return f"draws={m.group(1)} presents={m.group(2)} pending={m.group(3)} gpu={g.group(1) if g else '?'}"
    return None


def stop_game(wd, h, proc):
    log(wd, "invio F10")
    post(h, WM_KEYDOWN, 0x79)
    post(h, WM_KEYUP, 0x79)
    for _ in range(150):
        if proc.poll() is not None:
            log(wd, f"processo terminato exit={proc.returncode}")
            return
        time.sleep(0.1)
    log(wd, "processo ancora attivo dopo F10: terminate")
    proc.terminate()


def main():
    wd = pathlib.Path(sys.argv[1])
    wd.mkdir(parents=True, exist_ok=True)
    with_save = None
    if "--with-save" in sys.argv:
        with_save = pathlib.Path(sys.argv[sys.argv.index("--with-save") + 1])
    play = "--play" in sys.argv
    steer_enabled = "--steer" in sys.argv
    play_delay = 4.0
    if "--play-delay" in sys.argv:
        play_delay = float(sys.argv[sys.argv.index("--play-delay") + 1])
    for p in wd.glob("reuc_*.bmp"):
        p.unlink()
    for name in ("native_runtime.log", "auto_drive.log", "native_stderr.log"):
        q = wd / name
        if q.exists():
            q.unlink()
    if (wd / "nand").exists():
        shutil.rmtree(wd / "nand")
    if with_save and (with_save / "nand").exists():
        shutil.copytree(with_save / "nand", wd / "nand")
        log(wd, f"copiato nand da {with_save}")

    exe = r"C:\Users\Valerio\Desktop\wiirecomp\build\Release\Game_Native.exe"
    env = dict(os.environ)
    env["WII_GAME_PATH"] = r"D:\Wii\Need for Speed - Undercover (Europe) (Es,It).rvz"
    env["WII_GX_BACKEND"] = "d3d12"
    env["WII_EXIT_MS"] = "960000"
    env["WII_SCREENSHOT_DIR"] = str(wd)
    env["UC_DX_SPEC_SYNC"] = "1"
    for k in ("WII_INPUT_SCRIPT", "WII_RENDER_SCALE", "WII_DUMP_FRAME", "WII_QUIT_AFTER", "WII_PRESENT_DUMP",
              "WII_XFB_DUMP", "WII_DIAG_PC"):
        env.pop(k, None)
    stderr_file = open(wd / "native_stderr.log", "wb")
    p = subprocess.Popen([exe], cwd=str(wd), env=env, stdout=subprocess.DEVNULL, stderr=stderr_file,
                         creationflags=0x00000008 | 0x00000200)
    log(wd, f"pid {p.pid} avviato")
    h = hwnd()
    user32.ShowWindow(h, 0)
    log(wd, f"hwnd {h:#x} nascosto")

    t0 = time.time()
    phase = "menu"
    started = False
    kb_armed = False
    last_act = {}
    last_num = -1
    last_stats_log = 0.0
    loading_since = None
    loading_key = None
    loading_changed = None
    race_since = None
    post_diff_since = None
    freeze_key = None
    freeze_changed = None
    last_freeze_check = 0.0
    pending = None  # (num, size) while waiting for BMP write to finish
    max_seconds = float(os.environ.get("SI_MAX_SECONDS", "900"))
    race_hold = float(os.environ.get("SI_RACE_HOLD", "120" if play else "75"))
    race_scale = os.environ.get("SI_RACE_SCALE", "")

    def set_time_scale(value):
        try:
            (wd / "time_scale.cfg").write_text(value + "\n", encoding="ascii")
            log(wd, f"time_scale.cfg = {value}")
        except OSError as e:
            log(wd, f"time_scale.cfg errore: {e}")
    play_keys = set()  # vk attualmente premuti dal pilota di gara
    play_steer = None
    play_next = 0.0
    outcome = "timeout"

    def play_set(vk, down, label):
        if down and vk not in play_keys:
            post(h, WM_KEYDOWN, vk)
            play_keys.add(vk)
            log(wd, f"play: {label} giu'")
        elif not down and vk in play_keys:
            post(h, WM_KEYUP, vk)
            play_keys.discard(vk)
            log(wd, f"play: {label} su")

    try:
        while True:
            now = time.time()
            elapsed = now - t0
            if elapsed >= max_seconds:
                outcome = "max_seconds"
                break
            if p.poll() is not None:
                log(wd, f"processo uscito inaspettatamente exit={p.returncode} a {elapsed:.0f}s")
                outcome = "exited"
                break
            if now - last_stats_log >= 20.0:
                sk = read_stats_key(wd)
                if sk:
                    log(wd, f"stats [{phase}] {sk}")
                last_stats_log = now
            if phase == "race" and race_since is not None and now - race_since >= race_hold:
                outcome = "race_hold_done"
                break
            if play and phase == "race" and race_since is not None and now - race_since >= play_delay:
                play_set(0x08, True, "B (accelerate)")
                if steer_enabled and now >= play_next:
                    # 3 s dritto, poi destra/sinistra alternati da 1.2 s con pausa 0.8 s.
                    t_play = now - race_since - play_delay
                    cycle = int((t_play - 3.0) // 2.0)
                    phase_in = (t_play - 3.0) % 2.0
                    want = None
                    if t_play >= 3.0 and phase_in < 1.2:
                        want = 0x44 if (cycle % 2 == 0) else 0x41
                    if want != play_steer:
                        if play_steer is not None:
                            play_set(play_steer, False, "sterzo")
                        play_steer = want
                        if want is not None:
                            play_set(want, True, "sterzo D" if want == 0x44 else "sterzo A")
                    play_next = now + 0.05
            if phase in ("post_diff", "loading") and now - last_freeze_check >= 5.0:
                last_freeze_check = now
                cur = read_stats_key(wd)
                if cur is not None:
                    if cur != freeze_key:
                        freeze_key = cur
                        freeze_changed = now
                    elif freeze_changed is not None and now - freeze_changed >= 60.0:
                        log(wd, f"SOSPETTO BLOCCO [{phase}]: stats ferme da {now - freeze_changed:.0f}s ({freeze_key})")
                        outcome = f"{phase}_frozen"
                        break

            num = latest_num(wd)
            if num <= last_num:
                time.sleep(0.15)
                continue
            path = wd / f"reuc_{num:03d}.bmp"
            if not path.exists():
                cands = [q for q in wd.glob("reuc_*.bmp") if shot_num(q) == num]
                if not cands:
                    time.sleep(0.15)
                    continue
                path = cands[0]
            size = path.stat().st_size
            if size < 7900000:
                time.sleep(0.15)
                continue
            if pending != (num, size):
                pending = (num, size)
                time.sleep(0.15)
                continue
            pending = None
            try:
                cls, d0, n0, d1, n1, mean = classify(path)
            except Exception as e:
                log(wd, f"classify errore su {path.name}: {e}")
                time.sleep(0.2)
                continue
            hs = race_hud_score(path)
            if hs <= HUD_DIST and mean >= 15.0:
                cls = "race_hud"
            last_num = num
            log(wd, f"t={elapsed:.0f}s {path.name} -> {cls} d={d0:.1f} ({n0}) 2nd={d1:.1f} ({n1}) hud={hs:.1f} mean={mean:.0f} fase={phase}")
            if cls != "keyboard":
                kb_armed = False
            if cls in ("cover", "dialog", "career_dialog", "save", "keyboard", "menu", "carriera",
                       "difficulty", "loading", "loading_wii"):
                started = True

            acted = False
            if cls == "wiimote_lost" and now - last_act.get("wiimote_lost", -1e9) >= 6.0:
                last_act["wiimote_lost"] = now
                tap(h, "A", 220, 0)
                acted = True
                log(wd, f"wiimote_lost a {elapsed:.0f}s: tap A")
            if phase == "menu":
                if cls in ("warn", "cover"):
                    if cls == "warn" or now - last_act.get("cover", -1e9) >= 25.0:
                        if cls == "cover":
                            last_act["cover"] = now
                        tap(h, "A", 220, 0)
                        acted = True
                elif cls in ("dialog", "career_dialog"):
                    tap(h, "DOWN", 150, 600)
                    tap(h, "A", 220, 0)
                    acted = True
                elif cls == "save":
                    tap(h, "A", 220, 0)
                    acted = True
                elif cls == "keyboard":
                    if kb_armed:
                        for name, hold, gap in (("A", 180, 350), ("RIGHT", 150, 350), ("RIGHT", 150, 350),
                                                ("A", 180, 350), ("RIGHT", 150, 350), ("RIGHT", 150, 350),
                                                ("A", 180, 450), ("PLUS", 220, 0)):
                            tap(h, name, hold, gap)
                    else:
                        tap(h, "PLUS", 240, 0)
                    kb_armed = True
                    acted = True
                elif cls == "menu":
                    label, ld = classify_menu_label(path)
                    log(wd, f"menu label={label} d={ld:.1f}")
                    if label == "carriera":
                        tap(h, "A", 220, 0)
                        acted = True
                    elif label in ("multigiocatore", "opzioni"):
                        tap(h, "RIGHT", 180, 0)
                        acted = True
                    elif label == "garaveloce":
                        tap(h, "LEFT", 180, 0)
                        acted = True
                    else:
                        log(wd, "menu label non riconosciuta: attendo")
                elif cls == "quickrace":
                    tap(h, "B", 220, 0)
                    acted = True
                    log(wd, f"quickrace: B per tornare al menu a {elapsed:.0f}s")
                elif cls == "carriera":
                    if now - last_act.get("carriera", -1e9) >= 12.0:
                        tap(h, "A", 220, 0)
                        last_act["carriera"] = now
                        acted = True
                    else:
                        log(wd, "carriera: attendo transizione")
                elif cls == "difficulty":
                    tap(h, "A", 220, 0)
                    last_act["difficulty"] = now
                    phase = "post_diff"
                    post_diff_since = now
                    freeze_key = None
                    freeze_changed = now
                    acted = True
                    if race_scale:
                        set_time_scale(race_scale)
                    log(wd, f"difficolta A a {elapsed:.0f}s -> fase post_diff")
                elif cls in ("loading", "loading_wii"):
                    phase = "loading"
                    loading_since = now
                    loading_key = read_stats_key(wd)
                    loading_changed = now
                    log(wd, f"LOADING ({cls}) rilevato a {elapsed:.0f}s")
                elif cls == "unknown" and (not started) and 8.0 <= mean <= 60.0:
                    tap(h, "A", 220, 0)
                    acted = True
                    log(wd, "fallback boot A su frame sconosciuto")
                elif cls == "unknown" and started and now - last_act.get("unknown", -1e9) >= 8.0 and mean >= 8.0:
                    last_act["unknown"] = now
                    tap(h, "A", 220, 0)
                    acted = True
                    log(wd, f"unknown dopo avvio a {elapsed:.0f}s: tap A")
            elif phase == "post_diff":
                if cls in ("loading", "loading_wii"):
                    phase = "loading"
                    loading_since = now
                    loading_key = read_stats_key(wd)
                    loading_changed = now
                    log(wd, f"LOADING ({cls}) rilevato a {elapsed:.0f}s (dopo diff)")
                elif cls == "race_hud":
                    phase = "race"
                    race_since = now
                    if race_scale:
                        set_time_scale(race_scale)
                    log(wd, f"race_hud/countdown rilevato a {elapsed:.0f}s -> fase race")
                elif cls == "difficulty":
                    if now - last_act.get("difficulty", -1e9) >= 12.0:
                        tap(h, "A", 220, 0)
                        last_act["difficulty"] = now
                        acted = True
                        log(wd, f"retry difficolta A a {elapsed:.0f}s")
                elif cls in ("dialog", "career_dialog"):
                    tap(h, "DOWN", 150, 600)
                    tap(h, "A", 220, 0)
                    acted = True
                    log(wd, f"{cls} in post_diff a {elapsed:.0f}s: DOWN+A")
                elif cls == "save":
                    tap(h, "A", 220, 0)
                    acted = True
                    log(wd, f"save in post_diff a {elapsed:.0f}s: A")
                elif cls == "keyboard":
                    if kb_armed:
                        for name, hold, gap in (("A", 180, 350), ("RIGHT", 150, 350), ("RIGHT", 150, 350),
                                                ("A", 180, 350), ("RIGHT", 150, 350), ("RIGHT", 150, 350),
                                                ("A", 180, 450), ("PLUS", 220, 0)):
                            tap(h, name, hold, gap)
                    else:
                        tap(h, "PLUS", 240, 0)
                    kb_armed = True
                    acted = True
                    log(wd, f"keyboard in post_diff a {elapsed:.0f}s")
            elif phase == "loading":
                if cls in ("loading", "loading_wii"):
                    cur = read_stats_key(wd)
                    if cur is not None and cur != loading_key:
                        loading_key = cur
                        loading_changed = now
                    if now - loading_changed >= 75.0:
                        log(wd, f"SOSPETTO BLOCCO: schermata loading da {now - loading_since:.0f}s con stats ferme ({loading_key})")
                        outcome = "loading_frozen"
                        break
                elif cls == "race_hud":
                    phase = "race"
                    race_since = now
                    if race_scale:
                        set_time_scale(race_scale)
                    log(wd, f"loading terminato con race_hud a {elapsed:.0f}s -> fase race")
                else:
                    phase = "post_diff"
                    freeze_key = None
                    freeze_changed = now
                    log(wd, f"loading terminato ({cls}) a {elapsed:.0f}s -> attendo race_hud (niente tasti)")
            elif phase == "race":
                if race_since is None:
                    race_since = now
                    log(wd, f"primo contenuto in fase race ({cls}) a {elapsed:.0f}s")
                if cls in ("loading", "loading_wii"):
                    log(wd, "nota: frame loading in fase race")
                elif cls == "mission_failed":
                    for vk in list(play_keys):
                        play_set(vk, False, "stop")
                    tap(h, "A", 220, 0)
                    log(wd, f"mission_failed a {elapsed:.0f}s: A (Continua) -> fase menu")
                    phase = "menu"
                    race_since = None
                    play_steer = None
                    play_next = 0.0
                    acted = True

            if acted:
                last_num = max(last_num, latest_num(wd))
    finally:
        stop_game(wd, h, p)
    log(wd, f"fine driver: {outcome} a {time.time() - t0:.0f}s")


if __name__ == "__main__":
    main()
