# Installing d0pe.labs

d0pe.labs has two parts:

| Part | What it is | Platforms |
| --- | --- | --- |
| **VCV Rack plugin** `d0pelabs` | The modules FDAM, MINOTAUR, SEND, RECV, LINK, CLOCKS and VOICE | Windows, Linux (macOS: not built yet) |
| **DAW plug-ins** `rackbridge.vst3` | rackbridge Receive, Send, MIDI and I/O, the DAW side of SEND, RECV and VOICE | Windows |

FDAM, MINOTAUR, LINK and CLOCKS need only the Rack plugin. The DAW plug-ins are needed only
to move audio or MIDI between Rack and a DAW on the same computer (SEND, RECV, VOICE).

## 1. The Rack plugin

**Easiest: from the VCV Library.** Open https://library.vcvrack.com/d0pelabs, log in and
click **Add** on the modules you want. In Rack, log in with the same account (Library
menu); Rack then downloads the plugin and keeps it up to date.

**By hand, from the release download:**

1. Download the `.vcvplugin` for your system from the
   [latest release](https://github.com/d0pe1/d0pelabs/releases/latest):
   `d0pelabs-<version>-win-x64.vcvplugin` or `d0pelabs-<version>-lin-x64.vcvplugin`.
   The Windows bundle zip contains it too.
2. In Rack: **Help > Open user folder**. Put the file into the `plugins-win-x64` (or
   `plugins-lin-x64`) folder there. Don't unpack it: Rack does that itself.
3. Restart Rack. The modules are in the module browser under the brand **d0pe.labs**.

A hand-installed copy and a Library subscription are the same plugin; the Library simply
replaces it with newer versions.

## 2. The DAW plug-ins (Windows)

1. Download `d0pelabs-<version>-windows.zip` from the
   [latest release](https://github.com/d0pe1/d0pelabs/releases/latest) and unpack it.
2. Close your DAW. Copy the whole **`rackbridge.vst3`** folder into
   `C:\Program Files\Common Files\VST3\` (Windows asks for administrator rights).
3. Start the DAW and rescan plug-ins. In Ableton Live: **Settings > Plug-Ins**, switch on
   **Use VST3 Plug-In System Folders**, then **Rescan**.
4. You now have **rackbridge Receive** and **rackbridge Send** (audio effects) and
   **rackbridge MIDI** and **rackbridge I/O** (instruments).

To update, close the DAW and replace the folder.

## 3. First connection: Rack into the DAW

1. In Rack: add **SEND** and patch your mix into inputs 1 and 2. Its OK light turns on.
2. In the DAW: put **rackbridge Receive** on an audio track (Bus 1, Pair 1/2).
3. Play. Receive's **Status** shows `ok`.

The other directions (the DAW into Rack, MIDI into Rack, Ableton Link clock) are recipes in
the [rackbridge manual](rackbridge/docs/MANUAL.md#recipes).

## Coming from the old separate plugins?

FDAM, MINOTAUR and rackbridge used to be three plugins. They are now modules of this one
(the VCV Library lists one plugin per brand). Remove the old ones from `plugins-*`, or they
show up twice in the module browser. A patch saved with them names the old plugin:
`tools/migrate_patch.sh` writes a converted copy (it never changes the original). The
rackbridge DAW plug-ins work with these modules; since 2.1.1 they have their own window,
so replace `rackbridge.vst3` with the one from the latest release.

## Stuck?

[Open an issue](https://github.com/d0pe1/d0pelabs/issues/new/choose) ("Question or help"),
no question is too small.

## Manuals

- FDAM: [fdam/docs/MANUAL.md](fdam/docs/MANUAL.md)
- MINOTAUR: [minotaur/README.md](minotaur/README.md)
- SEND, RECV, LINK, CLOCKS, VOICE and the DAW plug-ins:
  [rackbridge/docs/MANUAL.md](rackbridge/docs/MANUAL.md)
