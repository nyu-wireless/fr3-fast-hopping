// SPDX-License-Identifier: GPL-3.0-or-later
//
// hop_two_level - big hops of the front end's high LO and small hops of the B210 together (receive only).
//
//   ./hop_two_level --fe-host <front-end address> --los 10.0e9,10.4e9 --ifs 642.5e6,687.5e6,732.5e6,777.5e6
//
//   --fe-host  address of the front end, where "lmxhop high" runs
//   --fe-port  its UDP port                             default 37101
//   --setup    1: send J first (see below), 0: skip it  default 1
//   --los      high-LO frequencies in Hz (big hops)
//   --ifs      1 to 8 B210 centre frequencies in Hz (small hops), at the front end's IF output
//   --low-lo   the front end's low LO in Hz, only used to print the RF frequency   default 800e6
//   --rounds 10   --dwell 1e-3   --settle-big 0.7e-3   --settle-small 0.15e-3
//   --rate 10e6   --gain 40   --antenna RX2   --args type=b200
//
// Every LO in --los must be one that you are allowed to use: the LO leaks out of the front end's ports.
// J, the set-up, puts the high LO on 5.65 GHz for about 0.15 s and then on 10.3 GHz.
#include "b210_fastlock.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <iostream>

// UDP client of lmxhop. Each command gets one reply, "OK <spi_us> <writes>" or "ERR <message>".
class FrontEnd {
 public:
  FrontEnd(const std::string& host, int port) {
    fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
    timeval tv{2, 0};
    ::setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(uint16_t(port));
    if (fd_ < 0 || ::inet_pton(AF_INET, host.c_str(), &to.sin_addr) != 1 ||
        ::connect(fd_, reinterpret_cast<sockaddr*>(&to), sizeof to) != 0)
      throw std::runtime_error("cannot open a UDP socket to \"" + host + "\" (give an IPv4 address)");
  }
  ~FrontEnd() { ::close(fd_); }
  void command(const std::string& m) {
    char b[256];
    if (::send(fd_, m.data(), m.size(), 0) < 0) throw std::runtime_error("lmxhop: send failed");
    const ssize_t k = ::recv(fd_, b, sizeof b, 0);
    if (k <= 0) throw std::runtime_error("lmxhop: no reply to " + m);
    if (std::string(b, size_t(k)).compare(0, 2, "OK") != 0)
      throw std::runtime_error("lmxhop: " + m + ": " + std::string(b, size_t(k)));
  }
  void prestage(double hz) {  // write the next LO; nothing changes yet
    char q[64];
    std::snprintf(q, sizeof q, "P %.1f", hz);
    command(q);
  }
  void trigger() { command("R"); }  // the big hop

 private:
  int fd_ = -1;
};

int main(int argc, char** argv) try {
  const std::string host = opt(argc, argv, "fe-host", "");
  const auto los = parse_list(opt(argc, argv, "los", ""));
  const auto ifs = parse_list(opt(argc, argv, "ifs", ""));
  const double low_lo = std::stod(opt(argc, argv, "low-lo", "800e6"));
  const int rounds = std::stoi(opt(argc, argv, "rounds", "10"));
  const double dwell = std::stod(opt(argc, argv, "dwell", "1e-3"));
  const double settle_big = std::stod(opt(argc, argv, "settle-big", "0.7e-3"));
  const double settle_small = std::stod(opt(argc, argv, "settle-small", "0.15e-3"));
  if (host.empty() || los.empty() || ifs.empty()) {
    std::cerr << "usage: hop_two_level --fe-host <address> --los h1,h2,... --ifs f1,f2,... (see the top of the file)\n";
    return 1;
  }

  FastLockRx radio(opt(argc, argv, "args", "type=b200"), std::stod(opt(argc, argv, "rate", "10e6")),
                   std::stod(opt(argc, argv, "gain", "40")), opt(argc, argv, "antenna", "RX2"));
  radio.store(ifs);

  FrontEnd fe(host, std::stoi(opt(argc, argv, "fe-port", "37101")));
  if (opt(argc, argv, "setup", "1") == "1") fe.command("J");
  fe.prestage(los[0]);

  radio.start();
  const size_t n = std::max<size_t>(1, size_t(dwell * radio.usrp->get_rx_rate()));
  std::vector<double> sum_db(los.size() * ifs.size(), 0);
  for (int r = 0; r < rounds; r++) {
    for (size_t h = 0; h < los.size(); h++) {
      fe.trigger();     // big hop to los[h], which was pre-staged
      radio.recall(0);  // first small hop, while the synthesiser settles
      auto t0 = radio.usable_after(std::max(settle_big, settle_small));
      fe.prestage(los[(h + 1) % los.size()]);  // write the next LO now; it has no effect until the next trigger
      for (size_t w = 0; w < ifs.size(); w++) {
        if (w > 0) {
          radio.recall(w);
          t0 = radio.usable_after(settle_small);
        }
        sum_db[h * ifs.size() + w] += radio.power_db(t0, n);
      }
    }
  }
  radio.stop();

  for (size_t h = 0; h < los.size(); h++)
    for (size_t w = 0; w < ifs.size(); w++)
      std::printf("LO %.3f MHz  IF %.3f MHz  RF %.3f MHz  mean power %.1f dBFS\n", los[h] / 1e6, radio.lo[w] / 1e6,
                  (los[h] + radio.lo[w] - low_lo) / 1e6, sum_db[h * ifs.size() + w] / rounds);
  std::printf("overflows %d\n", radio.overflows);
  return 0;
} catch (const std::exception& e) {
  std::cerr << "error: " << e.what() << "\n";
  return 1;
}
