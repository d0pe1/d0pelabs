# Tools

| Name | Kind | What it does | Date |
| --- | --- | --- | --- |
| migrate_patch.sh | reusable | Writes a converted copy of a Rack 2 patch (.vcv or patch.json) whose FDAM / MINOTAUR / rackbridge modules now name the d0pe.labs plugin; never changes the original | 2026-12-20 |
| make_bundle.sh | reusable | Builds the release zips (Windows: Rack plugin + rackbridge.vst3 + INSTALL/README/CHANGELOG/LICENSE; Linux: Rack plugin + docs) for a GitHub release | 2026-12-21 |

Each module family has its own tools: fdam/tools, minotaur/tools, rackbridge/tools.
| frames_to_gif.py | reusable | Turns a numbered PNG sequence (rackbridge/tools/rack_patch_screenshots.ps1 -Frames N) into a looping GIF: crop, scale, one shared palette from several frames, no dither. Needs Pillow in a throwaway venv. 2026-12-22: the manuals' GIFs, 0.3-0.6 MB each | 2026-12-22 |
