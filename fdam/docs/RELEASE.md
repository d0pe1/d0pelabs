# Releasing FDAM to the VCV Library

Status 2026-12-19. The VCV Library builds open-source plugins from their public
source for Windows, macOS (x64 and arm64) and Linux; a release is a request on
github.com/VCVRack/library naming the plugin and the commit.

## Decisions for Nico

- [x] **Public repository.** github.com/d0pe1/FDAM, public since 2026-12-19,
      tag v2.0.0, a GitHub release with the Windows build, issues with bug and
      idea forms.
- [x] **Guidelines.** No other company's trademark in the plugin's name, slug,
      description, tags, presets or menu text; the docs name the inspiration with a
      non-affiliation note.
- [ ] **Library submission.** Open an issue on github.com/VCVRack/library titled
      `FDAM`, giving the source URL and the commit of v2.0.0. The Library team
      builds every platform from that commit; later versions are announced in
      the same issue with a new version and commit.
- [x] **Name and slug.** Decided 2026-12-19: keep FDAM. Moog and DFAM stay out of
      plugin.json (name, description, tags) and preset names; the manual and README name
      the inspiration with a non-affiliation note.
- [x] **Brand / author fields** filled: brand FDAM, author "Nico (d0pe1)", contact via
      authorUrl (GitHub profile, no email), plugin/source/manual/changelog URLs on
      github.com/d0pe1/FDAM (branch `main`). They resolve once the repo is public.

## Engineering checklist

- [x] GPL-3.0-or-later, LICENSE shipped in the plugin folder
- [x] Panel text drawn at runtime, no fonts or images of others
- [x] Factory presets (`presets/FDAM`, from `tools/make_presets.py`)
- [x] DSP tests headless (137 checks), anti-aliasing measured, -Wall -Wextra clean
- [x] UTF-8 paths for wavetables (`_wfopen` on Windows, plain `fopen` elsewhere)
- [ ] **Build on macOS and Linux.** Only Windows (MinGW) is built here. The plugin
      code is standard C++17 and the Rack API, warning-free with -Wall -Wextra, and no
      longer uses `std::filesystem` (macOS targets older than 10.15 lack it; Windows
      opens UTF-8 paths via `_wfopen`). Serum detection uses `HOME/Documents/Xfer` on
      macOS. The Library's build is the real check.
- [x] **Sample rates.** Tested at 44.1, 48, 96 and 192 kHz: exact pitch, finite and
      bounded with every feature on. Anti-aliasing now targets an internal rate, so
      192 kHz sessions no longer pay 4x (it cost 15.5 % of a core per voice).
- [ ] **CPU** under Rack's own meter with several FDAMs (headless: 1.8 % of a
      core per voice at 2x).
- [ ] **Panel polish**: the layout is functional; a designed SVG (section lines,
      a logo) would help the Library screenshot.
- [x] **Manual**: `docs/MANUAL.md` (for players), README (technical), CHANGELOG.md.
- [x] **Package**: `make dist` builds `FDAM-<version>-<platform>.vcvplugin` with
      plugin, manifest, LICENSE, panel and the 7 presets.
- [x] **Version**: `2.0.0` (Rack 2 plugins are numbered 2.x.y); bump for every
      Library update.

## The rackbridge side (if released together)

rackbridge (LINK, CLOCKS, SEND, RECV, VOICE) has its own list: a public repo,
the "LINK" name next to Ableton's trademark, and leaving the timing-probe VST3
out of releases.
