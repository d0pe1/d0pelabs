# SUBMARINICON · listening and development kit

Open [SUBMARINICON.html](SUBMARINICON.html) directly in a modern desktop browser and click Play. Set R3 chord to Sus 9. Try Logic → One. Switch Auto off, tap Throw and pull the dry stab down. Move Decay and Env scan to change the shape of the next chord.

Listen to [Pressure Return](Pressure_Return_132.wav) for a 132 BPM dub arrangement. [The five passes](SUBMARINICON_145.wav) compare the same 145 BPM phrase with one synthesis change at a time. The arranged mix is about 6 LU louder.

Read [the implementation spec](SUBMARINICON_Architecture_and_Implementation.md) for the architecture and targets. Part IV documents which controls run in this study. No Rack plugin binary is included.

## Reproduce

Run from the root of this unzipped kit. These commands recreate local outputs in place. Node uses only built-ins. The HTML works without installing anything.

    node test.js
    node render.js
    node pressure.js
    python3 build.py
    g++ -std=c++17 -O2 -Wall -Wextra -pedantic verify.cpp -o verify
    ./verify events.csv

- engine.js contains the audio, clock, tuning and rhythm logic.
- panel.html is the page template. build.py inlines the engine.
- render.js creates the comparison and events.csv. Each row describes one master tick.
- pressure.js arranges the instrument with synthesized percussion and a separate percussion ambience.
- test.js exercises the DSP, buffer boundaries, pitch and echo isolation.
- submarinicon.hpp and verify.cpp are the native control core and its headless test. The browser and audio files use the JS implementation.
- SHA256SUMS lists the original kit contents. Floating point render bytes may vary with the runtime.
