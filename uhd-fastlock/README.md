# Fast-lock receive profiles for the USRP B210 (UHD 4.11 patch)

The B210's receiver chip, an AD9361, can hold eight sets of receive-synthesiser settings. Analog Devices calls them fast-lock
profiles. The chip switches to a stored profile with one register write and no new calibration. Stock UHD does not use them.
This patch adds them to UHD's host code. The FPGA image and the firmware stay as shipped.

- Target: UHD `v4.11.0.0`, commit `0d7ed3b1a4e301032b0c6b04799d7631c5098528`.
- Files changed: five, all under `host/lib`. No transmit code is changed.

## Build and install

```bash
./build_uhd_fastlock.sh                            # installs in $HOME/uhd-fastlock
PREFIX=/some/other/folder ./build_uhd_fastlock.sh  # or somewhere else
```

The script downloads the UHD source, checks the commit, applies the patch, and builds the B200 family only. It does not touch a
UHD that is already installed. The top of the script lists its settings.

To do it by hand, run `git apply 0001-ad9361-rx-fastlock-profiles.patch` at the top of the UHD source tree. Then build UHD as
usual, with `-DCMAKE_INSTALL_PREFIX` set to a folder of its own.

If the B210 is not visible without root, install UHD's own udev rule once:

```bash
sudo cp $HOME/uhd-fastlock/lib/uhd/utils/uhd-usrp.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
```

Link your program to the patched library. With CMake, add `-DCMAKE_PREFIX_PATH=$HOME/uhd-fastlock`. The first line that UHD
prints then ends in `UHD_4.11.0.0-0-fastlock`. If it does not, look for another UHD in `LD_LIBRARY_PATH`.

## Use

The patch adds these nodes to UHD's property tree. On a B210 they are under
`/mboards/0/dboards/A/rx_frontends/A/fastlock/`.

| Node | Type | Meaning |
|---|---|---|
| `store` | int, set | store the current receive LO as profile n (0 to 7) |
| `recall` | int, set | hop to profile n |
| `exit` | bool, set | leave fast-lock mode |
| `current` | int, get | profile in use, or -1 |
| `freqs` | vector of double, get | LO of each profile in Hz, 0 if empty |
| `words` | vector of double, get | for every stored profile: n, LO, and its 16 register words |
| `words` | vector of double, set | write one saved profile back: n, LO, 16 words |

Store each profile once at start-up. Then recall:

```cpp
auto usrp = uhd::usrp::multi_usrp::make("type=b200");
usrp->set_rx_rate(10e6);            // set rate, bandwidth, antenna and gain first
usrp->set_rx_bandwidth(10e6);
usrp->set_rx_antenna("RX2");
usrp->set_rx_gain(40);

auto tree = usrp->get_device()->get_tree();
const std::string fl = "/mboards/0/dboards/A/rx_frontends/A/fastlock/";
for (int n = 0; n < 8; n++) {
  usrp->set_rx_freq(uhd::tune_request_t(freqs[n]));   // a normal tune, with its calibration
  tree->access<int>(fl + "store").set(n);
}

tree->access<int>(fl + "recall").set(3);              // the hop; returns in about 0.01 ms
// Drop the samples of the next 0.105 ms or more. See "Measure the settling time" below.
```

[`../examples/hop_b210.cpp`](../examples/hop_b210.cpp) is a complete program.

UHD's Python API can reach the same nodes. Build it with `PYTHON_API=1 ./build_uhd_fastlock.sh`, which also needs `python3-dev`
and `python3-numpy`. Add the installed `site-packages` folder to `PYTHONPATH`. Then:

```python
usrp = uhd.usrp.MultiUSRP("type=b200")
tree = usrp.get_tree()
tree.access_int(fl + "store").set(n)     # after usrp.set_rx_freq(...)
tree.access_int(fl + "recall").set(n)
```

We checked these Python calls against a simulated chip only, not on a radio.

## Measure the settling time

This section covers both the small hop (recall) and the front end's big hop (`P`, then `R`). Neither is timed to the samples.
The recall is a plain register write over USB, and `set_command_time` does not apply to it. The trigger is a UDP packet. So the
radio cannot tell you which sample is the first good one. You have to know the settling time in advance and drop every sample
before it.

| Counted from the command | Small hop (recall) | Big hop (`P`, then `R`) |
|---|---|---|
| Worst case we measured | 0.105 ms | 0.645 ms |
| Default in the examples | 0.15 ms | 0.7 ms |

These numbers hold for our B210, our front end, our host and our network. They are not a guarantee. To measure your own unit:

1. Feed a steady carrier of known frequency into the window that you hop to. Use a cable and an attenuator.
2. Record samples without a break while you hop into that window and out of it many times.
3. Read the B210's clock just before and just after each command. This places the command among the samples.
4. Cut the recording into short frames. We used 10 µs.
5. The window is usable once the carrier stays close to its final level and frequency. We used 3 dB and 20 kHz.
6. Take the worst case over all hops and add a margin. We added 15 µs.

The examples do it the simple way. They read the B210's clock after the command has returned, add the settling time, and
drop every sample with an earlier time stamp.

## Good to know

- **The recall is not timed.** It is a register write on a control path that ignores `set_command_time`.
- **A profile holds synthesiser settings only.** It does not hold gain, antenna, sample rate, DC-offset or I/Q corrections. The
  digital shift in the FPGA also stays as the last normal tune left it, so tune without an LO offset before you store.
- **A recall is refused** (UHD throws `uhd::value_error`) if the profile is empty, or if it lies in another range than the current
  LO. The ranges are: below 1.3 GHz, 1.3-2.2 GHz, 2.2-4 GHz, above 4 GHz. At their edges the B210 changes its receive port or its
  gain table, and a recall does neither. To change range, tune normally first.
- **A store is refused** while a profile is in use. Set `exit` or tune normally first.
- **A normal tune leaves fast-lock mode.** So does a change of the master clock rate. The profiles stay in the chip. We did not
  test old profiles after a clock change, so store them again.
- **One synthesiser serves both receive channels.** A hop moves both.
- The first recall after a normal tune takes a few more register writes than the next ones. Sometimes a recall also rewrites
  one profile word first. This is Analog Devices' workaround for two profiles with the same amplitude word.
- After a recall, the DC level on our unit was similar to the one after a normal tune. We could not measure the image rejection.
- We stored the profiles at start-up and ran for at most 30 minutes. We did not test how long a profile stays good while the
  chip's temperature changes.

## Undo

Delete the install folder and the `uhd-build` folder. The patch leaves nothing in the B210. UHD loads the stock firmware and FPGA
image as before.

## Licence and credits

GPL-3.0-or-later, like UHD (Ettus Research, a National Instruments Company). The store, load, recall, prepare and save
steps follow the routines of Analog Devices' no-OS AD9361 driver, which Analog Devices publishes under the BSD-3-Clause
licence, Copyright (c) 2014-2026 Analog Devices, Inc. Both texts are in [`../LICENSES/`](../LICENSES/).
