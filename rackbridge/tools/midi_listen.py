"""Log every message on a Windows MIDI input (WinMM) for a while, next to whatever else listens.

loopMIDI ports allow several readers, so this can watch what Rack's CV-MIDI sends into a
loopMIDI port while Live records from the same port. Opens nothing that can disappear.

    py -3 -I tools/midi_listen.py --port MidiMixShim --seconds 8 --log <file.tsv>

Log columns: seconds since start, status, data1, data2 (decimal).
"""
import argparse
import ctypes
import sys
import time
from ctypes import wintypes

winmm = ctypes.WinDLL("winmm")


class MIDIINCAPSW(ctypes.Structure):
    _fields_ = [("wMid", wintypes.WORD), ("wPid", wintypes.WORD), ("vDriverVersion", wintypes.UINT),
                ("szPname", wintypes.WCHAR * 32), ("dwSupport", wintypes.DWORD)]


CB = ctypes.WINFUNCTYPE(None, wintypes.HANDLE, wintypes.UINT, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_size_t)
MIM_DATA = 0x3C3
CALLBACK_FUNCTION = 0x30000


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", required=True, help="exact WinMM input name")
    ap.add_argument("--seconds", type=float, default=8.0)
    ap.add_argument("--log", required=True)
    a = ap.parse_args()

    idx = None
    for i in range(winmm.midiInGetNumDevs()):
        caps = MIDIINCAPSW()
        winmm.midiInGetDevCapsW(i, ctypes.byref(caps), ctypes.sizeof(caps))
        if caps.szPname == a.port:
            idx = i
    if idx is None:
        print("no MIDI input named %r" % a.port, file=sys.stderr)
        return 1

    t0 = time.perf_counter()
    rows = []

    def on_msg(h, msg, inst, p1, p2):
        if msg == MIM_DATA:
            rows.append((time.perf_counter() - t0, p1 & 0xFF, (p1 >> 8) & 0xFF, (p1 >> 16) & 0xFF))

    cb = CB(on_msg)
    h = wintypes.HANDLE()
    if winmm.midiInOpen(ctypes.byref(h), idx, cb, 0, CALLBACK_FUNCTION):
        print("cannot open %r" % a.port, file=sys.stderr)
        return 1
    winmm.midiInStart(h)
    time.sleep(a.seconds)
    winmm.midiInStop(h)
    winmm.midiInClose(h)
    with open(a.log, "w", encoding="ascii") as f:
        for r in rows:
            f.write("%.6f\t%d\t%d\t%d\n" % r)
    print("%d messages" % len(rows))
    return 0


if __name__ == "__main__":
    sys.exit(main())
