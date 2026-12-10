# Melodee on the SMK-37 (beta)

Melodee also builds for the M-Vave SMK-37, a 37-key controller with the same chip as the FM-1. The FM-1 build is
unchanged; everything for the SMK-37 is behind `BOARD_SMK37`. The port follows
[genkigenki/fm1-to-smk37](https://github.com/genkigenki/fm1-to-smk37); its decisions are in
[smk37-port.yaml](smk37-port.yaml).

**Status:** beta. The SMK-37 build has host tests (storage, update path, installers, the mapping arithmetic) but
has not been played on a keyboard yet; see "Not yet checked on a keyboard" below.

## Supported models

- **SMK-37 Pro** (also sold as Starrykey 37 Play): the default build (package identity `SMK-37 Pro_900`).
- **SMK-37 Elite**: `MODEL=elite` (identity `SMK-37 Elite_900`).
- **MKE-P37**: `MODEL=mke` (identity `MKE-P37_900`).

All of them are the same hardware. Each build carries its model's name, so the stock updater still takes that
unit's stock package later: install the package for your model. The installers take a package only for exactly the
connected model (an Elite package is refused on a Pro, an FM-1 package on any SMK, an SMK package on an FM-1), also
when finishing an interrupted install.

## Controls

The FM-1's manual still applies; the SMK-37's controls map onto the FM-1's like this.

| SMK-37 | Melodee |
| --- | --- |
| Keys F3..G5 (the middle 27) | the FM-1's 27 keys, with velocity |
| Keys C3..E3 and G#5..C6 (the outer 10) | more keys for the selected part, past either end of the 27: its scale, octave and chords; on a DRUM part they continue the kit (more drums) |
| 16 pads | the 16 white keys F3..G5 in reading order: 1-8 the top row, 9-16 the bottom row, so the steps of the step sequencer read like the screen. With velocity. They light as the FM-1's key LEDs, in the selected part's colour; dark when off |
| K1 | MASTER (volume) |
| K2 / K3 / K4 | SELECT / ALGORITHM / PRESETS |
| K5..K8 | KNOB 1..4 (the screen's four dials; hints that say K1..K4 show K5..K8 here) |
| FX, SCALE, CHORD, NOTE REPEAT, PARA, GLOBE | FX, SCL, ENV, LFO, EDIT, GLO |
| PATCH / BT | HOME / SAVE |
| ARP / SEQ | ARP / SEQ |
| SEQ PLAY / SEQ REC | PLAY / REC |
| OCTAVE- / OCTAVE+ | OCT- / OCT+ |
| KNOB BANK | the selected part's sound on K5..K8: its EDIT 1 page; again, EDIT 2; again, EDIT 1 (lit on EDIT 2) |
| < / > | the previous / next page of the current page's button (GLOBE: MIXER and the GLO pages, in the order GLOBE visits them; HOME has no pages); in the menu, the previous / next row |
| FADER BANK | what the faders set on parts 1..4 (lit off bank A): **A** LEVEL, **B** TONE (the engine's tone: SID and PROPHET CUT, DRUM TONE, FM6 MLVL; none on CZ-1 or a MIDI track), **C** SEND 1 (into shared FX 1), **D** SEND 2 (into shared FX 2) |
| Faders 1..4 | parts 1..4 in the current bank. Soft takeover: a fader changes nothing until it reaches the value the parameter has (after a bank change, a knob turn or a new sound too); the top bar shows the part, the parameter and its value, and PICK UP with the way to move while it has not reached it |
| Pitch wheel | bends the selected part's pitch, BEND RANGE in the menu (+-2 semitones unless set; FM6 and PROPHET use their patch's own bend range, as for MIDI). Also sent as MIDI |
| Mod wheel | the selected part's mod wheel (CC1: the MOD matrix's MODW; FM6's wheel assign and PROPHET's LFO amount as on those instruments), and on SID and CZ-1 parts a vibrato (5.5 Hz, up to +-1/2 semitone). Also sent as MIDI |
| Pedal | sustain on the part selected when it went down; CC64 is sent as MIDI too, so a MIDI track's notes are held by the receiver |
| Switch on while holding OCTAVE- and OCTAVE+ | HARDWARE CALIBRATION: teach the buttons and knobs again (it asks for them by their SMK names) |
| OCTAVE- + OCTAVE+ held 5 s | UBOOT (update mode), as on the FM-1 |

Menu (PATCH held), SMK-37 only:

- **KEY VELOCITY:** DYNAMIC (as played, the default), SOFT (a light touch plays louder), HARD (a firm one is
  needed), FIXED 64 / 100 / 127 (100 is what the FM-1's keys play). For the keys, the outer keys and the pads.
- **BEND RANGE:** +-1, 2, 3, 4, 5, 7 or 12 semitones for the pitch wheel (default 2). MIDI IN's bend range is
  separate.

The SMK-37's TRS jack is not used (its MIDI IN pin is a key-matrix row on this board); MIDI works over USB and
Bluetooth. Song mode, punch FX, the step sequencer and everything else work as on the FM-1.

## Storage

The SMK-37 has less flash for Melodee than the FM-1: one shared pool of 51 sectors (FM-1: 79) for projects and saved
sounds, first come first served. All 32 project slots stay; when the pool is full, saving shows STORAGE FULL.

## Build

See [BUILDING.md](BUILDING.md) for the toolchain.

```sh
BOARD=smk37 ./build.sh                 # build/melodee-smk37.fwsc (SMK-37 Pro)
BOARD=smk37 MODEL=elite ./build.sh     # build/melodee-smk37-elite.fwsc
BOARD=smk37 MODEL=mke ./build.sh       # build/melodee-smk37-mke.fwsc
./build.sh                             # the FM-1 build again before tests/run_tests.sh (the tests use its files)
```

## Install

Connect the keyboard by USB and run, with the package for your model:

```sh
python3 tools/fm1_install.py build/melodee-smk37-elite.fwsc
```

`fm1_install.py` needs `mido` and `python-rtmidi` (`pip3 install mido python-rtmidi`). It checks that the package
is for the connected model. The web installer is for the FM-1 only for now.

For bring-up there is a console build: a USB serial port instead of USB audio, with the read-only commands `smk`
(the raw pads, faders, wheels, pedal, battery, buttons and encoders), `padtest`, `leds`, `status` and `help`:

```sh
MELODEE_CDC=1 MELODEE_USB_AUDIO=0 BOARD=smk37 MODEL=elite ./build.sh   # build/melodee-smk37-elite-console.fwsc
```

## If it does not start

Two starts in a row that crash or hang within their first 30 seconds put the keyboard in update mode (the update
loader Melodee keeps in flash): run `tools/fm1_install.py` with a package for your model again. If that loader is
damaged too, the keyboard starts the chip's USB boot instead (a USB disk named `WL82 UBOOT`); then follow the
recovery section of the fm1-to-smk37 guide, with your flash backup.

## Going back to the stock firmware

Install the manufacturer's firmware package for your model with the manufacturer's updater. It works directly,
because the installed package keeps the keyboard's model name. `tools/fm1_install.py` also knows the stock SMK-37
Pro V016 package; on an SMK-37 Elite or MKE-P37, use the manufacturer's updater (or the installer with `--force`).

## Safety

- Back up first: have the stock package for your model and the manufacturer's updater ready before you install.
- Keep the USB cable connected until the install has finished and the keyboard has restarted.
- The first start clears the stock firmware's settings, and any other firmware's data, in the shared data area.
- The stock firmware's own key, knob and fader mapping (in its user area) is kept until Melodee needs that space
  for projects or sounds. Before the first write there, Melodee erases the stock firmware's marker for that area,
  so after going back to stock the stock firmware rebuilds its factory mapping. A custom stock mapping is lost
  then.
- The firmware never writes the keyboard's calibration, Bluetooth pairing or key areas; the flash map refuses them
  at compile time and again in the flash driver.
- Installing other firmware is at your own risk.

## Not yet checked on a keyboard

Host tests cover the storage layout, the update path, the installers and the mapping arithmetic (tests/smk_*).
Checked on an SMK-37 Elite (flash chip 0xB36014, December 2026): keys and velocity, pads and their colours, K1-K8,
the buttons, KNOB BANK, < / >, the faders, both wheels, the menu, saving projects and sounds, USB and Bluetooth
MIDI and USB audio. Not yet checked: the battery reading, the sustain pedal, and the SMK-37 Pro and MKE-P37.

## Credits

SMK-37 board layer: M. Geisler (genkigenki), from the Felucca SMK-37 branch and the fm1-to-smk37 guide. Melodee
port: Glenn Thomas Davis (glennonymous). Melodee: Kerem Kilic (Ellic Studio).

## Misc notes

Things worth knowing in daily use, found while bringing the port up.

**USB audio on a Mac (Logic Pro and others)**

- The keyboard is a USB sound card as well as a MIDI controller, at 44.1 kHz only. The Mac's Sound settings list it
  as **Melodee FM-1** (the firmware's USB name); MIDI shows it as **Melodee SMK-37**. The console package has no
  USB audio.
- In Logic, set both **Input Device** and **Output Device** to **Melodee FM-1** (Logic Pro > Settings > Audio) and
  listen through the keyboard's headphone jack. With the keyboard as input and the Mac's own headphones as output,
  two clocks meet and the sound comes through in short broken pieces.
- On a software instrument track you hear two sounds: Melodee's own part and Logic's instrument, because the keys
  both play Melodee and send MIDI. Pull that part's fader down (bank A, LEVEL), or set the part to MIDI TRACK in
  the sound browser, which makes no sound of its own. Recordings hold only Logic's instrument either way.

**K1 (MASTER) and the Mac's volume**

- K1 sets the volume of Melodee's own sound only. Sound from the Mac through the keyboard follows the Mac's volume
  slider, not K1.
- If an app plays the keyboard's input back out to the keyboard, you hear your playing twice: Logic with Input
  Monitoring on a track whose input is Melodee, or a QuickTime Player audio recording window with its volume raised.
  The copy coming back from the Mac is taken before MASTER and follows the Mac's volume, so K1 then seems not to go
  all the way down, or to do nothing at all with the Mac at full volume. Turn Input Monitoring off, or quit
  QuickTime (any open recording window counts).
- If K1 still seems stuck after closing those apps, switch the keyboard off and on.

**Menu and pages**

- The menu opens while PATCH is **held**; a tap goes HOME. In the menu, < / > move between rows.
- HOME has a single page, so < / > do nothing there.

**Earlier SMK-37 builds**

- On the SMK-37 Elite this port was tested on (flash chip 0xB36014), an earlier Melodee SMK-37 build (1.4.5) did
  not keep saved projects. This port supports that flash chip, and saving works on that keyboard.
