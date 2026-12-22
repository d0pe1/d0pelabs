# Review: GitHub issue 9 - add RACKTRAVOX to issue forms and manual links

Reviewer: a6. Scope: final state of the three YAML files in .github/ISSUE_TEMPLATE against the issue and artifacts/manifest.json (goals g1-g6). Project files were not modified by this review.
## Worktree state

cmd: git status --porcelain -> only three modified project files:

    M .github/ISSUE_TEMPLATE/bug_report.yml
    M .github/ISSUE_TEMPLATE/config.yml
    M .github/ISSUE_TEMPLATE/idea.yml
    ?? artifacts/

cmd: git diff --stat -> 3 files changed, 5 insertions(+), 0 deletions. The untracked artifacts/ directory is the harness hand-off folder (manifest, check script, pylibs, this review), not a project change. Nothing else in the worktree was changed.

## Diff check (exactly the three specified additions, nothing else)

- bug_report.yml: one line inserted, eight-space-indented "- RACKTRAVOX", directly after "- MINOTAUR" and before "- SEND" in the module dropdown (now line 19).
- idea.yml: one line inserted, eight-space-indented "- RACKTRAVOX", directly after "- MINOTAUR" and before "- SEND / RECV / VOICE / DAW plug-ins (rackbridge)" in the module dropdown (now line 13).
- config.yml: three lines inserted between the MINOTAUR manual about line (11) and the rackbridge manual entry (15), in the existing three-field format:

      - name: RACKTRAVOX manual
        url: https://github.com/d0pe1/d0pelabs/blob/main/racktravox/README.md
        about: Ten-band vocoder and filter bank.

  Placement after MINOTAUR matches plugin.json module order (FDAM, MINOTAUR, RACKTRAVOX, ...), consistent with decided assumptions x1/x2 in the manifest.

No other lines were added, removed, or reformatted in any of the three files.

## Formatting match

- Dropdown entries: identical 8-space-indented dash style to FDAM/MINOTAUR/SEND and all other neighbouring options in both files.
- config.yml entry: identical 2-space dash indent and 4-space field indent to all four pre-existing contact_links entries; about is one short sentence, opening with the plugin.json:48 description lead-in (Ten-band vocoder and filter bank), matching the one-sentence style of the neighbouring entries.

## YAML validity and behaviour proxies

cmd: PYTHONPATH set to the artifacts/pylibs folder, then python -c with yaml.safe_load on all three files -> exit code 0, PyYAML 6.0.5: all three files parse OK. Parsed structure confirms: bug_report module options now include RACKTRAVOX at index 2 (multiple: true, validations.required: true preserved); idea module options include RACKTRAVOX at index 2 (multiple: true preserved); config.yml contact_links has 5 entries including the RACKTRAVOX manual entry.

cmd: PYTHONPATH set to the artifacts/pylibs folder, then python artifacts/check_issue9.py -> exit code 0, PASS: all issue 9 checks passed.

## URL cross-check

config.yml:13 url https://github.com/d0pe1/d0pelabs/blob/main/racktravox/README.md matches plugin.json:54, the manualUrl of the RACKTRAVOX module entry (plugin.json:45-55), character-for-character (verified programmatically in the parse check above). The target file racktravox/README.md exists in the worktree (checked by check_issue9.py).

## Not run - left for the human

The live GitHub UI verification in g4 was NOT run: no GitHub session, browser, or network submission exists in this environment. Submitting a report with RACKTRAVOX alone selected, and opening the manual link from New issue, must be confirmed by a human after these files reach GitHub. The worktree-verifiable proxies (option present, multiple: true, required: true, link target file exists, url matches plugin.json) all pass, and every property determining the UI behaviour is covered by them, but this is a proxy, not the live check itself.

## Findings

None. The diff is exactly the three RACKTRAVOX additions specified by a2/a3/a4, formatting matches the neighbouring entries exactly, all three files parse as YAML, the config.yml url matches plugin.json:54, and no other project file was changed.

verdict: pass
