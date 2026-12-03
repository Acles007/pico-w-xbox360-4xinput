#include "bluepad32_xinput_bridge.h"

#include <string.h>
#include <btstack_run_loop.h>
#include <pico/cyw43_arch.h>
#include <pico/time.h>

#include "sdkconfig.h"

#ifndef CONFIG_BLUEPAD32_PLATFORM_CUSTOM
#error "Pico W must use CONFIG_BLUEPAD32_PLATFORM_CUSTOM"
#endif

//--------------------------------------------------------------------+
// Estado de los 4 slots XInput (todo ejecutado en Core 0)
//--------------------------------------------------------------------+
static xinput_report_t    g_reports[CFG_TUD_XINPUT];
static uni_hid_device_t*  g_slot_devices[CFG_TUD_XINPUT];
static uint8_t            g_connected_count = 0;

static btstack_timer_source_t g_led_blink_timer;
static bool                   g_led_toggle = false;

// Colores RGB por jugador para mandos con barra de luz (PS4 DualShock 4, PS5 DualSense, etc.)
static const uint8_t kPlayerLightbarColors[CFG_TUD_XINPUT][3] = {
    { 0x00, 0xCC, 0x20 }, // Player 1: Verde Xbox
    { 0xEE, 0x10, 0x10 }, // Player 2: Rojo
    { 0x00, 0x50, 0xFF }, // Player 3: Azul
    { 0xFF, 0xA0, 0x00 }  // Player 4: Ámbar / Amarillo
};

//--------------------------------------------------------------------+
// Funciones auxiliares de mapeo universal (Xbox / PS / Nintendo / Genérico)
//--------------------------------------------------------------------+
static uint8_t classify_bt_controller(const uni_hid_device_t* d) {
    if (!d) return PICO_BT_KIND_GENERIC;

    switch (d->controller_type) {
        case CONTROLLER_TYPE_XBox360Controller:
        case CONTROLLER_TYPE_XBoxOneController:
            return PICO_BT_KIND_XBOX;

        case CONTROLLER_TYPE_PS3Controller:
        case CONTROLLER_TYPE_PS4Controller:
        case CONTROLLER_TYPE_PS5Controller:
        case CONTROLLER_TYPE_XInputPS4Controller:
        case CONTROLLER_TYPE_PSMoveController:
            return PICO_BT_KIND_PLAYSTATION;

        case CONTROLLER_TYPE_WiiController:
        case CONTROLLER_TYPE_SwitchProController:
        case CONTROLLER_TYPE_SwitchJoyConLeft:
        case CONTROLLER_TYPE_SwitchJoyConRight:
        case CONTROLLER_TYPE_SwitchJoyConPair:
        case CONTROLLER_TYPE_SwitchInputOnlyController:
        case CONTROLLER_TYPE_XInputSwitchController:
        case CONTROLLER_TYPE_Switch2ProController:
        case CONTROLLER_TYPE_Switch2JoyConLeft:
        case CONTROLLER_TYPE_Switch2JoyConRight:
            return PICO_BT_KIND_NINTENDO;

        default:
            break;
    }

    switch (d->vendor_id) {
        case 0x045E: return PICO_BT_KIND_XBOX;        // Microsoft
        case 0x054C: return PICO_BT_KIND_PLAYSTATION; // Sony
        case 0x057E: return PICO_BT_KIND_NINTENDO;    // Nintendo
        default:     return PICO_BT_KIND_GENERIC;     // 8BitDo, Android, Genérico HID, etc.
    }
}

static inline int16_t scale_bp32_axis_to_xinput(int32_t v, bool invert) {
    if (v < -512) v = -512;
    if (v >  511) v =  511;

    if (invert) {
        v = -v;
        if (v > 511)  v = 511;
        if (v < -512) v = -512;
    }

    if (v > -10 && v < 10) {
        return 0;
    }

    int32_t scaled = (v >= 0) ? ((v * 32767) / 511) : ((v * 32768) / 512);
    if (scaled >  32767) scaled =  32767;
    if (scaled < -32768) scaled = -32768;
    return (int16_t)scaled;
}

static void reset_report_idle(xinput_report_t* r, bool bt_connected, uint8_t bt_kind) {
    memset(r, 0, sizeof(xinput_report_t));
    r->report_id   = 0x00;
    r->report_size = 0x14; // 20 bytes
    r->reserved[0] = PICO_REPORT_MAGIC_BYTE0;
    r->reserved[1] = bt_connected ? 1 : 0;
    r->reserved[2] = bt_kind;
}

static int find_slot_for_device(const uni_hid_device_t* d) {
    for (int i = 0; i < CFG_TUD_XINPUT; i++) {
        if (g_slot_devices[i] == d) {
            return i;
        }
    }
    return -1;
}

static int allocate_slot_for_device(uni_hid_device_t* d) {
    int existing = find_slot_for_device(d);
    if (existing >= 0) {
        return existing;
    }
    for (int i = 0; i < CFG_TUD_XINPUT; i++) {
        if (g_slot_devices[i] == NULL) {
            g_slot_devices[i] = d;
            return i;
        }
    }
    return -1;
}

static void update_connected_count(void) {
    uint8_t cnt = 0;
    for (int i = 0; i < CFG_TUD_XINPUT; i++) {
        if (g_slot_devices[i] != NULL) {
            cnt++;
        }
    }
    g_connected_count = cnt;
}

static void status_led_timer_handler(btstack_timer_source_t* ts) {
    if (g_connected_count > 0) {
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);
    } else {
        g_led_toggle = !g_led_toggle;
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, g_led_toggle ? 1 : 0);
    }

    btstack_run_loop_set_timer(ts, 400);
    btstack_run_loop_add_timer(ts);
}

//--------------------------------------------------------------------+
// Callbacks de Plataforma Bluepad32
//--------------------------------------------------------------------+
static void bp32_plat_init(int argc, const char** argv) {
    ARG_UNUSED(argc);
    ARG_UNUSED(argv);

    uni_virtual_device_set_enabled(false);
    uni_gamepad_set_mappings_type(UNI_GAMEPAD_MAPPINGS_TYPE_XBOX);
}

static void bp32_plat_on_init_complete(void) {
    // Listar claves guardadas en Flash y arrancar escaneo + autoconexión
    uni_bt_list_keys_unsafe();
    uni_bt_start_scanning_and_autoconnect_unsafe();

    btstack_run_loop_set_timer_handler(&g_led_blink_timer, status_led_timer_handler);
    btstack_run_loop_set_timer(&g_led_blink_timer, 400);
    btstack_run_loop_add_timer(&g_led_blink_timer);
}

static uni_error_t bp32_plat_on_device_discovered(bd_addr_t addr, const char* name, uint16_t cod, uint8_t rssi) {
    ARG_UNUSED(addr);
    ARG_UNUSED(name);
    ARG_UNUSED(cod);
    ARG_UNUSED(rssi);

    if (g_connected_count >= CFG_TUD_XINPUT) {
        return UNI_ERROR_IGNORE_DEVICE;
    }
    return UNI_ERROR_SUCCESS;
}

static void bp32_plat_on_device_connected(uni_hid_device_t* d) {
    ARG_UNUSED(d);
}

static uni_error_t bp32_plat_on_device_ready(uni_hid_device_t* d) {
    if (!d || uni_hid_device_is_virtual_device(d)) {
        return UNI_ERROR_IGNORE_DEVICE;
    }

    int slot = allocate_slot_for_device(d);
    if (slot < 0) {
        return UNI_ERROR_NO_SLOTS;
    }

    update_connected_count();
    uint8_t kind = classify_bt_controller(d);
    reset_report_idle(&g_reports[slot], true, kind);

    // Asignar LED indicador de jugador (1..4) en Switch, Wii, PS3, PS5, 8BitDo, etc.
    if (d->report_parser.set_player_leds != NULL) {
        d->report_parser.set_player_leds(d, (uint8_t)(1u << slot));
    }

    // Asignar color de barra de luz por jugador en PS4 / PS5
    if (d->report_parser.set_lightbar_color != NULL) {
        d->report_parser.set_lightbar_color(
            d,
            kPlayerLightbarColors[slot][0],
            kPlayerLightbarColors[slot][1],
            kPlayerLightbarColors[slot][2]
        );
    }

    // Vibración corta de confirmación al completar la vinculación
    if (d->report_parser.play_dual_rumble != NULL) {
        d->report_parser.play_dual_rumble(d, 0, 120, 80, 140);
    }

    if (g_connected_count < CFG_TUD_XINPUT) {
        uni_bt_start_scanning_and_autoconnect_safe();
    } else {
        uni_bt_stop_scanning_safe();
    }

    return UNI_ERROR_SUCCESS;
}

static void bp32_plat_on_device_disconnected(uni_hid_device_t* d) {
    if (!d) return;

    int slot = find_slot_for_device(d);
    if (slot >= 0) {
        g_slot_devices[slot] = NULL;
        update_connected_count();
        reset_report_idle(&g_reports[slot], false, PICO_BT_KIND_NONE);
    }

    uni_bt_start_scanning_and_autoconnect_safe();
}

static void bp32_plat_on_controller_data(uni_hid_device_t* d, uni_controller_t* ctl) {
    if (!d || !ctl || uni_hid_device_is_virtual_device(d)) {
        return;
    }

    int slot = find_slot_for_device(d);
    if (slot < 0) {
        slot = allocate_slot_for_device(d);
        if (slot < 0) return;
        update_connected_count();
    }

    xinput_report_t rep;
    reset_report_idle(&rep, true, classify_bt_controller(d));

    if (ctl->klass == UNI_CONTROLLER_CLASS_GAMEPAD) {
        const uni_gamepad_t* gp = &ctl->gamepad;

        if (gp->dpad & DPAD_UP)                  rep.buttons_0 |= XINPUT_GAMEPAD_DPAD_UP;
        if (gp->dpad & DPAD_DOWN)                rep.buttons_0 |= XINPUT_GAMEPAD_DPAD_DOWN;
        if (gp->dpad & DPAD_LEFT)                rep.buttons_0 |= XINPUT_GAMEPAD_DPAD_LEFT;
        if (gp->dpad & DPAD_RIGHT)               rep.buttons_0 |= XINPUT_GAMEPAD_DPAD_RIGHT;
        if (gp->misc_buttons & MISC_BUTTON_START)  rep.buttons_0 |= XINPUT_GAMEPAD_START;
        if (gp->misc_buttons & (MISC_BUTTON_SELECT | MISC_BUTTON_CAPTURE)) rep.buttons_0 |= XINPUT_GAMEPAD_BACK;
        if (gp->buttons & BUTTON_THUMB_L)        rep.buttons_0 |= XINPUT_GAMEPAD_LEFT_THUMB;
        if (gp->buttons & BUTTON_THUMB_R)        rep.buttons_0 |= XINPUT_GAMEPAD_RIGHT_THUMB;

        if (gp->buttons & BUTTON_SHOULDER_L)     rep.buttons_1 |= XINPUT_GAMEPAD_LEFT_SHOULDER;
        if (gp->buttons & BUTTON_SHOULDER_R)     rep.buttons_1 |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
        if (gp->misc_buttons & MISC_BUTTON_SYSTEM) rep.buttons_1 |= XINPUT_GAMEPAD_GUIDE;
        if (gp->buttons & BUTTON_A)              rep.buttons_1 |= XINPUT_GAMEPAD_A;
        if (gp->buttons & BUTTON_B)              rep.buttons_1 |= XINPUT_GAMEPAD_B;
        if (gp->buttons & BUTTON_X)              rep.buttons_1 |= XINPUT_GAMEPAD_X;
        if (gp->buttons & BUTTON_Y)              rep.buttons_1 |= XINPUT_GAMEPAD_Y;

        if (gp->brake > 0) {
            int32_t b = (gp->brake > 1023) ? 1023 : gp->brake;
            rep.lt = (uint8_t)((b * 255) / 1023);
        } else if (gp->buttons & BUTTON_TRIGGER_L) {
            rep.lt = 255;
        }

        if (gp->throttle > 0) {
            int32_t t = (gp->throttle > 1023) ? 1023 : gp->throttle;
            rep.rt = (uint8_t)((t * 255) / 1023);
        } else if (gp->buttons & BUTTON_TRIGGER_R) {
            rep.rt = 255;
        }

        rep.lx = scale_bp32_axis_to_xinput(gp->axis_x,  false);
        rep.ly = scale_bp32_axis_to_xinput(gp->axis_y,  true);
        rep.rx = scale_bp32_axis_to_xinput(gp->axis_rx, false);
        rep.ry = scale_bp32_axis_to_xinput(gp->axis_ry, true);
    } else if (ctl->klass == UNI_CONTROLLER_CLASS_KEYBOARD) {
        const uni_keyboard_t* kb = &ctl->keyboard;
        for (int i = 0; i < UNI_KEYBOARD_PRESSED_KEYS_MAX; i++) {
            uint8_t k = kb->pressed_keys[i];
            if (k == 0) continue;
            if (k == 0x52 || k == 0x1A) rep.buttons_0 |= XINPUT_GAMEPAD_DPAD_UP;
            if (k == 0x51 || k == 0x16) rep.buttons_0 |= XINPUT_GAMEPAD_DPAD_DOWN;
            if (k == 0x50 || k == 0x04) rep.buttons_0 |= XINPUT_GAMEPAD_DPAD_LEFT;
            if (k == 0x4F || k == 0x07) rep.buttons_0 |= XINPUT_GAMEPAD_DPAD_RIGHT;
            if (k == 0x28 || k == 0x2C) rep.buttons_1 |= XINPUT_GAMEPAD_A;
            if (k == 0x29 || k == 0x05) rep.buttons_1 |= XINPUT_GAMEPAD_B;
        }
    }

    g_reports[slot] = rep;
}

static const uni_property_t* bp32_plat_get_property(uni_property_idx_t idx) {
    ARG_UNUSED(idx);
    return NULL;
}

static void bp32_plat_on_oob_event(uni_platform_oob_event_t event, void* data) {
    ARG_UNUSED(event);
    ARG_UNUSED(data);
}

//--------------------------------------------------------------------+
// API Pública del Puente Bluepad32 <-> TinyUSB XInput
//--------------------------------------------------------------------+
void bp32_xinput_bridge_init(void) {
    memset(g_slot_devices, 0, sizeof(g_slot_devices));
    for (uint8_t i = 0; i < CFG_TUD_XINPUT; i++) {
        reset_report_idle(&g_reports[i], false, PICO_BT_KIND_NONE);
    }
}

struct uni_platform* bp32_xinput_get_platform(void) {
    static struct uni_platform plat = {
        .name                   = "PicoW 4-Player XInput Hub",
        .init                   = bp32_plat_init,
        .on_init_complete       = bp32_plat_on_init_complete,
        .on_device_discovered   = bp32_plat_on_device_discovered,
        .on_device_connected    = bp32_plat_on_device_connected,
        .on_device_disconnected = bp32_plat_on_device_disconnected,
        .on_device_ready        = bp32_plat_on_device_ready,
        .on_oob_event           = bp32_plat_on_oob_event,
        .on_controller_data     = bp32_plat_on_controller_data,
        .get_property           = bp32_plat_get_property,
    };
    return &plat;
}

void bp32_xinput_get_report(uint8_t player_idx, xinput_report_t* out_report) {
    if (!out_report || player_idx >= CFG_TUD_XINPUT) {
        return;
    }
    *out_report = g_reports[player_idx];
}

uint8_t bp32_xinput_get_connected_count(void) {
    return g_connected_count;
}

void bp32_xinput_on_usb_out_packet(uint8_t player_idx, const uint8_t* buffer, uint16_t len) {
    if (!buffer || player_idx >= CFG_TUD_XINPUT || len < 3) {
        return;
    }

    uni_hid_device_t* d = g_slot_devices[player_idx];
    if (!d) return;

    // Paquete oficial de vibración XInput: [0x00, 0x08, 0x00, large_motor, small_motor, ...]
    if (buffer[0] == 0x00 && buffer[1] == 0x08 && len >= 5) {
        uint8_t strong = buffer[3];
        uint8_t weak   = buffer[4];
        if (d->report_parser.play_dual_rumble != NULL) {
            if (strong == 0 && weak == 0) {
                d->report_parser.play_dual_rumble(d, 0, 0, 0, 0);
            } else {
                d->report_parser.play_dual_rumble(d, 0, 250, weak, strong);
            }
        }
    }
    // Paquete oficial de LED de jugador XInput: [0x01, 0x03, pattern]
    else if (buffer[0] == 0x01 && buffer[1] == 0x03) {
        uint8_t pat = buffer[2];
        uint8_t led_mask = (uint8_t)(1u << player_idx);
        if (pat == 0x02 || pat == 0x06) led_mask = 0x01;
        else if (pat == 0x03 || pat == 0x07) led_mask = 0x02;
        else if (pat == 0x04 || pat == 0x08) led_mask = 0x04;
        else if (pat == 0x05 || pat == 0x09) led_mask = 0x08;

        if (d->report_parser.set_player_leds != NULL) {
            d->report_parser.set_player_leds(d, led_mask);
        }
    }
}
