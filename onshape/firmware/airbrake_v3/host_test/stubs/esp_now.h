#pragma once
#include <cstdint>
#define ESP_OK 0
struct esp_now_recv_info_t { uint8_t *src_addr; };
struct esp_now_peer_info_t { uint8_t peer_addr[6]; int channel, ifidx; bool encrypt; };
typedef void (*FakeRecv)(const esp_now_recv_info_t *, const uint8_t *, int);
extern FakeRecv fakeRecv; extern uint8_t fakeSent[64];
inline int esp_now_init() { return 0; }
inline void esp_now_register_recv_cb(FakeRecv f) { fakeRecv = f; }
inline void esp_now_add_peer(esp_now_peer_info_t *) {}
#include <cstring>
inline void esp_now_send(const uint8_t *, uint8_t *d, int n) { memcpy(fakeSent, d, n); }
