# MDMM: Machinedrum & Monomachine plug-ins

MDMM is based on [gearmulator-md-mm](https://github.com/joelanders/gearmulator-md-mm)
by **joelanders**, which emulates the Elektron Machinedrum and Monomachine and is itself based
on [Gearmulator](https://github.com/dsp56300/gearmulator) by The Usual Suspects. The emulation
is their work. MDMM adds a **pattern editor**, a **mixer**, **your own samples in the Machinedrum**, **drawn panels,
light and dark**, an **output for each track**, a **startup memory**, a **kit library**, **patterns you drag out as MIDI**, **knobs you can
automate**, the **CLAP** format and **lower CPU use**.

There are two plug-ins: **MDMM Machinedrum** and **MDMM Monomachine**.

Each one has a **light** and a **dark** panel. Switch between them with a right-click, **Panel**.

### Machinedrum

![Machinedrum, light panel](doc/mdmm-metcha/machinedrum.jpg)

![Machinedrum, dark panel](doc/mdmm-metcha/machinedrum-dark.jpg)

### Monomachine

![Monomachine, light panel](doc/mdmm-metcha/monomachine.jpg)

![Monomachine, dark panel](doc/mdmm-metcha/monomachine-dark.jpg)

### Pattern editor

![Pattern editor of the Machinedrum](doc/mdmm-metcha/pattern-machinedrum.png)

⬇️ **[Download for Windows](https://github.com/inforlk/MDMM/releases/latest)**

📖 **Original project:** [README](README.gearmulator-md-mm.md) · [Downloads](https://github.com/joelanders/gearmulator-md-mm/releases)

> **No firmware is included.** It is under Elektron's copyright. This emulator is for people who
> own the original hardware. Please do not ask for firmware here or in the original project.

## What MDMM changes

Based on gearmulator-md-mm `2d661110`. Changes made in December 2026. Everything
works on both machines, except where it says otherwise.

**New in this version:**

- Load your own samples into the Machinedrum's ROM machines, and see and hear what is in each slot.
- Save one pattern with its kit, or everything the machine holds, and load it in any project.
- Choose whether the DAW's Play also starts the machine's pattern.
- Scales in the Monomachine's piano roll, which also shows more notes at once.
- Import a `.syx` file into the Monomachine without opening its receive screen first.
- Clearer settings, with smaller text.
- The track outputs, which did not work in 1.0.5, now do.
- Importing a `.syx` file no longer overloads the CPU.

**All the changes:**

| Change | What it does |
|---|---|
| Pattern editor | Trigs, notes, locks, accent, slide, swing and the kit of every track in one view. |
| Light and dark panels | Two drawn panels for each machine, with menus and settings to match. |
| Mixer | Level, pan, delay, reverb (Machinedrum), mute and solo of every track in one view, with a level meter for each track and for the main outputs. It has its own button on the panel. |
| Track Outputs | A stereo output for each track, next to the original outputs. Off by default. |
| Knob values | The name and value of a knob while you turn it. |
| Start from the OS file | Works with the `.syx` of the OS where there is no 8 MB dump. |
| Startup memory | New plug-in instances can start with your own kits, patterns, songs and globals instead of the factory memory. Also in the standalone app. |
| Kit library | Save kits under a name and load them in any project. |
| Pattern & Kit | Save a single pattern with the kit it plays with, and load it into another project. |
| Kits, Patterns & Songs | Save everything the machine holds under a name and bring it back in any project. |
| `.syx` import | Choose a file and it goes in. The Monomachine opens and closes its receive screen by itself and says how much it took. |
| Patterns as MIDI | Drag the current pattern out of the plug-in as a MIDI file. |
| Automatable knobs | Turn a knob on the panel and your DAW sees it move, under its real name, such as "BD Decay". |
| More on the display | Move the level and the tempo with the mouse. Double-click a control for its default value. |
| Knobs back to default | Double-click a panel knob, A to H or LEVEL. |
| Computer keys | The arrows, Enter and Escape work the panel. Hold an arrow to keep moving, as with the mouse. |
| Pattern editor sliders | They move sideways or up and down, with Ctrl for precise movement. |
| MIDI channel check | If the machine's own MIDI channel is off, mute, solo and the sound sliders of the pattern editor and the mixer offer to turn it on. |
| Tempo Sync | Choose Internal or External (DAW) in the right-click menu. |
| Samples (Machinedrum) | Drop WAV, AIFF or FLAC files on the machine's 48 ROM slots, name them, listen and send them. |
| Start With DAW | Choose in the right-click menu whether the DAW's Play also starts the machine's pattern. |
| Machinedrum LFO window | It takes the mouse on every track. |
| Saving without a gap | The sound no longer stops while the DAW saves the project. |
| Smaller CPU peaks | Shorter pauses on the first notes, and the machine's start is spread over several audio blocks. |
| Play while it starts | Press Play while the machine is still starting and it plays as soon as it is ready. |
| CLAP | Built next to the VST3 and the standalone app. |
| Less CPU | Faster emulation of both processors, and cheaper resampling when the DAW does not run at 44.1 kHz. |
| Smaller menus | The right-click menu and the settings window take less room. |
| Windows build fix | Turns ASIO off when the downloaded ASIO SDK is one that JUCE cannot compile, instead of failing the build. |

## How to use it

**Pattern editor.** Open it with the **PATTERN** key on the panel or from the menu. The tabs **Panel**,
**Pattern** and **Mixer**, and **Samples** on the Machinedrum, switch between the views.

| Mouse | What it does |
|---|---|
| Click an empty step, or drag | Puts trigs. |
| Right-click a trig, or drag | Removes them. |
| Shift + drag, or Ctrl + click | Selects trigs. |
| Alt + drag | Copies the selected trigs. |
| Drag over the lock bars | Draws parameter locks. A right-click or a double click clears one. |
| Notes lane (Monomachine) | Click puts or moves a note, right-click removes it, the wheel scrolls. |
| **Scale** (Monomachine) | Marks the notes of a scale. **Lock to scale** keeps the notes you place or drag in it. |
| **Octave**, **Semitone**, **Fit to scale** | Move the selected notes, or all of the track's, and take those outside to the scale. |
| Double click a slider | The parameter's default value. |

**Copy**, **Paste**, **Clear** and the arrows work on the selected trigs, on the track or on the whole
pattern. **Kit** and **Trigs** choose whether the sliders on the right set the kit or lock the selected
trigs. The letters and numbers at the top choose the pattern, **1-32** and **33-64** the steps you see, and
**Follow** turns the page with the machine. Ctrl + Z undoes and Ctrl + Shift + Z does it again.

![Pattern editor of the Monomachine](doc/mdmm-metcha/pattern-monomachine.png)

**Knob values.** While you turn a knob, its parameter and value show over it, and go away a second later.

![Value over a knob](doc/mdmm-metcha/knob-value.jpg)

**Mixer.** The **MIXER** key is on the panel, beside POWER, and also in the menu. Drag the
faders and the bars; Ctrl gives precise movement and a double click the default value. It changes the
sounds of the current kit, so save the kit to keep them. The meters show each track after its level and
volume; the tails of delay and reverb only show in **MAIN**. Mute and solo are the same ones as in the
**Pattern** view.

![Mixer of the Monomachine, with its level meters](doc/mdmm-metcha/mixer.png)

The other options are in the menu: right-click an empty part of the panel to open it.

**Dark or light panel.** Choose it in **Panel**.

**Track outputs.** In **Track Outputs**, choose **One Stereo Output per Track** and load the plug-in again. Each
track comes out after its effects, level and pan, as well as in the original outputs. Leave the setting on
to open projects that use these outputs. With all of them on, the plug-in uses more CPU.

**Startup memory.** In **New Instances Start With**, choose **Save This Machine's Memory As...**
to save the memory of this instance under a name. New instances start with the memory you select
there, or with **Factory Memory**, which is the default. Projects saved in your DAW are not
affected: they always load their own memory.

**Kit library.** In **Kits**, choose **Save This Kit As...**. Saved kits appear in the same menu.
Loading one replaces the current kit slot, and **Undo Last Kit Load** brings the old one back.
Kits do not carry samples or DigiPRO user waves. This needs Machinedrum OS 1.63 or Monomachine
OS 1.32b.

**A pattern with its kit.** In **Pattern & Kit**, save the pattern the machine is on, with its kit, under a name.
Loading one replaces the current pattern and the current kit slot, and leaves the other patterns as they are. A pattern
that uses the same kit slot changes its sound too. **Undo Last Pattern Load** brings both back.

**Kits, patterns and songs.** In **Kits, Patterns & Songs**, choose **Save All As...** to save everything the machine
holds under a name: kits, patterns, songs, settings and samples. Click a name to bring it back, in any project. It
replaces what is in the machine, so the plug-in asks first.

**Patterns as MIDI.** Open the **Pattern** view and drag the **MIDI** button to your DAW or to a
folder. It exports the tracks that are not muted, or only the selected trigs. Parameter locks and
slides are not exported. Machinedrum tracks 1 to 16 use notes 36 to 51, the ones the plug-in plays
its tracks with. Version 1.0.0 used other notes, so drag clips made with it again.

**The mouse.** Drag a knob, a control on the display or a slider of the pattern editor:

| Mouse | What it does |
|---|---|
| Ctrl + drag | Precise movement. |
| Ctrl + wheel | One step at a time. |
| Shift + drag in the TEMPO window | 0.1 bpm steps. |
| Double click on a knob or on the display | The control's default value: what the machine itself starts it with. |

**The keyboard.** The arrow keys, Enter (ENTER/YES) and Escape (EXIT/NO) work the panel while the
plug-in window has the focus, and your DAW does not get them then. Switch them off in **Settings >
Computer Keyboard**.

**Mute, solo and sliders of the pattern editor and the mixer.** They reach the machine over its own MIDI channel. If
it is off, the plug-in asks whether to turn it on. Answer **Yes**, wait a few seconds and click mute or
solo again. It changes the base channel in the machine's current global settings, and nothing else.

**Tempo sync.** In **Tempo Sync**, **External (DAW)** makes the machine follow your DAW's tempo
while it plays. Back on **Internal**, it stays at the DAW's last tempo.

**Samples** (Machinedrum). Press SAMPLES on the panel. Click a ROM slot to see its wave, and **Listen** to hear it.
Drop files on a slot or click the box to choose them, and press **Send to machine**. They become mono, 16 bit and at
most 44.1 kHz. Then put that ROM machine on a track. The samples stay in the DAW's project.

![Samples of the Machinedrum, with the wave of a ROM slot](doc/mdmm-metcha/samples.png)

**Start With DAW.** With the tick, the DAW's Play also starts the machine's pattern. Click it to take the tick away
and play the machine only with your MIDI clips. The project keeps the choice.

## CPU use

The resampler, measured in version 1.0.0. Machinedrum, share of one CPU core, median of 5 runs on
Linux (GCC, no PGO):

| DAW sample rate | Original | MDMM |
|---|---|---|
| 44.1 kHz | about 37 % | about 37 % |
| 48 kHz | about 50 % | about 41 % |

At 44.1 kHz the machine runs at its native rate and the output is bit-identical. At 48 kHz the
largest difference in the output was 4.2e-7 (about -127 dB).

Version 1.0.3 also runs the emulation itself with less work. Playing a pattern on the Machinedrum and
notes on the Monomachine, its profile-guided (PGO) build used less CPU than the one of 1.0.2, with
bit-identical output. Windows, 48 kHz, blocks of 256 samples, i7-12700K, share of one core:

| Machine | 1.0.2 | 1.0.3 | CPU time |
|---|---|---|---|
| Machinedrum | about 29 % | about 24 % | 15 % less |
| Monomachine | about 44 % | about 37 % | 14 % less |

Version 1.0.4 uses about the same CPU while playing, and no longer has the peak while the plug-in loads.
Slowest audio block of the first 4 seconds, same PC and settings, where a block lasts 5.3 ms:

| Machine | 1.0.3 | 1.0.4 |
|---|---|---|
| Machinedrum | about 12 ms | 4 to 5 ms |
| Monomachine | about 18 ms | 4 to 5 ms |

Version 1.0.5 generates code for the ColdFire processor too. Same PC and settings, PGO builds, bit-identical output,
CPU time to play 60 seconds, median of 5 runs:

| Machine | 1.0.4 | 1.0.5 | CPU time |
|---|---|---|---|
| Machinedrum | 15.8 s | 15.1 s | about 4 % less |
| Monomachine | 23.6 s | 22.7 s | about 4 % less |

Version 1.0.6 uses the same CPU as 1.0.5 with the track outputs off, and its output is bit-identical. With the track
outputs on it used about 13 % more on the Machinedrum and 3 % more on the Monomachine.

PGO builds need your own firmware for
training and are made with `scripts/windows/build_mdmm_pgo.ps1`.

## Installing

Download the [latest version](https://github.com/inforlk/MDMM/releases/latest) for Windows x64.
There are two files: the **PGO** one uses less CPU and sounds the same, so it is the recommended one.
Close your DAW, copy the files here and scan for plug-ins again:

| Format | Files | Folder |
|---|---|---|
| VST3 | `MDMM Machinedrum.vst3`, `MDMM Monomachine.vst3` | `C:\Program Files\Common Files\VST3` |
| CLAP | `MDMM Machinedrum.clap`, `MDMM Monomachine.clap` | `C:\Program Files\Common Files\CLAP` |
| Standalone | `MDMM Machinedrum.exe`, `MDMM Monomachine.exe` | any folder |

**Coming from MDMM-Metcha 1.0.0 to 1.0.4 or from the original?** Delete the old `Gearmulator MD` and
`Gearmulator MM` files from those folders, or your DAW may list each plug-in twice. The plug-in IDs are
the same, so projects open with the new files, and your settings, kits and memories stay where they were.

Your own firmware goes, as in the original, in the `roms` folder of
`Documents\Gearmulator Preview\Machinedrum` or `Documents\Gearmulator Preview\Monomachine`. It is either
of these, and the dump is used if both are there:

| File | What works |
|---|---|
| 8 MB dump (`.bin`) | Everything. |
| Elektron's OS file (`.syx`), Machinedrum OS 1.63 or Monomachine OS 1.32b | The machine, with its factory kits and patterns. The file has no factory samples (Machinedrum UW, ROM machines) and no factory DigiPRO waves (Monomachine), so sounds that use them are silent or different. |

Versions 1.0.0 to 1.0.4 are in [MDMM-Metcha](https://github.com/inforlk/MDMM-Metcha/releases).

## Building from source

```
git clone --recurse-submodules https://github.com/inforlk/MDMM
```

On GitHub, open **Actions → Elektron Windows artifacts → Run workflow**. The Windows x64 VST3, CLAP and standalone apps are saved as a workflow
artifact.

## Support

Please report problems with these changes in this repository, not to joelanders, The Usual
Suspects or Elektron.

## Credits and license

- [joelanders](https://github.com/joelanders/gearmulator-md-mm): Machinedrum and Monomachine emulation.
- [The Usual Suspects](https://github.com/dsp56300/gearmulator) and contributors: Gearmulator and the DSP56300 emulator.
- **Metcha**: maintainer of MDMM. The changes were written with Claude Code.

[GPL-3.0](LICENSE.md), like the original. Not affiliated with or endorsed by Elektron, joelanders
or The Usual Suspects. Elektron, Machinedrum and Monomachine are used
only to describe what is emulated.
