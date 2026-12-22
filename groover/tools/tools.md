# Tools

| Tool | Reusable | Description | Date |
|---|---|---|---|
| analyze_grooves.cpp | yes | Parses *.agr grooves and prints swing/profile measurements as tab-separated lines | 2026-12-22 |
| make_presets.cpp | yes | Writes presets/GROOVER: one data-only preset per factory swing in groover/factory.hpp (14 files), in Groover::dataToJson's format. `g++ -std=c++17 -O2 -Igroover/dsp/include groover/tools/make_presets.cpp -o <scratch>/make_presets && <scratch>/make_presets presets/GROOVER` from the repo root | 2026-12-22 |
