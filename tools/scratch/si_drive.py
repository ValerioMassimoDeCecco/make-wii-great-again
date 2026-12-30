"""Scratch helper: drive the recompiled game via WM_KEYDOWN/WM_KEYUP (no WII_INPUT_SCRIPT).

Usage:
  python si_drive.py tap <vk> [hold_ms] [gap_ms]
  python si_drive.py taps <vk> <count> [hold_ms] [gap_ms]
  python si_drive.py sheet <shot_dir> [from_sec] [cols]
  python si_drive.py waitshot <shot_dir> [timeout_s]   # wait for a new frame_*.bmp
"""
import ctypes
import pathlib
import sys
import time

user32 = ctypes.windll.user32
user32.FindWindowW.restype = ctypes.c_void_p
user32.PostMessageW.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_size_t, ctypes.c_long]
WM_KEYDOWN, WM_KEYUP = 0x0100, 0x0101
MAPVK_VK_TO_VSC = 0

VK = {
    "A": 0x0D,      # Wiimote A
    "B": 0x08,      # Wiimote B
    "PLUS": 0x50,   # 'P'
    "MINUS": 0x09,  # VK_TAB
    "HOME": 0x1B,   # VK_ESCAPE
    "UP": 0x26,
    "DOWN": 0x28,
    "LEFT": 0x25,
    "RIGHT": 0x27,
    "1": 0x31,
    "2": 0x32,
}


def hwnd():
    h = user32.FindWindowW("WiiNativeGameWindow", None)
    if not h:
        raise SystemExit("window WiiNativeGameWindow not found (process not running?)")
    return h


def post(h, msg, vk):
    sc = user32.MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)
    lparam = 1 | (sc << 16)
    if msg == WM_KEYUP:
        lparam |= (1 << 30) | (1 << 31)
    else:
        lparam |= (1 << 30)
    if not user32.PostMessageW(h, msg, vk, lparam):
        raise SystemExit(f"PostMessage failed msg={msg:#x} vk={vk:#x}")


def tap(vk, hold_ms=220, gap_ms=0):
    h = hwnd()
    post(h, WM_KEYDOWN, vk)
    time.sleep(hold_ms / 1000.0)
    post(h, WM_KEYUP, vk)
    if gap_ms:
        time.sleep(gap_ms / 1000.0)


def latest_shot(d):
    shots = sorted(pathlib.Path(d).glob("frame_*.bmp"), key=lambda p: int(p.stem.split("_")[1]))
    return shots[-1] if shots else None


def main():
    cmd = sys.argv[1]
    if cmd in ("tap", "taps"):
        vk = VK.get(sys.argv[2].upper(), None)
        if vk is None:
            vk = int(sys.argv[2], 0)
        hold = int(sys.argv[3]) if len(sys.argv) > 3 and cmd == "tap" else (int(sys.argv[4]) if len(sys.argv) > 4 else 220)
        if cmd == "tap":
            gap = int(sys.argv[4]) if len(sys.argv) > 4 else 0
            tap(vk, hold, gap)
            print(f"tapped vk={vk:#x} hold={hold}ms")
        else:
            count = int(sys.argv[3])
            gap = int(sys.argv[5]) if len(sys.argv) > 5 else 200
            h = hwnd()
            for i in range(count):
                post(h, WM_KEYDOWN, vk)
                time.sleep(hold / 1000.0)
                post(h, WM_KEYUP, vk)
                print(f"tap {i + 1}/{count} vk={vk:#x} hold={hold}ms t={time.strftime('%H:%M:%S')}", flush=True)
                if gap:
                    time.sleep(gap / 1000.0)
    elif cmd == "sheet":
        from PIL import Image, ImageDraw
        d = pathlib.Path(sys.argv[2])
        frm = int(sys.argv[3]) if len(sys.argv) > 3 else 0
        cols = int(sys.argv[4]) if len(sys.argv) > 4 else 4
        shots = [s for s in sorted(d.glob("frame_*.bmp"), key=lambda p: int(p.stem.split("_")[1]))
                 if int(s.stem.split("_")[1]) >= frm]
        tw, th = 476, 260
        rows = (len(shots) + cols - 1) // cols
        sheet = Image.new("RGB", (cols * tw, rows * (th + 18)), (30, 30, 30))
        dr = ImageDraw.Draw(sheet)
        for i, s in enumerate(shots):
            im = Image.open(s).convert("RGB").resize((tw, th), Image.BILINEAR)
            x, y = (i % cols) * tw, (i // cols) * (th + 18)
            sheet.paste(im, (x, y + 18))
            dr.text((x + 4, y + 2), s.stem, fill=(255, 255, 0))
        out = d / f"adaptive_{frm}.png"
        sheet.save(out)
        print("saved", out, sheet.size, "count", len(shots))
    elif cmd == "waitshot":
        d = pathlib.Path(sys.argv[2])
        timeout = float(sys.argv[3]) if len(sys.argv) > 3 else 8.0
        prev = latest_shot(d)
        prev_name = prev.name if prev else None
        t0 = time.time()
        while time.time() - t0 < timeout:
            cur = latest_shot(d)
            if cur and cur.name != prev_name:
                # wait until file size stabilizes
                time.sleep(0.4)
                print("new shot", cur.name)
                return
            time.sleep(0.2)
        print("no new shot within", timeout, "s; latest", (latest_shot(d).name if latest_shot(d) else None))


if __name__ == "__main__":
    main()
