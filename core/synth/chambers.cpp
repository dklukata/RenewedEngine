// The two-stroke's cylinder, with the gas laws of cylinders.cpp but its own ports and burn.
#include <algorithm>
#include <cmath>

#include "grw/cylinders.h"
#include "grw/mathx.h"

namespace grw {

namespace {
constexpr double kR = 287, kG = 1.32, kP0 = 101325, kWallT = 450;
constexpr int kVol = 1024, kTab = 256;
inline double look(const std::vector<float>& t, double x) {
  const int i = int(x);
  return t[size_t(i)] + (t[size_t(i) + 1] - t[size_t(i)]) * (x - i);
}
// how much of a chamber's breath leaves the port as a wave: a cylinder that did not burn only moves the gas standing there
inline double sent(double pBar, double least) {
  const double u = std::max(0.0, std::min(1.0, (pBar - 0.4) / 0.8));
  return least + (1 - least) * u * u * (3 - 2 * u);
}
}  // namespace

// The piston is its own valve: going down it uncovers the exhaust, then the transfers, through which the charge it has
// just squeezed in the crankcase sweeps the burnt gas out. Part of that charge follows it into the pipe, and the expansion
// chamber's returning wave pushes it back in on time, or not: that is the power band. At light throttle the sweep is too
// weak, so it takes two or more turns to clear a cylinder enough for it to burn again: the "ring-ding-ding".

void Cylinders::initTwoStroke() {
  exPort_.resize(kVol + 2);
  trPort_.resize(kVol + 2);
  const double clear = 1 / (s_.cr - 1);
  auto x = [&](double deg) { return s_.stroke * (look(vol_, deg / 360 * kVol) - clear); };
  const double exTop = x(180 - s_.exCam[0] / 2), trTop = x(180 - (s_.exCam[0] - 64) / 2);
  for (int i = 0; i < kVol + 2; i++) {
    const double y = s_.stroke * (vol_[size_t(i)] - clear), he = std::max(0.0, y - exTop), ht = std::max(0.0, y - trTop);
    // (an oval port: its rounded top opens over the first millimetres)
    exPort_[size_t(i)] = float(0.7 * 0.62 * s_.bore * he * std::min(1.0, 0.35 + he / (0.05 * s_.bore)));
    trPort_[size_t(i)] = float(0.7 * 1.25 * s_.bore * ht);
  }
}

void Cylinders::resetTwoStroke() {
  for (Cyl& c : c_) {
    c.V = Vd_ * look(vol_, c.a * kVol);
    c.Vc = Vd_ * (1 / (s_.caseCr - 1) + 1 + 1 / (s_.cr - 1)) - c.V;
    c.pc = 0.9 * kP0;
    c.mc = c.pc * c.Vc / (kR * 330);
    c.m = c.p * c.V / (kR * 500);
    c.res = 0.5 * c.m;
  }
}

// a share s of the cylinder's gas leaves, burntShare of it burnt
void Cylinders::outOf(Cyl& c, double s, double burntShare) {
  c.p *= 1 - kG * s;
  c.res = std::max(0.0, c.res - c.m * s * burntShare);
  c.m *= 1 - s;
  c.res = std::min(c.res, c.m);
}

void Cylinders::stepTwoStroke(double phase, double da, Pipe* ex, Pipe* in) {
  const double all = Vd_ * (1 / (s_.caseCr - 1) + 1 + 1 / (s_.cr - 1));
  const size_t n = c_.size();
  for (size_t i = 0; i < n; i++) {
    Cyl& c = c_[i];
    const double a0 = c.a;
    double a = phase - c.at;
    if (a < 0) a += 1;
    if (a >= 1) a -= 1;
    c.a = a;
    const unsigned bit = 1u << i;
    if (a < a0 && a0 > 0.5) top |= bit;
    if (a0 < 300.0 / 360 && a >= 300.0 / 360) { due |= bit; c.res0 = c.res / c.m; c.fill0 = (c.m - c.res) / mRef_; }
    const double V = Vd_ * look(vol_, a * kVol), iv = 1 / V;
    const double x = c.V * iv - 1, p0 = c.p;
    c.p *= 1 + x * (kG + 0.5 * kG * (kG - 1) * x);
    // the crankcase: what the piston leaves on one side it takes on the other
    const double Vc = all - V, xc = c.Vc / Vc - 1, pc0 = c.pc;
    c.pc *= 1 + xc * (1.38 + 0.26 * xc);
    work += (0.5 * (p0 + c.p) - 0.5 * (pc0 + c.pc)) * (V - c.V);
    c.V = V;
    c.Vc = Vc;
    if (c.lit) {
      const double deg = (a > 0.5 ? a - 1 : a) * 360, u = (deg - (c.b.a50 - 0.518 * c.b.dur)) / c.b.dur;
      if (u > 0 && u < 1) c.p += 0.29 * iv * std::max(0.0, c.m - c.res) * 3.1e6 * c.b.heat * look(burn_, u * kTab) / c.b.dur * da * 360;
      if (u >= 1 && a < 0.5) c.lit = false;
    }
    c.p += (c.m * kR * kWallT * iv - c.p) * kW_ * (1 + 0.25 * std::min(8.0, c.p * 1e-5));
    rise += (c.p - p0) * 1e-5;
    // exhaust port
    c.qx = 0;
    ex[i].out = 0.96 * ex[i].in;
    const double ae = look(exPort_, a * kVol), at = look(trPort_, a * kVol);
    if (ae > 0) {
      if (a < 0.5 && c.pEvo == 0) {
        opened |= bit;
        c.pEvo = c.p;
        c.send = sent(c.p * 1e-5, 0.4);
        c.lit = false;
        if (c.b.heat > 0.1) c.res = c.m;  // (else the fresh charge is still there, and the next sweep adds to it)
        c.lost = 0;
      }
      const double pp = std::max(2e4, pBack_ + 2 * ex[i].in * kUnit), d = c.p - pp;
      double q;
      if (d > 0) {
        q = flowInto(d, 2 * ae * ae * c.m * iv, zEx_, c.p);
        const double s = std::min(0.25, q * dt_ / c.m), xr = c.res / c.m;
        // the sweep pushes the burnt gas ahead of it: what leaves holds more of it than the cylinder does
        const double burnt = std::min(1.0, 1.6 * xr);
        c.lost = std::min(0.5 * mRef_, c.lost + c.m * s * (1 - burnt));
        outOf(c, s, burnt);
      } else {
        q = -flowInto(-d, 0.5 * ae * ae * pp / (kR * tEx_), zEx_, pp);
        const double s = std::min(0.25 * c.m + 1e-7, -q * dt_), fresh = std::min(c.lost, 0.85 * s);
        c.lost -= fresh;
        c.p += kG * kR * (tEx_ * (s - fresh) + 420 * fresh) * iv;
        c.m += s;
        c.res += s - fresh;
      }
      c.qx = zEx_ * q / kUnit;
      ex[i].out += c.send * c.qx;
    } else if (a > 0.5) c.pEvo = 0;
    // transfers, between the crankcase and the cylinder
    if (at > 0) {
      const double d = c.pc - c.p;
      if (d > 0) {
        const double q = std::min(std::sqrt(2 * d * c.mc / Vc), 330 * c.mc / Vc) * at, s = std::min(0.2 * c.mc, q * dt_);
        const double Tc = c.pc * Vc / (c.mc * kR);
        c.pc *= 1 - 1.38 * s / c.mc;
        c.mc -= s;
        c.p += kG * kR * Tc * s * iv;
        c.m += s;
      } else {
        const double q = std::min(std::sqrt(-2 * d * c.m * iv), 450 * c.m * iv) * at, s = std::min(0.2, q * dt_ / c.m), g = c.m * s;
        c.pc += 1.38 * kR * 700 * g / Vc;
        c.mc += g;
        outOf(c, s, c.res / c.m);
      }
    }
    // the reeds: thin petals the crankcase's suction lifts, shut the other way
    in[i].out = 0.88 * in[i].in;
    const double pi = std::max(5e3, pMan_ + 2 * in[i].in * kUnit), di = pi - c.pc;
    c.reed += (std::max(0.0, std::min(1.0, di / 9000)) - c.reed) * std::min(1.0, dt_ / 0.00025);
    if (di > 0 && c.reed > 1e-3) {
      const double cd = 0.62 * s_.inArea * c.reed, q = flowInto(di, 2 * cd * cd * pi / (kR * tIn_), zIn_, pi);
      const double s = std::min(0.2 * c.mc, q * dt_);
      c.pc += 1.38 * kR * tIn_ * s / Vc;
      c.mc += s;
      in[i].out -= zIn_ * q / kUnit;
    }
  }
}

}  // namespace grw
