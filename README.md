# Fast hopping for FR3 radios: USRP B210 and Pi-Radio front end

This repository makes two radios hop fast. Everything here is receive only.

| Part | What it does | Worst-case hop |
|---|---|---|
| [`uhd-fastlock/`](uhd-fastlock/) | A patch to UHD 4.11. It adds the AD9361's fast-lock receive profiles to the USRP B210. | **0.105 ms** (small hop) |
| [`lmx2820-hop-server/`](lmx2820-hop-server/) | A UDP server for the Zynq board of a Pi-Radio FR3 front end. It drives the LMX2820 LO synthesiser directly. | **0.645 ms** (big hop) |
| [`examples/`](examples/) | Short versions of our own code for small hops, big hops and both. We ran them on simulated hardware only. | |

The UHD patch works alone with a B210 and a Linux host. We tested everything with a B210 (UHD 4.11, stock FPGA image),
a Jetson Orin NX host and a Pi-Radio FR3 front end. The README in each folder has the details.

## Small hops on a B210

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

In your own program, a hop is one line:

```cpp
tree->access<int>("/mboards/0/dboards/A/rx_frontends/A/fastlock/recall").set(3);   // hop to profile 3
```

## Big hops of the front end

Read the [safety notes](lmx2820-hop-server/README.md#safety) first. The LO leaks out of the front end's ports, so stay
inside your licence.

Copy the server to the front end's board, build it there, stop the stock control daemon and start the server:

```bash
scp lmx2820-hop-server/lmxhop.c lmx2820-hop-server/Makefile <user>@<front-end>:
ssh <user>@<front-end>
make
sudo systemctl stop curiectl      # the stock control daemon, "curiectl" on our unit
sudo ./lmxhop high                # high LO, UDP port 37101
```

Then hop from the host:

```bash
python3 examples/hop_frontend.py --host <front-end> --freqs 10.0e9,10.4e9
```

Each hop has two steps. `P <hz>` writes the next LO in advance and changes nothing yet. `R` triggers the hop.
When you are done, stop the server with Ctrl-C and run `sudo systemctl start curiectl`.

## Both hops together

`hop_two_level` triggers each big hop, recalls the first profile while the synthesiser settles, and pre-stages the next LO:

```bash
examples/build/hop_two_level --fe-host <front-end IPv4 address> \
  --los 10.0e9,10.4e9 --ifs 642.5e6,687.5e6,732.5e6,777.5e6
```

A signal at RF frequency `f` appears at the B210 at `f - H + L`. `H` is the high LO and `L` is the low LO (800 MHz here).

## After each hop

Neither hop is timed to the samples, so drop the samples that arrive while the radio settles. The examples drop 0.15 ms
after a small hop and 0.7 ms after a big hop. Settling times differ between units, so
[measure your own](uhd-fastlock/README.md#measure-the-settling-time).

## How to cite

If you use this software, please cite our paper:

> Amirreza Kiani, Aditya Dhananjay, Marco Mezzavilla, Sundeep Rangan, "Catch Me If You Scan: Fast Spectrum Sensing
> Across the Upper Mid-Band with a Portable Radio," 2026.

```bibtex
@unpublished{kiani2026catch,
  author = {Kiani, Amirreza and Dhananjay, Aditya and Mezzavilla, Marco and Rangan, Sundeep},
  title  = {Catch Me If You Scan: Fast Spectrum Sensing Across the Upper Mid-Band with a Portable Radio},
  year   = {2026},
  note   = {Submitted for publication}
}
```

## Licence

GPL-3.0-or-later, like UHD ([text](LICENSES/GPL-3.0-or-later.txt)). The credits are in each folder's README.
