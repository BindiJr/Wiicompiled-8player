#include "protocol.h"

uint8_t bridge_crc8(const uint8_t* bytes, size_t length) {
    uint8_t crc = 0;
    for (size_t i = 0; i < length; ++i) {
        crc ^= bytes[i];
        for (uint8_t bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0x07u) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

bool bridge_write_frame(bridge_write_fn write, void* context, uint8_t type,
                        const uint8_t* payload, uint8_t payload_length) {
    if (write == NULL || payload_length > BRIDGE_MAX_PAYLOAD ||
        (payload_length != 0 && payload == NULL)) {
        return false;
    }

    uint8_t frame[BRIDGE_MAX_FRAME];
    const uint8_t body_length = (uint8_t)(payload_length + 1u);
    frame[0] = BRIDGE_SYNC_BYTE;
    frame[1] = body_length;
    frame[2] = type;
    for (uint8_t i = 0; i < payload_length; ++i) {
        frame[3u + i] = payload[i];
    }
    frame[3u + payload_length] = bridge_crc8(&frame[1], (size_t)body_length + 1u);
    return write(context, frame, (size_t)body_length + 3u);
}
