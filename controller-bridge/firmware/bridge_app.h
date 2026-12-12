#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct uni_platform;

#define BRIDGE_PROTOCOL_VERSION 1u
#define BRIDGE_FW_MAJOR 0u
#define BRIDGE_FW_MINOR 1u
#define BRIDGE_FW_PATCH 0u

// Main-loop side (see main.c for the two contexts).
void bridge_app_init(void);
struct uni_platform* bridge_app_platform(void);
// Bytes of whole frames waiting for USB; returns how many were copied (0 = none).
size_t bridge_app_take_output(uint8_t* buffer, size_t capacity);
// Bytes read from the host; complete, valid frames become commands for the BTstack context.
void bridge_app_host_bytes(const uint8_t* bytes, size_t length);
// A host opened the port: send HELLO and a PAD_UP for every connected pad.
void bridge_app_host_attached(void);
// Timed work owned by the main loop (the pairing window's end).
void bridge_app_poll(void);
