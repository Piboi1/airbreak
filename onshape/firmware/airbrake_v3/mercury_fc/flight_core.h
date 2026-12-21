// flight_core.h - the flight brain of the airbrake computer. Plain C++ with no Arduino calls, so the exact same code
// runs on the Mercury and in the host tests (host_test/), which replay our real Pnut flights and simulated flights.
//
// What it does, every barometer sample (about 50 Hz):
//   1. Ground reference: while on the pad it slowly follows the pressure altitude (weather drift), and freezes at launch.
//   2. Filters: a Kalman filter on height/speed/acceleration (used on the pad, in boost and in descent) and, in coast,
//      an extended Kalman filter that also LEARNS the drag of this flight (k, see below) from how fast the rocket slows.
//   3. Flight state: SAFE -> (arm) -> PAD -> BOOST -> COAST -> DESCENT -> LANDED.
//   4. Airbrake decision (one way, once):
//        TIMER   mode: release at "timer_s" seconds after liftoff (never before the motor has burned out).
//        PREDICT mode: release at the moment when "apogee if we release NOW" first reaches the target apogee.
//        LOG_ONLY    : never releases, only records.
//
// Drag model (vertical only): dv/dt = -g - k*v*|v|, with k = (1/2 * rho * Cd * A) / m in 1/m.
// Coasting from height h at speed v gives the apogee  h + ln(1 + k v^2 / g) / (2 k).
// Tilt (weathercocking) shows up as a larger k, which is what we want: the filter learns the k that this flight really has.
// From our Pnut logs: fins in k = 1.6-1.9e-3 /m (flights 7 and 8), after the fins opened about 4-6x that (flight 8).
// All heights are metres above the pad, speeds m/s, times ms (uptime) unless the name says _s.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

namespace fc {

static const float G = 9.80665f;

enum State : uint8_t { SAFE = 0, PAD = 1, BOOST = 2, COAST = 3, DESCENT = 4, LANDED = 5 };
enum Mode : uint8_t { MODE_LOG_ONLY = 0, MODE_TIMER = 1, MODE_PREDICT = 2 };
enum Reason : uint8_t { R_NONE = 0, R_TIMER = 1, R_PREDICT = 2, R_PREDICT_LATE = 3 };

static inline const char *stateName(uint8_t s) {
  static const char *n[] = {"SAFE", "PAD", "BOOST", "COAST", "DESCENT", "LANDED"};
  return s <= LANDED ? n[s] : "?";
}
static inline const char *modeName(uint8_t m) {
  static const char *n[] = {"LOG_ONLY", "TIMER", "PREDICT"};
  return m <= MODE_PREDICT ? n[m] : "?";
}
static inline const char *reasonName(uint8_t r) {
  static const char *n[] = {"-", "timer", "predicted", "predicted (already high at earliest moment)"};
  return r <= R_PREDICT_LATE ? n[r] : "?";
}

struct Config {
  uint8_t mode = MODE_TIMER;
  // TIMER mode
  float timer_s = 3.6f;             // release this long after liftoff (= first motion). Flight 8 opened ~3.6 s after first
                                    // motion (Pnut clock 4.3 s) and lost 33 ft of apogee compared with flight 7
  // PREDICT mode
  float target_m = 182.9f;          // wanted apogee above the pad (600 ft)
  float k_closed = 1.8e-3f;         // starting guess for drag with the fins in (1/m); the filter refines it in flight
  float open_mult = 4.5f;           // drag after release = learned k * open_mult (flight 8 fits 3.5-6.4)
  float deploy_delay_s = 0.15f;     // decision -> fins really out (radio + servo + fins swinging)
  float margin_m = 0.0f;            // release when predicted apogee-if-released >= target - margin
  // both modes
  float min_deploy_s = 1.5f;        // never release earlier than this after liftoff, and never before burnout
  float min_deploy_alt_m = 30.0f;   // never release below this height
  float backup_s = 0.0f;            // PREDICT mode: servo board releases on its own at this time after liftoff if the radio
                                    // link is lost (0 = off). TIMER mode always uses timer_s + 0.3 s as the backup.
  // launch detection
  float launch_alt_m = 10.0f;       // height AND
  float launch_vz = 10.0f;          // upward speed AND
  float launch_g = 2.5f;            // (if the accelerometer works) more than this many g within the last 2 s
  float max_burn_s = 3.0f;          // burnout is assumed at the latest this long after liftoff
};

// One input sample. alt_m = pressure altitude from the standard atmosphere formula (any fixed reference: the core
// subtracts its own ground level). accel_g = magnitude of the accelerometer vector in g (about 1.0 at rest).
struct Sample {
  uint32_t t_ms = 0;
  float alt_m = 0; bool alt_ok = false;
  float accel_g = 0; bool accel_ok = false;
};

// apogee from coasting with constant k (closed form)
static inline float apogeeCoast(float h, float v, float k) {
  if (v <= 0) return h;
  if (k < 1e-7f) return h + v * v / (2 * G);
  return h + logf(1.0f + k * v * v / G) / (2.0f * k);
}
// apogee if the release is commanded now: coast with kClosed for `delay` seconds, then with kOpen
static inline float apogeeIfReleasedNow(float h, float v, float kClosed, float kOpen, float delay) {
  const float dt = 0.01f;
  for (float t = 0; t < delay && v > 0; t += dt) {
    float a = -G - kClosed * v * fabsf(v);
    h += (v + 0.5f * a * dt) * dt; v += a * dt;
  }
  return apogeeCoast(h, v, kOpen);
}

class Core {
 public:
  Config cfg;
  // ---- outputs (read them after step()) ----
  uint8_t state = SAFE;
  float h = 0, v = 0, a = 0;        // height above pad, vertical speed, vertical acceleration (filtered)
  float hRaw = 0;                   // unfiltered height above pad (last sample)
  float hMax = 0;
  float ground = NAN;               // pressure altitude of the pad
  float k = 0;                      // drag learned in coast (1/m), = cfg.k_closed before coast
  float kSigma = 0;                 // its uncertainty
  float predClosed = NAN;           // predicted apogee if we never release
  float predOpen = NAN;             // predicted apogee if we release now
  bool release = false;             // true once the decision to release is made (latched until reset)
  uint8_t reason = R_NONE;
  uint32_t tArm = 0, tLiftoff = 0, tBurnout = 0, tApogee = 0, tLanded = 0, tRelease = 0;
  float releaseH = NAN, releaseV = NAN;
  float kAtRelease = NAN;           // learned fins-in drag when the release was commanded
  float multMeasured = NAN;         // learned drag after release / before, measured at apogee: put this into open_mult next time
  bool baroOk = false, imuOk = false, imuSeen = false;
  float accelPeak = 0;
  uint16_t rejected = 0;            // barometer samples thrown away as glitches
  bool liftoffFromImu = false;
  bool resumed = false;             // armed state was restored after a reboot (accelerometer confirmation not required)

  void reset() {                    // back to SAFE, keep config
    Config c = cfg; uint32_t t = lastT; *this = Core(); cfg = c; lastT = t;
  }
  bool arm(uint32_t now) {
    if (state != SAFE) return false;
    state = PAD; tArm = now; release = false; reason = R_NONE; hMax = 0; accelPeak = 0; rejected = 0;
    return true;
  }
  bool disarm() { if (state != PAD) return false; state = SAFE; return true; }   // only on the pad
  // after a reboot while armed: restore the saved ground level and go straight to PAD
  void resumeArmed(uint32_t now, float savedGround) { ground = savedGround; state = PAD; tArm = now; tLow = now; resumed = true; }

  float sinceLiftoff(uint32_t now) const { return (state >= BOOST) ? (int32_t)(now - tLiftoff) / 1000.0f : -1.0f; }
  float backupSeconds() const {
    if (cfg.mode == MODE_TIMER) return fmaxf(cfg.timer_s, cfg.min_deploy_s) + 0.3f;
    if (cfg.mode == MODE_PREDICT) return cfg.backup_s;
    return 0;
  }

  void step(const Sample &s) {
    float dt = haveT ? (int32_t)(s.t_ms - lastT) / 1000.0f : 0.02f;
    if (dt <= 0 || dt > 0.5f) dt = 0.02f;
    lastT = s.t_ms; haveT = true;

    // ---- accelerometer ----
    if (s.accel_ok) {
      imuSeen = true; tImu = s.t_ms; imuOk = true;
      if (s.accel_g > accelPeak && state >= PAD) accelPeak = s.accel_g;
      if (s.accel_g > cfg.launch_g) { if (!highG) { highG = true; tHighStart = s.t_ms; } tHighLast = s.t_ms; }
      else highG = false;
      if (s.accel_g < 1.5f) { if (!lowG) { lowG = true; tLowStart = s.t_ms; } } else lowG = false;
    } else if (imuSeen && (int32_t)(s.t_ms - tImu) > 1000) imuOk = false;

    // ---- barometer + filters ----
    if (s.alt_ok) {
      tBaro = s.t_ms; baroOk = true;
      if (isnan(ground)) ground = s.alt_m;
      float z = s.alt_m - ground;
      if (kfNeedInit) { kfInit(z); kfNeedInit = false; }
      kfPredict(dt);
      if (coastEkf) ekfPredict(dt);
      if (coastEkf && s.accel_ok && ev > 20.0f && (int32_t)(s.t_ms - tBurnout) > 150) ekfUpdateAccel(s.accel_g * G);
      if (accept(z)) {
        hRaw = z;
        if (z < 1.0f && state <= PAD) tLow = s.t_ms;                 // last moment the rocket was still on the pad
        kfUpdate(z);
        if (coastEkf) ekfUpdate(z);
      }
      // pad: follow weather drift slowly (30 s time constant) while nothing is happening
      if (state <= PAD && fabsf(kh) < 3.0f && fabsf(kv) < 1.0f) {
        float g = dt / 30.0f; ground += kh * g; kh -= kh * g;
      }
    } else if ((int32_t)(s.t_ms - tBaro) > 500) baroOk = false;

    if (coastEkf) { h = eh; v = ev; a = -G - ek * ev * fabsf(ev); k = ek; kSigma = sqrtf(fmaxf(EP[2][2], 0)); }
    else { h = kh; v = kv; a = ka; if (state < COAST) { k = cfg.k_closed; kSigma = 0; } }
    if (state >= BOOST && h > hMax) hMax = h;

    stateMachine(s.t_ms);
    decide(s.t_ms);
  }

 private:
  uint32_t lastT = 0; bool haveT = false;
  uint32_t tBaro = 0, tImu = 0, tLow = 0, tHighStart = 0, tHighLast = 0, tLowStart = 0;
  bool highG = false, lowG = false;
  int launchCount = 0, apogeeCount = 0, predCount = 0, rejectRun = 0, burnCount = 0;
  uint32_t tStill = 0; bool predEvaluated = false; bool kSwitched = false;

  // ---- Kalman filter on [h v a] (constant-acceleration model, jerk noise q) ----
  float kh = 0, kv = 0, ka = 0, P[3][3] = {{0}}; bool kfNeedInit = true;
  float R = 0.09f;                                                    // baro noise variance (0.3 m)^2
  void kfInit(float z) {
    kh = z; kv = 0; ka = 0; memset(P, 0, sizeof(P)); P[0][0] = 1; P[1][1] = 1; P[2][2] = 1;
  }
  float jerkQ() const { return state == BOOST ? 4.0e4f : state == COAST ? 400.0f : state == DESCENT ? 100.0f : 30.0f; }
  void kfPredict(float dt) {
    float q = jerkQ();
    float F[3][3] = {{1, dt, 0.5f * dt * dt}, {0, 1, dt}, {0, 0, 1}};
    kh += kv * dt + 0.5f * ka * dt * dt; kv += ka * dt;
    float FP[3][3], NP[3][3];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { FP[i][j] = 0; for (int m = 0; m < 3; m++) FP[i][j] += F[i][m] * P[m][j]; }
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { NP[i][j] = 0; for (int m = 0; m < 3; m++) NP[i][j] += FP[i][m] * F[j][m]; }
    float d2 = dt * dt, d3 = d2 * dt, d4 = d3 * dt, d5 = d4 * dt;
    float Q[3][3] = {{d5 / 20, d4 / 8, d3 / 6}, {d4 / 8, d3 / 3, d2 / 2}, {d3 / 6, d2 / 2, dt}};
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) P[i][j] = NP[i][j] + q * Q[i][j];
  }
  void kfUpdate(float z) {
    float y = z - kh, S = P[0][0] + R;
    float K0 = P[0][0] / S, K1 = P[1][0] / S, K2 = P[2][0] / S;
    kh += K0 * y; kv += K1 * y; ka += K2 * y;
    float r0[3] = {P[0][0], P[0][1], P[0][2]};
    for (int j = 0; j < 3; j++) { P[0][j] -= K0 * r0[j]; P[1][j] -= K1 * r0[j]; P[2][j] -= K2 * r0[j]; }
  }
  // throw away pressure glitches (motor ignition, ejection, gusts on the ports): far outside what the filter expects.
  bool accept(float z) {
    float S = (coastEkf ? EP[0][0] : P[0][0]) + R;
    float y = z - (coastEkf ? eh : kh);
    float lim = fmaxf(6.0f * sqrtf(S), state == BOOST ? 8.0f : 4.0f);
    if (fabsf(y) <= lim || rejectRun >= 5) { rejectRun = 0; return true; }
    rejectRun++; rejected++; return false;
  }

  // ---- coast EKF on [h v k] with the drag model ----
  bool coastEkf = false;
  float eh = 0, ev = 0, ek = 0, EP[3][3] = {{0}};
  void ekfStart() {
    eh = kh; ev = kv; ek = cfg.k_closed; memset(EP, 0, sizeof(EP));
    EP[0][0] = P[0][0]; EP[0][1] = EP[1][0] = P[0][1]; EP[1][1] = P[1][1];
    float ks = 0.5f * cfg.k_closed; EP[2][2] = ks * ks;
    coastEkf = true;
  }
  void ekfPredict(float dt) {
    float av = fabsf(ev);
    float F[3][3] = {{1, dt, 0}, {0, 1 - 2 * ek * av * dt, -ev * av * dt}, {0, 0, 1}};
    float acc = -G - ek * ev * av;
    eh += ev * dt + 0.5f * acc * dt * dt; ev += acc * dt;
    float FP[3][3], NP[3][3];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { FP[i][j] = 0; for (int m = 0; m < 3; m++) FP[i][j] += F[i][m] * EP[m][j]; }
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { NP[i][j] = 0; for (int m = 0; m < 3; m++) NP[i][j] += FP[i][m] * F[j][m]; }
    const float sa = 6.0f;                          // unmodelled acceleration (wind, tilt change), (m/s^2)^2 per Hz
    float qk = kSwitched ? 1e-5f : 2e-7f;           // how fast k may drift ((1/m)^2 per s); faster while fins open
    float d2 = dt * dt, d3 = d2 * dt;
    NP[0][0] += sa * d3 / 3; NP[0][1] += sa * d2 / 2; NP[1][0] += sa * d2 / 2; NP[1][1] += sa * dt; NP[2][2] += qk * dt;
    memcpy(EP, NP, sizeof(EP));
  }
  void ekfUpdate(float z) {
    float y = z - eh, S = EP[0][0] + R;
    float K0 = EP[0][0] / S, K1 = EP[1][0] / S, K2 = EP[2][0] / S;
    eh += K0 * y; ev += K1 * y; ek += K2 * y;
    float r0[3] = {EP[0][0], EP[0][1], EP[0][2]};
    for (int j = 0; j < 3; j++) { EP[0][j] -= K0 * r0[j]; EP[1][j] -= K1 * r0[j]; EP[2][j] -= K2 * r0[j]; }
    // keep k physical; if the filter goes silly, fall back to the plain filter
    float kMin = 0.2f * cfg.k_closed, kMax = (kSwitched ? 3.0f * cfg.open_mult : 4.0f) * cfg.k_closed;
    if (!(ek == ek) || !(eh == eh) || !(ev == ev)) { coastEkf = false; return; }
    if (ek < kMin) ek = kMin;
    if (ek > kMax) ek = kMax;
  }

  // accelerometer in coast: it feels only the drag, k*V^2 (V = airspeed). With tilt this reads ~(1/cos tilt) high, a few %.
  // It pins down k right after burnout, when the pressure alone has not had time to show the slowing down.
  void ekfUpdateAccel(float zAcc) {
    const float Ra = 0.8f * 0.8f + 0.0025f * zAcc * zAcc;      // (0.08 g)^2 + (5 %)^2
    float av = fabsf(ev), pred = ek * ev * av;
    float H1 = 2 * ek * av, H2 = ev * av;                     // d(pred)/dv, d(pred)/dk
    float PH[3]; for (int i = 0; i < 3; i++) PH[i] = EP[i][1] * H1 + EP[i][2] * H2;
    float S = H1 * PH[1] + H2 * PH[2] + Ra, y = zAcc - pred;
    if (fabsf(y) > 4.0f * sqrtf(S)) return;                   // vibration spike or thrust tail-off: ignore
    float K[3] = {PH[0] / S, PH[1] / S, PH[2] / S};
    eh += K[0] * y; ev += K[1] * y; ek += K[2] * y;
    float NP[3][3];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) NP[i][j] = EP[i][j] - K[i] * PH[j];
    memcpy(EP, NP, sizeof(EP));
  }

  void stateMachine(uint32_t now) {
    switch (state) {
      case SAFE: break;
      case PAD: {
        bool baroLaunch = baroOk && kh > cfg.launch_alt_m && kv > cfg.launch_vz;
        bool imuRecent = tHighLast && (int32_t)(now - tHighLast) < 2000;
        bool confirm = !imuOk || resumed || imuRecent;
        launchCount = baroLaunch ? launchCount + 1 : 0;
        // barometer dead but accelerometer working: 0.3 s of continuous high g is a launch (TIMER mode still works)
        bool imuOnly = !baroOk && imuOk && highG && (int32_t)(now - tHighStart) >= 300;
        if ((launchCount >= 3 && confirm) || imuOnly) {
          state = BOOST;
          liftoffFromImu = imuOk && tHighStart && (int32_t)(now - tHighStart) < 3000;
          tLiftoff = liftoffFromImu ? tHighStart : tLow;      // back-date to the start of motion
          hMax = kh; burnCount = 0;
        }
        break;
      }
      case BOOST: {
        float tl = (int32_t)(now - tLiftoff) / 1000.0f;
        bool imuBurnout = imuOk && lowG && (int32_t)(now - tLowStart) >= 60 && tl > 0.3f;
        burnCount = (ka < -6.0f) ? burnCount + 1 : 0;
        bool baroBurnout = burnCount >= 5 && tl > 0.3f;
        if (imuBurnout || baroBurnout || tl >= cfg.max_burn_s) {
          state = COAST; tBurnout = now; apogeeCount = 0; predCount = 0; predEvaluated = false;
          if (baroOk && kv > 5.0f) ekfStart();
        }
        break;
      }
      case COAST: {
        apogeeCount = (v < 0) ? apogeeCount + 1 : 0;
        if (apogeeCount >= 5 || h < hMax - 5.0f || (!baroOk && sinceLiftoff(now) > 30)) {
          if (kSwitched && kAtRelease > 0) multMeasured = ek / kAtRelease;
          state = DESCENT; tApogee = now; coastEkf = false; tStill = now;
          kh = h; kv = v;                                  // continue with the plain filter
        }
        break;
      }
      case DESCENT: {
        if (fabsf(kv) > 1.5f) tStill = now;
        if ((int32_t)(now - tStill) > 3000 || (int32_t)(now - tApogee) > 300000) { state = LANDED; tLanded = now; }
        break;
      }
      case LANDED: break;
    }
    // after the release the drag jumps: tell the coast filter once the fins are out, so it can learn the new k
    if (release && coastEkf && !kSwitched && (int32_t)(now - tRelease) >= (int32_t)(cfg.deploy_delay_s * 1000)) {
      kSwitched = true; ek *= cfg.open_mult; float ks = 0.5f * ek; EP[2][2] = ks * ks; EP[0][2] = EP[2][0] = EP[1][2] = EP[2][1] = 0;
    }
  }

  void decide(uint32_t now) {
    if (state == COAST && v > 0) {
      float kc = kSwitched ? ek / cfg.open_mult : k;
      predClosed = apogeeCoast(h, v, kc);
      predOpen = apogeeIfReleasedNow(h, v, kc, kc * cfg.open_mult, cfg.deploy_delay_s);
    }
    if (release || state < BOOST || state == LANDED) return;
    float tl = sinceLiftoff(now);
    bool earliestOk = state >= COAST && tl >= cfg.min_deploy_s && h >= cfg.min_deploy_alt_m;
    if (cfg.mode == MODE_TIMER) {
      // timer: release at timer_s (but never in boost / too early / too low). Barometer dead: height rule skipped.
      bool okNoBaro = !baroOk && state >= COAST && tl >= cfg.min_deploy_s;
      if (tl >= cfg.timer_s && (earliestOk || okNoBaro)) fire(now, R_TIMER);
    } else if (cfg.mode == MODE_PREDICT) {
      if (!earliestOk || state != COAST || !coastEkf || !baroOk) return;
      if ((int32_t)(now - tBurnout) < 250 || v < 8.0f) return;   // let the filter settle after burnout; near apogee it's pointless
      bool hit = predOpen >= cfg.target_m - cfg.margin_m;
      bool first = !predEvaluated; predEvaluated = true;
      predCount = hit ? predCount + 1 : 0;
      if (hit && first) lateHit = true;
      if (predCount >= 2) fire(now, lateHit ? R_PREDICT_LATE : R_PREDICT);
    }
  }
  bool lateHit = false;
  void fire(uint32_t now, uint8_t why) { release = true; reason = why; tRelease = now; releaseH = h; releaseV = v; kAtRelease = k; }
};

}  // namespace fc
