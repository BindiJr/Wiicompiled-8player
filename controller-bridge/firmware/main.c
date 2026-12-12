// Controller bridge firmware, stage 1B: one Pico 2 W, Bluepad32 controllers in, bridge frames out on USB CDC.
//
// Two contexts:
//   - the BTstack context (cyw43_arch's background async context): every Bluepad32 callback, the timers and every
//     call into Bluepad32 / BTstack. bridge_app.c runs there. It never touches USB: frames go into a byte queue.
//   - this main loop: drains that queue into USB CDC, reads host frames from CDC and hands commands back to the
//     BTstack context.
#include <pico/cyw43_arch.h>
#include <pico/stdio/driver.h>
#include <pico/stdio_usb.h>
#include <pico/stdlib.h>
#include <tusb.h>
#include <uni.h>

#include "bridge_app.h"

int main(void) {
    stdio_init_all();
    // printf (Bluepad32's log) stays off the CDC port: binary frames only there.
    stdio_set_driver_enabled(&stdio_usb, false);

    if (cyw43_arch_init()) {
        return -1;
    }
    bridge_app_init();
    uni_platform_set_custom(bridge_app_platform());
    uni_init(0, NULL);

    // BTstack runs in the background context; nothing to execute here.
    // A host program has the port open when it raises DTR (serial libraries do by default). Until then frames are
    // thrown away, so a program that opens the port gets a clean stream that starts with HELLO and the connected
    // pads, not a backlog.
    bool was_open = false;
    uint8_t out[256];
    uint8_t in[64];
    for (;;) {
        const bool open = tud_cdc_connected();
        if (open && !was_open) {
            while (bridge_app_take_output(out, sizeof(out)) != 0) {
            }
            bridge_app_host_attached();
        }
        was_open = open;

        size_t n;
        while ((n = bridge_app_take_output(out, sizeof(out))) != 0) {
            if (open) {
                stdio_usb.out_chars((const char*)out, (int)n);
            }
        }
        int got;
        while ((got = stdio_usb.in_chars((char*)in, (int)sizeof(in))) > 0) {
            bridge_app_host_bytes(in, (size_t)got);
        }
        bridge_app_poll();
        sleep_us(500);
    }
}
