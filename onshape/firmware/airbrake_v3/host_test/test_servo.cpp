// Runs the REAL servo board code (xiao_airbrake_main.cpp) against fake hardware: does it hear the Mercury, release,
// relock, and run its backup timer?
#include "../xiao_airbrake/xiao_airbrake_main.cpp"
#include "../common/pad_wifi.h"
uint32_t fakeMs = 1000, fakeDuty = 0; FakeRecv fakeRecv; uint8_t fakeSent[64]; std::map<std::string, int> fakeNvs;
static int fails = 0;
static void check(bool ok, const char *what) { printf("  %s %s\n", ok ? "ok:  " : "FAIL:", what); fails += !ok; }
static uint8_t hotspot[6] = {0x9c, 0x13, 0x9e, 0xd5, 0xe2, 0xf5};   // what the Mercury's hotspot really sends from
static uint8_t stranger[6] = {0x9c, 0x13, 0x9e, 0xd5, 0xe2, 0x10};
static void sendMsg(uint8_t *mac, uint8_t type, uint8_t state, uint16_t id = 0, bool rel = false, uint32_t since = 0xFFFFFFFF, uint32_t backup = 0, int a = 0, int b = 0) {
  AbMsg m; memset(&m, 0, sizeof m); m.type = type; m.state = state; m.cmd_id = id; m.release = rel; m.since_liftoff_ms = since; m.backup_ms = backup; m.a = a; m.b = b;
  abSeal(m); esp_now_recv_info_t i{mac}; fakeRecv(&i, (uint8_t *)&m, sizeof m); loop();
}
static void beats(uint8_t state, int n = 5) { for (int i = 0; i < n; i++) { sendMsg(hotspot, AB_HEARTBEAT, state); fakeMs += 49; } }
static bool at(int deg) { return fakeDuty == dutyFor(deg); }
static bool sentHears() { return ((AbMsg *)fakeSent)->flags & 2; }
int main() {
  printf("== Servo board (real XIAO code, fake hardware) ==\n");
  setup(); check(at(180), "starts at the locked angle");
  for (int i = 0; i < 5; i++) { sendMsg(stranger, AB_HEARTBEAT, AB_SAFE); fakeMs += 49; }
  sendMsg(stranger, AB_TEST_RELEASE, AB_SAFE, 1); check(!released && !sentHears(), "ignores another board");
  beats(AB_SAFE); fakeMs += 100; loop(); check(sentHears(), "hears the Mercury's hotspot address and reports it");
  sendMsg(hotspot, AB_TEST_RELEASE, AB_SAFE, 7); check(released && at(110), "Test release moves the servo");
  loop(); check(((AbMsg *)fakeSent)->release == 1, "and reports RELEASED back");
  sendMsg(hotspot, AB_RELOCK, AB_SAFE, 8); check(!released && at(180), "Relock moves it back");
  sendMsg(hotspot, AB_TEST_RELEASE, AB_SAFE, 8); check(!released, "a repeated command id does nothing");
  sendMsg(hotspot, AB_SET_ANGLES, AB_SAFE, 9, false, 0xFFFFFFFF, 0, 170, 100); check(at(170), "Save angles works");
  beats(AB_PAD); sendMsg(hotspot, AB_TEST_RELEASE, AB_PAD, 10); check(!released, "Test release refused while armed");
  sendMsg(hotspot, AB_HEARTBEAT, AB_BOOST, 0, true, 500, 3900); check(!released, "no release during the motor burn");
  sendMsg(hotspot, AB_HEARTBEAT, AB_COAST, 0, true, 3600, 3900); check(released && at(100), "releases on the Mercury's flight command");
  beats(AB_LANDED); sendMsg(hotspot, AB_RELOCK, AB_LANDED, 11); check(!released, "Relock after landing");
  beats(AB_PAD); sendMsg(hotspot, AB_HEARTBEAT, AB_BOOST, 0, false, 200, 3900); uint32_t t0 = fakeMs - 200;
  while (!released && fakeMs - t0 < 10000) loop();
  check(released && why == AB_WHY_BACKUP && fakeMs - t0 >= 3900 && fakeMs - t0 < 3910, "Mercury goes silent after liftoff: backup timer releases at 3.9 s");
  { uint8_t base[6] = {0x9c, 0x13, 0x9e, 0xd5, 0xe2, 0xf4}; check(abMacMatch(base, FC_MAC) && abMacMatch(hotspot, FC_MAC), "accepts the Mercury's STA and hotspot addresses"); }
  printf("== Phone Wi-Fi on the pad ==\n");
  { PadWifi w; uint32_t t = 5000; auto run = [&](uint32_t ms, uint8_t st, bool linked = true, bool btn = false, bool sim = false) { bool r = w.on; for (uint32_t e = t + ms; t < e; t += 10) r = w.update(t, st, sim, btn, true, linked); return r; };
    check(run(300000, 0), "stays on in SAFE"); check(run(59000, 1), "still on 59 s after arming"); check(!run(2000, 1), "off after 60 s");
    check(!run(3600000, 1), "stays off for an hour on the pad"); check(run(100, 1, true, true) && run(170000, 1), "BOOT button brings it back for 3 minutes"); check(!run(20000, 1), "then off again");
    check(!run(1500, 2, false) && !run(5000, 3, false), "no change during the ascent, even with the link lost"); check(!run(60000, 4), "still off in descent"); check(run(100, 5), "back on after landing");
    run(100, 0); run(61000, 1); check(!w.on && run(6000, 1, false) && run(600000, 1), "servo board lost on the pad: Wi-Fi back on and stays on");
    run(100, 0); check(run(100, 1) && run(5000, 1) && run(5000, 2) && run(5000, 3) && run(1000, 4) , "launch within 60 s of arming: Wi-Fi left alone");
    run(100, 0); check(run(120000, 1, true, false, true), "never off in a simulated flight");
    run(100, 0); run(70000, 1); run(5000, 2); check(run(130000, 4), "no landing found: back on after 2 minutes of descent"); }
  printf("%s\n", fails ? "SERVO TESTS FAILED" : "ALL SERVO TESTS PASSED"); return fails != 0;
}
