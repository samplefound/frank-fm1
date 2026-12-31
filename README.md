# Frank × FM-1

![Frank, a robot with a television for a head, a green top hat and one orange boot, holds a hammer and a ghost on a string between two electric coils.](listing.png)

A drummer built from parts. Frank is firmware that turns the M-VAVE FM-1 into a drum machine: 100 grooves, a different take for each drum, your own kits on the pads, and fourteen punch-in effects on the keys the grooves leave free. His hits also go out as MIDI notes over USB and Bluetooth. Release 1.5.

This is unofficial firmware, not affiliated with M-VAVE.

## Install it

You need an FM-1, a USB cable, and Chrome on a Mac or a PC.

1. Open https://samplefound.com/apps/frank-fm1
2. Back up what is on the FM-1, following step 2 on the page.
3. Install, following step 3. Keep the cable in until the page says it is done.

The [latest release](https://github.com/samplefound/frank-fm1/releases/latest) has both pages in a zip, which open in Chrome from your own disk.

Step 3 also picks the screen's colors: Green, Neon, Phosphor or Candy. To change them later, connect the FM-1 to the same page and pick again. Nothing is reinstalled.

**The first install erases every project and sample on a stock FM-1,** and nothing M-VAVE offers can back those up. The page also puts M-VAVE's stock V15 back whenever you want it, which erases the kits and projects again.

**Newer FM-1s haven't been tried.** Many sold from autumn 2026, with the M-VAVE logo on the front, have another memory chip (0xB36014, where earlier ones have 0x856014). Frank has run on two FM-1s, both with the earlier chip.

**Nor has M-VAVE's newer stock firmware, V16,** from October 2026. Frank installs over V15, and the page installs nothing over V16. Going from V16 to V15 hasn't been tried here, and presets, sounds or fonts can come out garbled. The page can't put V16 back.

**Updating from 1.3 or 1.4** is the same step 3. Your kits, projects and saved settings stay.

**To start Frank over,** press SEL twice, quickly. You get a random groove, with the takes, densities, mutes, Feel, Timing and punch-in settings cleared. Your kits, the reverb and delay, and the tempo stay, and nothing is saved until you press SAVE.

Kits are built from your own WAVs with KB, at https://samplefound.com/apps/kb-fm1. Without a kit, Frank plays the FM-1's 808.

If the FM-1 won't start, The way back on the install page says how to recover it. If something else goes wrong, [open an issue](https://github.com/samplefound/frank-fm1/issues/new?template=bug.yml).

## Record him, or play something else with him

- **His sound** records over USB from USB-Audio, in stereo. Put a headphone plug in the FM-1's jack first, with nothing on its other end, and its speaker goes quiet. Turn the app's input monitoring on to hear him, and take the plug out when you're done.
- **His notes** go out over USB and Bluetooth on MIDI channel 1: kick 40, snare 41, closed hat 42, open hat 43, pedal hat 38, ghost kick 36, ghost snare 44. Step 5 on the page has where each belongs on Logic's kits.
- **An OP-1 Field stays silent on any other channel.** Set it to 1 under COM, then T1, on the MIDI page, and connect it over Bluetooth.
- **He follows a MIDI clock,** start and stop included: press FX and turn ALGORITHM right. He can't send one.

## What is here

| Folder | Holds |
|---|---|
| `app/` | The firmware's own code. `app/generate/` is the groove engine and its player |
| `sdk/`, `web/`, `third_party/` | M-VAVE's FM1 Open V14 kit, unchanged |
| `page/` | The two install pages, and `build.py`, which puts the firmware inside one |
| `tools/` | M-VAVE's page build, and the scripts behind the font, the statistics, the previews and the screen checks |

Some comments in the code name test tools that aren't in this repository.

## Build it

The firmware builds on Windows x64 with JieLi's toolchain 2.5.3, as M-VAVE's kit does. Set `FM1_PI32_TOOLCHAIN` to its `pi32` folder and `FM1_SOURCE_URL` to the https address of the source archive you are building, then run:

```
build.bat --package
```

That writes `build\official-web\FM1-Official-Open-Source.html`. Copy it into a folder named `firmware/`, with a file beside it named `BUILT_FROM` holding the hash of the commit you built. Then, with Python 3:

```
python3 -I page/build.py
```

The two pages land in `build/page/`. This needs a git clone, not the downloaded zip, because `build.py` compares `app/` with the commit in `BUILT_FROM`.

## License and credits

The firmware and its pages are GPL-3.0 with M-VAVE's linking exception: `LICENSE.md`. The FM1 SDK's binaries and the other parts keep their own terms, in `THIRD_PARTY.md`. Changes to M-VAVE's app, the groove engine and the pages are Copyright (C) 2026 Sample Found. The Sample Found name, mark and crew symbols are not covered by the license.

- The FM1 Open kit, its engine and its update code are by M-VAVE.
- The grooves come from statistics measured from Google's [Groove MIDI Dataset](https://magenta.tensorflow.org/datasets/groove) (Google LLC, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)) and from a notebook of written drum patterns. None of the dataset's recordings or files are here.
- Art direction by Worn PK, drawn with Claude.

Made by [Sample Found](https://samplefound.com).
