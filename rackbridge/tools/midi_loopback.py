"""Throwaway virtual MIDI loopback port for end-to-end tests (Windows, teVirtualMIDI).

Creates a port (default "rb-poly-test"), logs every message an app sends into it (e.g. Rack's
CV-MIDI) with a timestamp, and forwards it to apps that opened the port as an input (e.g. a
Live track recording). Touches no loopMIDI configuration; the port exists while this runs.

    py -3 -I tools/midi_loopback.py --seconds 120 --log <file.tsv>

Log columns: seconds since start, then the message bytes in hex.
"""
import argparse
import ctypes
import queue
import sys
import time
from ctypes import wintypes

PARSE_RX = 1
INSTANTIATE_BOTH = 12

CB = ctypes.WINFUNCTYPE(None, ctypes.c_void_p, ctypes.POINTER(ctypes.c_ubyte), wintypes.DWORD, ctypes.c_void_p)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--name", default="rb-poly-test")
    ap.add_argument("--seconds", type=float, default=120.0)
    ap.add_argument("--log", required=True)
    a = ap.parse_args()

    dll = ctypes.WinDLL("teVirtualMIDI64.dll")
    dll.virtualMIDICreatePortEx2.restype = ctypes.c_void_p
    dll.virtualMIDICreatePortEx2.argtypes = [wintypes.LPCWSTR, CB, ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD]
    dll.virtualMIDISendData.restype = wintypes.BOOL
    dll.virtualMIDISendData.argtypes = [ctypes.c_void_p, ctypes.c_char_p, wintypes.DWORD]
    dll.virtualMIDIClosePort.argtypes = [ctypes.c_void_p]

    t0 = time.perf_counter()
    q = queue.Queue()

    def on_data(port, data, length, ctx):
        if data and length:
            q.put((time.perf_counter() - t0, bytes(data[:length])))

    cb = CB(on_data)  # keep a reference for the port's lifetime
    port = dll.virtualMIDICreatePortEx2(a.name, cb, None, 512, PARSE_RX | INSTANTIATE_BOTH)
    if not port:
        print("cannot create port (error %d)" % ctypes.get_last_error(), file=sys.stderr)
        return 1
    print("port '%s' open for %.0f s; logging to %s" % (a.name, a.seconds, a.log), flush=True)
    n = 0
    with open(a.log, "w", encoding="ascii") as log:
        end = t0 + a.seconds
        while time.perf_counter() < end:
            try:
                t, msg = q.get(timeout=0.05)
            except queue.Empty:
                continue
            dll.virtualMIDISendData(port, msg, len(msg))
            log.write("%.6f\t%s\n" % (t, msg.hex()))
            log.flush()
            n += 1
    dll.virtualMIDIClosePort(port)
    print("closed after %d messages" % n, flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
