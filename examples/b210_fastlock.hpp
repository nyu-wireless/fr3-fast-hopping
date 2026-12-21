// SPDX-License-Identifier: GPL-3.0-or-later
//
// b210_fastlock.hpp - what the two C++ examples share: open a B210 (receive only), store fast-lock profiles, recall
// them, and measure the mean power of a stretch of samples chosen by its time stamp.
// Needs the patched UHD from uhd-fastlock/.
#pragma once

#include <uhd/property_tree.hpp>
#include <uhd/types/time_spec.hpp>
#include <uhd/types/tune_request.hpp>
#include <uhd/usrp/multi_usrp.hpp>

#include <chrono>
#include <cmath>
#include <complex>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

// "2.41e9,2.45e9" -> {2.41e9, 2.45e9}
inline std::vector<double> parse_list(const std::string& s) {
  std::vector<double> v;
  std::stringstream ss(s);
  for (std::string t; std::getline(ss, t, ',');)
    if (!t.empty()) v.push_back(std::stod(t));
  return v;
}

// "--name value" options. Every option of these examples takes one value.
inline std::string opt(int argc, char** argv, const std::string& name, const std::string& def) {
  for (int i = 1; i + 1 < argc; i += 2)
    if (argv[i] == "--" + name) return argv[i + 1];
  return def;
}

class FastLockRx {
 public:
  uhd::usrp::multi_usrp::sptr usrp;
  std::vector<double> lo;  // actual LO of each stored profile (Hz)

  FastLockRx(const std::string& args, double rate, double gain, const std::string& antenna) {
    usrp = uhd::usrp::multi_usrp::make(args);
    // Set everything that a profile does not hold first: a clock-rate change leaves fast-lock mode.
    usrp->set_rx_subdev_spec(uhd::usrp::subdev_spec_t("A:A"));
    usrp->set_rx_rate(rate);
    usrp->set_rx_bandwidth(rate);
    usrp->set_rx_antenna(antenna);
    usrp->set_rx_gain(gain);
    tree_ = usrp->get_device()->get_tree();
    if (!tree_->exists(dir_ + "recall"))
      throw std::runtime_error("this UHD has no fast-lock patch: check which libuhd this program is linked to");
  }

  // Tune normally to each frequency and store the result as profile 0, 1, 2, ...
  void store(const std::vector<double>& freqs) {
    if (freqs.empty() || freqs.size() > 8) throw std::runtime_error("give 1 to 8 frequencies");
    tree_->access<bool>(dir_ + "exit").set(true);  // storing needs the normal mode
    lo.clear();
    for (size_t p = 0; p < freqs.size(); p++) {
      const auto tuned = usrp->set_rx_freq(uhd::tune_request_t(freqs[p]));
      tree_->access<int>(dir_ + "store").set(int(p));
      lo.push_back(tuned.actual_rf_freq);
    }
  }

  // The small hop. It returns before the receiver has settled.
  void recall(size_t p) { tree_->access<int>(dir_ + "recall").set(int(p)); }

  void start() {
    uhd::stream_args_t sa("fc32", "sc16");
    rx_ = usrp->get_rx_stream(sa);
    buf_.resize(rx_->get_max_num_samps());
    uhd::stream_cmd_t cmd(uhd::stream_cmd_t::STREAM_MODE_START_CONTINUOUS);
    cmd.stream_now = true;
    rx_->issue_stream_cmd(cmd);
  }
  void stop() { rx_->issue_stream_cmd(uhd::stream_cmd_t(uhd::stream_cmd_t::STREAM_MODE_STOP_CONTINUOUS)); }

  // Device time that is `settle` seconds after now. Call it after the hop command has returned. The device clock is
  // then read after the command was sent, so the wait can only come out longer than `settle`, never shorter.
  uhd::time_spec_t usable_after(double settle) { return usrp->get_time_now() + uhd::time_spec_t(settle); }

  // Drop every sample before t0, then return the mean power of the next n samples, in dB relative to full scale.
  double power_db(const uhd::time_spec_t& t0, size_t n) {
    const double rate = usrp->get_rx_rate();
    double sum = 0;
    size_t have = 0;
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (have < n) {
      if (std::chrono::steady_clock::now() > give_up) throw std::runtime_error("no samples from the B210");
      uhd::rx_metadata_t md;
      const size_t got = rx_->recv(buf_.data(), buf_.size(), md, 0.5);
      if (md.error_code == uhd::rx_metadata_t::ERROR_CODE_OVERFLOW) {  // samples were lost: start this window again
        sum = 0;
        have = 0;
        overflows++;
        continue;
      }
      if (md.error_code != uhd::rx_metadata_t::ERROR_CODE_NONE) throw std::runtime_error(md.strerror());
      const long long skip = std::max(0LL, (long long)std::ceil((t0 - md.time_spec).get_real_secs() * rate));
      for (size_t i = size_t(std::min<long long>(skip, (long long)got)); i < got && have < n; i++, have++)
        sum += std::norm(buf_[i]);
    }
    return 10 * std::log10(sum / double(n) + 1e-20);
  }
  int overflows = 0;

 private:
  const std::string dir_ = "/mboards/0/dboards/A/rx_frontends/A/fastlock/";
  uhd::property_tree::sptr tree_;
  uhd::rx_streamer::sptr rx_;
  std::vector<std::complex<float>> buf_;
};
