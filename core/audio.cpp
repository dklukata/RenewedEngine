#include "audio.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <atomic>

#include "grw/car_spec.h"
#include "grw/dsp.h"
#include "grw/engine_synth.h"

namespace re {

namespace {

constexpr int kChannels = kAudioChannels;
constexpr int kBlock = kAudioBlock;           // synth block (2.5 ms at 48 kHz)

const std::vector<grw::CarSpec>* g_profiles = nullptr;
AudioHooks g_hooks;
double g_volume = 0.6;
int g_sr = 48000;

std::mutex g_m;
double g_cpu = 0, g_cpuAcc = 0, g_cpuSpan = 0;

double Now() { return AudioNow(); }

// ---- voices: one per car that sounds. The game thread writes the frames (g_m), the audio thread owns the rest.
constexpr int kVoices = 20;
struct Voice {
  bool used = false;      // g_m
  uintptr_t key = 0;      // g_m
  EngineFrame prev, cur;  // g_m
  bool have = false;      // g_m
  double interval = 1.0 / 30;
  // audio thread
  int profile = -1, quality = 1;
  std::unique_ptr<grw::EngineSynth> eng[2];  // [0] the full synth, [1] the light one (a far car); both while they cross
  std::unique_ptr<CarRender> mix[2];
  double part[2] = {0, 0};  // the crossfade
  grw::EngineParams par;
  bool curInit = false;
  double fade = 0, die = 0;  // die: how long the engine has been switched off (s)
  int lastShift = -1;
  // flames: counted by the audio thread from its synth, taken by the game thread in AudioPush
  const grw::EngineSynth* flameEng = nullptr;
  int flameLast = 0;
  double flameELast = 0;
  std::atomic<uint32_t> flames{0}, flameMilli{0};
};
Voice V[kVoices];

// ---- telemetry: the audio thread writes a snapshot, the game thread reads it without waiting (a sequence lock)
std::atomic<uint32_t> g_telSeq{0};
EngineTelemetry g_tel;
double g_telLast = -1;
void PublishTelemetry(const grw::EngineSynth& e, int profile, double now) {
  if (now - g_telLast < 0.02) return;
  g_telLast = now;
  const uint32_t s = g_telSeq.load(std::memory_order_relaxed);
  g_telSeq.store(s + 1, std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_release);
  g_tel.time = now;
  g_tel.profile = profile;
  g_tel.e = e.telemetry();
  std::atomic_thread_fence(std::memory_order_release);
  g_telSeq.store(s + 2, std::memory_order_release);
}
float g_scratch[kBlock * kChannels];

// ---- the light voices play at half the rate, together on one bus, brought to the full rate once (a half-band filter)
constexpr int kHalfTaps = 12;  // on each side
struct HalfBus {
  float x[(kBlock / 2 + 2 * kHalfTaps) * kChannels] = {};  // the last block's end, then this one
  double h[kHalfTaps];
  int tail = 0;  // blocks left to play after the last voice
  HalfBus() {
    double sum = 0;
    for (int i = 0; i < kHalfTaps; i++) {
      const double u = i + 0.5, w = 0.42 + 0.5 * std::cos(3.14159265358979 * u / kHalfTaps) + 0.08 * std::cos(2 * 3.14159265358979 * u / kHalfTaps);
      h[i] = std::sin(3.14159265358979 * u) / (3.14159265358979 * u) * w;
      sum += 2 * h[i];
    }
    for (double& v : h) v /= sum;
  }
  float* in() { return x + 2 * kHalfTaps * kChannels; }
  void clear() { std::fill(in(), in() + kBlock / 2 * kChannels, 0.f); }
  void addTo(float* out) {
    constexpr int n = kBlock / 2;
    for (int i = 0; i < n; i++)
      for (int c = 0; c < kChannels; c++) {
        const float* p = x + (i + kHalfTaps) * kChannels + c;
        double mid = 0;  // halfway between p and the next one
        for (int k = 0; k < kHalfTaps; k++) mid += h[k] * (double(p[-k * kChannels]) + p[(k + 1) * kChannels]);
        out[(2 * i) * kChannels + c] += p[0];
        out[(2 * i + 1) * kChannels + c] += float(mid);
      }
    std::memmove(x, x + n * kChannels, sizeof(float) * 2 * kHalfTaps * kChannels);
  }
};
HalfBus g_half;
int g_sounding = 0;
std::map<int, int> g_bad;  // audio thread: synths thrown away, per profile (3 of one: it is not built again)

// ---- synths are built on demand on a worker thread: the level calibration takes 30-80 ms, too long for the audio
// thread, and building every car's every exhaust line at start-up would take far too long. A synth has its own state,
// so two taxis need two synths: the built ones go back to a pool when their car goes away.
constexpr int kLight = 1 << 20;   // added to a profile's index: its light synth
constexpr int kQuality = 1 << 21;  // and the quality of its full one (0 to 3 times this)
/** what the built synths are filed under */
int Key(int profile, bool light, int quality) {
  return profile < 0 ? -1 : light ? profile + kLight : profile + (std::clamp(quality, 1, 4) - 1) * kQuality;
}
constexpr size_t kKeepIdle = 16;  // idle synths kept (the player's other lines, the traffic just passed)
std::mutex g_bm;
std::condition_variable g_bcv;
std::deque<int> g_want;                                         // to build, most wanted first
std::map<int, int> g_pending;                                   // queued or being built, per profile
std::map<int, int> g_held;                                      // ready, idle or in a voice, per profile
std::multimap<int, std::unique_ptr<grw::EngineSynth>> g_built;  // ready, not taken by the audio thread yet
unsigned g_builds = 0;
// audio thread: idle synths and when they were last used
struct Idle { int profile; double t; std::unique_ptr<grw::EngineSynth> eng; };
std::vector<Idle> g_idle;

void WantLocked(int profile, bool first) {  // g_bm held
  if (!g_profiles || profile < 0 || (profile & (kLight - 1)) >= int(g_profiles->size())) return;
  g_pending[profile]++;
  if (first) g_want.push_front(profile);
  else g_want.push_back(profile);
}

/** a synth of this profile for a voice: an idle one, a freshly built one, or null while one is built */
std::unique_ptr<grw::EngineSynth> TakeSynth(int profile, std::map<int, int>& waiting) {
  for (size_t i = 0; i < g_idle.size(); i++)
    if (g_idle[i].profile == profile) {
      auto e = std::move(g_idle[i].eng);
      g_idle.erase(g_idle.begin() + long(i));
      return e;
    }
  if (const auto bad = g_bad.find(profile); bad != g_bad.end() && bad->second >= 3) return nullptr;
  std::lock_guard<std::mutex> lk(g_bm);
  auto b = g_built.find(profile);
  if (b != g_built.end()) {
    auto e = std::move(b->second);
    g_built.erase(b);
    return e;
  }
  // one build per voice still waiting
  if (++waiting[profile] > g_pending[profile]) {
    WantLocked(profile, true);
    g_bcv.notify_one();
  }
  return nullptr;
}

void GiveBack(int profile, std::unique_ptr<grw::EngineSynth> e) {
  if (!e) return;
  g_idle.push_back({profile, Now(), std::move(e)});
  while (g_idle.size() > kKeepIdle) {
    size_t old = 0;
    for (size_t i = 1; i < g_idle.size(); i++) if (g_idle[i].t < g_idle[old].t) old = i;
    const int p = g_idle[old].profile;
    g_idle.erase(g_idle.begin() + long(old));
    std::lock_guard<std::mutex> lk(g_bm);
    g_held[p]--;
  }
}

double Lerp(double a, double b, double t) { return a + (b - a) * t; }
V3 Lerp(const V3& a, const V3& b, double t) { return {Lerp(a.x, b.x, t), Lerp(a.y, b.y, t), Lerp(a.z, b.z, t)}; }
Pose Lerp(const Pose& a, const Pose& b, double t) {
  if (a.exterior != b.exterior) return b;
  Pose p = b;
  p.car = Lerp(a.car, b.car, t);
  p.right = Lerp(a.right, b.right, t);
  p.up = Lerp(a.up, b.up, t);
  p.back = Lerp(a.back, b.back, t);
  p.lis = Lerp(a.lis, b.lis, t);
  p.lisRight = Lerp(a.lisRight, b.lisRight, t);
  p.occl = Lerp(a.occl, b.occl, t);
  p.tunnel = Lerp(a.tunnel, b.tunnel, t);
  p.tunnelW = Lerp(a.tunnelW, b.tunnelW, t);
  return p;
}

void DropSynths(Voice& R) {
  for (int i = 0; i < 2; i++) {
    if (R.eng[i]) GiveBack(Key(R.profile, i, R.quality), std::move(R.eng[i]));
    if (R.mix[i]) R.mix[i]->reset();
    R.part[i] = 0;
  }
}

// one voice's block, added to out (a light synth's to the half-rate bus); false when the voice has ended (faded out, its car gone)
bool RenderVoice(Voice& R, float* out, int n, bool silent, std::map<int, int>& waiting) {
  EngineFrame a, b;
  double interval;
  bool have;
  {
    std::lock_guard<std::mutex> lk(g_m);
    a = R.prev;
    b = R.cur;
    interval = R.interval;
    have = R.have;
  }
  const double now = Now();
  const double delay = std::clamp(interval * 1.1, 0.008, 0.08);
  const double span = b.time - a.time;
  const double t = span > 1e-4 ? std::clamp((now - delay - a.time) / span, 0.0, 1.0) : 1.0;
  const bool stale = now - b.time > 0.35;
  // an engine switched off: no more spark, the revs run down in ~0.7 s, then silence
  R.die = have && b.dying ? R.die + double(n) / g_sr : 0;
  const bool dying = R.die > 0;
  const bool want = have && b.active && (dying ? R.die < 0.75 : !stale) && !silent;

  if (b.profile >= 0 && (b.profile != R.profile || b.quality != R.quality)) {  // another car or another exhaust line
    DropSynths(R);
    R.profile = b.profile;
    R.quality = b.quality;
    R.curInit = false;
    R.lastShift = b.shiftCount;
  }
  const int L = b.light ? 1 : 0;
  if (!R.eng[L] && R.profile >= 0 && want) R.eng[L] = TakeSynth(Key(R.profile, L, R.quality), waiting);
  // the full and the light synth cross in 0.15 s, once the wanted one is ready
  const bool first = R.part[0] + R.part[1] <= 0;
  if (R.eng[L]) {
    const double st = first ? 1 : n / (0.15 * g_sr);
    R.part[L] = std::min(1.0, R.part[L] + st);
    R.part[1 - L] = std::max(0.0, R.part[1 - L] - st);
  }
  for (int i = 0; i < 2; i++) {
    if (R.eng[i] && R.part[i] <= 0) {
      GiveBack(Key(R.profile, i, R.quality), std::move(R.eng[i]));
      if (R.mix[i]) R.mix[i]->reset();
    }
    if (R.eng[i] && !R.mix[i]) R.mix[i] = std::make_unique<CarRender>(i ? g_sr / 2.0 : double(g_sr));
  }
  grw::EngineSynth* eng = R.eng[L] ? R.eng[L].get() : R.eng[1 - L].get();
  // a pause cuts short; a car that goes (too far, one too many) fades away, and traffic comes in the same way
  const double tau = silent ? 0.04 : want ? (b.soft ? 0.15 : 0.04) : dying ? 0.03 : stale ? 0.1 : 0.25;
  const double kFade = 1 - std::exp(-double(n) / (tau * g_sr));
  R.fade += ((want && eng ? 1.0 : 0.0) - R.fade) * kFade;
  if (!eng || (!want && R.fade < 1e-3)) {
    R.fade = 0;
    if (R.curInit) {
      R.curInit = false;
      for (auto& m : R.mix) if (m) m->reset();
    }
    // the car is gone (or silent for good): the voice ends, its synth goes back to the pool
    if (!have || !b.active || stale || dying) return false;
    return true;
  }

  // parameters of this block: the last two physics steps interpolated, then smoothed (12 ms)
  grw::EngineParams T;
  T.rpm = Lerp(a.rpm, b.rpm, t);
  T.throttle = Lerp(a.throttle, b.throttle, t);
  T.load = Lerp(a.load, b.load, t);
  T.outRev = Lerp(a.outRev, b.outRev, t);
  T.gload = T.load;
  T.gear = b.synthGear;
  T.limiter = b.limiter;
  T.speed = std::fabs(Lerp(a.speed, b.speed, t));
  T.ambient = b.ambientC;
  T.humidity = b.humidity;
  T.rain = b.rain;
  T.airSpeed = b.airSpeed >= 0 ? Lerp(a.airSpeed >= 0 ? a.airSpeed : b.airSpeed, b.airSpeed, t) : -1;
  if (dying) {
    T.rpm = std::max(60.0, b.rpm * (1 - std::pow(R.die / 0.75, 1.3)));
    T.throttle = T.load = T.gload = 0;
    T.limiter = false;
    for (auto& e : R.eng) if (e) e->flatShift(0.02);
  }
  grw::EngineParams& C = R.par;
  if (!R.curInit) {
    C = T;
    R.curInit = true;
    R.lastShift = b.shiftCount;
  }
  const double kP = 1 - std::exp(-double(n) / (0.012 * g_sr));
  C.rpm += (T.rpm - C.rpm) * kP;
  C.throttle += (T.throttle - C.throttle) * kP;
  C.load += (T.load - C.load) * kP;
  C.outRev += (T.outRev - C.outRev) * kP;
  C.gload += (T.gload - C.gload) * kP;
  C.gear = T.gear;
  C.limiter = T.limiter;
  C.speed = T.speed;
  C.ambient = T.ambient;
  C.humidity = T.humidity;
  C.rain = T.rain;
  C.airSpeed = T.airSpeed;

  // a gear change: the synchro (a manual), the ignition cut and the dog teeth (dual clutch), a soft clunk (torque converter)
  if (b.shiftCount != R.lastShift) {
    R.lastShift = b.shiftCount;
    const double d = b.shiftTime, ped = b.pedal;
    for (auto& e : R.eng) {
      if (!e) continue;
      if (b.shiftKind == 2) {
        e->gearboxEvent("sync", 1, d * 0.55);
        e->gearboxEvent("clunk", 0.2 + 0.6 * ped, d + 0.03);
      } else if (b.shiftKind == 1) {
        if (b.flatShift > 0) e->flatShift(b.flatShift);
        e->gearboxEvent("dog", 0.6 + 0.4 * std::max(ped, b.shiftUp ? 0.0 : 0.6), d * 0.5);
        e->gearboxEvent("clunk", 0.5 + 0.5 * ped, d);
      } else {
        e->gearboxEvent("clunk", 0.15 + 0.2 * ped, d * 0.6);
      }
    }
  }

  const double vol = g_volume * (g_hooks.volume ? g_hooks.volume() : 1.0) * R.fade * b.gain;
  const Pose pose = Lerp(a.pose, b.pose, t);
  for (int i = 0; i < 2; i++) {
    if (!R.eng[i]) continue;
    grw::EngineParams P = C;
    const int m = (i ? n / 2 : n) * kChannels;
    R.mix[i]->render(*R.eng[i], P, pose, vol * std::sqrt(R.part[i]), g_scratch, i ? n / 2 : n);
    // a synth gone wrong (a bad number in a data file) would silence every car for good: it is thrown away, not pooled
    float sum = 0;
    for (int k = 0; k < m; k++) sum += g_scratch[k];
    if (!std::isfinite(sum)) {
      const int p = Key(R.profile, i, R.quality);
      if (g_hooks.log) g_hooks.log("synth '%s' went wrong: %s", (*g_profiles)[size_t(R.profile)].id.c_str(), g_bad[p] < 2 ? "started again" : "given up");
      g_bad[p]++;
      R.eng[i].reset();
      R.mix[i].reset();
      R.part[i] = 0;
      R.flameEng = nullptr;
      std::lock_guard<std::mutex> lk(g_bm);
      g_held[p]--;
      continue;
    }
    float* to = i ? g_half.in() : out;
    for (int k = 0; k < m; k++) to[k] += g_scratch[k];
    if (i) g_half.tail = 2;
  }
  if (!R.eng[0] && !R.eng[1]) return true;  // (both gone wrong)
  eng = R.eng[L] ? R.eng[L].get() : R.eng[1 - L].get();
  if (b.telemetry) PublishTelemetry(*eng, R.profile, now);
  if (R.flameEng != eng) {
    R.flameEng = eng;
    R.flameLast = eng->flames();
    R.flameELast = eng->flameEnergy();
  } else if (eng->flames() != R.flameLast) {
    R.flames.fetch_add(uint32_t(eng->flames() - R.flameLast));
    R.flameMilli.fetch_add(uint32_t(std::max(0.0, eng->flameEnergy() - R.flameELast) * 1000));
    R.flameLast = eng->flames();
    R.flameELast = eng->flameEnergy();
  }
  return true;
}

void RenderBlock(float* out, int n) {
  std::fill(out, out + n * kChannels, 0.f);
  const bool silent = g_hooks.silent && g_hooks.silent();
  std::map<int, int> waiting;
  int sounding = 0;
  g_half.clear();
  for (Voice& v : V) {
    bool used;
    {
      std::lock_guard<std::mutex> lk(g_m);
      used = v.used;
    }
    if (!used) continue;
    if (RenderVoice(v, out, n, silent, waiting)) {
      if (v.fade > 0.01) sounding++;
      continue;
    }
    // ended: free the slot, unless its car came back meanwhile
    std::lock_guard<std::mutex> lk(g_m);
    if (v.have && v.cur.active && !v.cur.dying && Now() - v.cur.time < 0.35) continue;
    DropSynths(v);
    v.used = false;
    v.have = false;
    v.key = 0;
    v.profile = -1;
    v.curInit = false;
    v.fade = v.die = 0;
  }
  if (g_half.tail > 0) {
    g_half.tail--;
    g_half.addTo(out);
  }
  g_sounding = sounding;
}

}  // namespace

void AudioBuildLoop() {
  grw::flushDenormals();
  for (;;) {
    int p;
    unsigned n;
    {
      std::unique_lock<std::mutex> lk(g_bm);
      g_bcv.wait(lk, [] { return !g_want.empty(); });
      p = g_want.front();
      g_want.pop_front();
      n = g_builds++;
    }
    const double t0 = Now();
    const size_t id = size_t(p & (kLight - 1));
    const bool light = (p & kLight) != 0;
    // each copy its own seed: two cars of the same model do not sound exactly alike
    auto s = std::make_unique<grw::EngineSynth>((*g_profiles)[id], light ? g_sr / 2.0 : double(g_sr), 1234u + unsigned(id) + 7919u * n, 1 + p / kQuality);
    if (g_hooks.log) {
      const std::string kind = light ? " (light)" : p >= kQuality ? " (quality " + std::to_string(1 + p / kQuality) + ")" : "";
      g_hooks.log("synth '%s'%s ready in %.0f ms", (*g_profiles)[id].id.c_str(), kind.c_str(), (Now() - t0) * 1000);
    }
    std::lock_guard<std::mutex> lk(g_bm);
    g_pending[p]--;
    g_held[p]++;
    g_built.emplace(p, std::move(s));
  }
}

void AudioPrepare(const std::vector<int>& wanted, int quality) {
  std::vector<int> profiles;
  for (int p : wanted) profiles.push_back(Key(p, false, quality));
  {
    std::lock_guard<std::mutex> lk(g_bm);
    for (size_t i = profiles.size(); i-- > 0;)  // the first one first
      if (g_pending[profiles[i]] + g_held[profiles[i]] == 0) WantLocked(profiles[i], true);
  }
  g_bcv.notify_one();
}

void AudioSetup(const std::vector<grw::CarSpec>* profiles, const AudioHooks& hooks, double volume, int sampleRate) {
  g_profiles = profiles;
  g_hooks = hooks;
  g_volume = volume;
  g_sr = sampleRate;
}

void AudioRender(float* out, int blocks) {
  const double t0 = Now();
  for (int k = 0; k < blocks; k++) RenderBlock(out + k * kBlock * kChannels, kBlock);
  g_cpuAcc += Now() - t0;
  g_cpuSpan += double(kBlock * blocks) / g_sr;
  if (g_cpuSpan >= 1.0) {
    g_cpu = 100 * g_cpuAcc / g_cpuSpan;
    g_cpuAcc = g_cpuSpan = 0;
  }
}

int AudioPush(const EngineFrame& f, double* flameEnergy) {
  std::lock_guard<std::mutex> lk(g_m);
  Voice* v = nullptr;
  for (Voice& x : V) if (x.used && x.key == f.key) { v = &x; break; }
  if (!v) {
    if (!f.active || f.dying) return 0;
    for (Voice& x : V) if (!x.used) { v = &x; break; }
    if (!v) return -1;  // every voice taken: this car keeps the game's sound
    v->used = true;
    v->key = f.key;
    v->flames.store(0);
    v->flameMilli.store(0);
    v->have = false;
    v->interval = 1.0 / 30;
  }
  // (switched off or gone: it ends where it was, as it was)
  EngineFrame c = f;
  if ((!f.active || f.dying) && v->have) {
    c = v->cur;
    c.active = f.active;
    c.dying = f.dying;
  }
  c.time = Now();
  if (v->have) {
    const double dt = c.time - v->cur.time;
    if (dt > 0.001 && dt < 0.2) v->interval += (dt - v->interval) * 0.1;
  }
  v->prev = v->have ? v->cur : c;
  v->cur = c;
  v->have = true;
  if (flameEnergy) *flameEnergy = v->flameMilli.exchange(0) / 1000.0;
  return int(v->flames.exchange(0));
}

int AudioVoices() { return g_sounding; }
double AudioCpu() { return g_cpu; }

bool AudioTelemetry(EngineTelemetry& out) {
  for (int i = 0; i < 4; i++) {
    const uint32_t s1 = g_telSeq.load(std::memory_order_acquire);
    if (s1 & 1) continue;
    EngineTelemetry c = g_tel;
    std::atomic_thread_fence(std::memory_order_acquire);
    if (g_telSeq.load(std::memory_order_relaxed) == s1) {
      if (s1 == 0) return false;
      out = c;
      return true;
    }
  }
  return false;
}

}  // namespace re
