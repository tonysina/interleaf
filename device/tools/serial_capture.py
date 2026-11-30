#!/usr/bin/env python3
"""Log the X3's USB serial to a file across sleep/wake, without resetting the device.

Usage: serial_capture.py LOGFILE [PORT_GLOB]   (needs pyserial: uv run --with pyserial python device/tools/serial_capture.py ...)
The C3's built-in USB serial disappears in deep sleep and comes back on wake. Each reopen keeps
DTR high and RTS low: RTS high with DTR low is the C3 USB reset signal (pyserial would otherwise
lower DTR while RTS is still high on open).
"""
import glob, sys, time
import serial

log_path = sys.argv[1]
port_glob = sys.argv[2] if len(sys.argv) > 2 else "/dev/cu.usbmodem*"

def stamp():
    return time.strftime("%H:%M:%S") + f".{int(time.time() * 1000) % 1000:03d}"

with open(log_path, "a", buffering=1) as log:
    log.write(f"{stamp()} === capture start ===\n")
    while True:
        ports = glob.glob(port_glob)
        if not ports:
            time.sleep(0.2)
            continue
        port = serial.Serial()
        port.port, port.baudrate, port.timeout = ports[0], 115200, 0.5
        port.dtr = True   # DTR high + RTS low = no reset (RTS high with DTR low resets the C3)
        port.rts = False
        try:
            port.open()
        except (serial.SerialException, OSError):
            time.sleep(0.2)
            continue
        log.write(f"{stamp()} === port {ports[0]} open ===\n")
        try:
            while True:
                line = port.readline()
                if line:
                    log.write(f"{stamp()} {line.decode('utf-8', 'replace').rstrip()}\n")
        except (serial.SerialException, OSError):
            log.write(f"{stamp()} === port gone (sleep?) ===\n")
        finally:
            try:
                port.close()
            except Exception:
                pass
