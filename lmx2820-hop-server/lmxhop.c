// lmxhop.c - fast LO hops of a Pi-Radio FR3 front end, by direct SPI control of one of its two LMX2820 synthesisers.
// It runs as root on the front end's Zynq board (Linux) and takes one UDP command per hop.
// The stock control daemon must be stopped first, because it drives the same chips (sudo systemctl stop curiectl).
// Afterwards, sudo systemctl start curiectl reprograms every chip from the daemon's own configuration file.
// SPDX-License-Identifier: GPL-3.0-or-later. Origins: see "Origins" below.
//
// Usage: lmxhop low    low-LO LMX2820, /dev/spidev1.7, output divider /8 (706.25-1412.5 MHz), UDP 37100, home 800 MHz
//        lmxhop high   high-LO LMX2820, /dev/spidev1.6, VCO direct (5.65-11.3 GHz) or VCO doubler (11.3-22.6 GHz),
//                      UDP 37101, home 10.3 GHz
//
// UDP commands (one per datagram); the reply is "OK <spi_us> <writes>" or "ERR <msg>":
//   I        normal set-up: all registers descending at the home frequency, INSTCAL off, R0 with FCAL_EN = 1 (twice)
//   J        instant-calibration set-up as described below; ends locked at the home frequency
//   P <hz>   pre-stage (after J): write R45 R44 R43 R42 R36 only (and R78 when the hop crosses 11.3 GHz);
//            double-buffered, so nothing changes yet
//   R        trigger the pre-staged hop: one write of R0 (FCAL_EN = 0)
//   F <hz>   hop, instant calibration, all in one command: R45 R44 R43 R42 R36 R0(FCAL_EN=0)   (after J)
//   S <hz>   like F, but R0 with INSTCAL_SKIP_ACAL (R0[13]) = 1: no amplitude calibration on the hop (after J)
//   N <hz>   hop, normal VCO calibration (partial assist on the core, like the stock driver): R43 R42 R36 R22
//            R0(FCAL_EN=1)   (after I)
//   B <hz>   hop like the stock software but without its sleeps: all 113 registers descending, R0(FCAL_EN=1) (after I)
//   D <n>    write INSTCAL_DLY = n (1..2047) to R2 now; also used by later set-ups
//   T <k>    SPI cost only: rewrite R43 with its current value k times (double-buffered, no effect until R0)
//   Q        quit; the LO stays where it is
//
// Safety: the program opens ONLY one LO synthesiser (spidev1.7 or 1.6). It never opens the TX/RX mixers and amplifiers
// (spidev1.0-1.5), the bias/gain DAC (spidev1.8) or any GPIO. The TX chain shares the LOs, so an LO change moves the TX
// LO leakage too. J puts the synthesiser at the bottom of its VCO range (5.65 GHz, or 706.25 MHz on the low side) for
// about 0.15 s. The server answers anyone who can reach its UDP port, so use it on a private link only.
//
// Registers: the base table holds the values that the stock control software writes at 800 MHz, so every field not
// changed here is what the board normally runs. Changes, for all modes:
//   R70 = 0x00FE   all double buffering on (DBLBUF_PLL/CHDIV/OUTBUF/OUTMUX_EN, R70[7:4]; the stock driver sets
//                  bit 6 only, so its PLL_N/NUM/DEN take effect one write at a time)
//   R0             DBLR_CAL_EN (R0[6]) = 0, INSTCAL_SKIP_ACAL (R0[13]) = 0; FCAL_EN (R0[4]) per step
//   R2             INSTCAL_DLY (R2[11:1]) = 250 (25 us at the 10 MHz OSCin; TI: 2.5 us per 0.47 uF at pin 3, 5 us when
//                  the VCO core changes; the board's capacitor is unknown to us, so this covers up to 4.7 uF)
//   R35 = 0x3180   MASH order 3;  R38/R39 PLL_DEN = 2^31 fixed, so INSTCAL_PLL_NUM = 2^32 NUM/DEN = 2 NUM exactly
// The output path is fixed per side as the stock software sets it (low: R32 = 0x1081 /8, R78 = 0; high: R32 = 0x1001,
// R78 = 1 VCO direct; the stock tables for the two sides differ only there and in R22/R36). PFD 20 MHz (10 MHz OSCin x2).
//
// Instant-calibration set-up, following TI (E2E thread 1419808 "software patch that must be inserted when using instant
// cal", app note SNAA449): lock at fVCO = 5.65 GHz with no assist, INSTCAL_EN = 1, index routine on R106-R109,
// R0 with FCAL_EN = 1, wait 100 ms, R0 with FCAL_EN = 0. A hop is then INSTCAL_PLL_NUM, PLL_N, PLL_NUM and R0 with
// FCAL_EN = 0 (datasheet SNAS783C, 8.1.3).
//
// Doubler (high side): above 11.3 GHz the VCO runs at f/2 and OUTA_MUX (R78[1:0]) = 2 selects the doubler. R78 is
// double-buffered (DBLBUF_OUTMUX_EN, R70[7]), so it is written with the other hop registers and takes effect at the R0
// write. For instant calibration the lookup table must be generated with INSTCAL_DBLR_EN (R1[1]) = 1 (E2E 1419808 step
// 3, SNAA449 2.2); R1 = 0x57A3 in J on the high side. Normal-calibration hops (N, B) into the doubled range set
// DBLR_CAL_EN (R0[6]) = 1 so the doubler is calibrated too. SNAA449 warns that the table generation with the doubler
// can rarely fail (rb_DBLR_CAL_DONE, R75[12]). This server cannot read registers back, so after J check one doubled
// frequency with a signal of known frequency.
//
// Origins: the base register table and the choice of VCO core come from Pi-Radio's control software for this front end,
// and are published with Pi-Radio's permission.
// The instant-calibration steps come from the Texas Instruments documents named above.
//
// Build on the front end: make   (or: gcc -O2 -Wall -o lmxhop lmxhop.c -lm)
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/spi/spidev.h>
#include <math.h>
#include <netinet/in.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define FPFD 20000000ULL /* 10 MHz OSCin, doubler on */
#define DEN_SHIFT 31
static const char* SPI_DEV = "/dev/spidev1.7";
static int PORT = 37100;
static uint64_t CHDIV = 8;
static uint16_t R32V = 0x1081, R78V = 0x0000;
static int DBL_OK = 0;              /* high side: doubler allowed */
static double FMAX_DIRECT = 11.3e9; /* above this (high side) the doubler is used */
static double HOME = 800e6;

static const uint16_t BASE_800M[113] = {
  0x6070, 0x57A0, 0x8032, 0x0041, 0x4204, 0x3832, 0x0A43, 0x00C8, 0xC802, 0x0005, 0x0000, 0x0612,
  0x0408, 0x0038, 0x3001, 0x2001, 0x271C, 0x1440, 0x03E8, 0x2120, 0x272C, 0x1C64, 0x42BF, 0x1102,
  0x0E34, 0x0624, 0x0DB0, 0x8001, 0x0639, 0x318C, 0xB18C, 0x0401, 0x1081, 0x0000, 0x0010, 0x3000,
  0x0140, 0x0500, 0x0000, 0x03E8, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0300, 0x0300,
  0x4180, 0x0000, 0x0080, 0x203F, 0x0000, 0x0000, 0x0000, 0x0002, 0x0001, 0x0001, 0x0000, 0x1388,
  0x01F4, 0x03E8, 0x0000, 0xC350, 0x4080, 0x0001, 0x003F, 0x0000, 0x0000, 0x0011, 0x004E, 0x0000,
  0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x06CC, 0x0000, 0x0116, 0x01C0, 0x0000, 0x0000, 0x0F00,
  0x0040, 0x0000, 0x0040, 0xFF00, 0x03FF, 0x0000, 0x0000, 0x0000, 0x0000, 0x1000, 0x0000, 0x0000,
  0x17F8, 0x0000, 0x1C80, 0x19B9, 0x0533, 0x03E8, 0x0028, 0x0014, 0x0014, 0x000A, 0x0000, 0x0000,
  0x0000, 0x0000, 0x001F, 0x0000, 0xFFFF};

enum { R0_FCAL1 = 0x4030, R0_FCAL0 = 0x4020, R1_INSTCAL_OFF = 0x57A0, R1_INSTCAL_ON = 0x57A1, R2_DLY = 0x8000 | (250 << 1) };

static unsigned r2_dly = R2_DLY;
static unsigned r1_instcal_on = R1_INSTCAL_ON;
static int spi_fd = -1;
static int nwr = 0;
static uint16_t cur[113];
static enum { NONE, NORMAL, INSTCAL } mode = NONE;

static void wr(int reg, unsigned val) {
  uint8_t b[3] = {(uint8_t)(reg & 0x7F), (uint8_t)(val >> 8), (uint8_t)val};
  if (write(spi_fd, b, 3) != 3) { perror("spi write"); exit(2); }
  if (reg < 113) cur[reg] = (uint16_t)val;
  nwr++;
}

static double now_us(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1e6 + t.tv_nsec * 1e-3;
}

// VCO core as the stock driver picks it (boundaries in Hz)
static int vco_core(uint64_t fvco) {
  static const uint64_t B[8] = {5650000000ULL, 6350000000ULL, 7300000000ULL, 8100000000ULL,
                                9000000000ULL, 9800000000ULL, 10600000000ULL, 11300000000ULL};
  for (int i = 0; i < 7; i++)
    if (fvco >= B[i] && fvco <= B[i + 1]) return i + 1;
  return 7;
}

struct fr { unsigned n; uint32_t num, inum; int core; uint16_t r78; };

static int freq_fields(double f_hz, struct fr* r) {
  double fv = f_hz * (double)CHDIV;
  r->r78 = R78V;
  if (DBL_OK && f_hz > FMAX_DIRECT + 1) {  /* doubler: VCO at half the output frequency */
    fv = f_hz / 2;
    r->r78 = (uint16_t)((R78V & ~0x3u) | 0x2u);
  }
  if (fv < 5.65e9 - 1 || fv > 11.3e9 + 1) return -1;
  const uint64_t fvco = (uint64_t)llround(fv);
  uint64_t n = fvco / FPFD, rem = fvco % FPFD;
  uint64_t num = ((rem << DEN_SHIFT) + FPFD / 2) / FPFD;
  if (num >> DEN_SHIFT) { n++; num = 0; }
  r->n = (unsigned)n;
  r->num = (uint32_t)num;
  r->inum = (uint32_t)(num << 1); /* 2^32 * NUM / 2^31 */
  r->core = vco_core(fvco);
  return 0;
}

// base table with the changes common to every mode, frequency fields for f
static void table_for(double f_hz, uint16_t t[113], int no_assist) {
  struct fr r;
  freq_fields(f_hz, &r);
  memcpy(t, BASE_800M, sizeof BASE_800M);
  t[70] = 0x00FE;
  t[0] = R0_FCAL1;
  t[1] = R1_INSTCAL_OFF;
  t[2] = (uint16_t)r2_dly;
  t[35] = 0x3180;
  t[38] = 0x8000;
  t[39] = 0x0000;
  t[36] = (uint16_t)r.n;
  t[42] = (uint16_t)(r.num >> 16);
  t[43] = (uint16_t)(r.num & 0xFFFF);
  t[44] = (uint16_t)(r.inum >> 16);
  t[45] = (uint16_t)(r.inum & 0xFFFF);
  t[22] = (uint16_t)(((no_assist ? 7 : r.core) << 13) | (0x02 << 8) | 0xBF);
  t[32] = R32V;
  t[78] = r.r78;
  if ((r.r78 & 0x3) == 0x2) t[0] |= 0x40; /* DBLR_CAL_EN for a normal calibration into the doubled range */
}

static void prog_all(const uint16_t t[113]) {
  for (int i = 112; i >= 0; i--) wr(i, t[i]);
}

static int cmd_init_normal(void) {
  uint16_t t[113];
  table_for(HOME, t, 0);
  prog_all(t);
  usleep(10000);
  wr(0, R0_FCAL1);
  mode = NORMAL;
  return 0;
}

static int cmd_init_instcal(void) {
  uint16_t t[113];
  table_for(5.65e9 / (double)CHDIV, t, 1); /* fVCO = 5.65 GHz, VCO_SEL = 7: no assist */
  prog_all(t);                     /* ends with R0, FCAL_EN = 1: normal calibration to 5.65 GHz */
  usleep(20000);
  wr(1, r1_instcal_on); /* INSTCAL_EN, and INSTCAL_DBLR_EN on the high side so the table covers the doubler */
  wr(106, 0x0400); /* index routine (TI patch for instant calibration) */
  wr(107, 0x0000);
  wr(108, 0x0000);
  wr(109, 0x0000);
  for (unsigned idx = 514; idx <= 519; idx++) {
    wr(106, 0x0400 | idx);
    wr(106, 0x0C00 | idx);
    wr(106, 0x0400 | idx);
  }
  wr(106, 0x0000);
  wr(0, R0_FCAL1); /* generate the instant-calibration settings */
  usleep(100000);
  wr(0, R0_FCAL0);
  usleep(20000);
  struct fr r;
  freq_fields(HOME, &r);
  if (r.r78 != cur[78]) wr(78, r.r78);
  wr(45, r.inum & 0xFFFF);
  wr(44, r.inum >> 16);
  wr(43, r.num & 0xFFFF);
  wr(42, r.num >> 16);
  wr(36, r.n);
  wr(0, R0_FCAL0);
  mode = INSTCAL;
  return 0;
}

int main(int argc, char** argv) {
  if (argc != 2 || (strcmp(argv[1], "low") && strcmp(argv[1], "high"))) {
    fprintf(stderr, "usage: lmxhop low|high\n");
    return 1;
  }
  if (!strcmp(argv[1], "high")) {
    SPI_DEV = "/dev/spidev1.6";
    PORT = 37101;
    CHDIV = 1;
    R32V = 0x1001;
    R78V = 0x0001;
    HOME = 10.3e9;
    DBL_OK = 1;
    r1_instcal_on = R1_INSTCAL_ON | 0x2; /* INSTCAL_DBLR_EN */
  }
  spi_fd = open(SPI_DEV, O_RDWR);
  if (spi_fd < 0) { perror(SPI_DEV); return 1; }
  uint8_t m = SPI_MODE_0, bits = 8;
  uint32_t hz = 1000000; /* as the stock software */
  if (ioctl(spi_fd, SPI_IOC_WR_MODE, &m) < 0 || ioctl(spi_fd, SPI_IOC_WR_BITS_PER_WORD, &bits) < 0 ||
      ioctl(spi_fd, SPI_IOC_WR_MAX_SPEED_HZ, &hz) < 0) { perror("spi ioctl"); return 1; }
  memcpy(cur, BASE_800M, sizeof cur);
  struct sched_param sp = {.sched_priority = 50};
  if (sched_setscheduler(0, SCHED_FIFO, &sp) != 0) perror("sched_setscheduler (continuing)");
  mlockall(MCL_CURRENT | MCL_FUTURE);

  int s = socket(AF_INET, SOCK_DGRAM, 0);
  struct sockaddr_in a = {0};
  a.sin_family = AF_INET;
  a.sin_port = htons(PORT);
  a.sin_addr.s_addr = htonl(INADDR_ANY);
  if (s < 0 || bind(s, (struct sockaddr*)&a, sizeof a) != 0) { perror("bind"); return 1; }
  fprintf(stderr, "lmxhop: %s, UDP %d\n", SPI_DEV, PORT);
  char buf[128], out[128];
  for (;;) {
    struct sockaddr_in from;
    socklen_t fl = sizeof from;
    ssize_t k = recvfrom(s, buf, sizeof buf - 1, 0, (struct sockaddr*)&from, &fl);
    if (k <= 0) continue;
    const double t0 = now_us();
    buf[k] = 0;
    nwr = 0;
    int rc = 0;
    const char* err = NULL;
    double f = 0;
    char c = buf[0];
    if (k > 2) f = strtod(buf + 2, NULL);
    struct fr r;
    if (c == 'I') rc = cmd_init_normal();
    else if (c == 'J') rc = cmd_init_instcal();
    else if (c == 'D') {
      int n = (int)f;
      if (n < 1 || n > 2047) err = "D needs 1..2047";
      else { r2_dly = 0x8000u | ((unsigned)n << 1); wr(2, r2_dly); }
    } else if (c == 'P') {
      if (mode != INSTCAL) err = "send J first";
      else if (freq_fields(f, &r) != 0) err = "frequency outside this synthesizer's range";
      else {
        if (r.r78 != cur[78]) wr(78, r.r78); /* output mux, double-buffered */
        wr(45, r.inum & 0xFFFF);
        wr(44, r.inum >> 16);
        wr(43, r.num & 0xFFFF);
        wr(42, r.num >> 16);
        wr(36, r.n);
      }
    } else if (c == 'R') {
      if (mode != INSTCAL) err = "send J first";
      else wr(0, R0_FCAL0);
    } else if (c == 'N' || c == 'F' || c == 'B' || c == 'S') {
      if (freq_fields(f, &r) != 0) err = "frequency outside this synthesizer's range";
      else if ((c == 'N' || c == 'B') && mode != NORMAL) err = "send I first";
      else if ((c == 'F' || c == 'S') && mode != INSTCAL) err = "send J first";
      else if (c == 'N') {
        if (r.r78 != cur[78]) wr(78, r.r78);
        wr(43, r.num & 0xFFFF);
        wr(42, r.num >> 16);
        wr(36, r.n);
        wr(22, (r.core << 13) | (0x02 << 8) | 0xBF);
        wr(0, ((r.r78 & 0x3) == 0x2) ? (R0_FCAL1 | 0x40) : R0_FCAL1);
      } else if (c == 'F' || c == 'S') {
        if (r.r78 != cur[78]) wr(78, r.r78);
        wr(45, r.inum & 0xFFFF);
        wr(44, r.inum >> 16);
        wr(43, r.num & 0xFFFF);
        wr(42, r.num >> 16);
        wr(36, r.n);
        wr(0, c == 'S' ? (R0_FCAL0 | 0x2000) : R0_FCAL0);
      } else {
        uint16_t t[113];
        table_for(f, t, 0);
        prog_all(t);
      }
    } else if (c == 'T') {
      int n = (int)f;
      if (n < 1 || n > 10000) err = "T needs 1..10000";
      else for (int i = 0; i < n; i++) wr(43, cur[43]);
    } else if (c == 'Q') {
      sendto(s, "OK 0 0", 6, 0, (struct sockaddr*)&from, fl);
      break;
    } else err = "unknown command";
    const double t1 = now_us();
    if (err || rc) snprintf(out, sizeof out, "ERR %s", err ? err : "failed");
    else snprintf(out, sizeof out, "OK %.1f %d", t1 - t0, nwr);
    sendto(s, out, strlen(out), 0, (struct sockaddr*)&from, fl);
  }
  close(spi_fd);
  return 0;
}
