# MAMA64 ledger

Where the design (DESIGN.md) leaves a hardware behaviour open (U) or proposes a starting value,
this records what the module does instead and why. Nothing here was measured on a Mother-32;
every row is a policy that a bench measurement may replace.

| Topic | DESIGN.md | MAMA64 does | Status |
| --- | --- | --- | --- |
| Classic HP bass return | §3, U | HP tap + HP RET x resonance x LP tap; Clean HP is the ladder's (1 - LP1)^4 tap | provisional, by ear |
| VCO MOD pitch depth | §4.1, U | up to 2 octaves at full amount (EG branch unipolar, LFO bipolar) | provisional |
| Through-zero FM | §9.1 | negative frequency clamped to 0 (Reference) | as specified |
| Contour | §9.1 | 1 - exp(-ln 1000 / (Fs T)) per segment, snap after T; release during attack decays from there | as specified |
| Accent | §9.1 | one 42 ms decaying control, separate depths to VCF and VCA | as specified |
| Ladder | §9.1 | FDAM's ladder, 2x, drive default 0.14, k = 4.2 x RES; a 1e-5 excitation above RES 0.9 so it can start to self-oscillate | as specified |
| Clock pulse width | §4.2, U | clock out and CLK/2, CLK/4: high for half a clock period | provisional |
| STEP 1 pulse | §4.2, U | high for half a step | provisional |
| STEP, END outs | §10 | 10 V, 1 ms | Rack convention |
| Random (ASSIGN 8) | §4.2, U | new value per visit from its own seed (never the notes' or the order's) | as specified |
| Triangle (ASSIGN 7) | §4.2, U | up over one traversal, down over the next (a traversal: L visits; pendulum: its folded period) | provisional |
| ASSIGN 10-16 | §4.2 | 0 V: they come from MIDI and the module has no MIDI input yet | open |
| Single advance ratchets | §8.2 | median of the last three periods; unsent hits cancelled by an early edge | as specified |
| PPQN timeout | §8.2 | 2.5 estimated pulse intervals; gates close, WAIT lights | as specified |
| RESET duplicate clock | §8.2 | clock edges within 1 ms after RESET are ignored | as specified |
| Ties with ratchets | §8.3 | only the last hit ties forward | provisional (as the design) |
| Accent on ratchets | §8.3 | once per visit, on the first hit | as specified |
| Swing extremes | §8.1 | share limited to 5-95 % | as specified |
| Condition A:B | §7.1 | on the master loop count k / L | design choice |
| Probability | §8.2 | hash of (seed, visit), its own stream | as specified |
| Lane settings | §7.1, §10 | panel parameters (the brief: "lane lengths as stable parameters") applied to the playing pattern; donors are read raw | design choice |
| Locks | §8.3 | eight per step; cutoff in octaves, filter mode discrete, the rest as the knob position; 3 ms smoothing | as specified |
| PRINT edges | §7.2 | fresh attack and no wrap tie by default; pickup and wrap tie in the menu | as specified |
| Gate voltage | §10 | 5 V; 10 V from the menu | as specified |
| MIDI (notes, transpose, clock, program change) | §5.3 | not in this module | open |
| Pattern write protect, auto save, restore | §5.1 | patterns live in the patch; STORE + one UNDO | simplified |
