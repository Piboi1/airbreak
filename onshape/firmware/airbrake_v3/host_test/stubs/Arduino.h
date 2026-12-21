// Minimal fakes so the real xiao_airbrake_main.cpp runs on a computer (test_servo.cpp).
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
extern uint32_t fakeMs; extern uint32_t fakeDuty;
inline uint32_t millis() { return fakeMs; }
inline void delay(int ms) { fakeMs += ms; }
#define constrain(x, a, b) ((x) < (a) ? (a) : (x) > (b) ? (b) : (x))
const int D2 = 4;
inline void ledcAttach(int, int, int) {}
inline void ledcWrite(int, uint32_t d) { fakeDuty = d; }
struct portMUX_TYPE { int x; };
#define portMUX_INITIALIZER_UNLOCKED {0}
#define portENTER_CRITICAL(m) (void)(m)
#define portEXIT_CRITICAL(m) (void)(m)
struct String : std::string {
  using std::string::string; String() {}
  void trim() {} bool startsWith(const char *s) { return rfind(s, 0) == 0; }
};
struct FakeSerial { void begin(int) {} void setTxTimeoutMs(int) {} template <class... A> void printf(const char *, A...) {} void println(const char *) {} int available() { return 0; } int read() { return -1; } };
static FakeSerial Serial;
