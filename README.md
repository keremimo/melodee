# Melodee

[![License: GPL-3.0-only](https://img.shields.io/badge/license-GPL--3.0--only-blue.svg)](LICENSE)

![Current Melodee screens: HOME, SONG, MOTION and FX](docs/media/melodee-screens.svg)

**TL;DR:** connect your FM-1 to a computer by USB, open the
[web installer](https://keremimo.github.io/melodee/) in Chrome or Edge, and press Install.

Current builds use both CPU cores. Following the CPU voltage startup fix,
single-core packages are retired from the build, release and installer workflows.

Melodee 1.3.5 and later builds with boot protection return to USB update mode after an interrupted
firmware write, including power loss. Switch on again, or hold **OCT− alone** while
switching on; three short key-light flashes mean you can reconnect USB and press Install
again. The first installation of this protection still needs uninterrupted power while
its boot sector is written. Older releases do not have it. See
[boot protection and validation limits](docs/BOOT-SAFETY.md).

No extra hardware is needed. Use at your own risk. **Switching to another custom firmware?**
Use **Back up and install TransitFM1** in the web installer first, then install your
destination firmware with its own installer once the FM-1 shows **TRANSIT**. Use
[TransitFM1](https://quixotic7.github.io/TransitFM1/) as the stop between firmwares
instead of returning to V15: it guards the next write against interruptions, except
possibly the last sector. Use TransitFM1 **0.1.3**; 0.1 has startup and MIDI stalls,
and 0.1.2 was withdrawn. **For Baud Girl, install official V15 first, then use
Baud Girl's installer:** its image can exceed TransitFM1's write range. Keep power
and USB connected throughout, and close other apps sending MIDI.

**Return to official V15** is still available if you want the official firmware itself.
Both options save a complete backup first. If your firmware cannot export one, you can select
**Skip backup** and confirm that Melodee music, sounds and settings may be lost.
For a black-screen device already in ROM UBOOT, use the
[direct USB recovery tool](BUILDING.md#recover-a-black-screen-fm-1).

Multi-engine synthesizer and sequencer firmware for the M-VAVE FM-1. Current stable release:
**[Melodee 1.6.1](https://github.com/keremimo/melodee/releases/tag/v1.6.1)**
([release notes](docs/RELEASE_1.6.1.md)).

Four internal synth/MIDI parts plus four dedicated MIDI tracks, 64-section songs with timed
punch FX, 32 projects, USB Host input/output, Bluetooth MIDI, AUTO/AUTO2 harmony and a shared
audio rack. Stable is the default installer channel. Read the [stable manual](https://keremimo.github.io/melodee/webapp/manual/)
or the [nightly guide](https://keremimo.github.io/melodee/webapp/manual/nightly/) for development firmware.

Melodee is a modified version of [Felucca](https://github.com/hugelton/Felucca) by Leo Kuroshita
([@kurogedelic](https://github.com/kurogedelic)), [Hügelton Instruments](https://hugelton.com), and
follows Felucca 1.0's design. Melodee is not affiliated with or endorsed by Hügelton Instruments;
please report Melodee problems here, not to Felucca. The installer also finds an FM-1 that still
runs Felucca.

- Install: [web installer](https://keremimo.github.io/melodee/) (Chrome or Edge, USB), or `tools/fm1_install.py` from a terminal
- Editor: [web editor](https://keremimo.github.io/melodee/webapp/editor/)
- Build: [BUILDING.md](BUILDING.md)
- SMK-37 (beta): [SMK37.md](SMK37.md)

Tagged releases from 1.4.4 use the [FM-1 shared build workflow](https://github.com/zvenson/fm1-build)
to build and attest firmware from the tagged source. See [release verification](BUILDING.md#releases)
for the process and the command to check a downloaded package. An attestation establishes
build provenance; hardware validation is a separate check.

## In development since 1.6.1

**[Melodee 2.0.0-beta.1](https://github.com/keremimo/melodee/releases/tag/v2.0.0-beta.1)** is a pre-release of this work ([release notes](docs/RELEASE_2.0.0-beta.1.md)), on the installer's Pre-release channel. Every synth is a module the installer writes beside the firmware, named by its ID; DRUM is split into kit synths and a 16-pad SAMPLER; and the web installer converts a Melodee 1.x FM-1's projects and sounds during the update, since 2.0 does not read 1.x's records.

On the nightly channel, not yet in a stable release. Everything here but the SMK-37 builds themselves is covered by automated tests and has not yet run on hardware, apart from the one read-only recovery run described below.

- **SMK-37 family (beta):** builds for the SMK-37 Pro, SMK-37 Elite and MKE-P37, with pad modes, knob and fader banks, velocity, sustain pedal and TRS MIDI out. See [SMK37.md](SMK37.md).
- **Free take:** stopped, on an empty pattern, play a phrase and press and hold REC on the next 1. The loop plays from the top, and the tempo follows if nothing else has notes.
- **MIDI LEARN:** another controller's knobs and buttons now stand for the panel's own on every page, and stay learned after power-off. FORGET LEARNED clears them.
- **Capture:** holding EDIT takes all of a capture's notes away, with redo, and a capture no longer erases what a step already played.
- **Bluetooth:** a device the FM-1 once paired with on CONNECT OUT can connect back on VISIBLE.
- **USB HOST:** MIDI devices are found behind more hubs, and the screen says why none was found.
- **Tunings apart from scales:** a scale says which notes are used, a tuning what pitch they have, and each is chosen on its own. SCL's list has a Tuning row under Scale: equal, just, historical and maqam tunings, for any 12-tone scale. See [Scale keyboard](#scale-keyboard).
- **Maqam at QNT OFF:** picking Rast on SCALES brings its tuning, so the chromatic keyboard plays E and B a quarter tone flat while they stay E and B. Bayati, Saba, Husayni and Sikah work the same way; Hijaz is equal. These six are now 12-tone scales, so note names, AUTO and AUTO2 work on them.
- **Old projects:** a project on one of the 16 entries that moved keeps its stored scale, with the same notes and pitches. The entry stays listed on SCALES only while selected. The one exception is the next item.
- **Microtonal chords:** fixed chord shapes (MAJ to POW) aim at just ratios instead of equal-tempered intervals, on every microtonal entry, old ones included. So a fixed chord played on an old microtonal project can land on different notes than it did. DIA3, DIA7 and notes already saved stay as they were.
- **Microtonal note names:** notes read by the semitone they sound nearest and the cents off it, such as E4-14, where they read D3+1. Recordings and projects still store degrees.
- **Microtonal MIDI OUT:** sends the semitone nearest each pitch instead of a degree address, so an external synth plays the closest twelve-tone notes without sharing the tuning. A receiver set up to share Melodee's degree mapping no longer gets exact degrees.
- **SMK-37 TRS:** a MIDI Track's notes now end at the jack with no computer attached, and USB or BLE being gone or full no longer holds them back. Turning TRS MIDI OUT OFF ends what the jack sounds instead of leaving it held.
- **Recovery:** `tools/fm1_recover.py` now accepts the UC25HQ80 flash (JEDEC 0xB36014). yne ran the branch read-only on a unit on [#110](https://github.com/keremimo/melodee/issues/110) (backup verified, 0 application sectors differ). `--write` has not been tried on this chip, and all SPI work goes through the opaque `wl82loader.bin`, so this does not make UBOOT recovery supported on it.

## What's new in 1.6.1

Clock output and Song Position are covered by automated tests; they have not yet been tried with a real follower.

- **MIDI clock out:** with CLK on INT, the FM-1 sends clock on USB and Bluetooth, stopped or playing, with Start on PLAY and Stop on STOP.
- **Song Position:** PLAY from a SONG cursor sends Song Position and Continue. Following on USB, TRS or Bluetooth, Song Position then Continue starts every pattern where playing from the top would put it.
- **Timing:** INT runs on exact musical units, so nothing drifts, and synced LFOs lock to the song on either kind of clock. Clock and transport go ahead of notes in the MIDI queues.
- **CLK is the device's:** loading a project no longer changes it.
- **Manual:** rewritten against the firmware, with new sections for MIDI tracks, clock, MIDI LEARN, Bluetooth and USB Host.

Stored data is unchanged from 1.6.0. See the [1.6.1 release notes](docs/RELEASE_1.6.1.md).

## What's new in 1.6.0

- **Longer songs:** 64 sections with a time ruler, per-track rests, blocks that span sections, PLAY from the selected section, and Loop song.
- **Timed punch FX:** up to four master punches per section, on whole steps, with the 27 punch effects.
- **A preset for each block or pattern:** a block or pattern can carry its own sound, stored as an independent copy.
- **16 patterns and 32 projects:** 16 patterns on tracks 1–4, and one shared storage pool where a project takes only what it holds.
- **CR-78 and FM drum kits**, both on one voice.
- **Note editing:** length while playing, PITCH, LENGTH and VELOCITY on whole ranges, pattern copy to another track, nearest-degree microtonal SNAP and OCTAVE on SELECT.
- **Bluetooth MIDI:** one link in either role, VISIBLE for computers and phones, and the radio and last device kept across power-on.
- **MIDI and USB:** MIDI LEARN (kept until power-off), USB VOLUME apart from MASTER, stereo recording before MASTER, and USB HOST for audio+MIDI devices and two-chip hubs.
- **Levels:** chords no longer duck a held note, TPDF dither on every cut, and MASTER on the final output.

**Upgrading:** back up on your current firmware first; that backup is your way back, because older firmware
cannot read 1.6's project storage or restore its backups. Existing projects load, but CZ-1 tracks are 6 dB lower
and the limiter starts at −2 dBFS, so check your balance. The web installer needs one install; from 1.5.1 or
earlier through Firmware Hub, install twice. See the [1.6.0 release notes](docs/RELEASE_1.6.0.md) for
compatibility and hardware-validation limits.

## What's new in 1.5.1

- **Web editor connection hotfix:** fixes “Error: Invalid favorites reply” when connecting to 1.5 firmware.
- MIDI Track remains selectable; its unsupported favorite star is disabled. Sound and user-slot favorites still sync.
- The updated web editor also works with installed 1.5.0 firmware; no reflash is needed for this fix.

See the [1.5.1 release notes](docs/RELEASE_1.5.1.md).

## What's new in 1.5.0

- **Eight tracks:** four synth/MIDI parts and four extra MIDI tracks for external instruments.
- **USB Host input/output:** play from a USB keyboard or sequence a supported USB synth, directly or through one powered hub.
- **AUTO / AUTO2 chords:** context-aware harmony, or melody on top with accompaniment underneath.
- **Performance effects:** 27 SLOOP master punch choices and a three-slot shared audio rack with CHAIN/SPLIT sends.
- **PATTERNS workflow:** turn PRESET to audition sounds in place, create a missing track from its black key, and repeat half/double while holding a pattern.
- **Recording and controllers:** one project-wide recording grid, one armed track at a time, focused Take Taker capture, and optional eight-knob MIDI profiles.
- **Lean resource use:** compressed startup images, reduced fixed RAM reservations, synth/mixer optimizations and changed-tile display transfers.

**Upgrading:** old per-track audio processors load OFF; recreate them in SHARED and set track sends.
NOTE TAIL and NOTE ECHO remain per-track. Eight-track projects use FBKL, which older firmware cannot read;
fully dense projects can exceed a flash slot. See the [1.5.0 release notes](docs/RELEASE_1.5.0.md)
for routing migration, USB Host setup and compatibility limits.

## What's new in 1.4.5

- **USB identification:** the device and update loader identify as Melodee FM-1,
  retaining the hardware family name when switching firmware.
- **MIDI clock and ARP:** steadier external tempo measurement and display; held
  keys keep arpeggiating while the USB or TRS sync master is stopped.
- **Project root:** ROOT follows the project's shared scale across tracks.
- **Navigation:** ordinary GLO and SCL taps no longer show repeated shortcut hints.
- **Firmware switching:** the installer uses TransitFM1 0.1.3; recovery instructions
  explain how to enter ROM UBOOT directly.

See the [release notes](docs/RELEASE_1.4.5.md) for compatibility details.

## What's new in 1.4.4

- **Signed build provenance:** the shared FM-1 builder builds, tests and attests the
  firmware and application binary. GitHub can verify their source commit and builder.
- **Release process:** packages stay in a draft until recovery tools, attestations and
  checksums pass validation. The synthesizer and project format remain as in 1.4.3.

## What's new in 1.4.3

- **Four tracks to start:** Prophet, FM6 bass, CZ lead and 808 drums, with unused tracks listed.
- **Chord strums:** STRUM/STROKE spreads voiced chords down, up or alternating over a beat division.
- **Pattern halve and double:** C#/D# in SEQ's pattern dialog.
- **Voice weights:** GLO > WEIGHTS per-engine budget points with an optional overload SAFETY.
- **MPC pads:** Sample program banks E-H route to tracks, finger-drum layout, per-bank octaves.
- **Performance and memory:** the nightly CPU fast paths, compressed inactive pattern banks.
- **Fixes:** local PLAY with a stopped sync master, per-track browser lists, CPU1 safe hold.

See the [release notes](docs/RELEASE_1.4.3.md) for compatibility details.

## What's new in 1.4.0

- **Larger, clearer UI:** Rubik or Melodee Pixel, coloured track rows, full-pattern dots,
  new palettes and a persistent knob strip.
- **FX racks:** three track inserts and a shared rack, chain/split routing, and DARK–FULL–THIN
  TONE controls for ECHO, ROOM and REVERB with reduced bass buildup.
- **C64 SID and drum kits:** frame-rate chip models, held-chord chip arpeggios, SID KIT and SID DIGI.
- **Recording and patterns:** continuous explicit REC, one-pass pattern shortcuts, whole-take undo,
  loop-end destructive edits and SEQ track-selection keys.
- **Tracks and chords:** one to four tracks per song, a HOME chord wheel and assignable HOME/GLO SELECT.
- **Shared presets:** U001–U384 for every engine, native voice data and supported legacy migration.
- **USB audio:** one duplex Melodee device with host playback volume/mute; stereo or four-track capture.
- **Online manual:** generated screenshots and separate stable/nightly guides, thanks to @relyt29.
- **Performance and navigation:** audio optimizations, more audio RAM, a saved shared voice budget,
  remembered EDIT-map pages and retained knob detents. Current packages use both cores.

See the [release notes](docs/RELEASE_1.4.0.md) for compatibility and upgrade details.

## What's new in 1.3.6

- **Reset unsupported preset data at startup:** unreadable banks become empty
  defaults, while readable banks keep their compatible entries. This discards
  unsupported preset data. Projects keep their OLD FORMAT protection. The
  development line still converts recognized legacy Melodee presets normally.

## What's new in 1.3.5

- **Visible startup and update recovery:** maintenance is displayed before flash
  writes; a boot stub detects incomplete updates and requests the retained loader.
- **Safe first-boot settings:** foreign or invalid records reset once to sane
  defaults, including stereo USB audio. Compatible Melodee preferences survive.
- **Project compatibility:** unknown layouts and engine IDs cannot load at boot.
  Incompatible projects remain recoverable as OLD FORMAT.

## What's new in 1.3.4

- **No clock changes at all:** the OVERCLOCK menu and its 320 MHz option are gone. Melodee
  runs at the 360 MHz the FM-1's boot loader sets and never touches the clock: on some
  FM-1s, the ones that also had trouble with the second core, the clock change was the
  step that left the device in UBOOT behind a black screen. A 320 MHz chosen in 1.3.x is
  ignored; an FM-1 updated from a session at 320 MHz runs at 320 until it is switched off,
  then at 360 from the next power-on.

## What's new in 1.3.3

- **No clock change at 360 MHz, ever:** 1.3.2 still retuned the clock once, on the first
  start after updating from a 1.3.0 or 1.3.1 that ran at 320 MHz (the clock survives the
  update's restart). On the FM-1s that cannot take a retune, that was the step that fails.
  At 360 MHz, Melodee now never touches the clock: a 320 MHz left by the update stays until
  the next power-off, and the FM-1 comes up at 360 MHz from then on.
- **Switching to 360 MHz** in OVERCLOCK applies at the next power-on and says
  **360 MHZ AT POWER-ON**; switching to 320 MHz still offers a restart.

## What's new in 1.3.2

A fix for FM-1s that stayed on a black screen and came back as **WL82 UBOOT1.00** after
installing 1.3.0 or 1.3.1.

- **360 MHz by default again:** 1.3.0 started at 320 MHz, which retunes the FM-1's clock
  at every start, before the screen and USB come up. On some units, often the ones that
  had trouble with the second core, that retune fails, and two failed starts in a row
  entered UBOOT. Melodee now starts at the boot loader's 360 MHz and leaves the clock
  alone, as 1.2.1 did. 320 MHz stays available in the HOME-held menu's **OVERCLOCK**.
- **Clock guard:** a 320 MHz session that crashes or hangs is followed by a start that
  leaves the clock untouched and saves 360 MHz (**CPU FAULT: 360 MHZ**). If the retune
  itself fails, the FM-1 says **PLL FAULT: 360 MHZ** once and OVERCLOCK reads
  **360 ONLY** from then on. The retune also runs only once the watchdog reads back as
  armed (after [johnskiller](https://github.com/johnskiller)'s follow-ups to keremimo/melodee#27).
- **No automatic switch to 320 MHz:** a crash or a lost second core at 360 MHz no longer
  moves the FM-1 to 320 MHz for its next start.
- **Settings:** the 320 MHz default that 1.3.0 and 1.3.1 saved reads as 360 MHz. Choose
  320 MHz in OVERCLOCK again if you want it.
- **Second core:** once retired, the second core stays off until power-off from that
  moment.
- **Official V15 recovery:** the recovery downloads accept the unmodified M-VAVE
  `FM-1.fwsc`, as the corrected 1.3.1 archives did.

If an FM-1 is stuck in UBOOT, restore it with the
[recovery tool](BUILDING.md#recover-a-black-screen-fm-1) or M-VAVE's updater, then install
1.3.2. On 1.3.0 or 1.3.1 and still running, set OVERCLOCK to 360 MHz before updating.

## What's new in 1.3.1

- **Simpler updates:** the loader no longer scans or moves legacy Prophet banks from
  `0x89000`. That abandoned area is treated as application flash. Current Prophet user
  banks at `0x93000` remain supported. Legacy sounds need an export or backup if you want
  to retain them; they are no longer recovered automatically during an upgrade.
- **UBOOT recovery:** standalone command-line unbrickers for Windows, macOS (Intel and
  Apple Silicon), and Linux are included in the release downloads. They back up the
  device first and require `--write` to restore firmware. See
  [recovery instructions](BUILDING.md#recover-a-black-screen-fm-1).
- **Official V15 recovery:** recovery downloads were corrected on 2026-10-13 to
  accept the unmodified M-VAVE `FM-1.fwsc`, verified by its complete SHA-256.
  Download the recovery archive again if an older copy rejects official firmware.

This removes the relocation step; it does not establish the cause of the reported
1.3.0 startup failures.

## What's new in 1.3.0

This release adds track and shared effects, one-pass recording, selectable USB capture,
and an optional autosave setting. The original release downloads included
standard and single-core firmware; the current installer offers dual-core firmware only.

- **Effects:** three inserts per track and a shared three-slot return, with independent
  sends. Choose Phaser, Width, Formant, Tape, Spit, Room or Chorus; tracks also offer Note tail and Note echo.
  Effects save with projects and templates; sound changes preserve the track's effects.
- **One-pass recording:** arm a track before PLAY to record from step zero, or arm it
  during playback to record at its next pattern start. Recording ends after one pass.
  While stopped and armed, the first key or MIDI note starts and records immediately.
  SEQ > TEMPO > QNT quantizes the new take when recording ends; OFF keeps played timing.
- **Note editing:** bulk deletion includes recorded notes, and pattern clearing removes
  manual notes, recorded notes and motion together.
- **USB capture:** stereo master capture is the default, including track and shared
  effects. Hold HOME and choose USB INPUT > 4 TRACKS for isolated mono stems.
- **Optional autosave:** hold HOME and set AUTOSAVE to OFF to keep project saves manual. AUTOSAVE TIME sets the inactivity delay from 5–60 seconds (default 15 seconds).
  It defaults ON, remembers the choice across power-offs, and leaves manual SAVE working.
- **Clock choice:** the HOME menu's OVERCLOCK chooses 320 MHz (default) or 360 MHz for
  the next start. A CPU fault at 360 MHz returns the device to 320 MHz.
- **Installer options:** stable and nightly remain selectable. Current builds
  use both CPU cores.
- **Compatibility:** earlier Melodee project and template layouts load with their
  effect routing preserved. Back up before upgrading; older firmware may not reproduce
  the new effects and recording behavior.

## What's new in 1.2.1

This release makes room for more voices. External effects are gone, the audio engine runs from fast
internal RAM, and the firmware is about 115 KB smaller. The original release downloads included
standard and single-core firmware; the current installer offers dual-core firmware only.

- **No external effects:** distortion, the SLICER, chorus, delay, reverb and the FX layer (repeat,
  reverse, filter sweeps, tape stop, freeze, harmonizer, flanger, phaser, FX LATCH and punch-in) are
  removed. The panel's FX button has no action and CC91 / CC93 do nothing. Older songs and presets
  still load; their former effect settings and automation are ignored, so they play dry.
- **Fewer cut notes:** the whole audio path runs from internal RAM, and the shared voice budget rises
  from 16 to 18 units while the second core is online. Per-engine caps and overload protection remain.
- **ANALOG and DIGITAL retired:** track 1 now powers on with PROPHET FUNK BASS II. Saved ANALOG and
  DIGITAL sounds keep their place but play silent.
- **Older formats:** projects, templates and presets saved by Melodee 1.0 or later load as before.
  Anything older shows OLD FORMAT and stays untouched until you choose to replace it; the device asks
  first. A backup the device cannot read is refused before anything is written. If you still have
  projects or presets from before 1.0, open and save them with 1.1.0 before updating.
- **Import SysEx:** a DX7, CZ-1, Prophet or Melodee preset sent over USB opens its USER list. Pick the
  destination and choose **Import here**; occupied slots ask before they are replaced.
- **Bulk presets:** hold OCT+ and turn a knob to select a range of USER or STORE slots, then send or
  erase them together.
- **Note tools:** move and copy notes or ranges at quarter-step boundaries, and quantize a pattern or
  a selection to 1, 0.5 or 0.25 step, each with one undo.
- **Fixes:** local PLAY keeps running until MIDI Start, Continue or Stop takes over; no pop at power-on;
  a list picker no longer covers half of a neighbouring value; Prophet parts no longer add a DC offset
  to the mix and USB stems; settings backups with recording preferences restore again.

## What's new in 1.1.0

The minor release carries forward 1.0.2's native synth motion, pattern operations and UI fixes,
whose original release downloads included standard and single-core firmware
with the same features and project format. Current builds use both cores.

**On-device sound designer:** choose a sound goal or an expert synthesis path, start with INIT
or your current tone, switch on the features the sound needs (Prophet pulse, Poly-Mod and unison,
FM operators, CZ-1 ring and noise), shape the engine's real controls, compare against the original
and name your own preset. Open **Sound designer** from the HOME hold menu
or a sound page's action sheet. [Controls and saving](docs/SOUND_DESIGNER.md).

- **Clearer header:** the four track dots are gone. A REC mark beside the tempo shows recording
  (filled: the selected track is ready/recording; a ring: waiting or another track is armed), the octave shift is a small
  `+2` / `-1` badge, and a page's dots always fit. The bar under a sound page starts with the
  track's number in its colour.
- **Larger small text:** labels, names and values are a pixel larger and easier to read.
- **Short pages become knob pages:** CHORD, ENV DEST, LFO DEST, LFO 2, ARP 2 and DLY 2 put their
  settings on the four knobs. MPC's degree moved into the SCL list (shown with QNT MPC). Number
  settings (GLO DRUM channel, FM6 ALG, CZ-1 SUS and END) step in place instead of opening a picker.
- **Prophet tone controls:** keyed tuning moves in audible semitone steps, controls whose signal
  path is switched off still show, and unison shows the native default voice count.
- **Steadier dim lights:** idle key and button lights are dimmed by hardware PWM. If the startup
  check finds a conflict on the input rows, the earlier frame dimming is used instead.
- **Fixes:** the header BPM no longer freezes mid-roll on fast turns, and a small patch of the
  screen can no longer stay out of date after an update.

## What's new in 1.0.2

- **Historical installer builds:** 1.0.2 originally offered standard and single-core
  packages with the same features and project format. Following the CPU voltage
  startup fix, current builds and installer channels use both cores.
- **Motion records the native synth settings:** Prophet and CZ-1 Stage knobs, their sound pages,
  and FM6 operator and voice pages now record and replay their changes. Arm REC, start playback,
  then turn a sound knob. Turning one while armed but stopped shows **PLAY TO RECORD MOTION**.
  Stopping or bypassing motion restores the original patch; project snapshots keep that original.
  MOTION is hidden until the selected pattern has recorded motion.
- **Init sound starts from scratch:** Prophet, CZ-1, SID and FM6 use their own init patches,
  with effects off. Switching engines in the sound browser starts on that engine's init sound.
- **SCALES stays unobscured:** changing a scale no longer opens a second picker over its list.
- **Copy and delete patterns:** OCT+ on PATTERNS opens the current pattern's menu. Copy notes
  and motion within the track, confirm before replacing a used slot, or delete with confirmation.
  Holding EDIT undoes the action.

Projects with native synth motion require 1.0.2 or later; older firmware cannot load those events.
Existing projects remain readable by 1.0.2. The motion pool still holds 64 events shared across tracks
and patterns; settings represented by multiple patch bytes can use multiple events.

## What's new in 1.0.1

- **Fixes the crashes some FM-1s had with 1.0.0:** a red MELODEE CRASH screen, on some units every
  minute or so, sometimes ending in update mode. On those units the FM-1's second core now and then
  reads memory wrong. Melodee now checks every job it hands to the second core and never runs one it
  read wrong. If the second core misreads, faults or stops answering, it is switched off and the
  first core plays every voice, with no crash or freeze; PROPHET then plays up to five voices
  instead of eight. Such a unit stays on one core until it is switched off and on again. Units
  without the fault keep both cores.
- **No crash loop into update mode:** after a crash in the first 30 seconds, the next start runs
  on one core.

## What's new in 1.0.0

- **A new instrument on the screen:** Stage puts the four tracks, their sounds, patterns and live
  controls on HOME. Rubik type, Melodee's own icons, track colours and NIGHT / DAY / CONTRAST
  palettes carry through the sound browser, mixer, pattern and song views, full-height NOTES and
  drum editors, curve pages and action sheets.
- **One navigation language:** KNOB 1 moves across, KNOB 2 moves down, SELECT changes pages,
  OCT+ enters and OCT− goes back. Named values open pickers; actions open sheets instead of hiding
  behind button combinations. The octave buttons keep their musical job on Stage.
- **Faster display:** the firmware sends only the areas that changed to the LCD. Scrolling NOTES,
  moving its playhead and turning most controls no longer resend the whole screen.
- **More sound and performance:** dual-core rendering is on by default, DSP signal paths use the
  FM-1's native single-precision FPU. Modulation, stereo spread and screen sleep are included;
  **FX** opens the selected track's rack.
  Track inserts also offer **Note tail** (envelope release) and **Note echo** (timed note repeats with velocity decay).
- **808 and 909 kits:** both DRUM kits synthesize every voice in real time. The 909 kick, snare,
  toms, rim and clap use circuit models from
  [fm1-x0x](https://github.com/charlesvestal/fm1-x0x/tree/201e5c5c1ac056a028a006bd1eabb23ac1bb174d);
  hats, crash and ride use metallic oscillator/noise approximations rather than samples. EDIT sets
  each drum's tuning, decay, tone, attack/snappy and level; a recorded hit can keep its own pitch
  and length.
- **Finish the song on the box:** Capture writes the last bars you played, Jam logs pattern changes,
  REC held on SONG turns that jam into an arrangement, and projects save themselves after five idle
  seconds. SONG's four knobs select section, track, pattern and repeats.
- **SID replaces LOFI:** a Commodore MOS 6581 / 8580 for every note, modelled at the register level after
  [reSID](https://github.com/libsidplayfp/resid): three oscillators on the chip's 16-bit frequency register,
  pulse, triangle, sawtooth, the 23-bit noise register, ring modulation and hard sync, and the combined
  waveforms as reSID sampled them from real chips. The chip's own envelope generator (its 16 rates,
  exponential decay and ADSR delay), each revision's DACs, cutoff curve and resonance, the 6581's thump
  through the C64's output stage, and 32 factory presets. MODEL switches between 6581 and 8580.
- **A smaller, focused engine list:** PROPHET, FM6, CZ-1, SID and DRUM are selectable. PHASE,
  VOICE and NOISE join TRIO, WHEEL and PHYS as retired engine IDs; old tracks using them remain
  identifiable but silent. Phrases and their pages are removed.

**Upgrading from 0.13.1:** export important Prophet programs or keep a complete backup.
Current firmware ignores the old Prophet bank location; it no longer moves those banks.
The four legacy project objects are retired and are
not read by 1.0.0. Former effect fields in older saves are ignored.
Tracks and user presets that used LOFI keep their engine number and load as SID with LOFI's control
values, so they sound different; choose a SID preset to start again.

## What's new in 0.13.1

- **PROPHET Lo Freq:** oscillator B's Lo Freq switch drops it seven octaves instead of ten, as measured
  on a Rev 4 recording, and a new note finds it anywhere in its cycle, as on the free-running original.
  Programs that use it as a slow modulator (Pickle Pincher, FLUTES, TRUMPET FLUTE and others) move at
  their intended rate; Pickle Pincher no longer falls silent after the first note
- **PROPHET filter:** smoother saturation at the filter's last stage and output removes a faint grain
  that became audible as the filter closed, for example in Internalized's sustain
- **Web editor:** importing more native .syx programs than there are empty slots offers to overwrite
  them from the selected slot onwards

## What's new in 0.13

- **PROPHET**, a new engine for Sequential Prophet-5 Rev 4 programs: two oscillators with hard sync,
  Poly-Mod, LFO and noise wheel modulation, the SSI (Rev 1/2) and Curtis (Rev 3) four-pole filters,
  separate filter and amplifier envelopes, Vintage, glide, unison and five voices per track.
  **All 200 programs of Sequential's v1.03 factory bank are its presets.** LFO rates, vibrato depth,
  filter tracking and envelope times are fitted to recordings of a Rev 4. Sixteen device pages edit
  every native parameter, and 128 native user slots (P001–P128) start with the first 128 factory
  programs. The web editor imports and exports Prophet-5/10 .syx programs and banks; the device also
  accepts single and edit-buffer dumps over USB. PROPHET takes ANALOG's place in the engine list
- **Note editing:** SEQ > NOTES is now the single editor for entered steps and recorded takes:
  SELECT walks the notes, the knobs change pitch, length and velocity, SCL moves and EDIT deletes;
  hold EDIT while recording to erase as the playhead passes
- **FM6:** DX7 librarians can send 32-voice banks straight to the device over USB, into F001–F032
  or F033–F064 (EDIT > STORE > SLOT), and bank dump requests answer from there; STORE > SEND sends
  the track's voice. The fourth main knob is DTUN
- **Performance:** engine and bank memory is allocated when it is used, idle USB capture and silent
  tracks cost no processing, and the screen draws while the LCD transfers
- **Retired engines:** PHYS, TRIO and WHEEL. Tracks that use them are silent; their saved values are kept

**Upgrading from 0.12:** projects, templates, banks and presets migrate. Projects and templates saved
by 0.13 include their Prophet programs and need 0.13. Installing 0.12 or the official V15 afterwards
erases the Prophet user slots: export them, or keep the installer's backup, first.

## What's new in 0.12

- **Microtonal scales:** 54 new tunings, for 70 scales in total, including equal divisions,
  just intonation, historical temperaments, maqam models and Bohlen–Pierce. The SCALES browser
  groups them by family, shows full names and note counts, and saves device favorites; the web
  editor adds filtering, search and browser favorites. Chords, ARP and recordings retain scale degrees
- **Concert pitch:** set A4 from **400–480 Hz** on GLO > GLOBAL, saved independently of projects;
  440 Hz remains the default and TUNE still adds a fine offset in cents
- **Recording:** retain the original note timing and gate lengths, with **1,024 timed notes across
  all 32 pattern banks**. SEQ > TEMPO > QNT applies an automatic quantization pass when recording ends and defaults OFF
- **Recorded-note editing:** SEQ > NOTES selects individual synth or drum hits, zooms the original
  take, deletes selected hits and supports undo without changing neighbouring notes
- **Native user presets:** 64 FM6 voices and 128 CZ-1 tones in separate collections, alongside 64 general
  user presets. Scroll and favorite them in PRESETS; import/export Dexed/DX7 and Casio .syx in the editor.
  Native slots store only the tone, so loading keeps the track's mix and patterns
- **FM6 diagrams:** MARK I algorithms 4 and 6 show their longer feedback paths

**Upgrading from 0.11 / 0.11.1:** existing projects, templates, settings and presets migrate.
Expanded recordings and new scale IDs need 0.12; older firmware cannot reproduce those additions.
Microtonal MIDI OUT sends degree addresses, so an external synth needs the same tuning and mapping.

## What's new in 0.11.1

- **Web editor connects again:** with 0.11 it stopped after "Reading" the parameters, because the
  device cut the list of CZ-1's 65 preset names short. The device now sends the whole list, and the
  editor also connects to an FM-1 that still runs 0.11 (the last CZ-1 presets show as numbers there)

## What's new in 0.11

- **CZ-1**, a new engine playing native Casio CZ-1 tones: two lines, each with its own eight-step pitch,
  timbre and volume envelopes, the CZ's waveforms and windows, ring and noise modulation, detune, vibrato,
  key follow, line levels and velocity sensitivity (from MIDI)
- **Casio's 64 CZ-1 preset tones** (A-1 BRASS 1 to H-8 TYPHOON SOUND) as CZ-1's factory presets
- **Every tone value on the device:** 38 EDIT pages for the lines, detune, vibrato, windows and the six
  envelopes, and CZ TOOLS (NAME, copy line 1 > 2 or 2 > 1, COMPARE). A value that has no effect on the
  tone as it is (line 2 in LINE1, steps after END, vibrato without DEPTH) is drawn dim
- **Casio SysEx over MIDI:** CZ editors and librarians can send named tones to the CZ-1 user slots and request track tones
- **PHASE** keeps its own six presets and gains LINK / SPLIT: separate native DCO, DCW and DCA envelopes
- **Installer:** **Return to official V15** can skip the backup when the firmware cannot export one
- **Removed:** the SAMPLE, GRAIN and SLICE engines and the custom drum kit (DRUM plays the 808)

**Upgrading from 0.10:** projects, templates, settings and user presets load. Tracks and user presets
that used SAMPLE, GRAIN or SLICE need another sound; a track with the custom drum kit plays the 808.

## What's new in 0.10

Melodee 0.10 is built on Felucca 1.0: its screen design, quick layers, sequencer and file formats.
On top of Felucca 1.0 it adds:

- **FM6** plays DX7 voices using Dexed's algorithms and envelope rules, with up to 16 voices, operator pages on the
  device and DX7 SysEx import. Each track keeps its own function settings (MODERN / MARK I / OPL,
  pitch bend, portamento and controllers), saved with the project
- **KIT 808** on the DRUM engine: TR-808 circuit models on the eight lanes
- **USB audio:** Melodee Out plays the computer through the FM-1, Melodee In records the four tracks
  as separate channels; each can be switched off
- **Patterns:** eight banks per track, with songs that pick a bank for each track
- **Step editing:** set a note's length while its key is held, resize it with ENV, move it with SCL,
  delete it with EDIT, and undo or redo up to eight edits; MIDI step entry; unquantized live recording with optional quantization when the take ends
  and the cursor following playback
- **Startup:** a BOOT project loaded at power-on and a template for new projects; CLK, TUNE, MIDI and
  ROUT kept between starts
- **Panel:** HOME names the notes and chords you play; key lights for the scale and the sounding
  notes (the menu's LIGHTS); REC + PLAY records at once and REC held captures what you just played; SAVE + REC
  saves the project to its slot, and it saves itself when stopped and left alone; BPM and swing on SEQ > TEMPO, saved
  with the project
- **MIDI:** a DRUM channel (10 by default) for the first DRUM track; QNT ALL and MPC pad layouts that
  incoming MIDI follows too; a more reliable TRS input; GLO > SYSTEM shows the input's activity

**Upgrading from an earlier Melodee:** device data starts fresh. Projects, settings, templates and
user presets saved by earlier Melodee versions are not imported, and the user sample slots are gone
(see [Startup and compatibility](#startup-and-compatibility)). Felucca 1.0 projects load.

## Features

- **Five selectable instruments:** PROPHET, FM6, CZ-1, SID and DRUM, each with factory presets;
  DRUM contains synthesized 808, 909, SID, CR78 and FM kits
- **MIDI Track:** a MIDI engine with one **DEFAULT** preset. Its **CH** control (Stage KNOB 1,
  EDIT 1 KNOB 1) selects output channel 1–16, initially the track number. Keys, scales, chords, arpeggios,
  step sequences, recorded takes, pattern changes and SONG use the same musical paths as the instruments.
  **TRS** (THRU, KNOB 2) additionally accepts routed TRS input, alongside the input chosen at SYSTEM **MIDI**; with it
  off, MIDI Track receives only that input. Instrument tracks accept every input. Incoming channel
  controls are forwarded on the chosen output channel. Projects save Channel and TRS THRU for every track;
  templates retain them for tracks 1–4.
  Notes go out over USB to the computer and over a Bluetooth connection. With Menu > **USB HOST** on, the USB output
  goes instead to the first attached device with a USB-MIDI interface (cable 0), alone or behind an externally powered
  hub, including hubs built from two chips. Output-only USB synths are supported; the device must supply a MIDI 1.0
  streaming interface and may be more than MIDI, such as a sampler or audio interface.
  Track level, pan, audio modulation, insert FX, note FX and FX sends are disabled; MIDI Track allocates no
  audio voices or engine/FX working memory. Mute, solo, stop and sound/channel changes release outgoing notes.
- **Up to eight tracks:** tracks 1–4 can use any instrument, including MIDI Track; tracks 5–8 are MIDI-only.
  A blank song starts with four parts; Stage’s **Add track** adds the extra MIDI tracks when needed. Remove parts
  to use the FM-1 as a single synth. FM6 plays up to 16 voices; PROPHET plays up
  to eight voices per track in the default dual-core build (five if CPU1 is unavailable or disabled).
  ALGORITHM selects the track on every page. Running several eight-voice Prophet tracks together
  has not yet been stress-tested on hardware
- **Sequencer:** 64 steps per track with chords, ties, accent, slide and per-step chance; a piano
  roll of the steps; a drum grid (white keys = steps, black keys = lanes); motion recording of knob
  moves; unquantized live loop recording with overdub and optional quantization at take end; MIDI step entry; tied-note length,
  movement and deletion; eight-level manual step undo/redo; divisions from 1/32 to 4 bars;
  loading a sound never touches your patterns
- **Patterns:** 16 independent 64-step patterns on each of tracks 1–4 and eight on each of tracks 5–8, with up to
  four notes per step, ties, chance, drum hits and pattern-specific motion (64 automation events shared across the
  project). A pattern can carry its own sound
- **Songs:** up to 64 sections, each choosing a pattern or a rest for every track, with an elapsed-time ruler, blocks
  that span sections, up to four timed master punches per section, a sound per block and Loop song
- **Chord keys:** AUTO chooses scale-compliant Western chords with melodic context and smooth voice leading;
  AUTO2 keeps your played melody on top with stable harmony underneath;
  one finger also plays the scale's triads or sevenths, or fixed chord
  shapes), with voicings; on the keys, MIDI in, recording and the arpeggiator
- **Arpeggiator** with REPEAT and a beat LED, 60 scales and 15 tunings with a white-key mode, glide,
  MONO / LEGATO / UNISON
- **Modulation matrix:** 4 slots per track, MIDI controllers as sources
- **Mixer and effects:** track level, pan and synth voice spread, per-track note effects, a three-slot shared audio
  rack with CHAIN or SPLIT sends, 27 master punch effects and output protection
- **Quick layers:** hold GLO or SCL for shortcuts on the keys and knobs; double-press GLO to lock
  its layer. Repeated SCL taps navigate the scale pages. Multi-level undo (EDIT held); REC on every page;
  OCT+ confirms, OCT- goes back
- **Presets:** browse by category (BASS, LEAD, PAD, KEYS, ORGAN, STRING, BRASS, WIND, PLUCK, BELL, DRUM, FX), favourites or
  RECENT, with knob acceleration; factory presets, 384 shared user slots and 32 projects, named on the device, in one
  storage pool; a startup project and a template for new projects; projects from Melodee 1.0 or later load
- **Screen:** Melodee's own look: Rubik type, icons drawn for Melodee, every track in its own colour (the screen takes the
  selected track's, each knob a shade of it), eight palettes: NIGHT, DAY, CONTRAST, SUNSET, OCEAN, NEON, CANDY and LO-FI
- **Stage (HOME):** the selected track's own four knobs (its engine's: the Prophet's cutoff, resonance, filter envelope
  and release, the CZ-1's wave, DCW, detune and vibrato), the notes and chord it plays in front of the live waveform
  (the last voicing stays after release; a DRUM track lights its lanes as they hit), and a lane per track: its sound,
  its pattern (and the next one while it waits for the bar) and every step of that pattern as dots. An armed track's lane has a
  soft red border: breathing while it waits, flashing on each beat while it records. A knob turning shows its value
  in its cell, never over the picture
- **Lights:** one grammar for keys and buttons: dark nothing there, dim something there, bright happening now,
  breathing waiting. The keys that play glow (the scale's notes with QNT OFF, every key of a kit), a key lights up
  while its note sounds, MIDI in too, and the idle buttons glow; REC breathes while armed and waiting for the pattern start, PLAY while
  counting in; the HOME-held menu's LIGHTS sets the level (OFF: only what is pressed, engaged or selectable)
- **USB:** class-compliant MIDI in and out; one **Melodee** audio device handles playback and recording.
  Playback plays the computer through the FM-1; recording defaults to a stereo copy of the finished mix,
  including track effects, shared effects, punch FX,
  pan and output protection, taken before MASTER, so a low knob does not mean a quiet take. The HOME-held menu's
  **USB INPUT** selects **STEREO** or
  **4 TRACKS** (four isolated mono stems, after track effects/level, before shared effects and master).
  Stereo skips stem collection and halves capture transfer/packing work; no extra effects pass or resampling.
  Computer playback and the monitor click stay out of recordings. Both support 16/24-bit audio at 44.1 kHz.
  Playback's level is the HOME-held menu's **USB VOLUME** (0–100%, default 50) times the computer or phone's standard
  USB volume, with smooth level changes; their mute applies. It does not follow MASTER, and neither volume changes
  what is recorded.
  Each direction can be disabled with **USB AUDIO**. Changing USB options reconnects automatically; reselect the
  input in your DAW if needed. Switching between stereo and four-track modes changes the USB layout
  revision along with the channel count. No driver needed
- **System clock:** Melodee runs at 360 MHz, the clock the FM-1's boot loader sets, and never changes it. The
  OVERCLOCK menu of 1.3.x is gone: on some FM-1s its clock change left the device in UBOOT
- **MIDI:** USB, TRS and Bluetooth MIDI in; GLO > SYSTEM **ROUT** selects **CH1-4**, **CH5-8**, **CH9-12** or **CH13-16**.
  The panel abbreviates these as **1-4**, **5-8**, **9-12**, **13-16**. Only that range plays tracks 1–4
  (those in use), in order; other channels are ignored. **SEL** receives all
  channels on the selected track. **DRUM** (10 by default, any channel or OFF) redirects its channel to the
  first DRUM track only within the chosen range; without a DRUM track, normal routing applies.
  The keys send on the track's channel; pitch bend, sustain, panic;
  GLO > SYSTEM KNOB 1 shows the selected input's status (RX while it receives; instrument tracks accept every input;
  MIDI Track follows this selection and its TRS THRU option).
- **Clock and transport:** GLO > GLOBAL **CLK** chooses who keeps time. It is the device's setting: it survives
  power-off and loading a project does not change it. **INT** (default): the FM-1 leads. It sends MIDI clock on USB and
  Bluetooth, stopped or playing, with Start on PLAY and Stop on STOP. GLO + PLAY sends Stop then Start, PLAY from a
  cursor on SONG sends Song Position and Continue, and leaving INT sends one Stop. **USB**, **TRS** or **BLE**: the FM-1
  follows clock, Start, Continue, Stop and Song Position from that input and sends no clock. Song Position followed by
  Continue starts every pattern where playing from the top would put it; the FM-1 stays in its patterns and does not
  run its own SONG sections. Local PLAY uses the internal tempo until the selected input sends Start, Continue or Stop.
  Clock pulses alone do not take over, and if the leader has stopped, PLAY runs on the internal tempo until its next
  Start, Continue or Stop. Changing the clock source clears this transport selection. TRS is an input only, so no clock
  leaves through it
- **MIDI LEARN and controllers:** the HOME menu's **MIDI LEARN** gives another controller's knobs and buttons to the
  panel's own, on every page: touch a control, send a CC (a button also takes a note). They stay learned after
  power-off and travel in backups; **FORGET LEARNED** clears them. **MIDI KNOBS** (GENERAL or MINILAB) operates the
  eight panel controls from a controller
- **Bluetooth MIDI:** one BLE-MIDI connection, in and out, alongside USB and TRS. Hold HOME and choose **BLUETOOTH**.
  **Mode** picks how you connect: **CONNECT OUT** scans for BLE controllers and synths from that page; **VISIBLE**
  advertises as Melodee XXXX so a Mac, iPad or phone can connect. The radio's on/off state, the pairing and the last
  device stay across power cycles, and after a power-on Melodee looks for the last device until it connects. Bluetooth
  audio, two connections at once, Secure Connections pairing, wireless updates and editor or SysEx traffic are not
  included. See [Bluetooth MIDI](docs/BLE_MIDI.md)
- **USB Host:** Menu > **USB HOST** makes the USB-C port the host of a USB-MIDI keyboard, controller or synth, alone
  or behind a hub, instead of talking to a computer. The FM-1 supplies no USB power, so use a hub with its own supply or
  an OTG adapter that powers the device. It is not saved: every power-on starts as a normal USB device
- **Web:** editor for every parameter (with a 6-operator FM patch editor), step grid, mixer,
  preset library and FM6 voice editor; full backup and restore; return to the official firmware. The editor
  understands rests, continued blocks, 64 sections and Loop song; its arrangement view has four tracks, its pattern
  view shows eight patterns and its project command reaches slots 1–4. Timed punches and song presets are edited on
  the device, and replacing a whole arrangement from the editor clears them. Backups keep them all

## Feature feedback improvements

Thanks to [@aroum](https://github.com/aroum) for the detailed feedback in
[issue #39](https://github.com/keremimo/melodee/issues/39). These changes add:

- **Motion editing:** on SEQ > MOTION, KNOB 2 selects the lane, KNOB 3 selects the step,
  and KNOB 4 changes its value. Editing a step without a point inserts one at the held
  value. KNOB 1 controls motion playback. Hold SEQ and turn KNOB 2 to clear the selected
  lane, or KNOB 4 to remove the selected point.
  The lane’s OCT+ sheet also offers **Clear <parameter>**. Each edit or clear can be undone
  with EDIT held. Other parameters, tracks and pattern banks are preserved; song playback
  must be stopped before editing.
- **Picker popups:** hold HOME and choose **PICKER POPUPS > OFF** to edit named parameters
  inline. This device setting persists across restarts; action sheets and explicit list
  selection remain available. ON keeps the existing automatic picker for longer named lists.
- **UI feedback:** ON/OFF values have filled or outlined badges. SONG and SCALES put their
  titles on the right, and MOTION clears the entire page background when entering.
- **Installer:** choose a stable release explicitly. The flashing log scrolls within a bounded
  box, and the banner no longer names an outdated version.
- **Documentation:** the screen strip comes from the firmware renderer, and the hardware
  diagram matches the current buttons, HOME assignment, effects and shortcuts.

## Controls

![Current FM-1 controls in Melodee](docs/media/melodee-controls.svg)

- **SELECT** turns the pages of the open section (both ways); **MASTER** sets the volume,
  **ALGORITHM** picks the track (T1 up to the last one in use), and **PRESETS** browses its sounds. KNOB 1 moves across
  lists and grids, KNOB 2 moves down; on parameter pages KNOB 1–4 edit the four controls
- **BPM**, the song's **SWG** and the selected track's recording **QNT** are on **SEQ > TEMPO**:
  the project's, saved and loaded with it (power-on: the BOOT project's, the template's or 120);
  on GLO > GLOBAL, A4, BUDGET and CLK are the device's and stay when you load a project, while TUNE, and SYSTEM's
  MIDI and ROUT, come back at power-on but follow the project or template you load
- **GLO > WEIGHTS** sets how many BUDGET points one voice of **P5** (Prophet), **CZ-1**, **FM6** and **SID** costs;
  **WEIGHTS 2** has **DRUM**, **BUDGET** and **GUARD**. AUTO keeps the built-in cost; 1–15 replaces it, so a
  heavier weight lets fewer voices of that engine start. **GUARD ON** lets an audio overload cut releasing voices. With
  **OFF** (default) the audio may glitch instead, and an overload that lasts several seconds can freeze the panel and
  restart the FM-1. Device settings, kept across projects
- SCL, ENV, LFO, EDIT, GLO, SAVE, ARP and SEQ open their pages; press again for the next page.
  HOME returns home; on HOME, tap HOME again for its second page: the chord in the middle of a wheel
  of the twelve notes in fifths (the key's notes marked, the notes sounding lit in their track's colour and joined
  into the chord's shape), each track's level pulsing in the corners, the output's waveform and four octaves of keys
  lit as they sound. The knobs and octave buttons work there as on Stage
- **SELECT on HOME** turns what you choose in the menu (hold HOME): **HOME SELECT** BPM (default), MOD WHEEL (the
  selected track's, as MIDI CC1; also sent to MIDI out), LEVEL, SWING, TRANSPOSE, OCTAVE (the same shift as the octave
  buttons, −3 to +3), CHORD (the choices on the CHORD page), ARP RATE, PATTERN (the selected track's next pattern) or OFF.
  The header shows the value
- **GLO + SELECT** turns the menu's **GLO SELECT** on any page: the same choices, BPM by default
- **Held:** GLO and SCL open their quick layers; EDIT undoes, SAVE saves the project, HOME opens the menu, SEQ the PATTERNS grid with
  the song under it, REC captures (below).
- **Undo:** hold EDIT to undo a finished recording take or Capture (**UNDO RECORDING**; there is one such undo), else the
  last sound or pattern load; hold it again to go further back (up to 8 levels); while EDIT is held, OCT- undoes and OCT+ redoes. On the step pages EDIT's undo
  covers the step edits first
  When editing synth steps, SCL and EDIT use the editing controls below instead.
- **FX** opens the track's rack: three note-effect slots and a Shared row; SELECT visits the racks and occupied slots.
- **Tracks:** a blank song starts with four parts. On Stage, hold OCT+ for the sheet: **Add track** adds the next
  track, up to eight, with empty patterns and selects it. Tracks 1–4 open the sound browser (OCT− keeps the starting
  sound); tracks 5–8 open their MIDI channel controls, initially channels 5–8. **Remove track** removes the selected track after a question, stopped only: the tracks after
  it move down a place with their sounds, patterns, song sections, motion and recordings. Stage, MIXER, PATTERNS,
  SONG and GLO show the group of four containing the selected track. ALGORITHM cycles through every track; with
  SEQ held, the first eight black keys select tracks 1–8 directly. Menu > **UNUSED TRACKS** HIDE drops the greyed Add
  track rows so the tracks in use fill the screen; one track is then drawn large. Projects keep every track’s settings and patterns. Templates
  keep the track count and the first four parts’ settings; extra MIDI tracks start with their default settings
- PLAY starts and stops all tracks; REC arms or disarms the selected track without starting the
  transport. While playing, REC waits for that track's next pattern start and keeps recording
  across loops until tapped again or playback stops. STOP leaves the track armed for the next start.
  SEQ + pattern-key shortcuts arm one pass and automatically disarm at its end. While stopped and armed, the first
  key or MIDI note starts playback and records from step zero, skipping count-in.
  **REC + PLAY** arms and starts in one gesture, keeping recording active across loops
- On Stage, OCT− / OCT+ shift the octave (both: reset). Everywhere else OCT+ enters, opens or
  confirms and OCT− goes back. During synth step editing they move the step cursor
- Save a sound: stop, tap SAVE, choose USER and a slot, press OCT+ to open its sheet with
  **Save here** selected, then OCT+ again (name it with the keys)
- **Import SysEx:** a valid USB DX7, CZ-1, Prophet or Melodee preset opens its matching USER list,
  preserving the full native name. Choose a destination with KNOB 1, press OCT+ and choose **Import here**.
  A DX7 cartridge needs 32 consecutive slots starting there. Occupied slots ask before replacement;
  saving requires stopped playback. **Cancel import** leaves the slots unchanged. Imports do not load a track.
- **Bulk presets:** hold OCT+ and turn SELECT, KNOB 1 or KNOB 2 to select a contiguous range in USER
  or STORE. Release, then tap OCT+ for **Send selected** over USB SysEx, **Erase selected** (one confirmation),
  or **Clear selection**. Empty slots are skipped. Single-slot **Send** is also available in USER.
- **New song:** SAVE > PROJECT, move past the slots and **T** (the template) to **+** and press OCT+, stopped only (unsaved changes ask
  first). Set the key (KNOB 1 ROOT, 2 SCALE) and tempo (KNOB 3), OCT+; give each track a role with KNOB 1–4 (--
  for no track, KEEP, DRUMS, BASS, CHORDS, LEAD, PAD), OCT+ creates it: the tracks with a role, in order (all four
  KEEP to start with, or KEEP on as many as your template has tracks), your template's sounds (none saved: the
  power-on ones), a role's first sound where the template's does not fit it, every pattern empty. Add MIDI tracks from
  Stage's sheet afterwards
- **Hold SAVE** (or **SAVE + REC**) to save the project back to the slot it was loaded from or last saved to (`SAVED 02`), stopping
  the transport first; a new project opens SAVE > PROJECT on a free slot. **Autosave:** stopped and untouched for
  the **AUTOSAVE TIME** interval (5–60 seconds, default 15; no key, button, knob or MIDI), a project that has a slot saves itself there when it changed.
  Hold **HOME** and set **AUTOSAVE** to **OFF** to disable it (default **ON**). The choice survives power-off;
  manual saves still work
- **Capture:** while the transport runs and no track is recording, Melodee keeps what you play on the selected track;
  switching tracks clears it. Hold **REC** to write the selected track's last bars into its pattern, with their timing, velocities and lengths: an
  empty pattern takes 1, 2 or 4 bars (as many as your notes span) and its LEN follows; a pattern with notes takes its
  last LEN steps over what it holds. Hold EDIT to undo
- **Free take:** stopped, on an empty pattern, with nothing armed and CLK on INT, play a phrase and press and hold **REC**
  on the next 1. The press ends the loop; when the hold registers, the pattern plays it from the top. If every other
  track's current pattern is empty and you played more than one note, the tempo follows: the BPM nearest the current
  one that makes the loop 16, 32 or 64 steps. Otherwise the tempo stays and the loop is as short as your notes allow.
  A rest over 8 seconds starts again. Hold EDIT to undo; the tempo stays as set

### Browsing sounds

Turn **PRESETS** to open the sound browser. **KNOB 1** chooses the list and **KNOB 2** chooses a
sound: each engine's factory presets in engine order, followed by the shared user slots that use that engine.
The list can be **FAV**, **RECENT** (sounds browsed since power-on, newest first) or one category: **BASS LEAD PAD KEYS ORGAN STRING
BRASS WIND PLUCK BELL DRUM FX OTHER**. Every factory sound, the Prophet, CZ-1 and FM6 libraries included, has a
category; shared user slots take the category of a factory sound with the same name, otherwise the words in
their name (BASS, PIANO, STRINGS, ...). Each track remembers its own list; a track without one takes the last one
picked, kept with the device settings (RECENT is not kept).

**KNOB 4** chooses the engine and starts it from its init sound, nothing changed and dry (INIT PROPHET, INIT TONE,
INIT SID, FM6's INIT VOICE; DRUM its 808 kit), for designing a sound from scratch; each engine's init sound comes
first in its list. **Init sound** in the sound's sheet (OCT+ held) does the same for the
track's engine.

Knobs accelerate: a slow turn moves one step a detent, and a few clicks are one step each however quick. Only a spin
(four detents or more in a row) speeds up, to 3, 5 and then 8 steps a detent on wide values, so a quick half turn
sweeps 0–127; the tempo and lists of more than 256 entries go twice as far, so the end of a 400-sound list is a flick
away. Lists of names (waveforms, modes) never accelerate.
MENU > **KNOB ACCEL** OFF keeps every detent one step. While the list moves fast, the screen follows at once and the
sound loads when the knob rests, so a flick does not load every sound it passes; playing a key or changing the track
loads it at once. **OCT−** in the browser, or **EDIT** held afterwards, returns to the sound you had before browsing.

### Patterns and songs

Hold **SEQ** to enter **PATTERNS**. While the selected track is unarmed, the keys select tracks and patterns;
they do not play notes. Arming a pattern immediately restores normal playing, including while stopped or waiting
for the loop. Play a note to start recording immediately, or press **PLAY** to use the configured count-in.
When the take disarms, the keys return to selection. Holding **SEQ** also gives these selection shortcuts on other pages.

The white keys F3–G5 pick patterns 1–16 (F3–F4, patterns 1–8, on a MIDI track): the pattern playing is lit, the others
holding notes glow, the one waiting for the loop end breathes. Picking an empty pattern arms REC with it; on a
pattern with notes, hit its key twice quickly to arm REC. These shortcuts record one pattern pass
and automatically disarm. Selecting an empty pattern preserves existing explicit REC arming.
Hold a pattern key alone for a second: a small dialog asks what next: press it again to delete the pattern, another
pattern key to copy it there, OCT- to leave it. In the dialog the 4th and 5th black keys (C#, D#) blink: C# halves the
pattern (LEN /2, the steps past it kept hidden), D# doubles it (LEN x2, its steps, recorded notes and motion copied
after themselves; 64 steps at most). While the original pattern key or SEQ is held the dialog stays, its title saying
the length, so either can be pressed again; after a resize, releasing both closes it. On the pattern playing EDIT held undoes them. The first eight black keys select
tracks 1–8 directly (the selected one lit, an armed one breathing). **SEQ + SELECT** also chooses a pattern. While playing,
destructive edits wait for the track's loop end, as a pattern change does: deleting or clearing a pattern, clearing
its motion, copying over a pattern in use or the one playing (the header says **… AT LOOP END**, the pattern's key
breathes); STOP does them at once. Live edits (a note, a hit, ERASE, a motion lane) stay immediate. While playing, each
track changes at its own loop end. Selecting the active pattern cancels a queued change. STOP applies pending choices.

**SEQ > PATTERNS** (or hold SEQ) shows the selected group’s four rows, eight patterns to a page. A part's 16 patterns
are two pages, marked by dots over the numerals; a tick at the edge of a row says its pattern is on the other page.
The one playing is in the track's colour (with how far it has played), the one waiting is dashed, the others holding
notes show three bars; at the foot, the song as its sections' letters, the one playing lit (no song yet: the jam's).
**KNOB 1–4** pick that group’s patterns; SELECT goes on to SONG.
**OCT+** opens the selected track's pattern's sheet: **Set preset** and **Remove preset** (below); **Copy to…** frames
the place it goes on the track's row (the first empty one): that track's knob moves the frame along the row, another
track's knob jumps to that row and ALGORITHM picks any track; OCT+ copies there (over a pattern in use it asks first)
and OCT- cancels. To another track, steps, timing and recorded notes are copied, motion only between tracks of the same
engine, and the target keeps its own sound. **Delete pattern** asks, then empties the pattern, its notes, automation
and preset (hold EDIT to undo).

On **SEQ > SONG**, KNOB 1 chooses the section (up to 64), KNOB 2 the track, KNOB 3 that track's pattern or REST, and
KNOB 4 resizes the selected block into the following sections on that track: notes and automation continue through it,
trimming leaves rests, and extending stops at another occupied block and can add empty sections at the end. A ruler
above the blocks shows elapsed minutes:seconds. A rest leaves that track silent while tails decay.
OCT+ opens Set preset, Remove preset, Set rest, Copy to…, Move to…, Add empty section, Loop song and Punch FX. Hold OCT+
for Insert empty section, Duplicate section, Move section, Copy sections, Delete section, Loop song, Punch FX, Take jam
and Clear song; hold OCT+ and turn KNOB 1 to select a phrase. EDIT held undoes song edits, and EDIT + OCT− / OCT+ undo
and redo up to eight of them. **Jam to song:** from PLAY on, every loop of track 1 logs all tracks’
patterns as a section (the same patterns again: a repeat), so switching patterns while you jam writes a song;
hold **REC** on SONG, or choose Take jam, to turn the logged jam into the arrangement (over a song with sections: confirm).
PLAY starts at the selected section, including the position inside a long block; a note still held at that point plays
from there. Sections change all tracks at track 1's loop boundary and the final section stops, unless **Loop song**
(saved per project, default off) returns it to section 1; PLAY still stops it. STOP returns to the patterns selected before
SONG.

**Timed punch FX:** tap **FX** on SONG, or choose Punch FX on its sheet, to place master punches in the selected section:
up to four per section, any of the 27 punch effects, with START and END step numbers. START 5 / END 8 covers steps 5
through 8, on every section repeat. Effect-coloured spans show inside the song blocks, and PLAY auditions them with a
playhead. Edits need the transport stopped; holding a live FX key overrides the lane until you release it.

**A preset for each block or pattern:** **Set preset** on SONG gives one track's block its own sound, across its
continued sections; on PATTERNS it gives a pattern its own sound. Playback uses the song block's, then the pattern's,
then the track's sound, and STOP returns to the track's. Each assignment is an independent copy, native patches
included, so later library edits cannot change the song: up to 64 distinct copies, subject to memory and the project's
saved size.

Project saves and complete backups include every pattern and the arrangement. About 1,450 set steps fit across a
project's patterns: an edit past that is refused with **PATTERN STORAGE FULL**, so the music can always be saved. A
save that still does not fit says **PROJECT FULL** and preserves the previous saved copy; a full storage pool says
**STORAGE FULL**, and erasing a project frees its space.

### Note editing

**SEQ > NOTES** is the single editor for entered steps and recorded performances. Press SEQ to
open it; tap SEQ again to reach PATTERN, TEMPO and the other sequence pages. The piano roll
shows recorded notes at their original timing alongside ordinary notes and continuous tie tails.
The highlighted note has a bright outline; the playhead is a separate moving line.

- **SELECT** keeps its global job: turning the SEQ pages. **KNOB 1 STEP** walks every interval,
  including empty ones, and visits separate chord pitches or repeated hits one at a time. Going
  backwards lands on the previous interval's last note.
- **KNOB 2 PITCH** changes the highlighted pitch, heard with NOTE PREVIEW on. On an empty step the screen says
  **SELECT A NOTE**: PITCH never adds a note. While stopped, playing keys or MIDI enters a note or chord, then
  advances when released; while the sequence plays they only play. Playing on a recorded
  interval auditions without replacing the take. During live recording, keys and MIDI record normally.
- **KNOB 3 LENGTH** extends or shortens a note at hard quarter-step boundaries (0.25, 0.50, 0.75,
  1.00, 1.25…), also while the sequence plays; hold **ENV** for 1/16-step boundaries. Adjusting an ordinary step note while stopped
  converts its chord and ties into precise timed notes, retaining their pitches and velocities.
  Recorded chord pitches then have independent lengths. Held-key entry and ENV + SELECT retain
  their whole-step tie controls for manual notes.
- **KNOB 4 VEL** adjusts velocity from 1 to 127. Turning it on an accented manual note makes the
  displayed velocity its playback velocity. Hold **ENV** and turn KNOB 4 to switch a manual note's
  **SLIDE** on or off; the card changes to SLIDE while ENV is held.
- **PRESETS** zooms around the selected interval from 16 steps down to one. Selection stays put.
- **OCT+** places a note or drum hit in empty space, or opens the selected note/hit's sheet for
  Length, Velocity, Chance, Slide, Move, Copy and Delete. OCT− closes it or goes back.
- Choose **Move note** from the note's sheet, then turn **KNOB 1** to move it while stopped.
  Note durations and velocities stay intact; moving into an unselected manual note or tie is blocked.
  Hold **ENV** and turn SELECT or KNOB 1 to resize instead.
- Hold **OCT+** and turn SELECT, KNOB 1 or KNOB 2 to select a range; turn **KNOB 1** to move its notes
  at quarter-step boundaries, preserving relative timing, durations and velocities. **KNOB 2 PITCH**, **KNOB 3 LENGTH**
  and **KNOB 4 VEL** change every selected note by the same amount, so the intervals and differences stay; a turn stops
  where the first note meets its limit, and a run of turns is one undo. Tap or hold OCT+ for **Move: KNOB 1**,
  **Copy: KNOB 1**, **Quantize**, **Delete selected** or **Clear selection**. A single note's sheet offers **Move note**
  and **Copy note**; choose either, then turn KNOB 1 to place it or KNOB 2 to change its pitch (in Copy mode KNOB 2 makes
  the copy in place first and pitches the copy). After copying, KNOB 1 moves the duplicate; OCT- finishes the move.
  Copies and moves wrap around the loop. Hold OCT+ without a range to open the pattern tools: **Clear pattern**,
  **Clear motion** and **Quantize**, which snaps
  the pattern's note onsets, or only the selected range when one exists. On the Quantize row, KNOB 1 chooses
  **1**, **0.5**, or **0.25 step**, and OCT+ applies it. Durations and velocities stay intact; EDIT held undoes it.
- Tap **EDIT** to delete the highlighted pitch. Recorded deletion affects just that hit; manual
  chords retain their other pitches and ties. Deleting the final manual pitch clears its tie tail.
  Using another control while EDIT is held consumes the tap.
- While the selected track is recording and playing, **hold EDIT to erase**. The current step and
  each step the playhead crosses lose their notes, including recorded hits, drum hits and tied
  notes already sounding. The header reads **ERASING**; release EDIT to stop immediately.
  Keys and MIDI still audition while erasing, but do not record new notes. The gesture stays on
  the selected track and bank; leaving NOTES, changing track/bank or stopping recording cancels it.
  This is live recording: it starts a fresh edit history, so the eight-edit undo does not restore
  an erased pass.
- Hold **EDIT** to undo. **EDIT + OCT− / OCT+** undo/redo up to eight edits, restoring note data
  and focus. A new edit clears redo. Recording, external edits, changing track, bank or loop length
  start a fresh history. With no manual edit to undo, held EDIT retains sound/pattern-load undo.
  Fractional manual conversions and grouped moves/copies have one complete undo/redo snapshot.
  Starting playback releases that temporary snapshot; these transforms require stopped playback.

Recorded properties and deletion are editable during playback; stop live recording before editing
those notes. Live recording follows the playhead; ordinary playback leaves the editing focus alone.
The screen shows the four knob controls plus selection, zoom, movement and deletion hints.
The DRUM grid retains white-key step entry and black-key lane selection for manual patterns;
recorded drum performances use the same precise NOTES piano roll and individual-hit controls after
recording stops. During live drum recording, the grid and lane keys stay in place.

Armed live recording preserves played timing, velocity and each note's held duration, including
repeated hits within one step and overlapping chord notes with different releases.
**SEQ > TEMPO > QNT** defaults to **OFF**, preserving captured timing. Choose a division to
quantize the new take's onsets to a swung grid when recording finishes. Note lengths and velocities
stay intact; the piano roll and playback use the committed timing. Changing QNT afterward chooses
the next take's grid. An occupied manual step leaves the take intact and shows **QNT STEP OCCUPIED**.
This is independent of scale/key-map QNT on SCL. Track GATE controls manually entered steps.

Project saves, backups and bank copies preserve edited performance events and their stored timing.
User-preset patterns and the ordinary step-edit protocol carry only the grouped step overview;
external overview edits can replace a recording group with ordinary step sequencing.

A project holds **1,024 timed notes shared across all its patterns**. A chord uses one entry per note.
Distinct repeated hits are separate entries; repeating the same pitch at exactly the same time
replaces that event. **RECORDING FULL** leaves existing recordings intact; clearing or replacing
recorded steps makes space for new takes. Notes held longer than 128
nominal steps are capped at that duration.

Each track has **three note-effect slots** for **Note tail** (envelope release) and
**Note echo** (note repeats with tempo divisions and velocity decay), followed by a
**Shared** row. Audio processors run in the shared rack. Press **FX** for the track's
rack; KNOB 2 selects its row, KNOB 1 the effect, and KNOB 4 its amount. OCT+ opens the
selected slot, its effect picker if empty, or the shared rack; SELECT visits the racks
and occupied slots. Note tail has its single REL control on the rack; Note echo has
LEVEL, TIME and DECAY on its page.

The shared rack's audio choices are **Phaser, Width, Formant, Tape, Spit, Room, Reverb,
Chorus, Drive, Crush, Flanger, Pedal phaser and Pedal chorus**, grouped into Space,
Motion, Dirt and Colour. OCT+ on an empty shared slot opens the effect browser: KNOB 1
selects a family, KNOB 2 an effect, and OCT+ confirms. Audio processors in older projects' track
slots load OFF; recreate them in the shared rack and set the track's send.

Phaser sweeps all-pass sections, Width processes the left side with the right
dry, Formant makes vowel shapes, Tape drifts smooth crossover filters, and Spit
retunes a resonant saturated band. These filters require no audio delay buffer.
**Room** retains its damped four-comb sound at 11.025 kHz and **2 KiB per slot**;
its controls are MIX, SIZE, DECAY and TONE. **Chorus** uses two modulated stereo
taps at 44.1 kHz and **2 KiB per slot**, with MIX, RATE and DEPTH controls.
OFF / MIX 0 fades to dry and frees their buffer. A failed allocation leaves the
slot dry and shows MEMORY FULL; switch it off and on to retry.

**Shared** opens three shared audio slots, with CHAIN or SPLIT routing and a
RETURN level. In CHAIN, each track's SEND feeds the three slots in series. In
SPLIT, each shared slot has its own track send. Only one shared REVERB can be
active. Effects, routing and send levels save with projects and templates; sound
changes preserve them. Four mono USB stems are taken after each track's effects
and level, before the shared rack; the stereo master includes the shared return.

**SLOOP master punch FX and REVERB are available.** Hold FX and press any of
its 27 keys for loops, reverse, tape stop, half speed, filter sweeps, crush,
aliasing, gate, echo, wobble, band kills, rewind, octave up, flanger, auto-pan,
freeze, mono or fade. Double-tap FX to lock the layer; tap it again to close.
Release the effect key to restore dry audio. KNOB 1 browses the key reference.
The effects process the complete stereo master, including shared returns and
USB stereo capture. They do not alter notes or instrument patches. To time them
in a song, see **Timed punch FX** above.

SLOOP's **REVERB** replaces Echoverb at effect ID 8, with SIZE (decay), DAMP
and TONE in the shared rack. It has a mono input and a stereo return at
44.1 kHz, using 19,396 bytes per active slot. Echoverb's DSP and 60,340-byte
allocation are removed. Existing ID 8 slots now play the new reverb; the other
effect IDs and routing stay intact. FREEZE uses this reverb in the optional
punch allocation, with no second tank.

The shared rack also offers SLOOP-style **DRIVE**, **CRUSH**, **FLANGER**,
**PEDAL PHASER** and **PEDAL CHORUS**. DRIVE exposes DRIVE, TONE and SHAPE
(SOFT, HARD, FOLD or FUZZ) with unity output level; CRUSH has BITS and ALIAS
with bit-depth and sample-rate readouts and a fixed protective low-pass.
The swept effects expose RATE, DEPTH and signed RESO. They preserve stereo,
process equal mono input once until stereo arrives, and run on the
CHAIN/SPLIT shared returns. Shared swept returns exclude the pedal's dry
half. The existing PHASER/CHORUS remain distinct choices: the normal CHORUS is
cheaper in host instruction measurements, while PEDAL CHORUS offers feedback.

Buffered punches request 32 KiB while in use. MEMORY FULL / FX MEMORY indicates
insufficient working memory. Hold FX briefly before reverse/rewind so the
optional history contains past audio. See [implementation and key map](docs/SLOOP_PUNCH_FX.md).
Audio Echo ID 6 stays retired and loads OFF. Note tail and Note echo remain note
inserts. The old FX RATE fidelity setting is removed.

With **CLK TRS**, **CLK USB** or **CLK BLE**, musical timing follows MIDI clock pulses directly, so tempo
changes do not shift the pattern. DIV sets the pattern's step length, while TEMPO QNT independently
selects the grid committed at recording end. The DRUM grid keeps its white-key step and black-key lane controls.

### Startup and compatibility

On **SAVE > PROJECT**, KNOB 1 and KNOB 2 move through the slots 01–32, **T** (the template) and **+** (New song).
OCT+ opens a slot's sheet: Load, Save here, Rename, **Boot** (load that project at power-on; the slot shows a Boot mark)
and Erase. The template's sheet offers Load template and Save as template: your sounds and settings as the template for
new projects, with empty patterns and its number of tracks. With no boot project, power-on uses the template when one
is saved, else four tracks with the default sounds (It's a Prophet, FM6 SOLID BASS, CZ-1 SYNTH.LEAD 1 and the 808 kit).
A4, BUDGET and CLK are device settings: they survive power-off and stay when you load a project. TUNE, MIDI
and ROUT persist between starts, but loading a project or template applies its own. DRUM is the
device's own setting.

For handpans and other instruments with a different concert pitch, open **GLO > GLOBAL** and turn
**KNOB 1 A4**: **400–480 Hz**, in 1 Hz steps, with **440 Hz** as the default. Set **432 Hz** for an
A=432 instrument and leave **TUNE** at 0; TUNE still adds a fine offset in cents. A4 retunes all
pitched engines, including FM6 and CZ-1, and takes effect on held notes. It is saved with device
settings and stays selected when loading projects, templates or presets. MIDI note numbers and
incoming computer audio are unchanged; external MIDI instruments need their own tuning adjustment.

Projects and preset banks share one storage pool. A project takes only what it holds, typically about two 4 KB
sectors, and an empty slot takes nothing; the selected slot shows the room left in KB. A save finishes writing before
it replaces the old version, so an interrupted save keeps the previous one. Projects hold every pattern, their timing,
the arrangement, punches, song and pattern presets and automation, in the formats FBKM to FBKQ, which older firmware
cannot read and may overwrite.
Projects from Melodee 1.0 or later load, songs included, with patterns 9–16 empty; they keep their full size until
saved again, and a dense one that does not fit the new format is saved in its earlier format while patterns 9–16 stay
unused. Anything saved before Melodee 1.0 shows **OLD FORMAT** and stays untouched until you choose to replace it.

Factory sounds, the Rubik font and the Bluetooth radio program live in a resource region apart from the application.
The update package carries it and the web installer writes it. If it is missing, the FM-1 says **Setup unfinished** at
startup and your own sounds stay; press **Finish setup** in the installer. From 1.5.1 or earlier through Firmware Hub,
install twice: the first install's firmware moves the old preset banks out of that region, and the second writes the
factory sounds.

User sample slots USR1–3 and sample uploads are removed; their flash space now stores projects.
SAMPLE, GRAIN, SLICE, OBXF and the custom drum kit are removed; DRUM provides synthesized 808, 909, SID, CR78 and
FM kits. Earlier sample data is overwritten as projects
are saved. Complete backups with nonempty user samples require firmware that supports those slots.
All engines use **one bank of 384 user presets, U001–U384**. Every slot can hold any engine:
fill the entire bank with CZ-1 tones, Prophet programs, FM6 voices, SID sounds, drum sounds, or any mix.
**SAVE > USER**, **FM6 > STORE**, and **P5 STORE** all show these same slots, including presets
made with other engines. PRESETS groups user sounds beneath their own engine's factory tones.

First boot converts the preceding preset banks automatically. A dedicated startup screen shows
**MIGRATING PRESETS**, progress, and **KEEP POWER CONNECTED** before conversion begins.
Update cleanup uses the same screen. If migration fails, the error stays visible:
**OCT+** keeps the presets and continues, with preset writes protected until conversion succeeds;
**OCT-** offers **wipe all user presets and continue**, followed by a separate OCT+ confirmation
(OCT- goes back). Wiping clears user presets for every engine; projects, settings and factory
sounds remain. A completed wipe ends migration retries and makes all shared slots available.
If power is interrupted after the wipe choice is committed, startup resumes the wipe.
Later boots skip conversion once the banks are updated. Update cleanup errors offer continue/retry
without a preset wipe option.

Saving keeps the complete native voice and the sound's envelopes, modulation, voice controls and
stereo spread. Loading keeps the destination track's mix, effects, scale, arpeggiator and notes.
The web editor has one shared bank; native .syx imports identify their engine automatically and
check occupied slots across every engine before offering an overwrite. Native exports retain the
manufacturer's voice format; JSON bank exports also retain the Felucca sound parameters.

The first boot converts the immediately preceding general, FM6, CZ-1 and current Prophet banks
using atomic A/B writes. Names, native bytes and favorites survive; slot numbers are reassigned
within the shared bank. A failed conversion keeps its source data and blocks further preset writes
until conversion succeeds. Unsupported older formats remain protected as **OLD FORMAT**.
The retired Prophet bank format is still ignored. Full backups contain all shared slots, and the
current editor can restore preceding complete backups. Older firmware cannot read the new bank
format; use a backup made before conversion when returning to an older version.

## Engines

In the order the device lists them:

CZ-1, FM6 and Prophet use the FM-1's native single-precision FPU for continuous
signal arithmetic. Patch bytes and precise integer phase counters remain intact.
CZ-1 evaluates the chip's phase functions continuously; FM6 retains the MARK I
and OPL ROM quantization, with float buses, gains and feedback. Float rounding
and fractional feedback mean FM6 is no longer sample-exact against Dexed.
Prophet's filters, envelopes, oscillators, sync and Poly-Mod now keep fractional
state until the final PCM conversion. Its SSI/Curtis models still require audio
calibration; the FPU conversion does not establish hardware fidelity.

- **PROPHET**: Sequential Prophet-5 Rev 4 programs, eight voices per track with the default
  dual-core build (five if CPU1 is unavailable or disabled): oscillators A and B (saw,
  pulse, B triangle, low-frequency and keyboard switches), hard sync, Poly-Mod, LFO and noise wheel
  modulation, the SSI (Rev 1/2) or Curtis (Rev 3) four-pole filter, filter and amplifier envelopes,
  Vintage, glide and unison. Each voice uses two of the shared voice slots with CPU1 online,
  or three with serial rendering
- **FM6**: classic 6-operator FM (Dexed-based): 32 algorithms, a full patch per track edited in the
  web editor or on the device; operator frequency, levels, envelopes and scaling, pitch envelope,
  LFO, STORE and DX7 SysEx; an algorithm chart on screen. The main knobs control MLVL, MRAT,
  MEG and DTUN. PRESETS selects the operator on operator pages. Algorithms 4 and 6 use three- and two-operator feedback loops in MARK I; MODERN and OPL
  use OP6 self-feedback, so 4 / 6 sound like 3 / 5 in those engines. Set ENGINE to MARK I on
  FM PORTA and raise FB above 0 to hear the longer loops; the algorithm chart follows ENGINE.
  Each track keeps its own patch and function settings (MODERN / MARK I / OPL, pitch bend,
  portamento, wheel, foot, breath and aftertouch), saved with the project and the template
- **CZ-1**: native Casio tones, with separate eight-point pitch, timbre and volume envelopes on each line
- **SID**: a Commodore MOS 6581 / 8580 per note, modelled at the register level after reSID: three oscillators on the 16-bit frequency register (pulse width 12 bits, the 23-bit noise register, ring modulation, hard sync, combined waveforms sampled from real chips), the chip's envelope generator (16 rates, exponential decay, the ADSR delay), each revision's DACs and cutoff curve, the 6581's thump through the C64's output stage; 32 factory presets. MODEL C64 6581 / C64 8580 plays the track as one channel of a C64 tune: one voice, with frequency, pulse width, cutoff and resonance written once a PAL frame (50 Hz) as a player routine writes them; in POLY a held chord is arpeggiated on that voice, one note a frame, with one gate and envelope for the whole chord
- **DRUM**: synthesized TR-808, TR-909, SID, CR78 and FM kits with the General MIDI key map. Every drum has its
  own tuning, decay, tone, attack/snappy and level controls; recorded hits can override pitch and length.
  KIT SID plays the track as a C64 drum routine on one 6581: its three voices take the hits, each drum a
  50 Hz frame program (waveform, frequency slide, gate) on the chip's envelope; TONE and RES set its filter
  for kick, snare, toms and clap; DIGI ON plays kick and snare as 4-bit samples on the volume register
  ($D418), synthesized at build time, and the voices ringing meanwhile follow that volume as on a C64.
  Two factory kits: SID KIT (every drum on the chip's voices) and SID DIGI (DIGI ON).
  KIT CR78 is a late-1970s rhythm box after the CompuRhythm CR-78's voice list, built from the 808's circuit pieces and
  not measured from a unit, with tambourine, cowbell, conga, bongos, claves and maracas; HATS (HAT or METAL, its metal
  beat) replaces KICK on the HIT page. KIT FM is two-operator FM drums with noise. Both play all eight lanes on one
  voice, like the SID kit

ANALOG, DIGITAL, PHASE, VOICE, NOISE, TRIO, WHEEL and PHYS are retired. Their engine IDs, saved edit
values and favourite bits remain reserved; old tracks using these engines are silent. PROPHET replaces
ANALOG in the engine list, and track 1 powers on with PROPHET FUNK BASS II.

PROPHET opens on It's a Prophet 5. PRESETS lists INIT and Sequential's 200 factory programs,
then the shared user slots containing Prophet programs. In the web editor,
choose PROPHET to edit a track's program field by field, read and send it, import or export .syx
programs and banks in Sequential's format, and manage the user slots. Calibration, storage and format
notes: [docs/PROPHET5_PROTOTYPE.md](docs/PROPHET5_PROTOTYPE.md).

The DIGITAL engine of 0.9 has been replaced by FM6: projects and presets with DIGITAL sounds load
as FM6 sounds converted from them.

CZ-1 opens with a native INIT TONE; PRESETS then lists Casio's 64 CZ-1 preset tones (A-1 BRASS 1 to
H-8 TYPHOON SOUND). Shared user slots start empty on a fresh device. Imported Casio tones use
their original oscillator and six eight-point envelope parameters.

**Native CZ-1 SysEx**: choose CZ-1 in the web editor, then **CZ-1 native patches → Import .syx**.
Select a tone from the imported bank and **Send to track**. **Read track** retrieves its original tone;
**Export .syx** writes a CZ-1-compatible tone. **Add to library** retains it for later use.
In **User presets**, choose **CZ-1**, then import .syx into free native slots or save the current track's
native tone. Export writes the collection as Casio frames. The device scrolls these tones in PRESETS;
there is no BANK / PTCH selection page. Full backups include all 384 shared slots.
Both lines have separate eight-point DCO/DCW/DCA envelopes, including sustain,
end points, velocity sensitivity and key follow. The original 144-byte CZ-1 tone survives user presets,
projects, templates and library export; it is not reduced to common ADSR values. Compatible 128-byte
CZ tones are accepted with CZ-1 defaults for fields they lack. See [format and fidelity notes](docs/CZ1_SYSEX.md).

Native mode uses the documented uPD933 phase functions, rate law and logarithmic DCA response.
Vibrato timing, key follow, velocity response, DAC behavior and output filtering still need hardware
calibration; this build does not establish near-identical CZ-1 audio.

SAMPLE, GRAIN and SLICE and all recorded sample material have been removed. Engine numbers 4, 8
and 13 remain reserved so existing projects do not accidentally select another instrument. Old tracks
using those engines are silent until another sound is chosen. Historical separate GM drum parts load
as the synthesized 808 kit.


## Scale keyboard

**Scale, tuning, ROOT (key note), and scale/key-map QNT apply to the whole project.** Changing them on any track
updates every track. Drum tracks keep their drum note mappings and bypass scale quantization and tuning.
TRN remains per track. Projects and templates save the shared settings; older projects with different
roots per track use the selected track's root when loaded.

The first **SCL** page is **SCALES**, a browser with full names and note counts.
**KNOB 1** selects a family (or ALL / FAV), **KNOB 2** browses that list,
**KNOB 3** sets ROOT beside SCALE, and **KNOB 4** sets QNT.
The **PRESETS** knob also browses scales on this page. Family changes select the first
matching scale when the current one is outside the family; an empty favorites list keeps
that scale and shows how to add it. Device favorites survive power-off.
Press **SCL** again for the settings list: Root, Scale, Tuning, Quantize, Transpose and Favourite
(MPC degree with QNT MPC). **KNOB 2** picks a row and **KNOB 1** changes it; on Favourite that saves
or removes the active scale without leaving it. **OCT+** opens Scale's browser or Tuning's list.
Press **SCL** once more for CHORD.
The web editor adds family filtering, search by full or short name, and favorites saved
in that browser. Its filters keep the active scale until another is selected;
browser favorites and device favorites are separate.

On the **SCL** page, set **QNT** to WHITE to play the selected scale using only the
white keys (SNAP keeps every key and moves it onto the scale: down on 12-tone scales, to the nearest degree on microtonal ones). C4 plays **ROOT**; consecutive white keys play consecutive scale notes
above and below it. Black keys are silent, including during live recording and
step entry. **TRN** transposes the resulting notes; the octave buttons shift them
by full repeat periods (octaves for the original scales). Set QNT to OFF for the normal chromatic keyboard.

Available scales: chromatic (CHR), major (MAJ), natural minor (MIN), Dorian (DOR),
Mixolydian (MIX), major pentatonic (PEN), minor pentatonic (MPEN), harmonic minor
(HARM), Phrygian (PHRY), Lydian (LYD), Locrian (LOC), ascending melodic minor (MEL),
minor blues (BLUES), whole tone (WHOLE), half-whole diminished (DIMHW), and
whole-half diminished (DIMWH). Scales with other than seven notes continue across
the white keys without repeating notes; their roots need not fall on every C key.

The list also includes the six maqam scales (Rast, Bayati, Hijaz, Saba, Husayni and Sikah), 12-tone
scales like those above, and **38 microtonal selections**, for **60 scales** to choose from:
selected equal divisions from 5 to 53, just intonation, harmonic scales, Partch, shruti, gamelan
examples and Bohlen–Pierce. See the [complete catalogue and playing notes](assets/scales/README.md).

**Tunings.** A scale says which notes are used; a tuning says what pitch they have. The **Tuning** row
in SCL's list sets it for the project, on any 12-tone scale and in every QNT mode: Equal, Just chromatic,
7-limit just, Pythagorean, Meantone 1/4, 1/3 and 1/6, Werckmeister 3, Kirnberger 3, Vallotti, Young 2,
Rast, Bayati and Saba (these two share one tuning), Husayni and Sikah. The temperaments stay fixed on C, so each key keeps
its colour; the just and maqam tunings are built on ROOT + TRN. A key keeps its note, so note names, chords,
AUTO and recordings work as on any 12-tone scale, and the octave under the rows shows each key off its line
by its cents, flat lower. MIDI OUT sends those notes without the tuning. Picking a maqam scale also sets its
tuning, so Rast at QNT OFF plays E and B a quarter tone flat on the chromatic keyboard; leaving it puts Equal
back, unless you changed the tuning meanwhile. A microtonal selection tunes itself: the row hides and its value
waits. Projects and templates save the tuning; loading a sound leaves it alone. The web editor has the same control.

**Microtonal selections.** QNT WHITE, ALL and MPC play consecutive degrees;
SNAP rounds the keyboard and incoming MIDI pitches to the nearest scale degree. QNT OFF bypasses
microtonal tuning. ROOT and TRN shift pitch in ordinary semitones. The octave buttons,
ARP OCT and chord voicings move by the scale's repeat period (3:1 for Bohlen–Pierce).
Microtonal notes read by the semitone they sound nearest and the cents off it, such as E4-14
(on a page's cell, -14c over E4), and retain separate identities when several degrees fit inside
one semitone. Recordings and projects store these degrees, not the names. DIA3 and DIA7 stack every other
degree; fixed chord shapes aim at just ratios (a major triad at 4:5:6), each note the scale's nearest degree.
MIDI OUT sends the semitone nearest each pitch, ROOT and TRN included, so an external synth plays
the closest twelve-tone notes without sharing the tuning. A release goes to the note its press
sent. Degrees that share a semitone strike it again, and it ends with the last of them.

**Older projects.** The ten twelve-note tunings and the six quarter-tone maqams used to be scale entries.
A project on one keeps its stored scale and plays the same notes and pitches as before: it reads as a scale
(Werck3, Rast-D), has no Tuning row, and QNT OFF still bypasses it. SCALES lists the entry only while it is
selected; once you leave it, pick a scale and a tuning instead. One thing does change: fixed chord shapes on
these entries, as on every microtonal selection, now aim at just ratios, so a fixed chord played on such a
project can land on different notes. DIA3, DIA7 and notes already saved stay as they were.

QNT **ALL** plays the next scale note on every key, black keys included. QNT **MPC** routes MPC Sample
Bank **E → track 1**, **F → track 2**, **G → track 3** and **H → track 4**, on any MIDI channel,
overriding ROUT and the DRUM channel for notes. Each melodic bank's 16 pads play successive scale degrees;
**DEG** in the SCL list sets the degree pad 02 plays (1 = ROOT), with pad 01 one degree below it.
On Stage, the octave buttons shift only the selected track's bank (−3 to +3); press both to reset
that bank. The header and button lights show its octave. Each bank keeps its setting when switching
tracks or sounds, and projects/templates save all four settings. Outside MPC mode the shared keyboard
octave stays independent. The default program map is E: MIDI 100–115,
F: 116–127 then 0–3, G: 4–19, H: 20–35. Banks A–D and banks for absent tracks are silent.
Use the MPC's default pad map and enable Pad MIDI Out (Always, or Empty for empty pads).
WHITE and ALL map incoming MIDI as the keys, without the octave buttons.
ROOT, SCL, QNT and DEG are shared by all tracks; TRN stays per track. DRUM tracks automatically
use the finger-drumming layout below in their assigned bank. Drum pads ignore bank octave, ROOT, TRN
and DEG so each pad keeps its sound; the native keys retain their chromatic drum map and octave.
Other kits and slices keep their own pitches. Controllers retain their MIDI channel routing;
sustain and panic also follow notes already held by that channel across banks.
Playing an MPC pad automatically selects its track, so the controls and octave display follow the
most recently played bank. MPC input does not show the “MIDI IN → T…” notification; normal MIDI keeps it.

MPC DRUM layout for 808 and SID, viewed from above (pad 01 is bottom left):

| Left | Middle left | Middle right | Right |
| --- | --- | --- | --- |
| 13 Conga low | 14 Conga mid | 15 Conga high | 16 Clave |
| 09 Tom low | 10 Tom mid | 11 Tom high | 12 Maraca |
| 05 Closed hat | 06 Open hat | 07 Cowbell | 08 Cymbal |
| 01 Kick | 02 Snare | 03 Clap | 04 Rim |

The 909 keeps the same main positions: pad 07 is Ride and 08 is Crash. Its extra pads repeat useful
hits: 12 Ride, 13 Kick, 14 Snare, 15 Closed hat and 16 Open hat. Each pad retriggers the hit even
while its duplicate is held. CR78 and FM use the 808's pad positions and play their own sound for each; on CR78, for
example, 03 is its tambourine. Normal MIDI drum notes outside MPC mode and existing recorded patterns keep their GM mapping.

On the **CHORD** page, CHRD picks the chord keys (OFF, the scale's triads or
sevenths, a fixed shape, AUTO or AUTO2) and VOIC the voicing.

**AUTO** chooses three- or four-note chords using only pitches in the selected Western scale
(the first 16 scales, including pentatonic, blues, whole-tone and diminished). It prefers familiar
triads, uses suspended or seventh chords when supported by the melody or the previous chord,
and favours a dominant seventh for ii/IV → V and a triad for V → I when the scale permits them.
Each key supplies the chord root; an out-of-scale root takes the scale note below it, or the next
available note at the bottom of the MIDI range. TRN shifts the complete harmonic scale.
CHR permits all twelve notes and defaults to major triads; it does not assume a hidden major key.

With VOIC CLOSE, AUTO chooses nearby inversions to connect chords smoothly. OPEN, INV1, INV2 and
+OCT override this automatic voicing. At MIDI endpoints it moves the complete chord by octaves
instead of dropping notes. Recent chords and melody on other unmuted melodic tracks with CHRD OFF
guide the choice; live, arpeggiated and sequenced melody onsets are remembered for two beats.
Held live notes and sounding step notes also count. Drums, slices, microtonal tracks and generated
chords do not supply melodic context. AUTO chooses at each press and freezes the notes through
release, sustain and strumming. UI previews do not change its history. A two-beat pause, STOP,
panic or a scale/root/transpose/layout/voicing change starts a fresh harmonic phrase.

The CHORD page shows the chosen chord name. When no supported named chord fits a root, AUTO uses
a three-note in-scale collection labelled `set`, rather than adding forbidden pitches.
This is automatic accompaniment, not recognition of a song's intended chord chart. Mono modes play
only the mapped root and kits retain their own mapping. AUTO plays the input note alone for
microtonal selections; use the existing DIA3/DIA7 or fixed modes there. A tuned 12-tone scale and the
six maqam scales are not microtonal selections: AUTO and AUTO2 work on them. Existing chord mode IDs,
saved songs and manually recorded notes retain their meaning. Recordings store the chosen notes,
so playback reproduces the take rather than reharmonizing it.

**AUTO2** is the second automatic option, for playing a tune with harmony underneath.
The key supplies the melody, rather than the chord root: its mapped note is always the highest
note. AUTO2 chooses a familiar three-note chord containing that melody, entirely within the
selected Western scale. It favours tonic harmony and familiar major/minor triads, with augmented,
diminished and suspended alternatives when needed. The chord for a key stays the same regardless
of previous presses, timing, or notes on other tracks. Original AUTO keeps its existing behaviour.

With CLOSE, accompaniment sits within the octave below the melody. OPEN lowers the bottom voice;
INV1/INV2 choose the third/fifth as bass (doubling the melody below when necessary), and +OCT adds
a lower root. All keep the melody fixed at the top. With strumming, the melody sounds immediately;
DOWN/UP/ALT order the accompaniment after it. At the bottom of the MIDI range unavailable lower
voices are omitted instead of shifting your melody. Out-of-scale inputs follow the same downward
mapping as AUTO; QNT ALL makes successive keys walk scale degrees. Mono modes play the mapped
melody alone; kits and microtonal selections keep the same bypass policy as AUTO. The CHORD page
labels the actual harmony and highlights the melody key. Recordings keep the notes you heard.

## Layout

| Path | What |
| --- | --- |
| `firmware/` | firmware sources: `src/` app, `hal/` hardware layer, `loader/` update loader |
| `tools/` | build script, generators, package maker, installer and sample uploader |
| `assets/` | UI font and icon names |
| `web/` | web installer and editor sources |
| `tests/` | tests that run on the build machine |
| `LICENSES/` | licence texts of the bundled font, icons, ported DSP and SDK files |

## Support

You can leave a tip with [ko-fi](https://ko-fi.com/keremimo).

## Credits

- Melodee by Ellic Studio (Kerem Kilic, [@keremimo](https://github.com/keremimo))
- Logo: Smallcutekitty ([smallcutekitty.net](https://smallcutekitty.net)), Kerem's wife
- Based on [Felucca](https://github.com/hugelton/Felucca) by Leo Kuroshita ([@kurogedelic](https://github.com/kurogedelic)), [Hügelton Instruments](https://hugelton.com)
- **[Hügelton Instruments](https://hugelton.com)** (Leo Kuroshita, [@kurogedelic](https://github.com/kurogedelic)):
  Felucca itself; the PHASE engine's waveforms (a C port of the oscillator of
  [CrispyZebra](https://github.com/hugelton/CrispyZebra), GPL-3.0); the [Fukiai](https://github.com/hugelton/Fukiai) icon
  font of the web editor ([MIT](LICENSES/MIT-Fukiai.txt))
- Font: [Rubik](https://github.com/googlefonts/rubik) by The Rubik Project Authors, [SIL OFL 1.1](LICENSES/OFL-Rubik.txt);
  the panel diagram: [Inter Tight](https://github.com/rsms/inter-tight) by The Inter Project Authors, [SIL OFL 1.1](LICENSES/OFL-InterTight.txt)
- VOICE engine: after [klattsch](https://github.com/tgies/klattsch) by Tony Gies (MIT); formant data from Klatt (1980) and Hillenbrand et al. (1995)
- Native CZ engine: uPD933 model by Devin Acker in [MAME](https://github.com/mamedev/mame/blob/master/src/devices/sound/upd933.cpp) ([BSD-3-Clause](LICENSES/BSD-3-Clause-uPD933.txt))
- PHYS engine: models ported from [DaisySP](https://github.com/electro-smith/DaisySP) by Electrosmith and Emilie Gillet ([MIT](LICENSES/MIT-DaisySP.txt)) and from Emilie Gillet's [eurorack](https://github.com/pichenettes/eurorack) code ([MIT](LICENSES/MIT-Rings.txt))
- SID engine: after [reSID](https://github.com/libsidplayfp/resid) by Dag Lem (GPL-2.0-or-later); its samples of a real
  6581's and 8580's combined waveforms are included as data ([assets/resid](assets/resid/README.md))
- FM6 engine: msfa from [Dexed](https://github.com/asb2m10/dexed) by Google Inc. and Pascal Gauthier ([Apache-2.0](LICENSES/Apache-2.0-msfa.txt))
- Bluetooth MIDI: the BLE stack of [Optimist](https://github.com/w0ts/optimist) (GPL-3.0-only); provenance in [docs/BLE_MIDI.md](docs/BLE_MIDI.md#source-provenance)
- Package format and boot files: [JieLi AC79 SDK](https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK) ([Apache-2.0](LICENSES/Apache-2.0.txt); three of its files are in every package, none in this tree)
- Contributions: [Charles Vestal](https://github.com/charlesvestal) (knob acceleration, 808/909 models and the radio calibration, PR #90),
  gabo_tor (nearest-degree microtonal SNAP, PR #93), David Konsumer (web emulator build, PR #53), HNguyen0325 (UC25HQ80 flash, PR #111),
  [keremimo](https://github.com/keremimo) (white-key scales, #2), [ChanceTheMaker](https://github.com/ChanceTheMaker)
  (TRS MIDI, bend, sustain and clock, palettes, favourites, editor display settings: #8, #10, #11, #12),
  [andreahaku](https://github.com/andreahaku) (sample recording and trim, #29; SLICE manual slices and tests, #27, #22),
  [johnskiller](https://github.com/johnskiller) (the SYS clock register findings and the 1.3 clock option, keremimo/melodee#27)

## Licence

Free software: [GPL-3.0-only](LICENSE). The bundled font and the
ported DSP keep their own licences ([LICENSES/](LICENSES/)); details in [LICENSING.md](LICENSING.md).

"Felucca" and "Hügelton Instruments" are names of Hügelton Instruments. M-VAVE and FM-1 are
trademarks of their respective owners. Melodee is not affiliated with or endorsed by any of them.

Melodee code and modifications: Copyright (C) 2026 Kerem Kilic (Ellic Studio)\
Retained Felucca portions: Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments

See [Recording and performance controls](docs/RECORDING_PERFORMANCE.md) for count-in, metronome, drum levels, temporary knob edits, additive chords and MIDI parameter control.

### Beat-synced chord strumming

On **SCL → CHORD**, KNOB 1 selects the chord, KNOB 2 the voicing,
KNOB 3 **STRUM** and KNOB 4 **DIR** (stroke direction). STRUM defaults to OFF. Choose
1/8, 1/16, 1/32, 1/64, 1/128, 16T or 32T to spread a complete chord across
that musical duration. DOWN plays low to high; UP plays high to low; ALT
alternates each press. The first tone sounds immediately, the last one division
later, and all played tones ring until release. At 120 BPM, a 1/64 sweep lasts
31.25 ms and a 1/16 sweep 125 ms.

Panel keys and incoming MIDI use the same timing, following internal tempo or
the selected MIDI clock. Releasing a key cancels its unplayed tones; STOP cancels
pending sweeps. Sustain pedal retains MIDI-held chords. Live recording captures
the actual staggered onsets and releases (use recording QNT OFF to retain them).
STEP entry still writes the complete chord. ARP takes priority and receives the
whole chord immediately. Kits and single-voice modes retain their normal behavior.
Strum settings belong to the track, survive sound loads and save with projects;
older projects load with STRUM OFF. Existing manually entered sequencer chords
are unchanged; recorded strums replay their captured timing.
