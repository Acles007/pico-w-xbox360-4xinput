#include "bluepad32_xinput_bridge.h"

#include <string.h>
#include <btstack.h>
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
static xinput_report_t        g_reports[CFG_TUD_XINPUT];
static uni_hid_device_t*      g_slot_devices[CFG_TUD_XINPUT];
static uint8_t                g_connected_count = 0;

static btstack_timer_source_t g_led_blink_timer;
static bool                   g_led_toggle = false;

static btstack_timer_source_t g_ready_feedback_timers[CFG_TUD_XINPUT];
static volatile bool          g_report_dirty[CFG_TUD_XINPUT];
static btstack_timer_source_t g_scan_window_timer;
static bool                   g_scan_window_active = true;
static uint32_t               g_combo_hold_start_ms[CFG_TUD_XINPUT];
static bool                   g_combo_pairing_latched[CFG_TUD_XINPUT];
static uint8_t                g_last_rumble_strong[CFG_TUD_XINPUT];
static uint8_t                g_last_rumble_weak[CFG_TUD_XINPUT];
static uint32_t               g_last_rumble_ms[CFG_TUD_XINPUT];
static uint8_t                g_last_led_mask[CFG_TUD_XINPUT];

static btstack_packet_callback_registration_t g_hci_event_callback;
static hci_con_handle_t       g_pending_policy_handles[CFG_TUD_XINPUT];
static uint8_t                g_pending_policy_count = 0;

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
static void flush_pending_link_policy(void) {
    if (g_pending_policy_count == 0 || !hci_can_send_command_packet_now()) {
        return;
    }

    hci_con_handle_t handle = g_pending_policy_handles[0];
    for (uint8_t i = 1; i < g_pending_policy_count; i++) {
        g_pending_policy_handles[i - 1] = g_pending_policy_handles[i];
    }
    g_pending_policy_count--;

    if (handle != UNI_BT_CONN_HANDLE_INVALID) {
        // Desactivar Sniff Mode en el enlace ACL para evitar latencia en clones PS4/HID
        hci_send_cmd(&hci_write_link_policy_settings, handle, LM_LINK_POLICY_ENABLE_ROLE_SWITCH);
    }
}

static void enqueue_disable_sniff_policy(hci_con_handle_t handle) {
    if (handle == UNI_BT_CONN_HANDLE_INVALID) {
        return;
    }
    for (uint8_t i = 0; i < g_pending_policy_count; i++) {
        if (g_pending_policy_handles[i] == handle) {
            flush_pending_link_policy();
            return;
        }
    }
    if (g_pending_policy_count < CFG_TUD_XINPUT) {
        g_pending_policy_handles[g_pending_policy_count++] = handle;
    }
    flush_pending_link_policy();
}

static void bt_hci_event_handler(uint8_t packet_type, uint16_t channel, uint8_t* packet, uint16_t size) {
    ARG_UNUSED(channel);
    if (packet_type != HCI_EVENT_PACKET || !packet || size < 2) {
        return;
    }

    uint8_t event = hci_event_packet_get_type(packet);
    switch (event) {
        case HCI_EVENT_COMMAND_COMPLETE:
        case HCI_EVENT_COMMAND_STATUS:
            flush_pending_link_policy();
            break;

        case HCI_EVENT_LINK_KEY_NOTIFICATION: {
            if (size < 25u) break;
            if (btstack_is_null(&packet[8], 16)) break;

            bd_addr_t addr;
            hci_event_link_key_request_get_bd_addr(packet, addr);
            link_key_type_t incoming_type = (link_key_type_t)packet[24];

            link_key_t existing_key;
            link_key_type_t existing_type = INVALID_LINK_KEY;
            bool has_existing = gap_get_link_key_for_bd_addr(addr, existing_key, &existing_type);

            link_key_type_t final_type = incoming_type;
            if (final_type == CHANGED_COMBINATION_KEY) {
                final_type = has_existing ? existing_type : COMBINATION_KEY;
            }

            // Garantizar persistencia en Flash incluso si el mando clon PS4 no activó flag de bonding SSP
            if (!has_existing || memcmp(existing_key, &packet[8], 16) != 0 || existing_type != final_type) {
                gap_store_link_key_for_bd_addr(addr, &packet[8], final_type);
            }
            break;
        }

        case HCI_EVENT_CONNECTION_COMPLETE: {
            if (size < 13u) break;
            if (hci_event_connection_complete_get_status(packet) != ERROR_CODE_SUCCESS) break;
            if (hci_event_connection_complete_get_link_type(packet) != HCI_LINK_TYPE_ACL) break;

            hci_con_handle_t handle = hci_event_connection_complete_get_connection_handle(packet);
            bd_addr_t addr;
            hci_event_connection_complete_get_bd_addr(packet, addr);

            enqueue_disable_sniff_policy(handle);
            gap_sniff_mode_exit(handle);
            // Solicitar baja latencia de polling baseband (4 ms) para PS3 / PS4 / HID Classic
            gap_qos_set(handle, HCI_SERVICE_TYPE_BEST_EFFORT, 0, 0, 4000, 4000);

            // Evitar Scatternet cuando coexisten mandos (Nintendo + PS4/PS3): mantener Pico W como Master
            if (gap_get_role(handle) == HCI_ROLE_SLAVE) {
                gap_request_role(addr, HCI_ROLE_MASTER);
            }

            // Si ya existe clave guardada en Flash, iniciar cifrado de inmediato al reconectar
            link_key_t stored_key;
            link_key_type_t stored_type;
            if (gap_get_link_key_for_bd_addr(addr, stored_key, &stored_type) && !gap_authenticated(handle)) {
                gap_request_security_level(handle, LEVEL_2);
            }
            break;
        }

        case HCI_EVENT_MODE_CHANGE: {
            if (size < 8u) break;
            if (hci_event_mode_change_get_status(packet) == ERROR_CODE_SUCCESS) {
                uint8_t mode = hci_event_mode_change_get_mode(packet);
                if (mode != 0) {
                    hci_con_handle_t handle = hci_event_mode_change_get_handle(packet);
                    gap_sniff_mode_exit(handle);
                    enqueue_disable_sniff_policy(handle);
                }
            }
            break;
        }

        default:
            break;
    }
}

static void ready_feedback_timer_handler(btstack_timer_source_t* ts) {
    int slot = (int)(uintptr_t)btstack_run_loop_get_timer_context(ts);
    if (slot < 0 || slot >= CFG_TUD_XINPUT) {
        return;
    }

    uni_hid_device_t* d = g_slot_devices[slot];
    if (!d) {
        return;
    }

    // Enviar feedback visual y vibración corta tras finalizar consultas iniciales de calibración PS4
    if (d->report_parser.set_lightbar_color != NULL) {
        d->report_parser.set_lightbar_color(
            d,
            kPlayerLightbarColors[slot][0],
            kPlayerLightbarColors[slot][1],
            kPlayerLightbarColors[slot][2]
        );
    } else if (d->report_parser.set_player_leds != NULL) {
        uint8_t mask = (uint8_t)(1u << slot);
        g_last_led_mask[slot] = mask;
        d->report_parser.set_player_leds(d, mask);
    }

    if (d->report_parser.play_dual_rumble != NULL) {
        d->report_parser.play_dual_rumble(d, 40, 100, 60, 110);
    }
}

static void scan_window_timer_handler(btstack_timer_source_t* ts) {
    ARG_UNUSED(ts);
    // Detener Inquiry/BLE scan mientras hay mandos jugando: libera 100% del radio CYW43439
    // (Page Scan sigue activo para reconectar mandos ya guardados como PS3/PS4/Switch/Wii).
    if (g_connected_count > 0 && g_scan_window_active) {
        g_scan_window_active = false;
        uni_bt_stop_scanning_safe();
    }
}

static void schedule_scan_auto_stop(uint32_t timeout_ms) {
    btstack_run_loop_remove_timer(&g_scan_window_timer);
    btstack_run_loop_set_timer_handler(&g_scan_window_timer, scan_window_timer_handler);
    btstack_run_loop_set_timer(&g_scan_window_timer, timeout_ms);
    btstack_run_loop_add_timer(&g_scan_window_timer);
}

static void open_pairing_scan_window(uint32_t duration_ms) {
    g_scan_window_active = true;
    uni_bt_start_scanning_and_autoconnect_safe();
    if (duration_ms > 0) {
        schedule_scan_auto_stop(duration_ms);
    } else {
        btstack_run_loop_remove_timer(&g_scan_window_timer);
    }
}

static void bp32_plat_init(int argc, const char** argv) {
    ARG_UNUSED(argc);
    ARG_UNUSED(argv);

    uni_virtual_device_set_enabled(false);
    uni_gamepad_set_mappings_type(UNI_GAMEPAD_MAPPINGS_TYPE_XBOX);
}

static void bp32_plat_on_init_complete(void) {
    // Política Bluetooth de baja latencia: sin Sniff Mode, flush rápido (20 ms) y Pico W como Master único
    gap_set_default_link_policy_settings(LM_LINK_POLICY_ENABLE_ROLE_SWITCH);
    gap_set_allow_role_switch(false);
    gap_enable_link_watchdog(20);
    gap_set_page_scan_activity(0x0200, 0x0024);

    // Reducir ciclo de escaneo BLE (25% vs 100% por defecto) y ajustar intervalo BLE a 7.5-11.25 ms
    gap_set_scan_parameters(0, 96, 24);
    gap_set_connection_parameters(96, 24, 6, 9, 0, 300, 0, 0);

    g_hci_event_callback.callback = &bt_hci_event_handler;
    hci_add_event_handler(&g_hci_event_callback);

    // Listar claves guardadas en Flash y arrancar escaneo inicial
    g_scan_window_active = true;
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

    g_last_rumble_strong[slot] = 0;
    g_last_rumble_weak[slot]   = 0;
    g_last_rumble_ms[slot]     = 0;
    g_last_led_mask[slot]      = 0xFF;

    if (d->conn.protocol == UNI_BT_CONN_PROTOCOL_BR_EDR && d->conn.handle != UNI_BT_CONN_HANDLE_INVALID) {
        enqueue_disable_sniff_policy(d->conn.handle);
        gap_sniff_mode_exit(d->conn.handle);
        gap_qos_set(d->conn.handle, HCI_SERVICE_TYPE_BEST_EFFORT, 0, 0, 4000, 4000);
        if (gap_get_role(d->conn.handle) == HCI_ROLE_SLAVE) {
            gap_request_role(d->conn.btaddr, HCI_ROLE_MASTER);
        }
    }

    // Enviar notificación instantánea de conexión Bluetooth al host Xbox 360 / PC
    g_report_dirty[slot] = true;
    bp32_xinput_flush_dirty_slot((uint8_t)slot);

    // Diferir LED / barra de luz / vibración 180 ms para no saturar clones PS4/PS3 durante setup HID
    btstack_run_loop_remove_timer(&g_ready_feedback_timers[slot]);
    btstack_run_loop_set_timer_context(&g_ready_feedback_timers[slot], (void*)(uintptr_t)slot);
    btstack_run_loop_set_timer_handler(&g_ready_feedback_timers[slot], ready_feedback_timer_handler);
    btstack_run_loop_set_timer(&g_ready_feedback_timers[slot], 180);
    btstack_run_loop_add_timer(&g_ready_feedback_timers[slot]);

    if (g_connected_count >= CFG_TUD_XINPUT) {
        btstack_run_loop_remove_timer(&g_scan_window_timer);
        g_scan_window_active = false;
        uni_bt_stop_scanning_safe();
    } else {
        // Mantener búsqueda activa 10 s tras conectar un mando y luego silenciar Inquiry/BLE scan para cero lag
        schedule_scan_auto_stop(10000);
    }

    return UNI_ERROR_SUCCESS;
}

static void bp32_plat_on_device_disconnected(uni_hid_device_t* d) {
    if (!d) return;

    int slot = find_slot_for_device(d);
    if (slot >= 0) {
        btstack_run_loop_remove_timer(&g_ready_feedback_timers[slot]);
        g_slot_devices[slot]        = NULL;
        g_combo_hold_start_ms[slot] = 0;
        g_combo_pairing_latched[slot] = false;
        g_last_rumble_strong[slot]  = 0;
        g_last_rumble_weak[slot]    = 0;
        g_last_rumble_ms[slot]      = 0;
        g_last_led_mask[slot]       = 0xFF;
        update_connected_count();
        reset_report_idle(&g_reports[slot], false, PICO_BT_KIND_NONE);
        g_report_dirty[slot] = true;
        bp32_xinput_flush_dirty_slot((uint8_t)slot);
    }

    // Reabrir escaneo solo si no queda ningún mando jugando; si hay mandos activos, Page Scan basta para reconectar
    if (g_connected_count == 0) {
        open_pairing_scan_window(0);
    }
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

    // Atajo para abrir emparejamiento de nuevos mandos (Select/Share/Back + Start mantenidos 800 ms)
    if ((rep.buttons_0 & (XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK)) == (XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK)) {
        uint32_t now_ms = to_ms_since_boot(get_absolute_time());
        if (g_combo_hold_start_ms[slot] == 0) {
            g_combo_hold_start_ms[slot] = now_ms ? now_ms : 1;
        } else if (!g_combo_pairing_latched[slot] && (now_ms - g_combo_hold_start_ms[slot]) >= 800u) {
            g_combo_pairing_latched[slot] = true;
            if (g_connected_count < CFG_TUD_XINPUT) {
                open_pairing_scan_window(30000);
                if (d->report_parser.play_dual_rumble != NULL) {
                    d->report_parser.play_dual_rumble(d, 0, 80, 90, 90);
                }
            }
        }
    } else {
        g_combo_hold_start_ms[slot]   = 0;
        g_combo_pairing_latched[slot] = false;
    }

    if (memcmp(&g_reports[slot], &rep, sizeof(xinput_report_t)) != 0) {
        g_reports[slot]      = rep;
        g_report_dirty[slot] = true;
        // Empujar de inmediato si el endpoint USB está libre; si está ocupado se enviará al completar TX
        bp32_xinput_flush_dirty_slot((uint8_t)slot);
    }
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
    memset((void*)g_report_dirty, 0, sizeof(g_report_dirty));
    memset(g_combo_hold_start_ms, 0, sizeof(g_combo_hold_start_ms));
    memset(g_combo_pairing_latched, 0, sizeof(g_combo_pairing_latched));
    memset(g_last_rumble_strong, 0, sizeof(g_last_rumble_strong));
    memset(g_last_rumble_weak, 0, sizeof(g_last_rumble_weak));
    memset(g_last_rumble_ms, 0, sizeof(g_last_rumble_ms));
    memset(g_last_led_mask, 0xFF, sizeof(g_last_led_mask));
    g_pending_policy_count = 0;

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

void bp32_xinput_flush_dirty_slot(uint8_t player_idx) {
    if (player_idx >= CFG_TUD_XINPUT || !g_report_dirty[player_idx]) {
        return;
    }
    if (tud_xinput_n_ready(player_idx)) {
        if (tud_xinput_n_report(player_idx, &g_reports[player_idx], sizeof(xinput_report_t))) {
            g_report_dirty[player_idx] = false;
        }
    }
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
            if (strong == g_last_rumble_strong[player_idx] && weak == g_last_rumble_weak[player_idx]) {
                return;
            }
            uint32_t now_ms = to_ms_since_boot(get_absolute_time());
            if (strong == 0 && weak == 0) {
                g_last_rumble_strong[player_idx] = 0;
                g_last_rumble_weak[player_idx]   = 0;
                g_last_rumble_ms[player_idx]     = now_ms;
                d->report_parser.play_dual_rumble(d, 0, 0, 0, 0);
            } else if ((now_ms - g_last_rumble_ms[player_idx]) >= 60u) {
                g_last_rumble_strong[player_idx] = strong;
                g_last_rumble_weak[player_idx]   = weak;
                g_last_rumble_ms[player_idx]     = now_ms;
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

        if (led_mask != g_last_led_mask[player_idx]) {
            g_last_led_mask[player_idx] = led_mask;
            if (d->report_parser.set_player_leds != NULL) {
                d->report_parser.set_player_leds(d, led_mask);
            }
        }
    }
}
