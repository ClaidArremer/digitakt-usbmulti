# USB MULTI for Digitakt

**This is for the Elektron Digitakt mk1 (OS 1.54) only.** Not for the Digitakt II.

USB MULTI makes the Digitakt's USB AUDIO/MIDI mode send 12 channels to the computer instead of 2,
class compliant (USB Audio Class 2.0), so no Overbridge driver or plug-in is needed:

| Inputs on the computer | What they carry |
|---|---|
| 1-2 | the main mix (as the outputs have it, master effects and all) |
| 3-10 | tracks 1-8 (mono, as Overbridge has them) |
| 11-12 | the Digitakt's audio inputs |

Audio from the computer to the Digitakt stays stereo. Overbridge mode is untouched.

## Using it

1. SETTINGS > SYSTEM > USB CONFIG > USB AUDIO/MIDI.
2. On a Mac, Audio MIDI Setup shows "Digitakt" with 12 inputs and 2 outputs.
3. To record it beside another interface in one DAW, make an Aggregate Device in Audio MIDI
   Setup: the other interface as the clock source, drift correction ticked for the Digitakt.

## How it works

The Digitakt's audio render already builds a 12-channel block for the USB stream on every pass
(main, tracks 1-8, inputs: what OVERBRIDGE mode sends); stock AUDIO/MIDI copies the main pair out
of it and sends that. USB MULTI:

- describes AUDIO/MIDI's stream to the computer as 12 channels with 336-byte packets (7 frames of
  12 x 32-bit samples), and gives endpoint 3's queue head the same maximum;
- replaces the two routines that pack that stream (0x40003f5e, the writer, and 0x40003d90, the
  start) with 12-channel versions: the same rate control, transfer descriptors and endpoint
  priming as stock, calling stock's own routines, with 48-byte frames read from the block;
- keeps its packets in stock's USB buffer area (0x80009A80-0x8000BF40), which only OVERBRIDGE
  mode uses otherwise.

`test/host.c` runs the packing on a computer against stand-ins for the OS's routines: every frame
arrives once, in order, with its 12 channels, at 5-7 frames a packet.

Unofficial, not made or endorsed by Elektron. The stock OS always recovers the unit (hold FUNC while
powering on, OS UPGRADE, send the stock .syx).

## Installing

Load `elemods/usbmulti-dt-0.1-os1.54.elemod` with your other mods in
[elekloader](https://github.com/irpina/elekloader). It needs no other mod.

## Licence

GPL-2.0-or-later.
