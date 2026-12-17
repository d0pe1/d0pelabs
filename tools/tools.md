# Tools

| Tool | Kind | What it does / measured | Added |
| --- | --- | --- | --- |
| `tools/rbprobe.cpp` (`build/rbprobe.exe`) | reusable | The other process in rackbridge tests, paced in real time with a high-res waitable timer. `send <bus>`: 997 Hz sine on ch 1, a click every 0.5 s on ch 2. `recv <bus>`: stats every second, then THD+N (100 ms windows), pitch/wobble, latency, underruns (`--json` for one line). `loop <out> <in>`: both at once, plus round-trip latency from the click. `stat <bus>`: who is on a stream. Build: `g++ -std=c++17 -O2 -Icore/include tools/rbprobe.cpp -o build/rbprobe.exe -static -ladvapi32 -lwinmm`. Measured 2026-12-17, two processes, 256→128 blocks: locked, 6.8 ms, 0 underruns, THD+N median −97 dB / worst −84.5 dB | 2026-12-17 |
