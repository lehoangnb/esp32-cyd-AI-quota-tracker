"""Capture the CYD TFT over USB serial (firmware "shot" command) and save PNGs.

    python tools/screenshot.py --port COM7 --out docs/images            # current screen
    python tools/screenshot.py --port COM7 --pages 0 1 2 3 --out docs/images
    python tools/screenshot.py --theme dark --prefix tft-dark --pages 0 1 2 3 --names overview claude codex weather --restore-theme auto

--theme switches the TFT theme in RAM only (the saved setting returns after a reboot).

Opens the port with DTR/RTS low so the board is not reset. Needs pyserial + Pillow.
"""
import argparse, os, time
import serial
from PIL import Image


def read_line(ser, prefix, timeout=5.0):
    end = time.time() + timeout
    while time.time() < end:
        line = ser.readline().decode("utf-8", "replace").strip()
        if line.startswith(prefix):
            return line
    raise TimeoutError(f"no '{prefix}' line from device")


def shot(ser):
    ser.reset_input_buffer()
    ser.write(b"shot\n")
    _, w, h, baud = read_line(ser, "AIQSHOT").split()
    w, h, baud = int(w), int(h), int(baud)
    ser.baudrate = baud
    need = w * h * 3
    data = bytearray()
    end = time.time() + 30
    while len(data) < need and time.time() < end:
        data += ser.read(need - len(data))
    time.sleep(0.2)
    ser.baudrate = 115200
    if len(data) < need:
        raise TimeoutError(f"got {len(data)}/{need} bytes")
    return Image.frombytes("RGB", (w, h), bytes(data))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="COM7")
    ap.add_argument("--out", default="docs/images")
    ap.add_argument("--prefix", default="tft")
    ap.add_argument("--pages", type=int, nargs="*", help="page indexes to show before each shot")
    ap.add_argument("--names", nargs="*", help="file name per page instead of its index")
    ap.add_argument("--theme", choices=["dark", "light", "auto"], help="TFT theme for the shots")
    ap.add_argument("--restore-theme", choices=["dark", "light", "auto"], help="theme to set afterwards")
    ap.add_argument("--settle", type=float, default=1.5, help="seconds to wait after a page switch")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    ser = serial.Serial()
    ser.port, ser.baudrate, ser.timeout = a.port, 115200, 0.5
    ser.dtr = ser.rts = False
    ser.open()
    try:
        if a.theme:
            ser.write(f"theme {a.theme}\n".encode())
            time.sleep(a.settle)
        for i, p in enumerate(a.pages if a.pages else [None]):
            if p is not None:
                ser.write(f"page {p}\n".encode())
                time.sleep(a.settle)
            img = shot(ser)
            tag = a.names[i] if a.names and i < len(a.names) else ("screen" if p is None else p)
            name = f"{a.prefix}-{tag}.png"
            img.save(os.path.join(a.out, name))
            print("saved", os.path.join(a.out, name))
        if a.restore_theme:
            ser.write(f"theme {a.restore_theme}\n".encode())
        if a.pages:
            ser.write(f"page {a.pages[0]}\n".encode())
    finally:
        ser.close()


if __name__ == "__main__":
    main()
