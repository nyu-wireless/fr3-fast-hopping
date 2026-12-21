# Fast hopping for FR3 radios: USRP B210 and Pi-Radio front end

This repository holds the software that makes two kinds of radio hop fast.

| Part | What it does | Worst-case time to a usable window |
|---|---|---|
| [`uhd-fastlock/`](uhd-fastlock/) | A patch to the host code of UHD 4.11. It adds the AD9361's fast-lock receive profiles to the USRP B210. | **0.105 ms** for a small hop |
| [`lmx2820-hop-server/`](lmx2820-hop-server/) | A small UDP server in C. It runs on the Zynq board of a Pi-Radio FR3 front end and drives an LMX2820 LO synthesiser directly. | **0.645 ms** for a pre-staged big hop |

For comparison, a stock B210 retune takes about 3.5 ms, or about 54 ms when it recalibrates. The front end's stock
software takes about 27 ms. All these times come from our paper (see [How to cite](#how-to-cite)) and hold for our hardware.

A small hop moves the B210's window. It keeps the stock FPGA image. A big hop moves the front end's local oscillator (LO).
Everything here is receive only.

**You do not have a Pi-Radio front end?** The UHD patch works alone. It needs only a B210 and a Linux host.
The hop server fits this front end only. For another board with an LMX2820 it can serve as a worked example, but the SPI
device, the reference clock, the output path and the register table will differ.

## Tested on

- USRP B210, stock FPGA image, USB 3.0, UHD 4.11.0.0.
- Host: Jetson Orin NX 16 GB, JetPack 6 (Ubuntu 22.04, 64-bit ARM). Sample rates up to 56 MS/s.
- Pi-Radio FR3 front end with two LMX2820 synthesisers. Its Zynq board runs Ubuntu 24.04 (32-bit ARM).

The patch also compiles for the B200, B200mini and B205mini, because they share the driver. We did not test them.
The programs in `examples/` are short versions of our own code. We compiled them and ran them against simulated hardware,
but not yet on a real radio.

## Quick start: small hops on a B210

Install the build tools (Ubuntu 22.04):

```bash
sudo apt install build-essential cmake git pkg-config libusb-1.0-0-dev \
  libboost-all-dev python3-mako python3-requests
```

Build the patched UHD. It goes into its own folder, `$HOME/uhd-fastlock`, so your normal UHD stays as it is:

```bash
cd uhd-fastlock
./build_uhd_fastlock.sh
$HOME/uhd-fastlock/bin/uhd_images_downloader -t b2xx     # stock FPGA image and firmware
$HOME/uhd-fastlock/bin/uhd_config_info --version         # prints "UHD 4.11.0.0-0-fastlock"
cd ..
```

Build the examples against it and hop among eight profiles:

```bash
cmake -S examples -B examples/build -DCMAKE_PREFIX_PATH=$HOME/uhd-fastlock
cmake --build examples/build
examples/build/hop_b210 --freqs 2.410e9,2.420e9,2.430e9,2.440e9,2.450e9,2.460e9,2.470e9,2.480e9
```

In your own program, a hop is one line. [`uhd-fastlock/README.md`](uhd-fastlock/README.md) explains the rest.

```cpp
tree->access<int>("/mboards/0/dboards/A/rx_frontends/A/fastlock/recall").set(3);   // hop to profile 3
```

## Quick start: big hops of the front end

Read [Safety](#safety) first. The LO moves as soon as you send the set-up command.

Copy the server to the front end's board, build it there, stop the stock control daemon and start the server:

```bash
scp lmx2820-hop-server/lmxhop.c lmx2820-hop-server/Makefile <user>@<front-end>:
ssh <user>@<front-end>
make
sudo systemctl stop curiectl      # the stock control daemon, "curiectl" on our unit
sudo ./lmxhop high                # high LO, UDP port 37101
```

Then hop from the host. Use LO frequencies that your licence covers:

```bash
python3 examples/hop_frontend.py --host <front-end> --freqs 10.0e9,10.4e9
```

Each hop has two steps. `P <hz>` writes the next LO in advance and changes nothing yet. `R` triggers the hop with one
register write. [`lmx2820-hop-server/README.md`](lmx2820-hop-server/README.md) lists every command.

When you are done, stop the server with Ctrl-C and restart the daemon:

```bash
sudo systemctl start curiectl
```

## Both hops together

`hop_two_level` combines the two. For each LO it triggers the big hop, recalls the first profile while the synthesiser
settles, and pre-stages the next LO:

```bash
examples/build/hop_two_level --fe-host <front-end IPv4 address> \
  --los 10.0e9,10.4e9 --ifs 642.5e6,687.5e6,732.5e6,777.5e6
```

A signal at RF frequency `f` appears at the B210 at `f - H + L`. `H` is the high LO and `L` is the low LO (800 MHz here).

## How long to wait after a hop

Neither hop command is timed to the samples. The recall is a plain register write over USB, and `set_command_time` does not
apply to it. The trigger is a UDP packet. So the radio cannot tell you which sample is the first good one. You have to know
the settling time in advance and drop every sample before it.

| Counted from the command | Small hop (recall) | Big hop (`P`, then `R`) |
|---|---|---|
| Worst case we measured | 0.105 ms | 0.645 ms |
| What we wait in our own system | 0.12 ms | 0.66 ms |
| Default in the examples | 0.15 ms | 0.7 ms |

These numbers hold for our B210, our front end, our host and our network. They are not a guarantee. **Measure your own unit:**

1. Feed a steady carrier of known frequency into the window that you hop to. Use a cable and an attenuator.
2. Record samples without a break while you hop into that window and out of it many times.
3. Read the B210's clock just before and just after each command. This places the command among the samples.
4. Cut the recording into short frames. We used 10 µs.
5. The window is usable once the carrier stays close to its final level and frequency. We used 3 dB and 20 kHz.
6. Take the worst case over all hops and add a margin. We added 15 µs.

The examples do it the simple way. They read the B210's clock after the command has returned, add the settling time, and
drop every sample with an earlier time stamp.

## Limits

- Receive only. The patch does not add transmit profiles.
- The B210 holds eight profiles. All of them must lie in the same one of these ranges: below 1.3 GHz, 1.3-2.2 GHz,
  2.2-4 GHz, above 4 GHz. A recall into another range is refused.
- We timed pre-staged hops on the front end's high LO only, not on its low LO.
- We stored the profiles at start-up and ran for at most 30 minutes. We did not test how long a profile stays good while
  the chip's temperature changes.
- We did not test the patch with GNU Radio or with a cellular stack. They do not use the profiles by themselves. Your
  code has to call them.

## Safety

- **Stay inside your own licence.** An LO leaks out of the front end's ports, so a hop also moves a weak emission. The
  server does not know your licence. It accepts every frequency that the synthesiser can reach.
- The front end's transmit chain shares both LOs. An LO change therefore moves the transmit LO leakage too, even if you never
  transmit. Put 50 ohm loads on the transmit ports that you do not use.
- The set-up command `J` puts the high LO on 5.65 GHz for about 0.15 s and then on 10.3 GHz. It also calibrates the VCO over
  its whole range. We did not measure what leaks out meanwhile. If your licence does not cover this, disconnect the antenna
  or load the ports during `J`.
- Stop the stock control daemon before you start the server, and never run both. They drive the same chips.
- The server has no password. Anyone who can reach its UDP port can move your LO. Use a private link.

## How to undo everything

- **UHD patch:** delete `$HOME/uhd-fastlock` and `uhd-fastlock/uhd-build`. Link your programs to your normal UHD again.
  Nothing stays in the B210.
- **Hop server:** stop it with Ctrl-C or the command `Q`. Run `sudo systemctl start curiectl` on the front end. The daemon
  then programs every chip again from its own settings. Delete `lmxhop`.
- If the front end behaves oddly afterwards, power-cycle it.

## How to cite

If you use this software, please cite our paper:

> Amirreza Kiani, Aditya Dhananjay, Marco Mezzavilla, "Catch Me If You Scan: Fast Spectrum Sensing Across the Upper
> Mid-Band with a Portable Radio," 2026.

```bibtex
@unpublished{kiani2026catch,
  author = {Kiani, Amirreza and Dhananjay, Aditya and Mezzavilla, Marco},
  title  = {Catch Me If You Scan: Fast Spectrum Sensing Across the Upper Mid-Band with a Portable Radio},
  year   = {2026},
  note   = {Submitted for publication}
}
```

## Licences and credits

- Everything in this repository is under GPL-3.0-or-later, the licence of UHD
  ([text](LICENSES/GPL-3.0-or-later.txt)). UHD is by Ettus Research, a National Instruments Company.
- The fast-lock steps in the patch follow the routines of Analog Devices' no-OS AD9361 driver. Analog Devices publishes
  them under the BSD-3-Clause licence ([text](LICENSES/BSD-3-Clause.txt)).
- The base register table of the hop server comes from Pi-Radio's control software for this front end. It is published
  with Pi-Radio's permission.
- The instant-calibration steps follow Texas Instruments' application note SNAA449 and TI E2E thread 1419808.
