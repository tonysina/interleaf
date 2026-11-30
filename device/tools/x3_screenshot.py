#!/usr/bin/env python3
"""Save the X3's current screen as a PNG over USB serial (reads the framebuffer; writes nothing to the device).
Usage: x3_screenshot.py OUT.png   (needs pyserial: uv run --with pyserial python device/tools/x3_screenshot.py OUT.png; uses sips)"""
import glob, re, subprocess, struct, sys, time
import serial
W, H = 792, 528  # panel size reported by the device's own support export
p = serial.Serial(); p.port = glob.glob("/dev/cu.usbmodem*")[0]; p.baudrate = 115200; p.timeout = 2
p.dtr = True; p.rts = False  # DTR high + RTS low = no reset (see serial_capture.py)
p.open(); time.sleep(0.3); p.reset_input_buffer(); p.write(b"CMD:SCREENSHOT\n")
buf = b""; t = time.time()
while not (m := re.search(rb"SCREENSHOT_START:(\d+)\n", buf)) and time.time() - t < 8: buf += p.read(256)
assert m, "no screenshot reply (device asleep or quick-locked?)"
n = int(m.group(1)); assert n == W * H // 8, f"unexpected framebuffer size {n}"
data = buf[m.end():]
while len(data) < n: data += p.read(n - len(data)) or sys.exit("short read")
fb = data[:n]
# 1 bpp, MSB first, 99 bytes per row; BMP rows are padded to 4 bytes and stored bottom-up.
pad = (-(W // 8)) % 4; rows = [fb[y * (W // 8):(y + 1) * (W // 8)] + b"\0" * pad for y in range(H)]
body = b"".join(reversed(rows))
hdr = b"BM" + struct.pack("<IHHI", 62 + len(body), 0, 0, 62) + struct.pack("<IiiHHIIiiII", 40, W, H, 1, 1, 0, len(body), 2835, 2835, 2, 2) + b"\0\0\0\0\xff\xff\xff\0"
bmp = sys.argv[1] + ".bmp"; open(bmp, "wb").write(hdr + body)
subprocess.run(["sips", "-r", "90", "-s", "format", "png", bmp, "--out", sys.argv[1]], check=True, capture_output=True)  # shortcut: portrait rotation assumed 90° clockwise; change if the image is upside down
print("saved", sys.argv[1])
