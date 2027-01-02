#include "grw/rotary.h"

#include <emmintrin.h>

#include <algorithm>
#include <cmath>

namespace grw {
namespace {
constexpr double R = 287, P0 = 101325, kPi = 3.14159265358979323846, kLHV = 44e6;
constexpr int kFaces = 6, kRotors = 2, kDeg = 2160;  // (a face's four strokes take three turns of the shaft, worked out by half degrees)
constexpr double kCycle = 1080;
// a jet that leaves an edge, a throat or a sudden widening is turbulent: its pressure flutters by a few hundredths of the
// head it loses there, slowly in a wide pipe, fast in a narrow gap (Strouhal ~0.3). The whole breath of an engine is this
constexpr double kTurb = 0.017, kPort = 0.005, kSpray = 0.03;
constexpr double kStrouhal = 0.3;
// outside, the jet tears itself apart in the still air and is heard straight from there, with no silencer in between. It
// goes as the square of the speed within a puff. From one engine speed or one car to the next, it grows with the speed only:
// left whole, a big engine on small tips turned into white noise (at a metre, for a metre of width at 40 m/s)
constexpr double kJet = 0.0006;
// the gas that brushes past the holes of a straight silencer whistles and tears on their edges: loose wool leaves them bare
constexpr double kBare = 9;
// the walls of a box give way a little to each wave, and scatter it: what a pass as long as the box is wide loses. Thin
// plastic (the airbox and what follows it) keeps less than the double steel of a silencer. With perfect walls, every box
// rang on a few notes of its own at every engine speed, and the engine was heard as over a telephone. The lows push on the
// whole box at once: they lose nothing
constexpr double kPlastic = 0.25, kShell = 0.2, kBox = 0.08;  // (kBox: m, the width from which a pipe is a box)
// a crest of pressure runs faster than the rest of its wave by (g + 1) / 2g of its height
constexpr double kSteep = 0.86;
constexpr double kLoud = 0.58;  // the ear's gain on a full pull (some three pascals)
// the walls of the intake: the plenum's (cast) and the airbox's (thin plastic), kilos a square metre.
// They shake with the pressure inside and are heard through: next to them the snorkel alone is a whisper. All the
// faces draw on the same air, so what they sing is the engine's own note, deep and whole
constexpr double kCast = 12, kSheet = 0.6;
// and they are springs as well: under its first own note a wall hardly gives way, and the lowest notes stay in the box
constexpr double kPanel1 = 170, kPanel2 = 450, kPanel3 = 1150, kRib = 800, kPlay = 2.2;
// how near the engine bay is heard from behind the car, next to the tips: a matter of mixing (render.cpp brings the intake
// up again by up to kMixer when the throttle is open)
constexpr double kBay = 0.25, kMixer = 4;
constexpr double kBlock = 6e-5;  // the block's walls: pascals at a metre for the push of a burn
/** when a face fires (degrees of its cycle): one rotor, then the other, half a turn apart */
double fire(size_t c) { return double(c) * 180 + 60; }
double clampd(double x, double a, double b) { return x < a ? a : x > b ? b : x; }
double area(double mm) { return kPi * mm * mm / 4e6; }
double sound(double T) { return std::sqrt((1.4 - 0.06 * clampd((T - 300) / 400, 0, 1)) * R * T); }  // (hot gas is a little softer)
/** the mass flow through an opening between two waves: M^2 / (2 rho A^2) + Z M = D (exact, always stable) */
double Flow(double D, double Z, double rho, double A) {
  const double k = 1 / (2 * rho * A * A), a = std::fabs(D);
  return 2 * D / (Z + std::sqrt(Z * Z + 4 * k * a));
}
}  // namespace

double RotaryEngine::rnd() {
  uint32_t s = seed_;
  s ^= s << 13; s ^= s >> 17; s ^= s << 5;
  seed_ = s;
  return int32_t(s) / 2147483648.0;
}

// ---------------- pipes

const double kShort = 0.036;  // m: the shortest piece that can be worked out

void RotaryEngine::Tube::init(double len, double mm, double sr) {
  L = std::max(len, kShort);
  S = area(mm);
  oa = ob = wa = wb = 0;
  set(400, 0, sr);
}

void RotaryEngine::Tube::set(double T, double M, double sr) {
  c = sound(T);
  Z = c / S;
  Y = 1 / Z;
  rho = P0 / (R * T);
  vol = 1 / rho;
  const double mach = clampd(M / (rho * S * c), -0.3, 0.3), n = L / c * sr;
  na = std::max(2.0, n / (1 + mach));
  nb = std::max(2.0, n / (1 - mach));
  // the wall: the gas next to it sticks and cools, a loss that grows with the root of the frequency. A steel pipe's is
  // small (a decibel or two a metre at 8 kHz): nothing in a plain pipe muffles
  const double nu = 1.5e-5 * std::pow(T / 300, 1.7), r = std::sqrt(S / kPi);
  auto dB = [&](double f) { return 8.686 * L * 1.48 * 1.5 / (r * c) * std::sqrt(kPi * f * nu); };
  const double lo = dB(120), hi = dB(9000);
  g = std::pow(10, -lo / 20);
  h = 1 - std::pow(10, -(hi - lo) / 20);
  k = 1 - std::exp(-2 * kPi * 2200 / sr);
}

// every pipe has two ends where a wave arrives: they are read four at a time
void RotaryEngine::gather() {
  all_.clear();
  for (auto* v : {&pri_, &ln_, &run_, &pl_, &in_}) {
    for (Tube& t : *v) all_.push_back(&t);
    if (v == &pri_) all_.push_back(&sec_);
  }
  const size_t n = (all_.size() * 2 + 3) / 4 * 4;
  for (auto* v : {&eN_, &eD_, &eX_, &eL_, &eG_, &eH_, &eK_, &eO_}) v->assign(n, 0.f);
  eAt_.assign(n, 0);
  eMask_.assign(n, 15);
  int size = 0;
  for (size_t j = 0; j < all_.size(); j++) {
    int len = 32;
    while (len < all_[j]->L / 200 * fs_ + 8) len *= 2;
    for (size_t q = 0; q < 2; q++) { eAt_[2 * j + q] = size; eMask_[2 * j + q] = len - 1; size += len + 4; }
  }
  for (size_t e = all_.size() * 2; e < n; e++) { eAt_[e] = size; }
  wave_.assign(size_t(size) + 32, 0.f);
  for (float& x : eN_) x = 4;
  now_ = 0;
  settle();
  eD_ = eN_;
}

void RotaryEngine::settle() {
  const double wall = 1 - std::exp(-2 * kPi * 400 / fs_);
  const size_t plastic = pri_.size() + 1 + ln_.size();  // (where the intake starts in all_)
  for (size_t j = 0; j < all_.size(); j++) {
    const Tube& t = *all_[j];
    const double d = std::sqrt(4 * t.S / kPi), keep = d < kBox ? 1 : 1 - (j < plastic ? kShell : kPlastic) * std::min(1.0, t.L / d);
    eN_[2 * j] = float(t.na); eN_[2 * j + 1] = float(t.nb);
    for (size_t e = 2 * j; e < 2 * j + 2; e++) { eG_[e] = float(t.g); eH_[e] = float(1 - (1 - t.h) * keep); eK_[e] = float(keep < 1 ? wall : t.k); }
  }
}

// the waves that reach the ends. The front of a strong one catches up with its foot; it never overtakes it: there it stands
// as a shock, a few samples steep. And only what vibrates rubs on the wall: a pressure that stands still loses nothing
void RotaryEngine::read() {
  const __m128 one = _mm_set1_ps(1), half = _mm_set1_ps(0.5f), lean = _mm_set1_ps(float(kSteep / P0)), lo = _mm_set1_ps(-0.4f), hi = _mm_set1_ps(0.8f);
  const __m128 back = _mm_set1_ps(1.5f), ahead = _mm_set1_ps(0.7f), two = _mm_set1_ps(2), mean = _mm_set1_ps(2e-4f), c25 = _mm_set1_ps(2.5f);
  const float* w = wave_.data();
  for (size_t e = 0; e < eN_.size(); e += 4) {
    __m128 x = _mm_loadu_ps(&eX_[e]), d = _mm_loadu_ps(&eD_[e]);
    const __m128 up = _mm_min_ps(hi, _mm_max_ps(lo, _mm_mul_ps(lean, _mm_sub_ps(_mm_loadu_ps(&eO_[e]), x))));
    const __m128 want = _mm_div_ps(_mm_loadu_ps(&eN_[e]), _mm_add_ps(one, up));
    d = _mm_max_ps(two, _mm_min_ps(_mm_add_ps(d, ahead), _mm_max_ps(_mm_sub_ps(d, back), want)));
    _mm_storeu_ps(&eD_[e], d);
    const __m128i q = _mm_cvttps_epi32(d);
    const __m128 f = _mm_sub_ps(d, _mm_cvtepi32_ps(q));
    alignas(16) int k[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(k), q);
    auto four = [&](int i) { return _mm_loadu_ps(w + eAt_[e + size_t(i)] + ((now_ - k[i] - 2) & eMask_[e + size_t(i)])); };
    __m128 y3 = four(0), y2 = four(1), y1 = four(2), y0 = four(3);
    _MM_TRANSPOSE4_PS(y3, y2, y1, y0);
    // a cubic through the four samples around
    const __m128 c1 = _mm_mul_ps(half, _mm_sub_ps(y2, y0));
    const __m128 c2 = _mm_sub_ps(_mm_add_ps(y0, _mm_add_ps(y2, y2)), _mm_add_ps(_mm_mul_ps(c25, y1), _mm_mul_ps(half, y3)));
    const __m128 c3 = _mm_add_ps(_mm_mul_ps(half, _mm_sub_ps(y3, y0)), _mm_mul_ps(back, _mm_sub_ps(y1, y2)));
    __m128 v = _mm_add_ps(_mm_mul_ps(_mm_add_ps(_mm_mul_ps(_mm_add_ps(_mm_mul_ps(c3, f), c2), f), c1), f), y1);
    x = _mm_add_ps(x, _mm_mul_ps(_mm_sub_ps(v, x), mean));
    _mm_storeu_ps(&eX_[e], x);
    v = _mm_sub_ps(v, x);
    __m128 l = _mm_loadu_ps(&eL_[e]);
    l = _mm_add_ps(l, _mm_mul_ps(_mm_sub_ps(v, l), _mm_loadu_ps(&eK_[e])));
    _mm_storeu_ps(&eL_[e], l);
    v = _mm_sub_ps(v, _mm_mul_ps(_mm_loadu_ps(&eH_[e]), _mm_sub_ps(v, l)));
    _mm_storeu_ps(&eO_[e], _mm_add_ps(x, _mm_mul_ps(_mm_loadu_ps(&eG_[e]), v)));
  }
  for (size_t j = 0; j < all_.size(); j++) { all_[j]->oa = eO_[2 * j]; all_[j]->ob = eO_[2 * j + 1]; }
}

void RotaryEngine::write() {
  float* w = wave_.data();
  for (size_t j = 0; j < all_.size(); j++) {
    const int m = eMask_[2 * j], i = now_ & m;
    float *a = w + eAt_[2 * j], *b = w + eAt_[2 * j + 1];
    a[i] = float(all_[j]->wa);
    b[i] = float(all_[j]->wb);
    if (i < 4) { a[m + 1 + i] = a[i]; b[m + 1 + i] = b[i]; }  // (so that four in a row can always be read)
  }
  now_++;
}

void RotaryEngine::meet(Tube& A, Tube& B, Joint& j) {
  if (j.wool > 0) {
    // the holes of a packed silencer: the gas in them has a weight, then it has to work its way between the fibres, first
    // through the layer next to the tube, then into the depth of the packing, and its air gives way like a spring. What
    // rubs there never comes back to the pipe
    const double at = j.pc - j.w * j.q, p = (2 * (A.oa * A.Y + B.ob * B.Y) + at * j.G) * j.D;
    j.q = (p - at) * j.G;
    const double s = (j.pc + j.q * j.k1 - j.deep) * j.thru;
    j.pc += (j.q - s) * j.k1;
    j.deep += s * j.k2;
    A.wb = p - A.oa;
    B.wa = p - B.ob;
    return;
  }
  if (j.hole > 0) {  // the small holes of a silencer's tube, into the wool or the room around it
    // (the gas in them has a weight: the highest notes pass by without entering)
    const double at = j.pc - j.w * j.q, p = (2 * (A.oa * A.Y + B.ob * B.Y) + at * j.G) * j.D;
    j.q = (p - at) * j.G;
    j.pc += j.q * j.room * dt_;
    A.wb = p - A.oa;
    B.wa = p - B.ob;
    return;
  }
  const double q = (j.M > 0 ? j.kf * A.vol : j.kb * B.vol) * std::fabs(j.M);
  const double M = j.M = (2 * (A.oa - B.ob) + kTurb * q * j.M * breath(j)) / (A.Z + B.Z + j.r + q);
  A.wb = A.oa - A.Z * M;
  B.wa = B.ob + B.Z * M;
}

// a jet's small eddies alone, -1..1 or so. Its big ones move no gas in or out on the whole, and make next to no sound
double RotaryEngine::spray(double& fine, double& slow, double k, double lo) {
  fine += (rnd() - fine) * k;
  slow += (fine - slow) * lo;
  return (fine - slow) * 1.732 / std::sqrt(k / (2 - k));
}

// the open end: the lows turn back, the highs leave (past ka = 1 a pipe's mouth no longer holds them); the jet takes the rest
double RotaryEngine::mouth(Tube& t, Joint& j, double& lp, double k) {
  const double q = (j.M > 0 ? j.kf : j.kb) * t.vol * std::fabs(j.M);
  const double M0 = (2 * t.oa + kTurb * q * j.M * breath(j)) / (t.Z + q);
  lp += (t.oa - t.Z * M0 - lp) * k;
  t.wb = lp;
  return j.M = (t.oa - lp) / t.Z;
}

// ---------------- the engine from its sheet

void RotaryEngine::init(const RotarySpec& sp, double sr, uint32_t seed) {
  s_ = sp;
  const RotarySpec& e = s_;
  over_ = sr < 40000 ? 1 : 2;
  fs_ = sr * over_;
  dt_ = 1 / fs_;
  seed_ = seed ? seed : 12345;
  Vs_ = e.chamber;
  Vd_ = Vs_ * kFaces * 720 / kCycle;  // the air of two turns
  Vc_ = Vs_ / (e.cr - 1);
  tV_.assign(size_t(kDeg) + 2, 0.f);
  tdV_.assign(size_t(kDeg) + 2, 0.f);
  for (int i = 0; i <= kDeg + 1; i++) {  // (the volume between a face and its housing is an exact sine)
    const double t = i / 2.0 * kPi / 180;
    tV_[size_t(i)] = float(Vc_ + 0.5 * Vs_ * (1 - std::cos(t * 2 / 3)));
    tdV_[size_t(i)] = float(Vs_ / 3 * std::sin(t * 2 / 3));
  }
  // the holes that a rotor's seals uncover
  auto hole = [&](std::vector<float>& T, double o, double f, double edge, double A) {
    T.assign(size_t(kDeg) + 2, 0.f);
    for (int i = 0; i <= kDeg; i++) {
      const double d = i / 2.0;
      if (d <= o || d >= f) continue;
      const double u = std::min(1.0, (d - o) / edge), w = std::min(1.0, (f - d) / edge);
      T[size_t(i)] = float(A * std::pow(u * w, 0.7));  // (the edge of the rotor sweeps over the hole at full speed)
    }
  };
  const double size = std::pow(Vs_ / 654e-6, 2.0 / 3);
  hole(holeE_, e.port[0], e.port[1], e.sidePort ? 80 : 60, (e.sidePort ? 9.5e-4 : 8e-4) * size * e.ports);
  hole(holeI_, e.port[2], e.port[3], 80, 8.5e-4 * size * e.ports);
  const size_t n = kFaces, np = kRotors;
  p_.assign(n, P0); V_.assign(n, Vc_); m_.assign(n, 0); fb_.assign(n, 0); mf_.assign(n, 0); th_.assign(n, 0); back_.assign(np, 0);
  bS_.assign(n, 0); bD_.assign(n, 50); bX_.assign(n, 0); Q_.assign(n, 0); heat_.assign(n, 1); left_.assign(n, 0); late_.assign(n, 0);
  mS_.assign(n, 1); fEx_.assign(n, 0); fIn_.assign(n, 0); dp_.assign(n, 0); half_.assign(n, 0); hit_.assign(n, 0); thud_.assign(n, 0);
  burning_.assign(n, 0); lit_.assign(n, 1);
  vE_.assign(np, {}); vI_.assign(np, {});
  thr_ = 0; phase_ = e.phaser; ierr_ = isum_ = 0; exT_ = 800; Mm_ = Mi_ = 0; pc_ = 0;
  tqAcc_ = tqMean_ = tqLast_ = 0; tqN_ = 0;

  // a sudden change of width: what widens loses its speed as a jet, what narrows contracts first
  auto change = [](Joint& j, double S1, double S2, double soft = 1) {
    auto loss = [&](double from, double to) {
      const double small = std::min(from, to), q = small / std::max(from, to);
      return soft * (to > from ? (1 - q) * (1 - q) : 0.5 * (1 - q)) / (2 * small * small);
    };
    j.kf = loss(S1, S2);
    j.kb = loss(S2, S1);
    j.S = std::min(S1, S2);
  };
  // the friction along a pipe, bends included, counts at its end
  auto rub = [](Joint& j, const Tube& t) {
    const double k = (0.03 * t.L / std::sqrt(4 * t.S / kPi) + 0.1) / (2 * t.S * t.S);
    j.kf += k;
    j.kb += k;
  };

  // ---------------- exhaust
  pri_.assign(np, {}); jPri_.assign(np, {});
  // (each header as long as the sheet says, never two alike: the puffs reach the tail pipe a tenth of a millisecond early or
  // late. The low notes do not notice, but from 600 Hz up each rotor is heard on its own, and that is the detail of an
  // engine. Cut to one length, they made one clean note, like an organ's)
  for (size_t c = 0; c < np; c++) {
    pri_[c].init(e.pri[c], e.priD, fs_);
    jPri_[c].S = pri_[c].S;
    jPri_[c].kf = 0.4 / (2 * pri_[c].S * pri_[c].S);  // (into the collector: the jets rub against each other)
    jPri_[c].kb = 0.3 / (2 * pri_[c].S * pri_[c].S);
    rub(jPri_[c], pri_[c]);
  }
  sec_ = {}; jSec_ = {};
  sec_.init(e.sec[0], e.sec[1], fs_);
  bare_ = 0;
  struct Piece { double len, d, r = 0, hole = 0, room = 0, soft = 1, wool = 0, shell = 0; };
  std::vector<Piece> P;
  double bore = e.sec[1];
  auto wool = [&](double len, double d, double shell, double open, int parts) {  // a pierced tube through a packed shell
    const double S = area(d), V = std::max(0.3 * S, area(shell) - S) * len;
    // (never equal pieces: they would all stop the same notes and let the same ones through)
    double all = 0;
    for (int i = 0; i < parts; i++) all += std::pow(1.6, i);
    for (int i = 0; i < parts; i++) {
      const double w = std::pow(1.6, i) / all;
      P.push_back({len * w, d, 0, open * S / 550 * (0.5 + 0.5 * w * parts), V * w});
    }
  };
  // the same, the packing known: short pieces, for the wave to feel its wall all along
  auto packed = [&](double len, double d, double shell, double wool) {
    const int parts = std::min(std::max(3, int(len / 0.05 + 0.5)), std::max(1, int(len / kShort)));
    // (each one of its own length, from 0.7 to 1.3 of the mean: equal ones whistled, all together, near 5 kHz)
    double w[64], all = 0;
    for (int i = 0; i < parts; i++) all += w[i & 63] = 0.7 + 0.6 * std::fmod(0.31 + 0.618034 * i, 1);
    for (int i = 0; i < parts; i++) P.push_back({len * w[i & 63] / all, d, 0, 1, 0, 1, wool * 1000, std::max(shell, d + 10)});
  };
  for (const auto& q : e.line) {
    if (q.kind == 'p') { P.push_back({q.len, q.d}); bore = q.d; continue; }
    if (q.kind == 'm' && q.type == "straight") bare_ = std::max(bare_, 1 / (1 + q.wool));
    if (P.empty()) P.push_back({0.1, bore});
    if (q.kind == 'c') {
      // thousands of channels a millimetre wide: the gas rubs through them as through a filter (its cones are gentle)
      const double S = 0.7 * area(q.d), res = 32 * 3.7e-5 * 0.55 * q.len / (1.1e-6 * S * 0.45);
      P.back().soft = 0.3;
      P.push_back({0.35 * q.len, 0.84 * q.d, res});
      P.push_back({0.65 * q.len, 0.84 * q.d, 0, 0, 0, 0.3});
    } else if (q.kind == 'r') {
      if (q.wool > 0) packed(q.len, bore, q.d, q.wool);
      else wool(q.len, bore, q.d, 0.5, 4);
      P.push_back({0.04, bore});
    } else if (q.type == "straight") {
      if (q.wool > 0) packed(q.len, bore, q.d, q.wool);
      else wool(q.len, bore, q.d, 0.6, 4);
      P.push_back({0.04, bore});
    } else {
      // the pipes go some way into the shell at both ends, pierced there, so that they do not ring like a flute
      const double in = 0.22 * q.len, out = std::max(0.1, 0.3 * q.len), shell = 0.7 * q.d;
      wool(in, bore, shell, 0.5, 2);
      if (q.type == "turbo") {  // three passes through pierced tubes in one packed shell, turning in its two ends
        wool(0.6 * q.len, 1.08 * bore, shell, 0.35, 2);
        P.push_back({0.22 * q.len, 0.75 * q.d});
        wool(0.6 * q.len, 1.08 * bore, shell, 0.35, 2);
        P.push_back({0.15 * q.len, 0.75 * q.d});
      } else if (q.type == "chambered") {  // rooms behind bare walls, and tubes from one to the next
        P.push_back({0.32 * q.len, 0.75 * q.d});
        P.push_back({0.07, 1.3 * bore});
        P.push_back({0.36 * q.len, 0.75 * q.d});
      } else {
        // the makers' box: the gas comes out in one room, goes back through a pierced tube across the middle one, and
        // leaves from the third
        P.push_back({0.41 * q.len, 0.75 * q.d});
        wool(0.5 * q.len, 1.15 * bore, shell, 0.35, 2);
        P.push_back({0.04, 1.15 * bore});
        P.push_back({0.24 * q.len, 0.75 * q.d});
      }
      wool(out, bore, shell, 0.8, 3);
      P.push_back({0.04, bore});
    }
  }
  if (P.empty()) P.push_back({0.15, e.sec[1]});
  // (four tips are cut out of the silencer's back: together they are not much wider than the pipe)
  const double tipD = std::min(e.tip[1] * std::sqrt(double(std::max(1, e.tips))), 1.7 * bore);
  P.push_back({std::max(0.06, e.tip[0]), tipD});
  ln_.assign(P.size(), {}); jl_.assign(P.size() - 1, {});
  for (size_t q = 0; q < P.size(); q++) ln_[q].init(P[q].len * (1 + 0.06 * (e.own[(q * 3) % 16] - 0.5)), P[q].d, fs_);
  for (size_t q = 0; q + 1 < P.size(); q++) {
    Joint& j = jl_[q];
    change(j, ln_[q].S, ln_[q + 1].S, std::min(P[q].soft, P[q + 1].soft));
    rub(j, ln_[q]);
    j.r = P[q].r;
    j.hole = P[q].hole;
    j.room = P[q].room > 0 ? 550 * 550 / P[q].room : 0;
    j.slug = j.hole > 0 ? 1 / (j.hole * 2 * kPi * 3000) : 0;
    j.wool = P[q].wool;
    j.r1 = P[q].d / 2000;
    j.r2 = P[q].shell / 2000;
    j.len = P[q].len;
  }
  change(jSec_, sec_.S, ln_[0].S);
  rub(jSec_, sec_);
  jTip_ = {};
  {
    const double S = ln_.back().S;
    jTip_.S = S;
    jTip_.kf = 1 / (2 * S * S);
    jTip_.kb = 0.8 / (2 * S * S);
    rub(jTip_, ln_.back());
    tipLp_ = tipM_ = 0;
  }
  sprayK_ = 1 - std::exp(-2 * kPi * 8000 / fs_);
  sprayLo_ = 1 - std::exp(-2 * kPi * 1500 / fs_);
  jetHush_ = 1 - std::exp(-2 * kPi * 4000 / fs_);

  // ---------------- intake
  const double tb = area(e.tb) * 0.9;
  At_ = tb;
  run_.assign(np, {}); jRun_.assign(np, {});
  for (size_t c = 0; c < np; c++) {
    run_[c].init(e.run[0] * (1 + 0.05 * (e.own[(c * 5 + 2) % 16] - 0.5)), e.run[1], fs_);
    jRun_[c].S = run_[c].S;
    jRun_[c].kf = 1 / (2 * run_[c].S * run_[c].S);
    jRun_[c].kb = 0.25 / (2 * run_[c].S * run_[c].S);  // (its mouth is a trumpet)
    rub(jRun_[c], run_[c]);
  }
  nodeP_.assign(np, 0);
  pl_.assign(np, {});
  for (auto& t : pl_) t.init(e.plenum[0] / kRotors, e.plenum[1], fs_);
  P.clear();
  if (e.turbo) {  // the charge pipe and the cooler's core, up to the compressor
    P.push_back({0.5 * e.duct[0], e.duct[1]});
    P.push_back({0.3, 1.9 * e.duct[1], 0.35 * 345 / area(e.duct[1])});
    P.push_back({0.5 * e.duct[0], e.duct[1]});
    fan_ = P.size() - 1;
    P.push_back({0.35, e.duct[1]});
  } else {
    P.push_back({std::max(0.1, e.duct[0]), e.duct[1]});
    fan_ = 0;
  }
  const double paper = 0.35 * 345 / area(e.airbox[1]);  // the filter's
  if (e.cone) {
    P.back().r += 0.12 * 345 / area(P.back().d);
    P.push_back({0.06, std::max(1.35 * P.back().d, 90.0)});
  } else {
    // (the filter lies slantwise across the box: the wave meets it bit by bit)
    P.push_back({0.27 * e.airbox[0], e.airbox[1], paper / 3});
    P.push_back({0.2 * e.airbox[0], e.airbox[1], paper / 3});
    P.push_back({0.16 * e.airbox[0], e.airbox[1], paper / 3});
    P.push_back({0.37 * e.airbox[0], e.airbox[1]});
    P.push_back({e.snorkel[0], e.snorkel[1]});
  }
  in_.assign(P.size(), {}); jIn_.assign(P.size() - 1, {});
  for (size_t q = 0; q < P.size(); q++) in_[q].init(P[q].len * (1 + 0.06 * (e.own[(q * 7 + 5) % 16] - 0.5)), P[q].d, fs_);
  for (size_t q = 0; q + 1 < P.size(); q++) {
    change(jIn_[q], in_[q].S, in_[q + 1].S);
    rub(jIn_[q], in_[q]);
    jIn_[q].r = P[q].r;
  }
  fanR_ = e.turbo ? 1.5 * 345 / area(e.duct[1]) : 0;  // (a compressor holds its pressure whatever the flow does: little gets back through it)
  jThr_ = {};
  jThr_.S = At_;
  jMouth_ = {};
  jMouth_.S = in_.back().S;
  jMouth_.kf = 1 / (2 * jMouth_.S * jMouth_.S);
  jMouth_.kb = 0.6 / (2 * jMouth_.S * jMouth_.S);
  inLp_ = inM_ = 0;
  // what a pascal inside makes at a metre, above the wall's own notes: there it is all weight
  auto wall = [](double A, double kg) { return 1.2 * A / (2 * kPi * kg); };
  double skin = 0;
  auto side = [](const Tube& t) { return kPi * std::sqrt(4 * t.S / kPi) * t.L; };
  for (const Tube& t : run_) skin += side(t);
  for (const Tube& t : pl_) skin += side(t);
  skinP_ = wall(skin, kCast) / double(pl_.size());
  // (a small box is stiffer than a big one)
  const double small = clampd(std::pow(0.009 / (area(e.airbox[1]) * e.airbox[0]), 1.0 / 3), 0.7, 1.5) * (0.92 + 0.16 * e.own[7]);
  const double at[4] = {kPanel1 * small, kPanel2 * small, kPanel3 * small, kRib * (0.92 + 0.16 * e.own[11])};
  for (int i = 0; i < 4; i++) {
    Panel& w = panel_[i];
    w = {};
    const double t = std::tan(kPi * at[i] / fs_), n = 1 / (1 + t / kPlay + t * t);
    w.g = n * (i < 3 ? 0.5 : 1);
    w.a1 = 2 * (t * t - 1) * n;
    w.a2 = (1 - t / kPlay + t * t) * n;
  }
  skinB_ = e.cone ? 0 : wall(kPi * e.airbox[1] / 1000 * e.airbox[0] + 2 * area(e.airbox[1]), kSheet);

  // ---------------- the block: a cast box that rings in a dozen ways, each one pushed by one rotor more than by the other
  modes_.assign(10, {});
  const double f0 = 560 * std::pow(86.0 / 90, 0.8) * std::pow(4.0 / kRotors, 0.3) * (0.9 + 0.2 * e.own[1]);
  for (size_t q = 0; q < modes_.size(); q++) {
    Mode& m = modes_[q];
    const double f = f0 * (1 + 0.52 * double(q)) * (0.94 + 0.12 * e.own[(q + 4) % 16]), w = 2 * kPi * f / sr, d = std::exp(-w / 2 / (9 + 0.8 * double(q)));
    m.b1 = 2 * d * std::cos(w);
    m.b2 = -d * d;
    m.g = (1 - d) / (1 + 0.25 * double(q));
    for (size_t c = 0; c < n; c++) {
      const int at = int(c) % kRotors;
      m.at.push_back(std::cos(kPi * double(q % 5) * (at + 0.5) / kRotors + 0.7 * e.own[(q + 9) % 16]));
    }
  }
  hitK_ = 1 - std::exp(-1 / (0.0003 * sr));
  hitD_ = 1 - std::exp(-1 / (0.0005 * sr));
  for (auto& x : hb_) for (double& y : x) y = 0;
  lowG_ = 1; lowGi_ = 0; lowK_ = 1 - std::exp(-2 * kPi * 85 / sr);
  for (double& x : low_) x = 0;
  ear_ = 0.01; earG_ = 4; earGi_ = 0; earH_ = 0; earN_ = 0;
  earA_ = 1 - std::exp(-1 / (0.1 * sr));
  earR_ = 1 - std::exp(-1 / (0.45 * sr));
  bayK_ = 1 - std::exp(-2 * kPi * 450 / sr);
  bay_[0] = bay_[1] = 0;
  hpK_ = 1 - std::exp(-2 * kPi * 18 / sr);
  for (double& x : hpE_) x = 0;
  earHk_ = 1 - std::exp(-2 * kPi * 40 / sr);
  gather();
  blk_ = 0;
  slowT_ = 0;
  theta_ = 0;
  for (size_t c = 0; c < n; c++) {
    const double t = th_[c] = std::fmod(2 * kCycle - fire(c), kCycle);
    V_[c] = tV_[size_t(t * 2)];
    m_[c] = P0 * V_[c] / (R * 320);
  }
  block();
}

double RotaryEngine::tipSpeed() const {
  const Tube& t = ln_.back();
  return std::max(0.0, Mm_ / (t.rho * t.S));
}

// every 32 steps: the control unit, and what the pipes' temperatures and mean flow change
void RotaryEngine::block() {
  const RotarySpec& e = s_;
  const double dt = 32 * dt_, rpm = ctl_.rpm, g = clampd(ctl_.gas, 0, 1);
  // the idle's air: as much as this engine needs to turn over on its own, against its friction (bar)
  const double fr = 0.62 + rpm * 9e-5 + rpm * rpm * 1.15e-8;
  const bool near = g < 0.03 && rpm < e.idle * 1.5;
  if (near && tqMean_ != 0) {
    ierr_ += (clampd(fr - tqMean_ / (Vd_ * 1e5 / (4 * kPi)), -1, 1) - ierr_) * std::min(1.0, dt * 2);
    isum_ = clampd(isum_ + ierr_ * dt * 0.12, -0.4, 0.6);
  } else ierr_ = 0;
  idleSpark_ = near ? -12 : 0;  // (an idle burns late: it keeps the revs steady, and leaves hot, pressed gas for the exhaust)
  // (the plate is set for the air an idle takes, near a third of a full charge: the control only trims it,
  // slowly, or the idle would swell and fade after each lift of the foot)
  const double idleM = Vd_ * e.idle / 120 * 1.18 * 0.3, full = At_ * P0 * 0.0404 / 17.2;
  const double idleA = clampd(idleM / full * (1 + isum_ + 0.08 * ierr_) + std::max(0.0, rpm - 1200) * 1.1e-6 * clampd(1.5 * Vd_ / At_, 0.5, 2.5), 0.002, 0.12);
  const double want = idleA + (1 - idleA) * (g < 0.999 ? std::pow(g, e.pedal) : 1);
  thr_ += (want - thr_) * std::min(1.0, dt * 45);
  phi_ = g > 0.8 ? 1.12 : 1;
  phase_ += (e.phaser * clampd(1 - (rpm - 1.25 * e.idle) / 1000, 0, 1) * clampd(1 - g / 0.15, 0, 1) - phase_) * std::min(1.0, dt * 8);
  pc_ = P0 * (ctl_.air * (1 + clampd(ctl_.boost, -0.4, 3)) - 1);
  jThr_.S = std::max(2e-5, At_ * thr_ * 0.25);  // (each side of the plate is a slot of its own)
  // the pipes' temperatures and mean flows drift slowly: every three milliseconds is enough
  if (slowT_-- > 0) return;
  slowT_ = 7;
  // the eddies of each jet: as slow as it is wide
  auto eddy = [&](Joint& j, double rho, double M) {
    const double u = std::min(500.0, std::fabs(M) / (rho * j.S) + 2), f = kStrouhal * u / std::sqrt(4 * j.S / kPi);
    j.nk = 1 - std::exp(-2 * kPi * std::min(f, 0.3 * fs_) / fs_);
    // (two poles in a row: their joint gain for white noise)
    const double a = 1 - j.nk, k2 = j.nk * j.nk;
    j.ng = 1.732 / std::sqrt(k2 * k2 * (1 + a * a) / std::pow(1 - a * a, 3));
  };
  const double hot = clampd(exT_, 350, 1350), per = Mm_ / kRotors;
  for (size_t c = 0; c < pri_.size(); c++) {
    pri_[c].set(hot, per, fs_);
    eddy(jPri_[c], pri_[c].rho, 2 * per);
    // (past a seal the gap is a few millimetres and the gas near the speed of sound: a bright hiss)
    vI_[c].S = 8e-5; eddy(vI_[c], 1.1, 100 * 1.1 * 8e-5);
  }
  sec_.set(0.94 * hot, Mm_, fs_);
  eddy(jSec_, sec_.rho, Mm_);
  const size_t n = ln_.size();
  for (size_t q = 0; q < n; q++) {
    const double x = (double(q) + 0.5) / double(n);
    ln_[q].set(std::max(280.0, ctl_.midK + (ctl_.tailK - ctl_.midK) * x), Mm_, fs_);
  }
  // (its finest eddies are born at the edge: up to the speed over the width, and less and less beyond)
  const Tube& t = ln_.back();
  const double wide = std::sqrt(4 * t.S / kPi), U = Mm_ / (t.rho * t.S), k = 1 - std::exp(-2 * kPi * clampd(2 * U / wide, 1000, 9000) / fs_);
  jetK_ = k;
  jetG_ = kJet * t.rho * wide * (1 + kBare * bare_) * 40 / std::max(20.0, U);
  for (size_t q = 0; q + 1 < n; q++) {
    Joint& j = jl_[q];
    if (j.wool > 0) {
      // a quarter of the tube's wall is holes, a millimetre thick and three and a half wide; the flow past them holds them
      // half shut. The fibres keep the gas between them at their own heat, cooler than the pipe's
      const double wall = 2 * kPi * j.r1 * j.len, open = 0.25, T = 0.5 * (450 + P0 / (R * ln_[q].rho)), rho = P0 / (R * T);
      const double visc = j.wool * std::pow(T / 300, 0.7) / (2 * kPi * j.len * rho), D = j.r2 - j.r1, a = j.r1 + D / 3;
      const double past = 0.3 * Mm_ / (ln_[q].rho * ln_[q].S) / open / wall;
      j.k1 = R * T / (kPi * (a * a - j.r1 * j.r1) * j.len) * dt_;
      j.k2 = R * T / (kPi * (j.r2 * j.r2 - a * a) * j.len) * dt_;
      // (what has to move before the fibres feel anything: the gas of the holes, that of the fibres right behind them, and
      // the tube's own, from its middle to its wall. So the highest notes run straight down the middle)
      j.w = (0.0055 / open + j.r1 / 4) / wall / dt_;
      j.G = 1 / (j.w + past + visc * std::log((j.r1 + D / 6) / j.r1) + j.k1);
      j.D = 1 / (ln_[q].Y + ln_[q + 1].Y + j.G);
      j.thru = 1 / (visc * std::log((j.r1 + D * 2 / 3) / (j.r1 + D / 6)) + j.k1 + j.k2);
      const double on = q + 2 < n && jl_[q + 1].wool > 0 ? kPi * rho / (j.wool * std::pow(T / 300, 0.7) * j.len) : 0;
      // (at most what makes the two pieces equal: beyond, they would throw the sound at each other, louder each time)
      j.on1 = std::min(on * (a * a - j.r1 * j.r1), 0.5 / j.k1);
      j.on2 = std::min(on * (j.r2 * j.r2 - a * a), 0.5 / j.k2);
    } else if (j.hole > 0) {
      j.w = j.slug / dt_;
      j.G = 1 / (1 / j.hole + j.w);
      j.D = 1 / (ln_[q].Y + ln_[q + 1].Y + j.G);
    } else eddy(j, ln_[q].rho, Mm_);
  }
  eddy(jTip_, ln_.back().rho, Mm_);
  // (each tip's own width: past ka ~ 1 its sound leaves for good)
  auto lip = [&](double c, double d) { return 1 - std::exp(-0.95 * c / (d / 2000) / fs_); };
  tipK_ = lip(t.c, e.tip[1]);
  // (its highs leave in a beam, and the listener is not in it: up to 2 kHz or so for a tip of 70 mm little is lost, then
  // it falls fast. From a disc that breathes, half way to the side)
  beam_ = 1 - std::exp(-1.7 * 343 / (e.tip[1] / 2000) / fs_);
  beamIn_ = 1 - std::exp(-343 / std::sqrt(in_.back().S / kPi) / fs_);
  for (auto& x : run_) x.set(ctl_.Ti + 12, -Mi_ / kRotors, fs_);
  for (auto& x : pl_) x.set(ctl_.Ti, 0, fs_);
  for (size_t q = 0; q < in_.size(); q++) in_[q].set(e.turbo && q <= fan_ ? ctl_.Ti + 10 : tAmb_, -Mi_, fs_);
  for (size_t q = 0; q < jIn_.size(); q++) eddy(jIn_[q], 1.18, Mi_);
  for (auto& j : jRun_) eddy(j, 1.18, 2 * Mi_ / kRotors);
  eddy(jMouth_, 1.18, Mi_);
  eddy(jThr_, 1.18, Mi_ * 0.25);
  inK_ = lip(in_.back().c, std::sqrt(4 * in_.back().S / kPi) * 1000);
  settle();
}

// ---------------- one step

// the faces between their ports; returns the gas's torque
double RotaryEngine::faces() {
  const RotarySpec& e = s_;
  const float *I = holeI_.data(), *E = holeE_.data(), *tV = tV_.data(), *tdV = tdV_.data();
  const double rpm = ctl_.rpm, Ti = ctl_.Ti + 12;
  const double hw = std::sqrt(0.3 + rpm / 3000) * 0.7;  // (the burn lasts half as long again as a piston engine's: as much goes to its walls)
  const double size = std::pow(Vs_ / 654e-6, 2.0 / 3), halfway = kCycle / 2, set = 1000;
  theta_ += ctl_.dth / over_;
  if (theta_ >= kCycle) theta_ -= kCycle;
  double tq = 0;
  // what the other faces of a rotor push through the port they share
  double mx[kRotors] = {}, mi[kRotors] = {};
  for (size_t c = 0; c < kFaces; c++) { const size_t q = c % kRotors; mx[q] += fEx_[c]; mi[q] += fIn_[c]; }
  for (size_t c = 0; c < kFaces; c++) {
    const size_t q = c % kRotors;
    double th = theta_ - fire(c);
    if (th < 0) th += kCycle;
    const double u = th * 2;
    const int i = std::min(kDeg - 1, int(u));
    const double f = u - i, V = tV[i] + (tV[i + 1] - tV[i]) * f, o = th_[c];
    // (a face whose ports are shut only presses, burns and expands: one step in two is enough)
    const double ui0 = u - 2 * phase_, ui = ui0 < 0 ? ui0 + kDeg : ui0;
    const int ii = std::min(kDeg - 1, int(ui));
    const double ae0 = E[i] + (E[i + 1] - E[i]) * f, ai0 = I[ii] + (I[ii + 1] - I[ii]) * (ui - ii);
    if (over_ == 2 && !half_[c] && ae0 <= 1e-7 && ai0 <= 1e-7 && fEx_[c] == 0 && fIn_[c] == 0) { half_[c] = 1; continue; }
    const double step = half_[c] ? 2 : 1, dt = dt_ * step;
    half_[c] = 0;
    th_[c] = th;
    if (th >= e.port[0] && o < e.port[0]) opened |= 1u << c;
    double p = p_[c], m = m_[c], fb = fb_[c];
    const double g = burning_[c] ? 1.29 : fb > 0.5 ? 1.28 : 1.36, x = V_[c] / V - 1, p1 = p;
    V_[c] = V;
    p *= 1 + g * x * (1 + (g - 1) * 0.5 * x);
    double T = p * V / (m * R);
    // the spark
    const double s0 = bS_[c], tt = th > halfway ? th - kCycle : th, oo = o > halfway ? o - kCycle : o;
    if (tt >= s0 && oo < s0 && tt - oo < 40 && !burning_[c]) {
      const double air = m * (1 - fb), full = clampd(m * R * 330 / (Vs_ * P0), 0, 1);
      if (lit_[c] && mf_[c] > air * 0.045 && mf_[c] > 1e-9) {
        burning_[c] = 1;
        left_[c] = fb;
        bX_[c] = 0;
        mS_[c] = m;
        // no two burns are alike: two hundredths apart with the foot down, four times that on the little gas of an idle
        Q_[c] = std::min(mf_[c], air / 14.7) * kLHV * (e.turbo ? 0.84 : 0.93) * 0.94 * heat_[c] *
                std::max(0.0, 1 + (0.025 + 0.06 * (1 - full)) * (rnd() + rnd() + rnd()));
      }
      mf_[c] = 0;  // (unlit, it is the afterfire's: engine_synth.cpp)
    }
    if (burning_[c]) {
      const double y = (tt - s0) / bD_[c];
      // the chamber is long and thin: the flame leaves its trailing end behind, which burns on into the pipe
      const double z = std::max(0.0, (y - 0.3) / 2.4);
      double xb = (1 - late_[c]) * (1 - std::exp(-5 * y * y * y)) + late_[c] * (1 - std::exp(-5 * z * z * z)) * 1.0013;
      if (z > 1.1) { burning_[c] = 0; xb = 1; }
      const double d = std::max(0.0, xb - bX_[c]);
      bX_[c] = std::max(xb, bX_[c]);
      p += 0.29 / V * Q_[c] * d * std::min(1.0, m / mS_[c]);
      fb = burning_[c] ? std::max(fb, 0.5 + 0.5 * xb) : 1;
    }
    // heat to the walls
    T = p * V / (m * R);
    const double pb = std::sqrt(p / P0), h = 210 * pb * std::sqrt(pb) * hw, Aw = 0.031 * size + 2 * V / 0.08;
    p -= 0.3 / V * h * Aw * (T - 440) * dt;
    if (p > 1.3 * P0) {  // the seals leak
      const double dm = std::min(0.02 * m, 1.6e-6 * p * 0.0404 / std::sqrt(T) * dt);
      p -= g * R * T * dm / V;
      m -= dm;
    }
    // the exhaust port
    double ae = ae0, M = 0;
    const Tube& pr = pri_[q];
    if (ae > 1e-7) {
      ae *= std::max(0.0, 1 + kSpray * spray(vE_[q].n0, vE_[q].n, sprayK_, sprayLo_));
      const double D = p - P0 - 2 * pr.ob - pr.Z * (mx[q] - fEx_[c]);
      M = Flow(D, pr.Z, D > 0 ? p / (R * T) : pr.rho, ae);
      M = clampd(M, -m * 0.2 / dt, std::min(ae * p * 0.0404 / std::sqrt(T), m * 0.2 / dt));
      const double dm = M * dt;
      if (M > 0) {
        exT_ += (T * 0.93 - exT_) * dm * 9 / (Vd_ * 500);
        p -= g * R * T * dm / V;
      } else {
        p -= 1.33 * R * exT_ * dm / V;
        fb = (fb * m - dm) / (m - dm);
      }
      m -= dm;
    }
    if (M == 0 && fEx_[c] != 0) hit_[c] += 0.9 + 0.12 * rnd();
    mx[q] += M - fEx_[c];
    fEx_[c] = M;
    // the intake port
    double ai = ai0, Mi = 0;
    const Tube& ru = run_[q];
    if (ai > 1e-7) {
      ai *= 1 + kPort * breath(vI_[q]);
      const double pu0 = P0 + 2 * ru.ob - ru.Z * (mi[q] - fIn_[c]), D = pu0 - p;
      Mi = Flow(D, ru.Z, D > 0 ? std::max(3e4, P0 + ru.ob) / (R * Ti) : p / (R * T), ai);
      const double pu = D > 0 ? std::max(2e4, pu0) : p, lim = ai * pu * 0.0404 / std::sqrt(D > 0 ? Ti : T);
      Mi = clampd(Mi, -std::min(lim, m * 0.2 / dt), lim);
      const double dm = Mi * dt;
      if (dm > 0) {
        double br = 0;
        if (back_[q] > 0) { br = std::min(dm, back_[q]); back_[q] -= br; }
        fb = (fb * m + br) / (m + dm);
        mf_[c] += (dm - br) / 14.7 * phi_;
        m += dm;
        p += 1.38 * R * Ti * dm / V;
      } else {
        back_[q] -= dm * fb;
        m += dm;
        p += g * R * T * dm / V;
      }
    } else if (fIn_[c] != 0) hit_[c] += 0.9 + 0.12 * rnd();
    mi[q] += Mi - fIn_[c];
    fIn_[c] = Mi;
    // the next spark
    if (th >= set && o < set) {
      const double thin = clampd(1 - m * R * 330 / (Vs_ * P0), 0, 1), dil = std::max(0.0, fb - 0.12), luck = (e.sidePort ? 0.6 : 1) * rnd();
      bD_[c] = std::min(210.0, (92 + 16 * rpm / e.red) * (1 + 0.25 * thin + 1.3 * dil) * (1 + (0.04 + 0.35 * dil) * luck));
      late_[c] = std::min(0.45, 0.14 + 0.1 * thin + 0.45 * dil + 0.05 * luck);
      bS_[c] = std::max(-55.0, 28 + 34 * dil + 0.4 * ctl_.retard - 0.5 * idleSpark_ + (4 + 26 * dil) * luck - 0.518 * bD_[c]) - e.spark * clampd(4 * ctl_.gas, 0, 1);
    }
    p_[c] = p = std::max(p, 5000.0);
    m_[c] = std::max(m, 1e-7);
    fb_[c] = clampd(fb, 0, 1);
    dp_[c] += p - p1;
    tq += step * (p - P0) * (tdV[i] + (tdV[i + 1] - tdV[i]) * f);
  }
  for (size_t q = 0; q < kRotors; q++) {
    pri_[q].wa = pri_[q].ob + pri_[q].Z * mx[q];
    run_[q].wa = run_[q].ob - run_[q].Z * mi[q];
  }
  return tq;
}

void RotaryEngine::exhaust() {
  const RotarySpec& e = s_;
  // the two headers meet
  double s = 0, y = 0, rz[kRotors];
  for (size_t c = 0; c < kRotors; c++) {
    const Joint& j = jPri_[c];
    const double q = 1 / (pri_[c].Z + (j.M > 0 ? j.kf : j.kb) * pri_[c].vol * std::fabs(j.M));
    rz[c] = q;
    s += 2 * pri_[c].oa * q;
    y += q;
  }
  s = (s + 2 * sec_.ob * sec_.Y) / (y + sec_.Y);
  for (size_t c = 0; c < kRotors; c++) {
    Tube& t = pri_[c];
    Joint& j = jPri_[c];
    const double k = (j.M > 0 ? j.kf : j.kb) * t.vol;
    j.M = (2 * t.oa - s + kTurb * k * j.M * std::fabs(j.M) * breath(j)) * rz[c];
    t.wb = t.oa - t.Z * j.M;
  }
  sec_.wa = s - sec_.ob;
  // through the turbines, or straight into the line
  {
    Tube &t = sec_, &to = ln_[0];
    Joint& j = jSec_;
    const double D = 2 * (t.oa - to.ob), Z = t.Z + to.Z;
    if (e.turbo) {
      const double A = e.turbine * (1 + ctl_.gate) * (1 + kTurb * breath(j)), pu = P0 + std::max(-5e4, 2 * t.oa - t.Z * j.M);
      j.M = Flow(D, Z, pu / P0 * t.rho, A);
      j.M = std::min(j.M, A * pu * 0.0404 / std::sqrt(std::max(300.0, exT_)));
    } else {
      const double q = (j.M > 0 ? j.kf * t.vol : j.kb * to.vol) * std::fabs(j.M);
      j.M = (D + kTurb * q * j.M * breath(j)) / (Z + q);
    }
    t.wb = t.oa - t.Z * j.M;
    to.wa = to.ob + to.Z * j.M;
    Mm_ += (j.M - Mm_) * 8 * dt_;
  }
  // the line
  for (size_t q = 0; q + 1 < ln_.size(); q++) {
    meet(ln_[q], ln_[q + 1], jl_[q]);
    if (q > 0 && jl_[q - 1].on1 > 0) {  // (some of the sound goes round by the wool, along the tube)
      Joint &a = jl_[q - 1], &b = jl_[q];
      const double m1 = (a.pc - b.pc) * a.on1, m2 = (a.deep - b.deep) * a.on2;
      a.pc -= m1 * a.k1; b.pc += m1 * b.k1;
      a.deep -= m2 * a.k2; b.deep += m2 * b.k2;
    }
  }
  // the tips: a small sphere of gas that breathes; the pressure at a metre is what its flow gains or loses
  Tube& t = ln_.back();
  const double M = mouth(t, jTip_, tipLp_, tipK_);
  double pa = (M - tipM_) * fs_ / (4 * kPi) * (1.18 / t.rho);  // (hot gas takes more room than the air it pushes)
  tipM_ = M;
  const double U = std::fabs(M) / (t.rho * t.S);
  pa += spray(jet_, jetLo_, jetK_, jetHush_) * jetG_ * U * U;  // (it breathes with each puff)
  paBeam_ += (pa - paBeam_) * beam_;
  paEx_ += (paBeam_ - paEx_) * beam_;
}

void RotaryEngine::intake() {
  const RotarySpec& e = s_;
  // the plenum: each runner's mouth, and the stretch of plenum on both sides of it
  double num[kRotors], den[kRotors];
  for (size_t c = 0; c < kRotors; c++) {
    const Joint& j = jRun_[c];
    const double q = 1 / (run_[c].Z + (j.M > 0 ? j.kf : j.kb) * run_[c].vol * std::fabs(j.M));
    num[c] = 2 * run_[c].oa * q;
    den[c] = q;
  }
  for (size_t k = 0; k < kRotors; k++) {
    double a = num[k] + 2 * pl_[k].ob * pl_[k].Y, b = den[k] + pl_[k].Y;
    if (k) { a += 2 * pl_[k - 1].oa * pl_[k - 1].Y; b += pl_[k - 1].Y; }
    const double p = nodeP_[k] = a / b;
    pl_[k].wa = p - pl_[k].ob;
    if (k) pl_[k - 1].wb = p - pl_[k - 1].oa;
  }
  for (size_t c = 0; c < kRotors; c++) {
    Joint& j = jRun_[c];
    Tube& t = run_[c];
    const double k = (j.M > 0 ? j.kf : j.kb) * t.vol;
    j.M = (2 * t.oa - nodeP_[c] + kTurb * k * j.M * std::fabs(j.M) * breath(j)) * den[c];
    t.wb = t.oa - t.Z * j.M;
  }
  // the throttle
  {
    Tube &A = pl_.back(), &B = in_[0];
    Joint& j = jThr_;
    // (past half the pressure the slot runs at the speed of sound: nothing of its turbulence goes back up to the filter)
    const double calm = clampd(1 - 1.9 * std::fabs(A.oa - B.ob) * 2 / P0, 0.06, 1);
    const double a = At_ * thr_ * (1 + kTurb * calm * breath(j)), D = 2 * (A.oa - B.ob), pu = std::max(1e4, P0 + (D > 0 ? 2 * A.oa - A.Z * j.M : 2 * B.ob + B.Z * j.M));
    const double lim = a * pu * 0.0404 / std::sqrt(ctl_.Ti);
    j.M = clampd(Flow(D, A.Z + B.Z, pu / (R * ctl_.Ti), a), -lim, lim);
    A.wb = A.oa - A.Z * j.M;
    B.wa = B.ob + B.Z * j.M;
    Mi_ += (-j.M - Mi_) * 8 * dt_;
  }
  for (size_t q = 0; q + 1 < in_.size(); q++) {
    if (q == fan_ && (e.turbo || pc_ != 0)) {  // the compressor: it holds its pressure, and hardly lets the pulses through
      Tube &A = in_[q], &B = in_[q + 1];
      Joint& j = jIn_[q];
      j.M = (2 * (A.oa - B.ob) - pc_ - fanR_ * Mi_) / (A.Z + B.Z + fanR_);
      A.wb = A.oa - A.Z * j.M;
      B.wa = B.ob + B.Z * j.M;
    } else meet(in_[q], in_[q + 1], jIn_[q]);
  }
  const double M = mouth(in_.back(), jMouth_, inLp_, inK_);
  paIn_ += ((M - inM_) * fs_ / (4 * kPi) - paIn_) * beamIn_;
  inM_ = M;
  double inside = 0;
  for (double x : nodeP_) inside += x;
  const Tube& box = in_[in_.size() - (in_.size() > 1 ? 2 : 1)];
  const double pb = (box.oa + box.wb) * skinB_;
  paSkin_ = panel_[3].run(inside * skinP_) + panel_[0].run(pb) + panel_[1].run(pb) + panel_[2].run(pb);
}

void RotaryEngine::step() {
  read();
  const double tq = faces();
  exhaust();
  intake();
  write();
  work += tq * ctl_.rpm * kPi / 30 * dt_;
  tqAcc_ += tq;
  tqN_++;
  if (theta_ < tqLast_) { tqMean_ = tqAcc_ / tqN_; tqAcc_ = 0; tqN_ = 0; }
  tqLast_ = theta_;
}

void RotaryEngine::sample(double& ex, double& in, double& mech) {
  opened = 0;
  work = 0;
  for (double& x : dp_) x = 0;
  double pe = 0, pi = 0;
  for (int o = 0; o < over_; o++) {
    if (blk_-- <= 0) {
      blk_ = 31;
      block();
    }
    step();
    if (over_ == 1) { pe = paEx_; pi = paIn_ + paSkin_; break; }
    // half the rate again: two chains of all-pass filters
    static const double K[2][4] = {{0.07711507983241622, 0.4820706250610472, 0.7968204713315797, 0.9412514277740471},
                                   {0.2659685265210946, 0.6651041532634957, 0.8841015085506159, 0.9820054141886075}};
    double* z[2] = {hb_[0] + 8 * (1 - o), hb_[1] + 8 * (1 - o)};
    double v[2] = {paEx_, paIn_ + paSkin_};
    for (int q = 0; q < 2; q++) {
      double x = v[q];
      for (int i = 0; i < 4; i++) { const double y = z[q][2 * i] + K[1 - o][i] * (x - z[q][2 * i + 1]); z[q][2 * i] = x; z[q][2 * i + 1] = y; x = y; }
      (q ? pi : pe) += 0.5 * x;
    }
  }
  // the block: the pressure's rise pushes on it, the seals knock on the edges of the ports, and it rings through its walls
  double v[kFaces];
  const double tap = 0.6 * 4.5e4 * std::min(1.1, s_.tick) * (0.6 + ctl_.rpm / 5000);
  for (size_t c = 0; c < kFaces; c++) {
    // (a soft knock of half a millisecond: always the same, or nearly, turn after turn)
    thud_[c] += (hit_[c] - thud_[c]) * hitK_;
    hit_[c] -= hit_[c] * hitD_;
    v[c] = dp_[c] + tap * thud_[c];
  }
  double pm = 0;
  for (Mode& m : modes_) {
    double x = 0;
    for (size_t c = 0; c < kFaces; c++) x += v[c] * m.at[c];
    const double y = m.g * x + m.b1 * m.y1 + m.b2 * m.y2;
    pm += y - m.y2;
    m.y2 = m.y1;
    m.y1 = y;
  }
  pm *= kBlock * s_.mech;
  // what is under hearing goes
  auto low = [&](double x, int q) { hpE_[q] += (x - hpE_[q]) * hpK_; return x - hpE_[q]; };
  pe = low(pe, 0);
  pi = low(pi, 1);
  // from outside, the engine is at the other end of the car, three times as far as the tips, under a bonnet and behind the
  // whole body, which its highs do not turn round
  const double far = 0.35 + 0.65 * ctl_.inside;
  auto bay = [&](double x, double& z) { z += (x - z) * bayK_; return far * (z + (x - z) * (0.12 + 0.58 * ctl_.inside)); };
  // the intake is most of what an engine sings under a kilohertz, outside too: the bonnet and the body only stop its highs
  bay_[0] += (pi - bay_[0]) * bayK_;
  pi = kBay * (1 + 0.4 * ctl_.inside) * (bay_[0] + (pi - bay_[0]) * (0.15 + 0.45 * ctl_.inside));
  pm = bay(pm, bay_[1]);
  // the ear gets used to a level in a tenth of a second and forgets it in half a one. It follows the loudness, never the
  // wave: between an idle and a full pull there are forty decibels, too many for a loudspeaker, and no pulse is touched
  // (it hears the mix, with the intake as loud as the mixer plays it)
  const double all = pe + pi * (2.5 + (kMixer - 2.5) * (1 - ctl_.inside) * std::min(1.0, 2 * ctl_.gas)) + pm;
  earH_ += (all - earH_) * earHk_;
  const double w = (all - earH_) * (all - earH_);
  ear_ += (w - ear_) * (w > ear_ ? earA_ : earR_);
  if (earN_-- <= 0) {
    earN_ = 63;
    const double g = std::pow(std::sqrt(ear_) + 0.02, -0.5);
    earGi_ = (g - earG_) / 64;
    // a sound brought closer gains less in its lows than in the rest (the ear's curves of equal loudness draw together
    // there): without it, an idle would be all hum
    lowGi_ = (kLoud * std::pow(g / kLoud, 0.4) - lowG_) / 64;
  }
  earG_ += earGi_;
  lowG_ += lowGi_;
  auto heard = [&](double x, double& z) { z += (x - z) * lowK_; return x * earG_ + z * (lowG_ - earG_); };
  ex = heard(pe, low_[0]);
  in = heard(pi, low_[1]);
  mech = heard(pm, low_[2]);
}

}  // namespace grw
