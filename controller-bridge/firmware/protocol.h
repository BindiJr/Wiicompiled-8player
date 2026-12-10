#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BRIDGE_SYNC_BYTE 0xB5u
#define BRIDGE_MAX_PAYLOAD 64u
#define BRIDGE_MAX_FRAME (BRIDGE_MAX_PAYLOAD + 4u)

typedef bool (*bridge_write_fn)(void* context, const uint8_t* bytes, size_t length);

typedef enum bridge_frame_type {
    BRIDGE_HELLO = 0x01,
    BRIDGE_PAD_UP = 0x02,
    BRIDGE_PAD_STATE = 0x03,
    BRIDGE_PAD_DOWN = 0x04,
    BRIDGE_HEARTBEAT = 0x05,
    BRIDGE_LINK_STATS = 0x06,
    BRIDGE_RUMBLE = 0x81,
    BRIDGE_PLAYER = 0x82,
    BRIDGE_PAIRING = 0x83,
    BRIDGE_FORGET = 0x84,
} bridge_frame_type_t;

uint8_t bridge_crc8(const uint8_t* bytes, size_t length);

// Writes one complete framed message. Payload is copied before the callback,
// so callers may pass stack-backed data. Returns false for invalid input or if
// the transport refuses the complete frame.
bool bridge_write_frame(bridge_write_fn write, void* context, uint8_t type,
                        const uint8_t* payload, uint8_t payload_length);
