# Machinedrum / Monomachine SysEx files

To send a user-data SysEx file to the emulated Machinedrum or Monomachine,
right-click anywhere on the instrument UI and choose **SysEx**, **Send SysEx File...**.
The context-menu item shows transfer progress when the menu is reopened and
becomes **Cancel SysEx Transfer...** while a transfer is active. Cancellation
terminates any partial SysEx message before releasing the emulated MIDI wire.

The sender accepts one or more complete Elektron user-data dump messages for the
active machine, up to 8 MiB: globals, kits, patterns, songs, and Monomachine
DigiPRO waveforms. Framing, 7-bit data, model identity, dump-command identity,
checksum, and declared length are validated for every message. Files for the
other machine, MIDI control/request commands, malformed/corrupt streams, and OS
updates are rejected.

Monomachine firmware accepts data dumps only while the matching receive screen
says **WAITING**, and drops them silently otherwise. The plug-in therefore opens
that screen itself (`mdreceivescreen.h`): it leaves whatever is shown, goes to
**GLOBAL > FILE > SYSEX RECV** in mode ORIG, or to **DIGIPRO MGR > RECEIVE** for
waveforms, checks in the machine's memory that it really waits, sends, waits for
**WRITING WAVEFORMS** to end and returns to the main screen. A file with both
kinds of data goes through both screens. Panel keys do nothing meanwhile. The
final message gives the machine's own count of the messages it took. With
firmware other than OS 1.32B the user opens the screen and confirms WAITING, as
before. The Machinedrum needs none of this.

Imported Monomachine DigiPRO data is included in newly saved plug-in/project
state. This adds a fixed 2 MiB user-flash image, with an independent CRC, to the
existing 1 MiB patch-RAM snapshot. Older version-1 Monomachine states remain
readable; because they predate user-flash persistence, they restore patch RAM
only and retain the user flash initialized by the loaded ROM.

The sender negotiates TurboMIDI with the emulated firmware and falls back to
standard MIDI speed when negotiation is unavailable. Transfer completion means
the bytes have drained through the emulated MIDI UART; the machine's display is
authoritative for whether its firmware accepted and imported the data. For the
Monomachine the plug-in reads the count that this display shows.
While it owns that serial wire, a MIDI event already in flight is allowed to
finish; subsequent host notes/controllers and automation-generated MIDI wait
behind the file. MIDI clock already queued at the ownership boundary crosses
first, and later clock traffic waits with the other input rather than being
inserted into the SysEx stream.

The host must keep processing the instrument while a transfer is active. If the
emulated MIDI port does not advance for five seconds, the UI warns that the
transfer is paused. Resume audio processing and disable plug-in bypass or host
suspension; the right-click cancellation command remains available.

The sender retains at most one file buffer, bounded by the 8 MiB input limit.
Completion leaves that storage available for control-plane retirement rather
than freeing it on the real-time scheduler. The editor normally retires it on
the next progress tick; reopening an editor retires a transfer that completed
while the editor was closed, and starting another transfer also retires an
unobserved terminal buffer outside the plug-in's process/device lock.
Cancellation hands the buffer directly to its control-plane caller for the same
off-lock destruction.

This operation is intentionally not part of the Escape/settings overlay.
Settings are persistent configuration, while sending a file is an active
machine operation with progress and a firmware-owned result.

## Verification

Build and run the deterministic transport and project-state regressions with:

```sh
cmake --build <build-directory> --target mdTurboMidiUnitTest mdStateTest
ctest --test-dir <build-directory> --output-on-failure \
  --tests-regex '^(mdTurboMidiUnitTest|mdStateTest)$'
```

The transport suite covers negotiation fallback, the documented TurboMIDI
handshake, checksum and message validation, concurrent transfer starts, MIDI
wire arbitration, suspended processing followed by resume, cancellation,
terminal payload retirement, and concurrent progress readers.

For firmware-level verification with legally obtained firmware and user-data
files, build `mdUserSysexFirmwareTest` and run one of:

```sh
mdUserSysexFirmwareTest md <firmware.bin> <user-data.syx> [first|cancel]
mdUserSysexFirmwareTest mm <firmware.bin> <1MiB-patch-ram.bin> \
  <user-data.syx> [first|cancel]
```

Machine-originated Monomachine exports have a separate firmware-backed check:

```sh
mmSysexExportFirmwareTest <MM-firmware.bin> <1MiB-patch-ram.bin>
MM_SYSEX_EXPORT_BLOCK=8192 \
  mmSysexExportFirmwareTest <MM-firmware.bin> <1MiB-patch-ram.bin> full
```

The first form requests and validates one Kit, Pattern, Song, and Global. The
`full` form drives the firmware's **SYSEX SEND → ALL** panel workflow, compares
raw UART bytes with host-visible messages, validates every checksum and length,
and requires all 128 Kits, 128 Patterns, 24 Songs, and 8 Globals with no UART
capture overflow. The block-size override stresses callback-sized output
bursts; it does not change firmware timing.

The harness drives the Monomachine receive screens, interleaves clock,
controller/automation-like traffic, and ordinary MIDI with the transfer, waits
for the emulated UART to drain, and requires persistent RAM or flash mutation.
For DigiPRO it also serializes project state and verifies byte-exact user-flash
restoration in a fresh hardware instance. `first` limits a concatenated file to
its first message; `cancel` verifies partial-message termination and return to
an idle transport.

### Verification record

On 2026-09-04, a clean macOS arm64 Release build from the feature commit passed
`mdTurboMidiUnitTest` and `mdStateTest`. Machinedrum and Monomachine Standalone,
VST3, and AU targets built successfully; all six bundles passed strict ad-hoc
signature verification, both AU property lists were valid, and the project
plug-in tester loaded both VST3s and passed its audio-bus and automation/state
smoke checks.

The same build completed firmware-backed imports of a 777,212-byte Machinedrum
backup, a 288,472-byte Monomachine backup, and a 449,728-byte Monomachine
DigiPRO bank. They respectively changed 178,359 patch-RAM plus 1,025,724 flash
bytes, 148,267 patch-RAM bytes, and 378,314 user-flash bytes. The DigiPRO run
also passed project-state serialization and byte-exact restoration into fresh
hardware. A separate Machinedrum run cancelled after 40 of 777,212 bytes and
verified a terminal transport with idle MIDI ingress.

This local record does not replace the normal Windows x64, Linux, or macOS
universal CI jobs. Those remain required before merge because they exercise
other compilers, sanitizers, CPU architectures, and release packaging.

## Known limitations

- Transfers advance only while the host processes the instrument. Some hosts
  suspend processing for bypassed, muted, or inaudible plug-ins.
- UART-drained completion cannot prove firmware acceptance. Follow the
  instrument display, especially the Monomachine's receive and flash-writing
  prompts.
- Import is deliberately limited to complete, checksum-valid user-data dump
  messages recognized for the active model, with an 8 MiB file-size limit.
- If a transfer completes with no editor open and no later transfer starts, its
  bounded file buffer remains owned by the machine until an editor opens or the
  plug-in instance is destroyed. This avoids an unbounded-time deallocation on
  the real-time scheduler.
- Platform and plug-in-format packaging remains the responsibility of the
  normal project CI matrix; the firmware harness requires user-supplied ROMs
  and therefore is not suitable for public CI artifacts.
- The Samples view builds Sample Dump Standard messages from audio files (`mdsamplebank.*`) and sends them all in one
  transfer. The machine shows them in its slot table only after its own window closes. ROM-33 to ROM-48 follow the RAM
  machines there and in the machine numbers (176 to 191).
- In the flash, 0x2c0000 to 0x79ffff, a sample starts a 64 KB sector with a 24-byte header: 0x18, the slot, the bits
  and, low word first, the period in ns and the length. The rest goes on in sectors that start with 0x1a and the slot,
  round the end of the area (`md::readSampleAudio`). A first byte of 0 marks a deleted sector.
- After a requested dump, OS 1.63 leaves the trigger keys to its sample window when that closes. `PadRepair`
  (`mdpadrepair.h`) gives them back after every transfer.
