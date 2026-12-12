// The bridge's Bluepad32 platform: controller events to bridge frames, host commands to Bluepad32 calls.
// Everything here runs in the BTstack context except the functions marked "main loop" (see main.c).
#include "bridge_app.h"

#include <string.h>

#include <btstack.h>
#include <btstack_run_loop.h>
#include <pico/cyw43_arch.h>
#include <pico/time.h>
#include <pico/unique_id.h>
#include <uni.h>

#include "protocol.h"
#include "sdkconfig.h"

#define MAX_PADS CONFIG_BLUEPAD32_MAX_DEVICES

// ---------------------------------------------------------------------------------------------------------------
// Frames to the host: a byte queue with one writer (BTstack context) and one reader (main loop). A frame is
// queued whole or not at all; when the host is not reading, new frames are dropped and counted.
// ---------------------------------------------------------------------------------------------------------------
#define OUT_SIZE 8192u // power of two
static uint8_t g_out[OUT_SIZE];
static volatile uint32_t g_out_head; // writer
static volatile uint32_t g_out_tail; // reader
static uint32_t g_dropped;

static bool queue_write(void* context, const uint8_t* bytes, size_t length) {
    (void)context;
    const uint32_t head = g_out_head;
    if (length > OUT_SIZE - (head - g_out_tail)) {
        ++g_dropped;
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        g_out[(head + i) & (OUT_SIZE - 1u)] = bytes[i];
    }
    g_out_head = head + (uint32_t)length;
    return true;
}

static void send(uint8_t type, const uint8_t* payload, uint8_t length) {
    bridge_write_frame(queue_write, NULL, type, payload, length);
}

size_t bridge_app_take_output(uint8_t* buffer, size_t capacity) { // main loop
    const uint32_t tail = g_out_tail;
    uint32_t n = g_out_head - tail;
    if (n > capacity) {
        n = (uint32_t)capacity;
    }
    for (uint32_t i = 0; i < n; ++i) {
        buffer[i] = g_out[(tail + i) & (OUT_SIZE - 1u)];
    }
    g_out_tail = tail + n;
    return n;
}

static void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t* p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }

// ---------------------------------------------------------------------------------------------------------------
// Pads. The handle is Bluepad32's device index (0 .. MAX_PADS-1), reused after PAD_DOWN.
// ---------------------------------------------------------------------------------------------------------------
typedef struct pad {
    bool up;            // PAD_UP sent, PAD_DOWN not yet
    uint16_t sequence;  // of the next PAD_STATE
    uint16_t reports;   // PAD_STATE frames since the last LINK_STATS
    uint32_t last_us;   // time of the last report, 0 = none yet in this interval
    uint32_t max_gap_us;
} pad_t;
static pad_t g_pads[MAX_PADS];

static void send_hello(void) {
    uint8_t p[19];
    p[0] = BRIDGE_PROTOCOL_VERSION;
    p[1] = BRIDGE_FW_MAJOR;
    p[2] = BRIDGE_FW_MINOR;
    p[3] = BRIDGE_FW_PATCH;
    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);
    memcpy(&p[4], id.id, 8); // the board's 64-bit ID, first byte first
    p[12] = MAX_PADS;
    bd_addr_t local;
    gap_local_bd_addr(local);
    memcpy(&p[13], local, 6);
    send(BRIDGE_HELLO, p, sizeof(p));
}

static void send_pad_up(int handle, uni_hid_device_t* d) {
    uint8_t p[12 + 31];
    p[0] = (uint8_t)handle;
    memcpy(&p[1], d->conn.btaddr, 6);
    put16(&p[7], uni_hid_device_get_vendor_id(d));
    put16(&p[9], uni_hid_device_get_product_id(d));
    size_t name = strnlen(d->name, sizeof(d->name));
    if (name > 31) {
        name = 31;
    }
    p[11] = (uint8_t)name;
    memcpy(&p[12], d->name, name);
    send(BRIDGE_PAD_UP, p, (uint8_t)(12 + name));
}

static void update_led(void) {
    bool any = false;
    for (int i = 0; i < MAX_PADS; ++i) {
        any = any || g_pads[i].up;
    }
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, any);
}

// ---------------------------------------------------------------------------------------------------------------
// Commands from the host. The main loop decodes frames and queues them; the BTstack context runs them.
// ---------------------------------------------------------------------------------------------------------------
typedef struct command {
    uint8_t type; // a host frame type, or CMD_RESYNC
    uint8_t length;
    uint8_t payload[8];
} command_t;
#define CMD_RESYNC 0xFFu
#define CMD_SIZE 16u // power of two
static command_t g_cmd[CMD_SIZE];
static volatile uint32_t g_cmd_head; // main loop
static volatile uint32_t g_cmd_tail; // BTstack context
static volatile bool g_cmd_scheduled;
static btstack_context_callback_registration_t g_cmd_callback;
static uint32_t g_pairing_until_ms; // 0 = no timed window open

static uni_hid_device_t* device_of(uint8_t handle) {
    if (handle >= MAX_PADS || !g_pads[handle].up) {
        return NULL;
    }
    return uni_hid_device_get_instance_for_idx(handle);
}

static void run_command(const command_t* c) {
    const uint8_t* p = c->payload;
    switch (c->type) {
        case CMD_RESYNC:
            send_hello();
            for (int i = 0; i < MAX_PADS; ++i) {
                uni_hid_device_t* d = g_pads[i].up ? uni_hid_device_get_instance_for_idx(i) : NULL;
                if (d != NULL) {
                    send_pad_up(i, d);
                }
            }
            break;
        case BRIDGE_RUMBLE: { // handle, weak, strong, duration ms u16
            uni_hid_device_t* d = c->length == 5 ? device_of(p[0]) : NULL;
            if (d != NULL && d->report_parser.play_dual_rumble != NULL) {
                d->report_parser.play_dual_rumble(d, 0, (uint16_t)(p[3] | (p[4] << 8)), p[1], p[2]);
            }
            break;
        }
        case BRIDGE_PLAYER: { // handle, player hint (0 off, 1-12)
            uni_hid_device_t* d = c->length == 2 ? device_of(p[0]) : NULL;
            if (d != NULL && d->report_parser.set_player_leds != NULL) {
                // 1-4 light one LED each; above that the number in binary (four LEDs can't show 5-12 one-hot)
                const uint8_t n = p[1];
                d->report_parser.set_player_leds(d, n == 0 ? 0 : n <= 4 ? (uint8_t)(1u << (n - 1u)) : (uint8_t)(n & 0x0Fu));
            }
            break;
        }
        case BRIDGE_PAIRING: { // duration seconds u16, 0 stops
            if (c->length != 2) {
                break;
            }
            const uint16_t seconds = (uint16_t)(p[0] | (p[1] << 8));
            if (seconds == 0) {
                g_pairing_until_ms = 0;
                uni_bt_stop_scanning_unsafe();
            } else {
                g_pairing_until_ms = to_ms_since_boot(get_absolute_time()) + seconds * 1000u;
                if (g_pairing_until_ms == 0) {
                    g_pairing_until_ms = 1;
                }
                uni_bt_start_scanning_and_autoconnect_unsafe();
            }
            break;
        }
        case BRIDGE_FORGET: { // Bluetooth address; FF:FF:FF:FF:FF:FF = every stored key
            if (c->length != 6) {
                break;
            }
            static const uint8_t all[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
            if (memcmp(p, all, 6) == 0) {
                uni_bt_del_keys_unsafe();
            } else {
                bd_addr_t addr;
                memcpy(addr, p, 6);
                gap_drop_link_key_for_bd_addr(addr); // Classic bonds; an LE bond is only removed by "forget all"
            }
            break;
        }
        default:
            break;
    }
}

static void run_commands(void* context) {
    (void)context;
    g_cmd_scheduled = false;
    while (g_cmd_tail != g_cmd_head) {
        run_command(&g_cmd[g_cmd_tail & (CMD_SIZE - 1u)]);
        g_cmd_tail = g_cmd_tail + 1u;
    }
}

static void queue_command(uint8_t type, const uint8_t* payload, uint8_t length) { // main loop
    if (length > sizeof(g_cmd[0].payload) || g_cmd_head - g_cmd_tail >= CMD_SIZE) {
        return;
    }
    command_t* c = &g_cmd[g_cmd_head & (CMD_SIZE - 1u)];
    c->type = type;
    c->length = length;
    if (length != 0) {
        memcpy(c->payload, payload, length);
    }
    g_cmd_head = g_cmd_head + 1u;
    if (!g_cmd_scheduled) {
        g_cmd_scheduled = true;
        g_cmd_callback.callback = run_commands;
        btstack_run_loop_execute_on_main_thread(&g_cmd_callback);
    }
}

void bridge_app_host_attached(void) { // main loop
    queue_command(CMD_RESYNC, NULL, 0);
}

// Host frames: the same framing as ours (sync, length, type, payload, CRC-8); garbage and bad frames are skipped.
void bridge_app_host_bytes(const uint8_t* bytes, size_t length) { // main loop
    static uint8_t buf[BRIDGE_MAX_FRAME];
    static size_t have;
    for (size_t i = 0; i < length; ++i) {
        if (have == 0 && bytes[i] != BRIDGE_SYNC_BYTE) {
            continue;
        }
        buf[have++] = bytes[i];
        if (have >= 2 && (buf[1] < 1 || buf[1] > BRIDGE_MAX_PAYLOAD + 1u)) {
            have = 0;
            continue;
        }
        if (have >= 2 && have == (size_t)buf[1] + 3u) {
            if (bridge_crc8(&buf[1], (size_t)buf[1] + 1u) == buf[have - 1]) {
                queue_command(buf[2], &buf[3], (uint8_t)(buf[1] - 1u));
            }
            have = 0;
        }
    }
}

void bridge_app_poll(void) { // main loop
}

// ---------------------------------------------------------------------------------------------------------------
// Timer, 4 times a second: HEARTBEAT; every fourth tick a LINK_STATS per pad; the pairing window's end.
// ---------------------------------------------------------------------------------------------------------------
static btstack_timer_source_t g_tick;
static uint8_t g_tick_count;

static void on_tick(btstack_timer_source_t* ts) {
    send(BRIDGE_HEARTBEAT, NULL, 0);
    if ((++g_tick_count & 3u) == 0) {
        for (int i = 0; i < MAX_PADS; ++i) {
            pad_t* pad = &g_pads[i];
            if (!pad->up) {
                continue;
            }
            uint8_t p[6];
            p[0] = (uint8_t)i;
            put16(&p[1], pad->reports);
            const uint32_t gap_ms = pad->max_gap_us / 1000u;
            put16(&p[3], gap_ms > 0xFFFFu ? 0xFFFFu : (uint16_t)gap_ms);
            p[5] = 127; // RSSI: not read yet
            send(BRIDGE_LINK_STATS, p, sizeof(p));
            pad->reports = 0;
            pad->max_gap_us = 0;
        }
    }
    if (g_pairing_until_ms != 0 && (int32_t)(to_ms_since_boot(get_absolute_time()) - g_pairing_until_ms) >= 0) {
        g_pairing_until_ms = 0;
        uni_bt_stop_scanning_unsafe();
    }
    btstack_run_loop_set_timer(ts, 250);
    btstack_run_loop_add_timer(ts);
}

// ---------------------------------------------------------------------------------------------------------------
// Bluepad32 platform
// ---------------------------------------------------------------------------------------------------------------
static void platform_init(int argc, const char** argv) {
    (void)argc;
    (void)argv;
}

static void platform_on_init_complete(void) {
    // Stage 1B: pairing is open from power-on, so the module works before any host tool can send PAIRING.
    // Stored keys are kept (the stock example deleted them at every start).
    uni_bt_start_scanning_and_autoconnect_unsafe();
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 0);
    send_hello();
    btstack_run_loop_set_timer_handler(&g_tick, on_tick);
    btstack_run_loop_set_timer(&g_tick, 250);
    btstack_run_loop_add_timer(&g_tick);
}

static uni_error_t platform_on_device_discovered(bd_addr_t addr, const char* name, uint16_t cod, uint8_t rssi) {
    (void)addr;
    (void)name;
    (void)cod;
    (void)rssi;
    return UNI_ERROR_SUCCESS;
}

static void platform_on_device_connected(uni_hid_device_t* d) {
    (void)d;
}

static void platform_on_device_disconnected(uni_hid_device_t* d) {
    const int handle = uni_hid_device_get_idx_for_instance(d);
    if (handle < 0 || handle >= MAX_PADS || !g_pads[handle].up) {
        return;
    }
    g_pads[handle].up = false;
    const uint8_t p[2] = {(uint8_t)handle, 0}; // reason: Bluepad32 does not say why; 0 until it can be told apart
    send(BRIDGE_PAD_DOWN, p, sizeof(p));
    update_led();
}

static uni_error_t platform_on_device_ready(uni_hid_device_t* d) {
    const int handle = uni_hid_device_get_idx_for_instance(d);
    if (handle < 0 || handle >= MAX_PADS) {
        return UNI_ERROR_NO_SLOTS;
    }
    memset(&g_pads[handle], 0, sizeof(g_pads[handle]));
    g_pads[handle].up = true;
    send_pad_up(handle, d);
    update_led();
    return UNI_ERROR_SUCCESS;
}

static void platform_on_controller_data(uni_hid_device_t* d, uni_controller_t* ctl) {
    const int handle = uni_hid_device_get_idx_for_instance(d);
    if (handle < 0 || handle >= MAX_PADS || !g_pads[handle].up || ctl->klass != UNI_CONTROLLER_CLASS_GAMEPAD) {
        return;
    }
    pad_t* pad = &g_pads[handle];
    const uni_gamepad_t* gp = &ctl->gamepad;
    const uint32_t now = time_us_32();
    if (pad->last_us != 0 && now - pad->last_us > pad->max_gap_us) {
        pad->max_gap_us = now - pad->last_us;
    }
    pad->last_us = now != 0 ? now : 1;
    ++pad->reports;

    // Canonical buttons (README): Bluepad32's bits 0-9 are already South, East, West, North, L1, R1, L2 click,
    // R2 click, L3, R3; then its D-pad (up, down, right, left) and misc buttons (system, select, start, capture).
    const uint32_t buttons = (gp->buttons & 0x3FFu) | ((uint32_t)(gp->dpad & 0x0Fu) << 10) |
                             ((uint32_t)(gp->misc_buttons & 0x0Fu) << 14);
    uint8_t p[24];
    p[0] = (uint8_t)handle;
    put16(&p[1], pad->sequence++);
    put32(&p[3], now);
    put32(&p[7], buttons);
    put16(&p[11], (uint16_t)(int16_t)gp->axis_x);
    put16(&p[13], (uint16_t)(int16_t)gp->axis_y);
    put16(&p[15], (uint16_t)(int16_t)gp->axis_rx);
    put16(&p[17], (uint16_t)(int16_t)gp->axis_ry);
    put16(&p[19], (uint16_t)gp->brake);
    put16(&p[21], (uint16_t)gp->throttle);
    p[23] = ctl->battery == UNI_CONTROLLER_BATTERY_NOT_AVAILABLE
                ? 0xFFu
                : (uint8_t)(((uint32_t)ctl->battery - 1u) * 100u / 254u);
    send(BRIDGE_PAD_STATE, p, sizeof(p));
}

static const uni_property_t* platform_get_property(uni_property_idx_t idx) {
    (void)idx;
    return NULL;
}

static void platform_on_oob_event(uni_platform_oob_event_t event, void* data) {
    (void)event;
    (void)data;
}

void bridge_app_init(void) { // main loop, before Bluepad32 starts
    memset(g_pads, 0, sizeof(g_pads));
}

struct uni_platform* bridge_app_platform(void) {
    static struct uni_platform platform = {
        .name = "WiiCompiled controller bridge",
        .init = platform_init,
        .on_init_complete = platform_on_init_complete,
        .on_device_discovered = platform_on_device_discovered,
        .on_device_connected = platform_on_device_connected,
        .on_device_disconnected = platform_on_device_disconnected,
        .on_device_ready = platform_on_device_ready,
        .on_oob_event = platform_on_oob_event,
        .on_controller_data = platform_on_controller_data,
        .get_property = platform_get_property,
    };
    return &platform;
}
