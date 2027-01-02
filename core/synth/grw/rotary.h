// The rotary: two rotors half a turn apart, three faces each. Every face is a mass of gas between ports; every pipe, box,
// silencer, filter and catalytic converter between it and the open air is there with its own size; what is heard is the air
// that leaves the tail pipe and enters the intake's mouth, in pascals at one metre. No tone curve and no note of its own: a
// car sounds like its sheet. (Piston engines play on pipes.h.)
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "pipes.h"

namespace grw {

struct RotarySpec {
  double chamber = 654e-6, cr = 10;               // the volume a face sweeps (m3), its compression
  bool sidePort = false;                          // the exhaust's hole: in the side plates, or in the housing's rim
  double port[4] = {195, 588, 572, 860};          // when the ports open and shut (degrees of the shaft after a face's firing top): exhaust, intake
  double phaser = 0;                              // how much later the intake's comes at idle (degrees)
  double ports = 1;                               // the ports' area against the maker's
  double spark = 0;                               // degrees sooner than the maker's, under load
  double pedal = 1.7;                             // how the throttle follows the pedal: 1 = opens with it, 1.7 = lags behind it
  double idle = 850, red = 7000;
  // the intake (m, mm)
  double run[2] = {0.3, 45}, plenum[2] = {0.3, 80}, tb = 60, duct[2] = {0.5, 65}, airbox[2] = {0.3, 160}, snorkel[2] = {0.3, 60};
  bool cone = false;                              // an open cone filter instead of the box and its snorkel
  bool turbo = false;
  double turbine = 3.5e-4;                        // m2: the throats of all the turbines
  // the exhaust (m, mm)
  std::vector<double> pri;                        // each rotor's header
  double priD = 42, sec[2] = {0.4, 55};             // after the collector
  struct El { char kind = 'p'; double len = 0.4, d = 60; std::string type; double wool = 0; };  // p pipe, c catalytic converter, r resonator, m silencer
  // (wool: how hard the packing around its pierced tube is to blow through, kPa s/m2 a metre: 5 loose, 20 tight. 0: not told)
  std::vector<El> line;
  int tips = 1;
  double tip[2] = {0.2, 50};
  double mech = 1, tick = 1;                      // the block's and the seals' own noise
  double own[16] = {};                            // 0..1: this car's small differences
};

class RotaryEngine : public EngineModel {
 public:
  void init(const RotarySpec& s, double sampleRate, uint32_t seed);
  void charge(int c, double heat, bool lights) override { heat_[size_t(c)] = heat; lit_[size_t(c)] = lights; }
  void control(const PipeCtl& c) override { ctl_ = c; }
  void sample(double& ex, double& in, double& mech) override;
  double burnt(int c) const override { return burning_[size_t(c)] ? left_[size_t(c)] : fb_[size_t(c)]; }
  double tipSpeed() const override;

 private:
  // a pipe: two waves, one each way. A crest runs faster than its trough, the flow carries both, the wall rubs
  struct Tube {
    double L = 1, S = 1e-3, c = 500, Z = 1, Y = 1, rho = 0.6, vol = 1.7, na = 2, nb = 2;  // Y: 1 / Z, vol: 1 / rho
    double g = 1, h = 0, k = 1;             // the wall's losses: the lows', what more of the highs
    double oa = 0, ob = 0, wa = 0, wb = 0;  // the waves that arrive (a: away from the engine), those that leave
    void init(double len, double mm, double sr);
    void set(double T, double M, double sr);
  };
  // where two pipes meet: the jet of a sudden change of width, a filter or a brick, small holes into a box around the pipe
  struct Joint {
    double kf = 0, kb = 0, r = 0;       // loss each way (over the density), resistance
    double hole = 0, room = 0, pc = 0, slug = 0, q = 0;  // the holes' conductance, the box's stiffness and pressure, the weight and flow in the holes
    double w = 0, G = 0, D = 0;         // (the holes' constants)
    double wool = 0, r1 = 0, r2 = 0, len = 0, thru = 0, k1 = 0, k2 = 0, deep = 0, on1 = 0, on2 = 0;
    // (the packing: its resistance, the tube's and the shell's radius; the flow from its first layer to the rest, their
    // stiffness, the pressure deep in it, and the flow along each layer to the next piece)
    double M = 0, n0 = 0, n = 0, nk = 0.2, ng = 1, S = 1e-3;
  };
  struct Panel {  // a wall: a weight on a spring; run() gives how hard it is shaken
    double g = 0, a1 = 0, a2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    double run(double x) { const double y = g * (x - 2 * x1 + x2) - a1 * y1 - a2 * y2; x2 = x1; x1 = x; y2 = y1; y1 = y; return y; }
  };
  struct Mode { double b1 = 0, b2 = 0, g = 0, y1 = 0, y2 = 0; std::vector<double> at; };  // the block's own

  double rnd();
  double breath(Joint& j) { j.n0 += (rnd() - j.n0) * j.nk; j.n += (j.n0 - j.n) * j.nk; return j.n * j.ng; }
  double spray(double& fine, double& slow, double k, double lo);
  void meet(Tube& A, Tube& B, Joint& j);
  double mouth(Tube& t, Joint& j, double& lp, double k);
  void block();
  void gather();
  void settle();
  void read();
  void write();
  void step();
  double faces();
  void exhaust();
  void intake();

  RotarySpec s_;
  PipeCtl ctl_;
  double fs_ = 96000, dt_ = 1 / 96000.0;
  int over_ = 2, blk_ = 0, slowT_ = 0;
  uint32_t seed_ = 1;
  double Vs_ = 0, Vd_ = 0, Vc_ = 0, At_ = 3e-3;
  std::vector<float> tV_, tdV_, holeI_, holeE_;  // by half degrees: a face's volume and its slope, the ports' area
  // per face: pressure, volume, mass, burnt share, fuel, angle; its burn's start, length, progress and heat; what it is given,
  // the burnt share it started with, the part that burns late, the mass it started with; its flows, its pressure's rise
  std::vector<double> p_, V_, m_, fb_, mf_, th_, bS_, bD_, bX_, Q_, heat_, left_, late_, mS_, fEx_, fIn_, dp_;
  std::vector<double> back_;  // per rotor: the burnt gas pushed back into its runner
  std::vector<char> burning_, lit_, half_;
  std::vector<Joint> vE_, vI_;  // the ports' own jets
  double theta_ = 0, thr_ = 0, pc_ = 0, phase_ = 0, ierr_ = 0, isum_ = 0, phi_ = 1, idleSpark_ = 0, exT_ = 800, Mm_ = 0, Mi_ = 0;
  double tqAcc_ = 0, tqMean_ = 0, tqLast_ = 0;
  int tqN_ = 0;
  // all the pipes' ends, two a pipe: the delays, the losses, the waves on their way
  std::vector<Tube*> all_;
  std::vector<float> eN_, eD_, eX_, eL_, eG_, eH_, eK_, eO_, wave_;
  std::vector<int> eAt_, eMask_;
  int now_ = 0;
  // exhaust: runners, what follows the collector, then the line piece by piece
  std::vector<Tube> pri_, ln_;
  Tube sec_;
  std::vector<Joint> jPri_, jl_;
  Joint jSec_, jTip_;
  double paEx_ = 0, paIn_ = 0, paBeam_ = 0;  // the pressures at one metre, before the ear (Pa)
  double tipLp_ = 0, tipK_ = 0.3, tipM_ = 0, beam_ = 1, beamIn_ = 1;
  double sprayK_ = 0.4, sprayLo_ = 0.1, jetHush_ = 0.2, jetLo_ = 0;
  double jet_ = 0, jetK_ = 0.2, jetG_ = 0, bare_ = 0;  // the jet out of the tips: its eddies, how fine and how strong they are; how bare the holes of the silencers are
  // intake: runners, the plenum (one node a rotor), the throttle, the duct, the box and its filter, the mouth
  std::vector<Tube> run_, pl_, in_;
  std::vector<Joint> jRun_, jIn_;
  std::vector<double> nodeP_;
  Joint jThr_, jMouth_;
  size_t fan_ = 0;  // the joint of in_ where the compressor sits
  double inLp_ = 0, inK_ = 0.3, inM_ = 0, fanR_ = 0;
  double skinP_ = 0, skinB_ = 0, paSkin_ = 0;  // the walls of the plenum and of the airbox: pascals outside for a pascal inside
  Panel panel_[4];  // the airbox in three pieces, the plenum
  // the block
  std::vector<Mode> modes_;
  std::vector<double> hit_, thud_;  // per face: a port just shut, and the block's answer
  double hitK_ = 0.2, hitD_ = 0.01;
  // the way out: half the rate, the ear
  double hb_[3][16] = {};
  double ear_ = 0, earG_ = 1, earGi_ = 0, earA_ = 2e-4, earR_ = 5e-5, hpE_[3] = {}, hpK_ = 0.002, earH_ = 0, earHk_ = 0.01, tAmb_ = 293;
  double bay_[2] = {}, bayK_ = 0.05, low_[3] = {}, lowK_ = 0.01, lowG_ = 1, lowGi_ = 0;
  int earN_ = 0;
};

}  // namespace grw
