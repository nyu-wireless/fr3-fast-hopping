# lmxhop: fast LO hops of a Pi-Radio FR3 front end

`lmxhop` is one C file. It runs on the front end's Zynq board, drives one of the two LMX2820 synthesisers over SPI, and takes one
UDP command per hop. It is faster than the stock software for three reasons:

- **Instant calibration.** The synthesiser calibrates its VCO once, at set-up. A hop then needs only new divider values.
- **Pre-staging.** The new values are double-buffered. You can write them while you still use the current LO.
- **One write.** The hop itself is a single register write.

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

## Build and start

On the front end's board, as in the main README:

```bash
make
sudo systemctl stop curiectl
sudo ./lmxhop high
```

| Start as | Synthesiser | SPI device | Range | UDP port | Home frequency |
|---|---|---|---|---|---|
| `lmxhop high` | high LO | `/dev/spidev1.6` | 5.65-22.6 GHz | 37101 | 10.3 GHz |
| `lmxhop low` | low LO | `/dev/spidev1.7` | 706.25-1412.5 MHz | 37100 | 800 MHz |

- Let the stock daemon start once after power-up before you stop it. It programs the mixers, filters, gains and references. The
  server does not touch them.
- The server needs root for the SPI device and for real-time priority.
- To drive both LOs, start one server for each.
- The server writes nothing to the chip until the first command arrives.
- The SPI devices, ports and home frequencies are constants in `lmxhop.c`. Change them there if your unit differs. The register
  values assume the front end's 10 MHz reference.

## Commands

Send one command per UDP datagram, as text. The reply is `OK <microseconds> <register writes>` or `ERR <message>`.

| Command | Needs | What it does |
|---|---|---|
| `J` | | set up instant calibration (about 0.15 s), end at the home frequency |
| `P <hz>` | `J` | pre-stage: write the next LO; nothing changes yet |
| `R` | `J` | trigger: hop to the pre-staged LO with one register write |
| `F <hz>` | `J` | hop in one command: all values and the trigger |
| `S <hz>` | `J` | like `F`, but without the amplitude calibration; it was not faster for us |
| `I` | | set up normal calibration, end at the home frequency |
| `N <hz>` | `I` | hop with a normal VCO calibration, changed registers only |
| `B <hz>` | `I` | hop like the stock software: rewrite all 113 registers |
| `D <n>` | | set the chip's instant-calibration delay (1 to 2047; default 250, which is 25 µs) |
| `T <k>` | | measure the SPI cost: rewrite one register k times, no effect on the LO |
| `Q` | | quit; the LO stays where it is |

You need only `J`, `P` and `R` for fast hops. The others are there to compare the methods.

## The hop sequence

```
J                    once, after the server starts
P 10000000000        write the first LO
R                    hop to 10.0 GHz;  drop the samples of the next 0.645 ms or more
P 10400000000        write the next LO while you still use 10.0 GHz
R                    hop to 10.4 GHz
...
```

Wait for each reply before you send the next command. [`../examples/hop_frontend.py`](../examples/hop_frontend.py) does exactly
this. You can also try it by hand:

```bash
printf 'P 10.4e9' | nc -u -w1 <front-end> 37101
printf 'R'        | nc -u -w1 <front-end> 37101
```

## How long a hop takes

These are our measurements on the high LO, from the command on the host to a usable window. They include the network.

| Method | Median | Worst case |
|---|---|---|
| `P`, then `R` (counted from `R`) | 0.575 ms | 0.645 ms |
| `F` | 0.795 ms | 0.865 ms |
| `N` | 2.25 ms | 2.515 ms |
| `B` | 6.075 ms | 6.375 ms |

Most of a pre-staged hop, about 0.44 ms, is the synthesiser settling through the board's loop filter. The hop is not timed to
your receiver's samples. Measure the settling time on your own unit, as
[`../uhd-fastlock/README.md`](../uhd-fastlock/README.md#measure-the-settling-time) describes.

## Limits

- The server only writes to the chip. It cannot read the lock state or the calibration result.
- Above 11.3 GHz the output passes through a frequency doubler. TI warns that the calibration for the doubler can fail in rare
  cases. After `J`, check one frequency above 11.3 GHz with a signal that you know.
- We timed pre-staged hops on the high LO only.
- Once, our front end stopped receiving after a session with the server. A restart of the front end fixed it. We could not repeat
  it and we do not know the cause.

## Undo

Stop the server with Ctrl-C or `Q`, then run `sudo systemctl start curiectl`. The daemon programs every chip again from its own
settings.

## Origins

The base register table and the choice of VCO core come from Pi-Radio's control software for this front end. They are
published with Pi-Radio's permission. The instant-calibration steps follow Texas Instruments' application note SNAA449, the LMX2820 datasheet SNAS783C and TI E2E thread
1419808.
