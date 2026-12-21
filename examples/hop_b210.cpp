// SPDX-License-Identifier: GPL-3.0-or-later
//
// hop_b210 - store up to eight AD9361 fast-lock profiles on a B210 and hop among them (receive only).
//
//   ./hop_b210 --freqs 2.410e9,2.420e9,2.430e9,2.440e9,2.450e9,2.460e9,2.470e9,2.480e9
//
//   --freqs   1 to 8 centre frequencies in Hz, all in one of these ranges: below 1.3 GHz, 1.3-2.2, 2.2-4, above 4 GHz
//   --rounds  how many times to visit all of them   default 100
//   --dwell   seconds of samples per visit          default 1e-3
//   --settle  seconds to drop after each hop        default 0.15e-3
//   --rate 10e6   --gain 40   --antenna RX2   --args type=b200
//
// It prints the mean power seen in each window. For clarity, one thread does everything and waits for the samples of
// one window before it sends the next hop. A fast sweep sends the next hop from the host's clock instead.
#include "b210_fastlock.hpp"

#include <algorithm>
#include <cstdio>
#include <iostream>

int main(int argc, char** argv) try {
  const auto freqs = parse_list(opt(argc, argv, "freqs", ""));
  const int rounds = std::stoi(opt(argc, argv, "rounds", "100"));
  const double dwell = std::stod(opt(argc, argv, "dwell", "1e-3"));
  const double settle = std::stod(opt(argc, argv, "settle", "0.15e-3"));
  const double rate = std::stod(opt(argc, argv, "rate", "10e6"));
  if (freqs.empty()) {
    std::cerr << "usage: hop_b210 --freqs f1,f2,... (see the top of hop_b210.cpp)\n";
    return 1;
  }

  FastLockRx radio(opt(argc, argv, "args", "type=b200"), rate, std::stod(opt(argc, argv, "gain", "40")),
                   opt(argc, argv, "antenna", "RX2"));
  radio.store(freqs);
  radio.start();

  const size_t n = std::max<size_t>(1, size_t(dwell * radio.usrp->get_rx_rate()));
  std::vector<double> sum_db(freqs.size(), 0), call_us;
  for (int r = 0; r < rounds; r++) {
    for (size_t p = 0; p < freqs.size(); p++) {
      const auto a = std::chrono::steady_clock::now();
      radio.recall(p);  // the hop
      const auto b = std::chrono::steady_clock::now();
      call_us.push_back(std::chrono::duration<double, std::micro>(b - a).count());
      sum_db[p] += radio.power_db(radio.usable_after(settle), n);
    }
  }
  radio.stop();

  for (size_t p = 0; p < freqs.size(); p++)
    std::printf("profile %zu  LO %.6f MHz  mean power %.1f dBFS\n", p, radio.lo[p] / 1e6, sum_db[p] / rounds);
  std::nth_element(call_us.begin(), call_us.begin() + call_us.size() / 2, call_us.end());
  std::printf("%zu hops, median recall call %.1f us, overflows %d\n", call_us.size(), call_us[call_us.size() / 2],
              radio.overflows);
  return 0;
} catch (const std::exception& e) {
  std::cerr << "error: " << e.what() << "\n";
  return 1;
}
