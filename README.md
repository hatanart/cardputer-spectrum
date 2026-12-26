# cardputer-spectrum

<p align="center">
  <img src="docs/cardputer.jpg" alt="2.4 GHz waterfall running on an M5Stack Cardputer" width="640">
</p>

A pocket **2.4 GHz spectrum analyzer and waterfall** for the M5Stack Cardputer (the first
version, with an ESP32-S3). It needs no extra hardware: it takes raw samples from the chip's own
Wi-Fi receiver, using the method found by [ESP-SDR](https://github.com/ESPARGOS/esp-sdr), so it
shows everything in the band and not only Wi-Fi networks: Bluetooth, Zigbee, video senders,
microwave ovens.

It only receives, and it stores nothing on the device.

![The four scales: Wi-Fi, Zigbee, BLE and MHz](docs/screens.png)

*The four scales, drawn by the PC simulation in `test/` with made-up signals.*

## Install

Copy `cardputer-spectrum-0.1.2.bin` from the
[releases](https://github.com/hatanart/cardputer-spectrum/releases) to the SD card and install it
with [M5Launcher](https://github.com/bmorcelli/Launcher).

The file is the app alone, without a bootloader, so do not flash it to address 0x0.

## Use

From top to bottom: channel numbers, live spectrum (blue) with peak hold (yellow), and the
waterfall with the newest sweep on top. The bottom line shows the frequency of the highest peak,
which channel numbers are on, the receiver gain and sweeps per second (about 4).

| Key | |
|---|---|
| C | scale: Wi-Fi, Zigbee, BLE or MHz |
| R | reset peak hold |
| B | record a baseline (20 sweeps), then show the difference from it; again: off |
| `;` and `.` (up, down) | receiver gain |
| Space | pause |

## Good to know

- It covers 2399-2495 MHz, 0.4 MHz per pixel. Levels are relative, not dBm.
- The fixed lines at 2440 and 2480 MHz are harmonics of the chip's own 40 MHz crystal. B hides
  them.
- The band is received in five parts, one after another, and each is sampled for only 0.4 ms per
  sweep. Short bursts such as Bluetooth hops are often missed, so watch the peak hold and the
  waterfall rather than a single sweep.
- 0.5 MHz on each side of the five tuning frequencies (2413, 2430, 2447, 2464 and 2481 MHz) is
  filled in from its neighbours, because the receiver's own DC offset sits there. A narrow signal
  exactly there does not show.

## Build

ESP-IDF **5.5.6**:

```sh
idf.py build        # the file for M5Launcher is build/cardputer-spectrum.bin
```

The receiver code calls private functions of the PHY library in that ESP-IDF version. Before using
another version, check it against `firmware-targets.json` in ESP-SDR.

The signal processing and the screen also run on a PC, as a test that writes screenshots:

```sh
cc -O2 -Imain -o /tmp/sim test/sim.c main/spectrum.c main/view.c -lm && /tmp/sim /tmp
```

## License and credits

GPL-3.0-or-later, see `LICENSE`.

- [ESP-SDR](https://github.com/ESPARGOS/esp-sdr) by Florian Euchner, Zoltan Doczi and
  contributors (GPL-3.0-or-later): the capture method. `main/esp-sdr/` holds unmodified files from
  it, and `main/radio.c` is condensed from its ESP32-S3 receiver.
- [M5Cardputer](https://github.com/m5stack/M5Cardputer) by M5Stack (MIT): keyboard pins and layout.
- The binary also contains [ESP-IDF](https://github.com/espressif/esp-idf) with its Wi-Fi and PHY
  libraries and [ESP-DSP](https://github.com/espressif/esp-dsp) (both Apache-2.0).
