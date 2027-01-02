// The cars' voices, the same on every system; the sound output itself is the platform's (windows/audio_xaudio2.cpp).
// Several cars sound at once (the player's and the nearest traffic), one voice each, keyed by the vehicle.
// The game thread pushes one EngineFrame per car and physics step; the audio thread renders the synth in blocks of 2.5 ms,
// one step behind, interpolating between the last two frames (smooth at any frame rate, 30 Hz logic included), and
// mixes it (render.h).
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

#include "render.h"
#include "grw/engine_synth.h"

namespace grw { struct CarSpec; }

namespace re {

struct EngineFrame {
  double time = 0;        // AudioNow() (set by Push)
  uintptr_t key = 0;      // the vehicle: one voice per key
  double gain = 1;        // this car's level (traffic setting)
  bool active = false;    // a car is synthesized
  bool dying = false;     // its engine has just been switched off: it runs down and stops
  bool soft = false;      // comes in slowly (traffic)
  bool light = false;       // the light synth: half the sample rate, half the cost
  int profile = -1;       // index into the profiles
  int quality = 1;        // of the full synth, 1 to 4: for a mod's own simulation (EngineSynth::makeGuest)
  double rpm = 800, throttle = 0, load = 0, outRev = 0, speed = 0;
  int synthGear = 1;
  bool limiter = false;
  Pose pose;              // the car and the camera (exterior = the spatialized sound, else the in-car mix)
  int shiftCount = 0;
  bool shiftUp = true;
  int shiftKind = 0;      // 0 torque converter, 1 dual clutch, 2 manual
  double flatShift = 0;   // ignition cut with the throttle held (s)
  double shiftTime = 0.3, pedal = 0;
  bool telemetry = false;  // publish this car's simulated state (the telemetry panel)
  double ambientC = 20, humidity = 0.5, rain = 0, airSpeed = -1;  // the weather (EngineParams)
};

// the simulated state of the car whose frame asked for it (AudioTelemetry)
struct EngineTelemetry {
  double time = 0;  // AudioNow() when it was taken
  int profile = -1;
  grw::EngineSynth::Telemetry e;
};

struct AudioHooks {
  float (*volume)() = nullptr;  // game SFX volume x fader, 0..1
  bool (*silent)() = nullptr;   // paused, menu, loading
  void (*log)(const char* fmt, ...) = nullptr;
};

// ---- written by each platform
/** starts the audio thread and the build thread (profiles must stay alive); synths are built on demand on a worker thread */
bool AudioStart(const std::vector<grw::CarSpec>* profiles, const AudioHooks& hooks, double volume, int sampleRate);
/** the sound output works: false while it could not start, or has lost its device */
bool AudioRunning();
/** the clock of the game thread and the audio thread (s); 0 before AudioStart */
double AudioNow();

// ---- for the platform's output
constexpr int kAudioChannels = 2, kAudioBlock = 120;  // frames a synth block (2.5 ms at 48 kHz)
/** to call first, from AudioStart */
void AudioSetup(const std::vector<grw::CarSpec>* profiles, const AudioHooks& hooks, double volume, int sampleRate);
/** audio thread: renders blocks x kAudioBlock interleaved stereo frames (flush the denormals on that thread) */
void AudioRender(float* out, int blocks);
/** builds the synths asked for; never returns, to run on a low-priority thread */
[[noreturn]] void AudioBuildLoop();

// ---- for the game thread
/** builds these profiles' synths ahead of need, the first one first (a car's stock line, then its tuning lines) */
void AudioPrepare(const std::vector<int>& profiles, int quality = 1);
/** this car's state for the next physics step; active = false lets its voice fade out and end. Returns the flames
 *  its exhaust spat since the last push (and their energy, cylinder charges); -1: no voice is free, the car is not heard */
int AudioPush(const EngineFrame& f, double* flameEnergy = nullptr);
/** voices sounding now */
int AudioVoices();
/** rendering cost, % of one core (moving average) */
double AudioCpu();
/** the last telemetry snapshot; never waits on the audio thread (false: none, or being written) */
bool AudioTelemetry(EngineTelemetry& out);

}  // namespace re
