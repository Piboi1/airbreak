// Host tests for common/flight_core.h. Build and run:  ./run_tests.sh   (needs only g++)
// 1. Replays our real Pnut flights 6, 7, 8 through the flight brain (barometer only, 20 Hz, 1 ft steps).
// 2. Closed-loop simulated flights (random drag, tilt, motor, noise, glitches): checks PREDICT hits the target.
// 3. Pad safety: noise, weather drift, carrying the rocket, shaking -> no launch. Accelerometer-only launch works.
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <vector>
#include <random>
#include <string>
#include <cstring>
#include "../common/flight_core.h"

static int failures = 0;
static bool gDbg = false;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); } else { printf("  ok:   "); printf(__VA_ARGS__); printf("\n"); } } while (0)

struct Row { float t, altFt, vFt; };
static std::vector<Row> loadPnut(int f, float &pnutLiftoff) {
  char p[256]; snprintf(p, sizeof p, "data/pnut_flight%d.csv", f);
  FILE *fp = fopen(p, "r"); std::vector<Row> r; char line[256]; pnutLiftoff = 0;
  if (!fp) { printf("cannot open %s\n", p); exit(1); }
  while (fgets(line, sizeof line, fp)) {
    if (line[0] == '#') { char *q = strstr(line, "at "); if (q) pnutLiftoff = atof(q + 3); continue; }
    Row x; if (sscanf(line, "%f,%f,%f", &x.t, &x.altFt, &x.vFt) == 3) r.push_back(x);
  }
  fclose(fp); return r;
}

struct ReplayResult { float motion, liftoff, burnout, apogeeT, apogeeM, release, releaseH, releaseV, kAt3, predAt2, predAt3; int reason; };
static ReplayResult replay(int f, fc::Config cfg, bool verbose) {
  float pl; auto rows = loadPnut(f, pl);
  fc::Core c; c.cfg = cfg;
  const uint32_t T0 = 100000;                     // uptime when the Pnut log starts
  fc::Sample s;
  for (uint32_t t = T0 - 8000; t < T0; t += 50) { s.t_ms = t; s.alt_m = 250.0f; s.alt_ok = true; c.step(s); if (t == T0 - 6000) c.arm(t); }
  ReplayResult R{}; R.release = NAN; R.kAt3 = NAN; R.predAt2 = NAN; R.predAt3 = NAN;
  float realApogee = 0, realApogeeT = 0;
  // first motion seen in the log: first sample of two in a row at >= 3 ft (a lone spike does not count)
  R.motion = NAN; for (size_t i = 0; i + 1 < rows.size(); i++) if (rows[i].altFt >= 3 && rows[i + 1].altFt >= 3) { R.motion = rows[i].t - pl; break; }
  for (auto &x : rows) {
    s.t_ms = T0 + (uint32_t)lroundf(x.t * 1000); s.alt_m = 250.0f + x.altFt * 0.3048f; s.alt_ok = true;
    c.step(s);
    if (x.altFt * 0.3048f > realApogee && x.t < 15) { realApogee = x.altFt * 0.3048f; realApogeeT = x.t; }
    if (verbose && c.state >= fc::BOOST && c.state <= fc::COAST && ((int)lroundf(x.t * 20)) % 4 == 0)
      printf("    t=%.2f (pnut+%.2f) %-7s h=%6.1f v=%6.1f a=%6.1f k=%.2fe-3 +-%.2f predClosed=%6.1f predOpen=%6.1f%s\n", x.t, x.t - pl,
             fc::stateName(c.state), c.h, c.v, c.a, c.k * 1e3, c.kSigma * 1e3, c.predClosed, c.predOpen, c.release ? " RELEASE" : "");
    if (std::isnan(R.kAt3) && c.state == fc::COAST && x.t - pl >= 3.0f) { R.kAt3 = c.k; R.predAt3 = c.predClosed; }
    if (std::isnan(R.predAt2) && c.state == fc::COAST && x.t - pl >= 2.0f) R.predAt2 = c.predClosed;
  }
  auto pt = [&](uint32_t t) { return (int32_t)(t - T0) / 1000.0f - pl; };   // seconds after the Pnut liftoff reference
  R.liftoff = pt(c.tLiftoff); R.burnout = pt(c.tBurnout); R.apogeeT = pt(c.tApogee); R.apogeeM = c.hMax;
  if (c.release) { R.release = pt(c.tRelease); R.releaseH = c.releaseH; R.releaseV = c.releaseV; R.reason = c.reason; }
  printf("  flight %d: [times in s after the Pnut liftoff mark] first motion in log %+.2f, liftoff detected %+.2f, burnout %.2f s, apogee detected %.2f s at %.1f m (log: %.1f m at %.2f s), %s, k at 3 s = %.2fe-3,"
         " predicted apogee at 2 s %.1f m / 3 s %.1f m, rejected %d glitches, final state %s\n",
         f, R.motion, R.liftoff, R.burnout, R.apogeeT, R.apogeeM, realApogee, realApogeeT - pl,
         c.release ? "released" : "no release", R.kAt3 * 1e3, R.predAt2, R.predAt3, c.rejected, fc::stateName(c.state));
  if (c.release) printf("            release at %.2f s after Pnut liftoff, h=%.1f m v=%.1f m/s (%s)\n", R.release, R.releaseH, R.releaseV, fc::reasonName(R.reason));
  return R;
}

// ---------- simulated flight ----------
struct SimParams { float kTrue, multTrue, openLag, thrustAcc, burn, noise, tiltDeg; int glitches; unsigned seed; bool imu; };
struct SimResult { float apogee, apogeeNoBrake; bool released; float releaseT; float kEst; };
static float simFlight(const SimParams &p, fc::Core *c, SimResult *out) {
  std::mt19937 rng(p.seed); std::normal_distribution<float> nd(0, 1); std::uniform_real_distribution<float> ud(0, 1);
  const float dt = 0.002f; float h = 0, v = 0, t = 0, hMax = 0; bool open = false; float tOpen = -1;
  uint32_t T0 = 50000; float groundAlt = 300; float drift = 0;
  fc::Sample s;
  if (c) for (uint32_t tt = T0 - 10000; tt < T0; tt += 20) {
    drift += 0.0002f;                                       // weather drift on the pad
    s.t_ms = tt; s.alt_m = groundAlt + drift + p.noise * nd(rng); s.alt_ok = true; s.accel_g = 1.0f + 0.01f * nd(rng); s.accel_ok = p.imu;
    c->step(s); if (tt == T0 - 8000) c->arm(tt);
  }
  float cosT = cosf(p.tiltDeg * 3.14159f / 180);
  float nextSample = 0;
  std::vector<float> glitchT; for (int i = 0; i < p.glitches; i++) glitchT.push_back(0.05f + ud(rng) * p.burn * 1.5f);
  while (t < 60) {
    float k = p.kTrue / cosT;                                // tilt shows up as more vertical drag
    if (open) k *= 1 + (p.multTrue - 1) * fminf(1, (t - tOpen) / 0.15f);
    float thrust = (t < p.burn) ? p.thrustAcc : 0;
    float acc = (h <= 0 && thrust < fc::G) ? 0 : thrust * cosT - fc::G - k * v * fabsf(v);
    v += acc * dt; h += v * dt; if (h < 0) { h = 0; if (v < 0) v = 0; }
    if (t > 0.5f && v < -8) { v = fmaxf(v, -8.0f); }       // chute
    if (h > hMax) hMax = h;
    t += dt;
    if (c && t >= nextSample) {
      nextSample += 0.02f;
      float meas = groundAlt + drift + h + p.noise * nd(rng);
      for (float gt : glitchT) if (fabsf(t - gt) < 0.011f) meas += (ud(rng) < 0.5f ? -1 : 1) * (10 + 20 * ud(rng));
      s.t_ms = T0 + (uint32_t)lroundf(t * 1000); s.alt_m = meas; s.alt_ok = true;
      float spec = (t < p.burn ? p.thrustAcc : 0) - k * v * fabsf(v) / cosT;   // specific force along the body (drag k*V^2)
      s.accel_g = (h <= 0 && t < 0.01f) ? 1.0f : fabsf(spec) / fc::G + 0.02f * nd(rng); s.accel_ok = p.imu;
      c->step(s);
      if (gDbg && c->release && c->tRelease == s.t_ms) printf("   at release: brain k=%.2fe-3 (true %.2fe-3) h=%.1f (true %.1f) v=%.1f (true %.1f) predOpen=%.1f\n", c->k*1e3, k*1e3, c->h, h, c->v, v, c->predOpen);
      if (c->release && !open && tOpen < 0) tOpen = -2;                         // decision made
      if (tOpen == -2 && (int32_t)(s.t_ms - c->tRelease) >= (int32_t)(p.openLag * 1000)) { open = true; tOpen = t; }
    }
    if (t > 3 && h <= 0) break;
  }
  if (out) { out->apogee = hMax; out->released = c && c->release; out->releaseT = c ? c->sinceLiftoff(c->tRelease) : 0; out->kEst = c ? c->k : 0; }
  return hMax;
}

int main() {
  printf("== 1. Replay of real Pnut flights (barometer only) ==\n");
  {
    fc::Config cfg; cfg.mode = fc::MODE_LOG_ONLY;
    auto r6 = replay(6, cfg, false), r7 = replay(7, cfg, false), r8 = replay(8, cfg, false);
    CHECK(fabsf(r7.liftoff - r7.motion) < 0.12f && fabsf(r8.liftoff - r8.motion) < 0.12f, "liftoff time within 0.12 s of the first motion in the log (7: %+.2f, 8: %+.2f s)", r7.liftoff - r7.motion, r8.liftoff - r8.motion);
    printf("  note: the Pnut liftoff mark (its velocity > 20 ft/s) comes %.2f / %.2f s BEFORE the altitude moves, so flight 8's\n"
           "        opening at Pnut clock 4.3 s = %.2f s after first motion. TIMER mode counts from first motion.\n", r7.motion, r8.motion, 4.3f - 0.5f - r8.motion);
    CHECK(r7.burnout > 0.6f && r7.burnout < 2.0f && r8.burnout > 0.6f && r8.burnout < 2.0f, "burnout found 0.6-2.0 s from pressure alone (the accelerometer finds it sooner) (7: %.2f, 8: %.2f)", r7.burnout, r8.burnout);
    CHECK(fabsf(r7.predAt2 - 211.5f) < 8 && fabsf(r7.predAt3 - 211.5f) < 5, "flight 7 apogee predicted at 2 s / 3 s within 8 / 5 m (%.1f / %.1f vs 211.5)", r7.predAt2, r7.predAt3);
    CHECK(r7.kAt3 > 1.2e-3f && r7.kAt3 < 2.4e-3f, "flight 7 learned k = %.2fe-3 (fit of the whole coast: 1.6-1.7e-3)", r7.kAt3 * 1e3);
    CHECK(r6.kAt3 > r7.kAt3 * 1.3f, "flight 6 (weathercocked) learned a larger k: %.2fe-3 vs %.2fe-3", r6.kAt3 * 1e3, r7.kAt3 * 1e3);
    CHECK(fabsf(r7.apogeeT - 6.9f) < 0.7f && fabsf(r8.apogeeT - 6.1f) < 0.7f, "apogee detected within 0.7 s (7: %.2f s, 8: %.2f s)", r7.apogeeT, r8.apogeeT);
  }
  printf("\n  flight 7 in PREDICT mode with the target = flight 8's apogee (201.5 m). Flight 8 opened at ~3.8 s:\n");
  {
    fc::Config cfg; cfg.mode = fc::MODE_PREDICT; cfg.target_m = 201.5f;
    auto r = replay(7, cfg, true);
    CHECK(!std::isnan(r.release) && r.release > 3.0f && r.release < 4.6f, "PREDICT would have released at %.2f s (flight 8 really opened at ~3.8 s)", r.release);
  }
  printf("\n  TIMER mode 3.6 s on flight 7 / 8 data:\n");
  {
    fc::Config cfg; cfg.mode = fc::MODE_TIMER; cfg.timer_s = 3.6f;
    auto r7 = replay(7, cfg, false), r8 = replay(8, cfg, false);
    CHECK(fabsf(r7.release - r7.motion - 3.6f) < 0.15f && fabsf(r8.release - r8.motion - 3.6f) < 0.15f, "timer 3.6 s released %.2f / %.2f s after first motion",
          r7.release - r7.motion, r8.release - r8.motion);
    cfg.timer_s = 0.5f; auto rEarly = replay(8, cfg, false);
    CHECK(rEarly.release >= 1.5f, "timer set to 0.5 s still waits for burnout and min_deploy_s (released at %.2f s)", rEarly.release);
  }
  printf("\n  PREDICT with an impossible target (above the no-airbrake apogee) and an easy one (far below):\n");
  {
    fc::Config cfg; cfg.mode = fc::MODE_PREDICT; cfg.target_m = 240;
    auto r = replay(7, cfg, false);
    CHECK(std::isnan(r.release), "target above reach: never releases");
    cfg.target_m = 120; r = replay(7, cfg, false);
    CHECK(!std::isnan(r.release) && r.release < 2.3f && r.reason == fc::R_PREDICT_LATE, "target far below: releases at the earliest moment (%.2f s, %s)", r.release, fc::reasonName(r.reason));
  }

  printf("\n== 2. Simulated flights, closed loop (PREDICT, target 180 m) ==\n");
  {
    std::mt19937 rng(7); std::uniform_real_distribution<float> U(0, 1);
    int n = 300, hit3 = 0, hit6 = 0, released = 0, reachable = 0; double se = 0; float worst = 0;
    for (int i = 0; i < n; i++) {
      SimParams p; p.kTrue = 1.4e-3f + 1.0e-3f * U(rng); p.multTrue = 3.0f + 3.5f * U(rng); p.openLag = 0.1f + 0.15f * U(rng);
      p.thrustAcc = 55 + 25 * U(rng); p.burn = 1.0f + 0.25f * U(rng); p.noise = 0.1f + 0.4f * U(rng); p.tiltDeg = 25 * U(rng);
      p.glitches = (int)(4 * U(rng)); p.seed = 1000 + i; p.imu = U(rng) < 0.8f;
      float noBrake = simFlight(p, nullptr, nullptr);
      fc::Core c; c.cfg.mode = fc::MODE_PREDICT; c.cfg.target_m = 180;
      SimResult r; simFlight(p, &c, &r);
      // reachable if releasing at the earliest moment gets below the target and no release stays above it
      if (noBrake < 180) { if (r.released && noBrake < 177) { failures++; printf("  FAIL: released although apogee %.1f < target\n", noBrake); } continue; }
      fc::Core early; early.cfg.mode = fc::MODE_PREDICT; early.cfg.target_m = 0; SimResult re; simFlight(p, &early, &re);
      if (re.apogee > 180) continue;            // even an immediate release overshoots: not a fair case
      reachable++; released += r.released;
      float e = r.apogee - 180; se += e * e; if (fabsf(e) > fabsf(worst)) worst = e;
      if (fabsf(e) <= 3) hit3++;
      if (fabsf(e) <= 6) hit6++;
    }
    float rms = sqrtf(se / fmaxf(1, reachable));
    printf("  %d reachable flights: RMS error %.2f m, worst %+.1f m, within 3 m: %d%%, within 6 m: %d%%\n", reachable, rms, worst, 100 * hit3 / reachable, 100 * hit6 / reachable);
    printf("  (open-drag multiplier in the sims is random 3-6.5 while the brain assumes 4.5: that mismatch is most of the error)\n");
    CHECK(reachable > 80, "enough reachable cases (%d)", reachable);
    CHECK(rms < 6.0f && hit6 * 100 / reachable >= 70, "PREDICT accuracy with the multiplier uncertain: RMS %.2f m < 6 m, %d%% within 6 m (>= 70%%)", rms, hit6 * 100 / reachable);
    // with the right multiplier it should be very accurate
    int n2 = 0; double se2 = 0;
    for (int i = 0; i < 100; i++) {
      SimParams p; p.kTrue = 1.4e-3f + 1.0e-3f * U(rng); p.multTrue = 4.5f; p.openLag = 0.15f; p.thrustAcc = 60 + 20 * U(rng); p.burn = 1.1f;
      p.noise = 0.2f; p.tiltDeg = 15 * U(rng); p.glitches = 1; p.seed = 5000 + i; p.imu = true;
      if (simFlight(p, nullptr, nullptr) < 190) continue;
      fc::Core c; c.cfg.mode = fc::MODE_PREDICT; c.cfg.target_m = 180; c.cfg.deploy_delay_s = 0.225f; SimResult r; simFlight(p, &c, &r);
      fc::Core early; early.cfg.mode = fc::MODE_PREDICT; early.cfg.target_m = 0; SimResult re; simFlight(p, &early, &re);
      if (re.apogee > 180) continue;
      n2++; se2 += (r.apogee - 180) * (r.apogee - 180);
    }
    float rms2 = sqrtf(se2 / fmaxf(1, n2));
    // the brain measures the real multiplier in flight (for tuning open_mult before the next flight)
    { SimParams p; p.kTrue = 1.8e-3f; p.multTrue = 5.5f; p.openLag = 0.15f; p.thrustAcc = 70; p.burn = 1.1f; p.noise = 0.2f; p.tiltDeg = 8; p.glitches = 0; p.seed = 99; p.imu = true;
      fc::Core c; c.cfg.mode = fc::MODE_TIMER; c.cfg.timer_s = 2.5f; SimResult r; simFlight(p, &c, &r);
      CHECK(fabsf(c.multMeasured - 5.5f) < 1.0f, "measured open/closed drag multiplier after a release: %.2f (true 5.5)", c.multMeasured); }
    CHECK(n2 > 30 && rms2 < 3.0f, "with the true multiplier known: RMS %.2f m over %d flights (< 3 m)", rms2, n2);
  }

  printf("\n== 3. Pad safety ==\n");
  {
    std::mt19937 rng(3); std::normal_distribution<float> nd(0, 1);
    fc::Core c; c.cfg.mode = fc::MODE_TIMER; fc::Sample s; uint32_t t = 1000;
    auto run = [&](float secs, auto alt, auto acc) { for (float x = 0; x < secs; x += 0.02f) { t += 20; s.t_ms = t; s.alt_m = alt(x); s.alt_ok = true; s.accel_g = acc(x); s.accel_ok = true; c.step(s); } };
    run(5, [&](float) { return 200 + 0.5f * nd(rng); }, [&](float) { return 1.0f; });
    c.arm(t);
    run(600, [&](float x) { return 200 + 0.5f * nd(rng) + x * 0.005f; }, [&](float) { return 1.0f + 0.05f * nd(rng); });   // 10 min, 3 m weather drift
    CHECK(c.state == fc::PAD, "10 min on the pad with noise + 3 m weather drift: still PAD (h now %.2f m)", c.h);
    run(10, [&](float x) { return 203 + 0.4f * x + 0.5f * nd(rng); }, [&](float x) { return 1.0f + 1.5f * fabsf(sinf(x * 6)); });   // carried up a 4 m hill, shaken
    CHECK(c.state == fc::PAD, "carried up 4 m while being shaken (up to 2.5 g): still PAD");
    run(2, [&](float) { return 207 + 15 * nd(rng); }, [&](float) { return 1.0f; });   // terrible pressure noise (wind on the ports)
    CHECK(c.state == fc::PAD, "2 s of +-15 m pressure noise without acceleration: still PAD");
    CHECK(c.disarm() && c.state == fc::SAFE, "disarm on the pad works");
    // barometer dead, accelerometer launch
    fc::Core d; d.cfg.mode = fc::MODE_TIMER; d.cfg.timer_s = 3.0f; t = 1000;
    for (int i = 0; i < 100; i++) { t += 20; s.t_ms = t; s.alt_ok = true; s.alt_m = 100; s.accel_ok = true; s.accel_g = 1; d.step(s); }
    d.arm(t);
    for (int i = 0; i < 100; i++) { t += 20; s.t_ms = t; s.alt_ok = false; s.accel_g = 1; d.step(s); }
    uint32_t tl = t;
    for (int i = 0; i < 300; i++) { t += 20; s.t_ms = t; s.alt_ok = false; s.accel_g = (t - tl) < 1100 ? 6.0f : 0.5f; d.step(s); }
    CHECK(d.state >= fc::COAST && d.release, "barometer dead: accelerometer launch + TIMER release still happen (state %s, release at %.2f s)", fc::stateName(d.state), d.sinceLiftoff(d.tRelease));
    // SAFE never launches
    fc::Core e; t = 1000;
    for (int i = 0; i < 500; i++) { t += 20; s.t_ms = t; s.alt_ok = true; s.alt_m = 100 + (i > 100 ? (i - 100) * 0.5f : 0); s.accel_ok = true; s.accel_g = 5; e.step(s); }
    CHECK(e.state == fc::SAFE && !e.release, "not armed (SAFE): a real-looking launch does nothing");
  }

  printf("\n== 4. Reboot in flight (brown-out at 2.5 s after liftoff on flight 7, armed state restored) ==\n");
  {
    float pl; auto rows = loadPnut(7, pl);
    fc::Core c; c.cfg.mode = fc::MODE_PREDICT; c.cfg.target_m = 201.5f; fc::Sample s; const uint32_t T0 = 100000;
    for (uint32_t t = T0 - 8000; t < T0; t += 50) { s.t_ms = t; s.alt_m = 250; s.alt_ok = true; c.step(s); if (t == T0 - 6000) c.arm(t); }
    float ground = c.ground; bool rebooted = false; fc::Config cfg = c.cfg;
    for (auto &x : rows) {
      s.t_ms = T0 + (uint32_t)lroundf(x.t * 1000); s.alt_m = 250 + x.altFt * 0.3048f; s.alt_ok = true;
      if (!rebooted && x.t - pl >= 2.5f) { rebooted = true; c = fc::Core(); c.cfg = cfg; c.resumeArmed(s.t_ms + 300, ground); continue; }
      if (rebooted && s.t_ms < T0 + (uint32_t)lroundf((pl + 2.5f) * 1000) + 300) continue;   // 0.3 s to boot
      c.step(s);
    }
    CHECK(c.state >= fc::DESCENT && fabsf(c.hMax - 211.5f) < 4, "after the reboot it found the flight again: state %s, apogee %.1f m", fc::stateName(c.state), c.hMax);
    CHECK(c.release, "and still made the PREDICT release (at %.2f s after reboot, h %.1f m)", c.sinceLiftoff(c.tRelease), c.releaseH);
  }

  printf("\n%s (%d failure%s)\n", failures ? "TESTS FAILED" : "ALL TESTS PASSED", failures, failures == 1 ? "" : "s");
  return failures ? 1 : 0;
}
