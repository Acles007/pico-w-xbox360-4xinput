#include "bluepad32_xinput_bridge.h"

#include <string.h>
#include <btstack.h>
#include <btstack_run_loop.h>
#include <hardware/gpio.h>
#include <hardware/structs/ioqspi.h>
#include <hardware/structs/sio.h>
#include <hardware/sync.h>
#include <pico/cyw43_arch.h>
#include <pico/platform.h>
#include <pico/time.h>

#include "sdkconfig.h"

#define PAIRING_WINDOW_MS           60000u  // Ventana temporal de 60 s para vincular 2.º/3.º/4.º mando
#define PAIRING_COMBO_HOLD_MS       1500u   // Mantener LB + RB + Back + Start durante 1.5 s
#define LED_BLINK_IDLE_MS           400u    // 0 mandos: parpadeo lento (emparejamiento abierto)
#define LED_BLINK_PAIRING_MS        150u    // 1..3 mandos + modo emparejamiento: parpadeo rápido
#define BOOTSEL_POLL_MS             80u     // Sondeo seguro de BOOTSEL (solo con 1..3 mandos)

#ifndef CONFIG_BLUEPAD32_PLATFORM_CUSTOM
#error "Pico W must use CONFIG_BLUEPAD32_PLATFORM_CUSTOM"
#endif

//--------------------------------------------------------------------+
// Estado de los 4 slots del Hub (todo ejecutado en Core 0)
//--------------------------------------------------------------------+
static pico_slot_state14_t    g_slot_states[CFG_TUD_XINPUT];
static bool                   g_slot_connected[CFG_TUD_XINPUT];
static uint8_t                g_assigned_xbox_user[CFG_TUD_XINPUT];
static uni_hid_device_t*      g_slot_devices[CFG_TUD_XINPUT];
static uint8_t                g_connected_count = 0;

static btstack_timer_source_t g_led_blink_timer;
static bool                   g_led_toggle = false;
static int8_t                 g_led_state  = -1;

static btstack_timer_source_t g_bootsel_timer;
static uint8_t                g_bootsel_debounce_cnt = 0;
static bool                   g_bootsel_latched      = false;

static btstack_timer_source_t g_ready_feedback_timers[CFG_TUD_XINPUT];
static volatile bool          g_hub_report_dirty = false;
static btstack_timer_source_t g_scan_window_timer;
static bool                   g_scan_window_active    = true;
static bool                   g_pairing_window_active = false;
static uint32_t               g_combo_hold_start_ms[CFG_TUD_XINPUT];
static bool                   g_combo_pairing_latched[CFG_TUD_XINPUT];
static uint8_t                g_last_rumble_strong[CFG_TUD_XINPUT];
static uint8_t                g_last_rumble_weak[CFG_TUD_XINPUT];
static uint32_t               g_last_rumble_ms[CFG_TUD_XINPUT];
static uint8_t                g_last_led_mask[CFG_TUD_XINPUT];

static btstack_packet_callback_registration_t g_hci_event_callback;
static hci_con_handle_t       g_pending_policy_handles[CFG_TUD_XINPUT];
static uint8_t                g_pending_policy_count = 0;

// Seguimiento de enlaces ACL activos para purgar Link Keys obsoletas de mandos usados en otro dispositivo
#define MAX_TRACKED_ACL_CONNS 8
typedef struct {
    bool             in_use;
    bool             incoming;
    hci_con_handle_t handle;
    bd_addr_t        addr;
} tracked_acl_conn_t;

static tracked_acl_conn_t     g_acl_conns[MAX_TRACKED_ACL_CONNS];
static uint8_t                g_local_bt_mac[6]      = {};
static volatile bool          g_local_bt_mac_valid   = false;
static uint8_t                g_mac_frame_part       = 0;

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

static inline int16_t __not_in_flash_func(scale_bp32_axis_to_xinput)(int32_t v, bool invert) {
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

static void reset_slot_idle(uint8_t slot, bool bt_connected, uint8_t bt_kind) {
    uint8_t next_seq = (uint8_t)(g_slot_states[slot].seq + 1u);
    memset(&g_slot_states[slot], 0, sizeof(pico_slot_state14_t));
    g_slot_states[slot].bt_kind = bt_kind;
    g_slot_states[slot].seq     = next_seq;
    g_slot_connected[slot]      = bt_connected;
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

static void set_status_led(bool on) {
    int8_t desired = on ? 1 : 0;
    if (g_led_state != desired) {
        g_led_state = desired;
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, desired);
    }
}

static void status_led_timer_handler(btstack_timer_source_t* ts) {
    uint32_t next_ms = LED_BLINK_IDLE_MS;

    if (g_connected_count == 0) {
        // 0 mandos: parpadeo lento (emparejamiento abierto permanente)
        g_led_toggle = !g_led_toggle;
        set_status_led(g_led_toggle);
        next_ms = LED_BLINK_IDLE_MS;
    } else if (g_connected_count < CFG_TUD_XINPUT && g_pairing_window_active) {
        // 1..3 mandos + modo emparejamiento activo: parpadeo rápido distintivo
        g_led_toggle = !g_led_toggle;
        set_status_led(g_led_toggle);
        next_ms = LED_BLINK_PAIRING_MS;
    } else {
        // 1..3 mandos en juego normal o 4 mandos conectados: LED fijo encendido
        g_led_toggle = true;
        set_status_led(true);
        next_ms = LED_BLINK_IDLE_MS;
    }

    btstack_run_loop_set_timer(ts, next_ms);
    btstack_run_loop_add_timer(ts);
}

static void refresh_status_led(void) {
    btstack_run_loop_remove_timer(&g_led_blink_timer);
    btstack_run_loop_set_timer_handler(&g_led_blink_timer, status_led_timer_handler);

    if (g_connected_count == 0) {
        g_led_toggle = !g_led_toggle;
        set_status_led(g_led_toggle);
        btstack_run_loop_set_timer(&g_led_blink_timer, LED_BLINK_IDLE_MS);
    } else if (g_connected_count < CFG_TUD_XINPUT && g_pairing_window_active) {
        g_led_toggle = false;
        set_status_led(false);
        btstack_run_loop_set_timer(&g_led_blink_timer, LED_BLINK_PAIRING_MS);
    } else {
        g_led_toggle = true;
        set_status_led(true);
        btstack_run_loop_set_timer(&g_led_blink_timer, LED_BLINK_IDLE_MS);
    }

    btstack_run_loop_add_timer(&g_led_blink_timer);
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

static void open_pairing_mode(uint32_t duration_ms);
static void close_pairing_mode(void);
static void toggle_pairing_mode(int trigger_slot);

static bool is_acl_addr_active(const bd_addr_t addr) {
    for (uint8_t i = 0; i < MAX_TRACKED_ACL_CONNS; i++) {
        if (g_acl_conns[i].in_use && bd_addr_cmp(g_acl_conns[i].addr, addr) == 0) {
            return true;
        }
    }
    for (uint8_t i = 0; i < CFG_TUD_XINPUT; i++) {
        if (g_slot_devices[i] && bd_addr_cmp(g_slot_devices[i]->conn.btaddr, addr) == 0) {
            return true;
        }
    }
    return false;
}

static void record_acl_incoming_request(const bd_addr_t addr) {
    for (uint8_t i = 0; i < MAX_TRACKED_ACL_CONNS; i++) {
        if (g_acl_conns[i].in_use && bd_addr_cmp(g_acl_conns[i].addr, addr) == 0) {
            g_acl_conns[i].incoming = true;
            return;
        }
    }
    for (uint8_t i = 0; i < MAX_TRACKED_ACL_CONNS; i++) {
        if (!g_acl_conns[i].in_use) {
            g_acl_conns[i].in_use   = true;
            g_acl_conns[i].incoming = true;
            g_acl_conns[i].handle   = UNI_BT_CONN_HANDLE_INVALID;
            bd_addr_copy(g_acl_conns[i].addr, addr);
            return;
        }
    }
}

static bool record_acl_connected(hci_con_handle_t handle, const bd_addr_t addr) {
    for (uint8_t i = 0; i < MAX_TRACKED_ACL_CONNS; i++) {
        if (g_acl_conns[i].in_use && bd_addr_cmp(g_acl_conns[i].addr, addr) == 0) {
            g_acl_conns[i].handle = handle;
            return g_acl_conns[i].incoming;
        }
    }
    for (uint8_t i = 0; i < MAX_TRACKED_ACL_CONNS; i++) {
        if (!g_acl_conns[i].in_use) {
            g_acl_conns[i].in_use   = true;
            g_acl_conns[i].incoming = false;
            g_acl_conns[i].handle   = handle;
            bd_addr_copy(g_acl_conns[i].addr, addr);
            return false;
        }
    }
    return false;
}

static bool lookup_acl_addr_by_handle(hci_con_handle_t handle, bd_addr_t out_addr) {
    for (uint8_t i = 0; i < MAX_TRACKED_ACL_CONNS; i++) {
        if (g_acl_conns[i].in_use && g_acl_conns[i].handle == handle) {
            bd_addr_copy(out_addr, g_acl_conns[i].addr);
            return true;
        }
    }
    return false;
}

static void remove_acl_by_handle(hci_con_handle_t handle) {
    for (uint8_t i = 0; i < MAX_TRACKED_ACL_CONNS; i++) {
        if (g_acl_conns[i].in_use && g_acl_conns[i].handle == handle) {
            g_acl_conns[i].in_use   = false;
            g_acl_conns[i].incoming = false;
            g_acl_conns[i].handle   = UNI_BT_CONN_HANDLE_INVALID;
        }
    }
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
            if (!g_local_bt_mac_valid) {
                bd_addr_t local_addr;
                gap_local_bd_addr(local_addr);
                if (!btstack_is_null(local_addr, 6)) {
                    memcpy(g_local_bt_mac, local_addr, 6);
                    g_local_bt_mac_valid = true;
                    g_hub_report_dirty   = true;
                }
            }
            break;

        case HCI_EVENT_CONNECTION_REQUEST: {
            if (size < 12u) break;
            if (hci_event_connection_request_get_link_type(packet) == HCI_LINK_TYPE_ACL) {
                bd_addr_t addr;
                hci_event_connection_request_get_bd_addr(packet, addr);
                record_acl_incoming_request(addr);
            }
            break;
        }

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
            if (hci_event_connection_complete_get_link_type(packet) != HCI_LINK_TYPE_ACL) break;

            bd_addr_t addr;
            hci_event_connection_complete_get_bd_addr(packet, addr);
            if (hci_event_connection_complete_get_status(packet) != ERROR_CODE_SUCCESS) {
                for (uint8_t i = 0; i < MAX_TRACKED_ACL_CONNS; i++) {
                    if (g_acl_conns[i].in_use && bd_addr_cmp(g_acl_conns[i].addr, addr) == 0) {
                        g_acl_conns[i].in_use = false;
                    }
                }
                break;
            }

            hci_con_handle_t handle = hci_event_connection_complete_get_connection_handle(packet);
            (void)record_acl_connected(handle, addr);

            // Comportamiento original (v1.2.0): cifrado anticipado si ya hay Link Key guardada.
            link_key_t stored_key;
            link_key_type_t stored_type;
            if (gap_get_link_key_for_bd_addr(addr, stored_key, &stored_type) && !gap_authenticated(handle)) {
                gap_request_security_level(handle, LEVEL_2);
            }
            break;
        }

        case HCI_EVENT_AUTHENTICATION_COMPLETE_EVENT: {
            if (size < 5u) break;
            // Borrar la clave SOLO si el mando la rechazó explícitamente (PIN_OR_KEY_MISSING): vínculo caduco
            // (mando usado en otro dispositivo). Cualquier otro fallo transitorio conserva la clave.
            if (hci_event_authentication_complete_get_status(packet) == ERROR_CODE_PIN_OR_KEY_MISSING) {
                hci_con_handle_t handle = hci_event_authentication_complete_get_connection_handle(packet);
                bd_addr_t addr;
                if (lookup_acl_addr_by_handle(handle, addr)) {
                    gap_drop_link_key_for_bd_addr(addr);
                }
            }
            break;
        }

        case HCI_EVENT_DISCONNECTION_COMPLETE: {
            if (size < 5u) break;
            if (hci_event_disconnection_complete_get_status(packet) == ERROR_CODE_SUCCESS) {
                remove_acl_by_handle(hci_event_disconnection_complete_get_connection_handle(packet));
            }
            break;
        }

        case HCI_EVENT_MODE_CHANGE: {
            if (size < 8u) break;
            if (hci_event_mode_change_get_status(packet) == ERROR_CODE_SUCCESS) {
                uint8_t mode = hci_event_mode_change_get_mode(packet);
                if (mode != 0) {
                    hci_con_handle_t handle = hci_event_mode_change_get_handle(packet);
                    // Solo forzar salida de Sniff en mandos PlayStation (PS3/PS4) para no desestabilizar clones Switch/Nintendo
                    for (uint8_t i = 0; i < CFG_TUD_XINPUT; i++) {
                        if (g_slot_devices[i] &&
                            g_slot_devices[i]->conn.handle == handle &&
                            classify_bt_controller(g_slot_devices[i]) == PICO_BT_KIND_PLAYSTATION) {
                            gap_sniff_mode_exit(handle);
                            enqueue_disable_sniff_policy(handle);
                            break;
                        }
                    }
                }
            }
            break;
        }

        default:
            break;
    }
}

static void apply_player_indicator_to_device(int slot, uint8_t xbox_user) {
    if (slot < 0 || slot >= CFG_TUD_XINPUT || xbox_user >= CFG_TUD_XINPUT) {
        return;
    }
    uni_hid_device_t* d = g_slot_devices[slot];
    if (!d) {
        return;
    }

    if (d->report_parser.set_lightbar_color != NULL) {
        d->report_parser.set_lightbar_color(
            d,
            kPlayerLightbarColors[xbox_user][0],
            kPlayerLightbarColors[xbox_user][1],
            kPlayerLightbarColors[xbox_user][2]
        );
    }
    if (d->report_parser.set_player_leds != NULL) {
        uint8_t mask = (uint8_t)(1u << xbox_user);
        if (mask != g_last_led_mask[slot]) {
            g_last_led_mask[slot] = mask;
            d->report_parser.set_player_leds(d, mask);
        }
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

    uint8_t xbox_user = (g_assigned_xbox_user[slot] < CFG_TUD_XINPUT)
                            ? g_assigned_xbox_user[slot]
                            : (uint8_t)slot;
    apply_player_indicator_to_device(slot, xbox_user);

    if (d->report_parser.play_dual_rumble != NULL) {
        d->report_parser.play_dual_rumble(d, 40, 100, 60, 110);
    }
}

static void scan_window_timer_handler(btstack_timer_source_t* ts) {
    ARG_UNUSED(ts);
    // Expiró la ventana temporal de emparejamiento (60 s): cerrar Inquiry/BLE scan
    // para devolver 100% del radio CYW43439 a cero latencia (Page Scan sigue activo).
    if (g_connected_count > 0) {
        close_pairing_mode();
    }
}

static void schedule_scan_auto_stop(uint32_t timeout_ms) {
    btstack_run_loop_remove_timer(&g_scan_window_timer);
    btstack_run_loop_set_timer_handler(&g_scan_window_timer, scan_window_timer_handler);
    btstack_run_loop_set_timer(&g_scan_window_timer, timeout_ms);
    btstack_run_loop_add_timer(&g_scan_window_timer);
}

static void open_pairing_mode(uint32_t duration_ms) {
    if (g_connected_count >= CFG_TUD_XINPUT) {
        return;
    }

    g_scan_window_active    = true;
    g_pairing_window_active = (g_connected_count > 0);
    uni_bt_start_scanning_and_autoconnect_safe();

    if (g_connected_count > 0 && duration_ms > 0) {
        schedule_scan_auto_stop(duration_ms);
    } else {
        btstack_run_loop_remove_timer(&g_scan_window_timer);
    }

    refresh_status_led();
}

static void close_pairing_mode(void) {
    btstack_run_loop_remove_timer(&g_scan_window_timer);
    g_pairing_window_active = false;

    if (g_connected_count > 0) {
        g_scan_window_active = false;
        uni_bt_stop_scanning_safe();
    }

    refresh_status_led();
}

static void toggle_pairing_mode(int trigger_slot) {
    if (g_connected_count == 0 || g_connected_count >= CFG_TUD_XINPUT) {
        return;
    }

    uni_hid_device_t* d = (trigger_slot >= 0 && trigger_slot < CFG_TUD_XINPUT)
                              ? g_slot_devices[trigger_slot]
                              : NULL;

    if (g_pairing_window_active) {
        close_pairing_mode();
        if (d && d->report_parser.play_dual_rumble != NULL) {
            d->report_parser.play_dual_rumble(d, 0, 60, 70, 0);
        }
    } else {
        open_pairing_mode(PAIRING_WINDOW_MS);
        if (d && d->report_parser.play_dual_rumble != NULL) {
            d->report_parser.play_dual_rumble(d, 0, 140, 110, 110);
        }
    }
}

// Lectura segura del botón físico BOOTSEL en RP2040/Pico W (Core 0 único, sin Core 1):
// Reside 100% en SRAM sin llamadas a Flash y deshabilita IRQs solo ~10 us.
static bool __no_inline_not_in_flash_func(read_bootsel_button)(void) {
    const uint CS_PIN_INDEX = 1;
    uint32_t flags = save_and_disable_interrupts();

    hw_write_masked(&ioqspi_hw->io[CS_PIN_INDEX].ctrl,
                    GPIO_OVERRIDE_LOW << IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_LSB,
                    IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_BITS);

    for (volatile int i = 0; i < 400; ++i) {
        __asm volatile("nop");
    }

    bool pressed = !(sio_hw->gpio_hi_in & (1u << CS_PIN_INDEX));

    hw_write_masked(&ioqspi_hw->io[CS_PIN_INDEX].ctrl,
                    GPIO_OVERRIDE_NORMAL << IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_LSB,
                    IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_BITS);

    restore_interrupts(flags);
    return pressed;
}

static void bootsel_poll_timer_handler(btstack_timer_source_t* ts) {
    // Sondear BOOTSEL únicamente cuando hay 1..3 mandos conectados (slots libres disponibles)
    if (g_connected_count > 0 && g_connected_count < CFG_TUD_XINPUT) {
        if (read_bootsel_button()) {
            if (!g_bootsel_latched) {
                if (++g_bootsel_debounce_cnt >= 2u) {
                    g_bootsel_latched = true;
                    toggle_pairing_mode(-1);
                }
            }
        } else {
            g_bootsel_debounce_cnt = 0;
            g_bootsel_latched      = false;
        }
    } else {
        g_bootsel_debounce_cnt = 0;
        g_bootsel_latched      = false;
    }

    btstack_run_loop_set_timer(ts, BOOTSEL_POLL_MS);
    btstack_run_loop_add_timer(ts);
}

static void bp32_plat_init(int argc, const char** argv) {
    ARG_UNUSED(argc);
    ARG_UNUSED(argv);

    uni_virtual_device_set_enabled(false);
    uni_gamepad_set_mappings_type(UNI_GAMEPAD_MAPPINGS_TYPE_XBOX);
}

static void bp32_plat_on_init_complete(void) {
    // Mantener políticas GAP/BLE nativas de Bluepad32 (sin acaparar antena 2.4 GHz en CYW43439 durante emparejamiento).
    bd_addr_t local_addr;
    gap_local_bd_addr(local_addr);
    if (!btstack_is_null(local_addr, 6)) {
        memcpy(g_local_bt_mac, local_addr, 6);
        g_local_bt_mac_valid = true;
        g_hub_report_dirty   = true;
    }

    g_hci_event_callback.callback = &bt_hci_event_handler;
    hci_add_event_handler(&g_hci_event_callback);

    // Listar claves guardadas en Flash y arrancar escaneo inicial (0 mandos = emparejamiento abierto)
    g_scan_window_active    = true;
    g_pairing_window_active = false;
    uni_bt_list_keys_unsafe();
    uni_bt_start_scanning_and_autoconnect_unsafe();

    refresh_status_led();

    btstack_run_loop_set_timer_handler(&g_bootsel_timer, bootsel_poll_timer_handler);
    btstack_run_loop_set_timer(&g_bootsel_timer, BOOTSEL_POLL_MS);
    btstack_run_loop_add_timer(&g_bootsel_timer);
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
    g_assigned_xbox_user[slot] = (uint8_t)slot;
    reset_slot_idle((uint8_t)slot, true, kind);

    g_last_rumble_strong[slot] = 0;
    g_last_rumble_weak[slot]   = 0;
    g_last_rumble_ms[slot]     = 0;
    g_last_led_mask[slot]      = 0xFF;

    // Desactivar Sniff Mode únicamente en mandos PlayStation (PS3/PS4) ya listos;
    // no tocar Nintendo/Switch ni Xbox/Genéricos para evitar bloqueos o retrasos de 2 s en clones Switch
    if (kind == PICO_BT_KIND_PLAYSTATION &&
        d->conn.protocol == UNI_BT_CONN_PROTOCOL_BR_EDR &&
        d->conn.handle != UNI_BT_CONN_HANDLE_INVALID) {
        enqueue_disable_sniff_policy(d->conn.handle);
        gap_sniff_mode_exit(d->conn.handle);
    }

    // Enviar notificación instantánea de conexión Bluetooth al host Xbox 360 / PC
    g_hub_report_dirty = true;
    bp32_xinput_flush_dirty_hub();

    // Diferir LED / barra de luz / vibración (350 ms en PS3 para completar enable report 0xF4, 180 ms en el resto)
    uint32_t ready_delay_ms = (d->controller_type == CONTROLLER_TYPE_PS3Controller) ? 350u : 180u;
    btstack_run_loop_remove_timer(&g_ready_feedback_timers[slot]);
    btstack_run_loop_set_timer_context(&g_ready_feedback_timers[slot], (void*)(uintptr_t)slot);
    btstack_run_loop_set_timer_handler(&g_ready_feedback_timers[slot], ready_feedback_timer_handler);
    btstack_run_loop_set_timer(&g_ready_feedback_timers[slot], ready_delay_ms);
    btstack_run_loop_add_timer(&g_ready_feedback_timers[slot]);

    // Al conectarse cualquier mando, cerrar Inquiry/BLE scan de inmediato para dedicar 100% del radio
    // CYW43439 a cero latencia (Page Scan sigue activo para mandos ya vinculados; nuevos mandos se
    // vinculan abriendo la ventana de 60 s con BOOTSEL o LB+RB+Back+Start durante 1.5 s).
    close_pairing_mode();

    return UNI_ERROR_SUCCESS;
}

static void bp32_plat_on_device_disconnected(uni_hid_device_t* d) {
    if (!d) return;

    int slot = find_slot_for_device(d);
    if (slot >= 0) {
        btstack_run_loop_remove_timer(&g_ready_feedback_timers[slot]);
        g_slot_devices[slot]          = NULL;
        g_assigned_xbox_user[slot]    = 0xFF;
        g_combo_hold_start_ms[slot]   = 0;
        g_combo_pairing_latched[slot] = false;
        g_last_rumble_strong[slot]    = 0;
        g_last_rumble_weak[slot]      = 0;
        g_last_rumble_ms[slot]        = 0;
        g_last_led_mask[slot]         = 0xFF;
        update_connected_count();
        reset_slot_idle((uint8_t)slot, false, PICO_BT_KIND_NONE);
        g_hub_report_dirty = true;
        bp32_xinput_flush_dirty_hub();
    }

    // Con 0 mandos: reabrir emparejamiento permanente (parpadeo lento).
    // Con 1..3 mandos: conservar modo actual sin inyectar Inquiry Scan durante partida.
    if (g_connected_count == 0) {
        open_pairing_mode(0);
    } else {
        refresh_status_led();
    }
}

static void __not_in_flash_func(bp32_plat_on_controller_data)(uni_hid_device_t* d, uni_controller_t* ctl) {
    if (!d || !ctl || uni_hid_device_is_virtual_device(d)) {
        return;
    }

    int slot = find_slot_for_device(d);
    if (slot < 0) {
        slot = allocate_slot_for_device(d);
        if (slot < 0) return;
        update_connected_count();
    }

    pico_slot_state14_t rep;
    memset(&rep, 0, sizeof(rep));
    rep.bt_kind = classify_bt_controller(d);
    rep.seq     = g_slot_states[slot].seq;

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

    // Atajo para activar/desactivar Modo Emparejamiento (60 s) con 1..3 mandos conectados:
    // mantener LB + RB + Back + Start (L1 + R1 + Select/Share + Start) durante 1.5 s.
    if (((rep.buttons_0 & (XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK)) ==
         (XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK)) &&
        ((rep.buttons_1 & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)) ==
         (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER))) {
        uint32_t now_ms = to_ms_since_boot(get_absolute_time());
        if (g_combo_hold_start_ms[slot] == 0) {
            g_combo_hold_start_ms[slot] = now_ms ? now_ms : 1;
        } else if (!g_combo_pairing_latched[slot] && (now_ms - g_combo_hold_start_ms[slot]) >= PAIRING_COMBO_HOLD_MS) {
            g_combo_pairing_latched[slot] = true;
            if (g_connected_count > 0 && g_connected_count < CFG_TUD_XINPUT) {
                toggle_pairing_mode(slot);
            }
        }
    } else {
        g_combo_hold_start_ms[slot]   = 0;
        g_combo_pairing_latched[slot] = false;
    }

    g_slot_connected[slot] = true;
    // Comparar los primeros 13 bytes (botones, gatillos, sticks y tipo BT, excluyendo seq)
    if (memcmp(&g_slot_states[slot], &rep, 13) != 0) {
        rep.seq = (uint8_t)(g_slot_states[slot].seq + 1u);
        g_slot_states[slot] = rep;
        g_hub_report_dirty  = true;
        // Empujar trama atómica de 64B de inmediato si el endpoint USB está libre (sin reentrancia en tud_task)
        bp32_xinput_flush_dirty_hub();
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
// API Pública del Puente Bluepad32 <-> TinyUSB Hub 4P (64 bytes)
//--------------------------------------------------------------------+
void bp32_xinput_bridge_init(void) {
    memset(g_slot_devices, 0, sizeof(g_slot_devices));
    memset(g_slot_states, 0, sizeof(g_slot_states));
    memset(g_slot_connected, 0, sizeof(g_slot_connected));
    memset(g_assigned_xbox_user, 0xFF, sizeof(g_assigned_xbox_user));
    memset(g_combo_hold_start_ms, 0, sizeof(g_combo_hold_start_ms));
    memset(g_combo_pairing_latched, 0, sizeof(g_combo_pairing_latched));
    memset(g_last_rumble_strong, 0, sizeof(g_last_rumble_strong));
    memset(g_last_rumble_weak, 0, sizeof(g_last_rumble_weak));
    memset(g_last_rumble_ms, 0, sizeof(g_last_rumble_ms));
    memset(g_last_led_mask, 0xFF, sizeof(g_last_led_mask));
    memset(g_acl_conns, 0, sizeof(g_acl_conns));
    memset(g_local_bt_mac, 0, sizeof(g_local_bt_mac));
    g_local_bt_mac_valid    = false;
    g_mac_frame_part        = 0;
    g_hub_report_dirty      = false;
    g_pending_policy_count  = 0;
    g_led_state             = -1;
    g_pairing_window_active = false;
    g_bootsel_debounce_cnt  = 0;
    g_bootsel_latched       = false;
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

void __not_in_flash_func(bp32_xinput_get_hub_report)(pico_hub_report64_t* out_report) {
    if (!out_report) {
        return;
    }
    memset(out_report, 0, sizeof(pico_hub_report64_t));
    out_report->magic0 = PICO_HUB_MAGIC0;
    out_report->magic1 = PICO_HUB_MAGIC1;

    uint8_t mask = 0;
    for (uint8_t i = 0; i < CFG_TUD_XINPUT; i++) {
        if (g_slot_connected[i] && g_slot_devices[i] != NULL) {
            mask |= (uint8_t)(1u << i);
        }
        out_report->slots[i] = g_slot_states[i];
    }
    out_report->connected_mask = mask;

    // Transmitir la dirección MAC Bluetooth local en mitades alternadas (reserved_hdr + reserved_tail[0..3])
    // para que el plugin de Xbox 360 pueda emparejar mandos PS3 / clones PS3 por cable USB automáticamente.
    if (g_local_bt_mac_valid) {
        uint8_t part = (uint8_t)(g_mac_frame_part & 1u);
        g_mac_frame_part ^= 1u;
        out_report->reserved_hdr = (uint8_t)(0x80u | part);
        if (part == 0u) {
            out_report->reserved_tail[0] = g_local_bt_mac[0];
            out_report->reserved_tail[1] = g_local_bt_mac[1];
            out_report->reserved_tail[2] = g_local_bt_mac[2];
        } else {
            out_report->reserved_tail[0] = g_local_bt_mac[3];
            out_report->reserved_tail[1] = g_local_bt_mac[4];
            out_report->reserved_tail[2] = g_local_bt_mac[5];
        }
        out_report->reserved_tail[3] = (uint8_t)(g_local_bt_mac[0] ^ g_local_bt_mac[1] ^ g_local_bt_mac[2] ^
                                                 g_local_bt_mac[3] ^ g_local_bt_mac[4] ^ g_local_bt_mac[5]);
    }
}

void __not_in_flash_func(bp32_xinput_flush_dirty_hub)(void) {
    if (!g_hub_report_dirty || !tud_pico_hub_ready()) {
        return;
    }
    pico_hub_report64_t report;
    bp32_xinput_get_hub_report(&report);
    if (tud_pico_hub_send(&report)) {
        g_hub_report_dirty = false;
    }
}

bool __not_in_flash_func(bp32_xinput_is_dirty)(void) {
    return g_hub_report_dirty;
}

uint8_t bp32_xinput_get_connected_count(void) {
    return g_connected_count;
}

bool bp32_xinput_get_local_bdaddr(uint8_t out_mac[6]) {
    if (!out_mac || !g_local_bt_mac_valid) {
        return false;
    }
    memcpy(out_mac, g_local_bt_mac, 6);
    return true;
}

void bp32_xinput_on_usb_out_packet(const uint8_t* buffer, uint16_t len) {
    if (!buffer || len < sizeof(pico_hub_out_cmd8_t)) {
        return;
    }

    const pico_hub_out_cmd8_t* cmd = (const pico_hub_out_cmd8_t*)buffer;
    if (cmd->magic0 != PICO_HUB_MAGIC0 || cmd->magic1 != PICO_HUB_OUT_MAGIC1) {
        return;
    }

    uint8_t slot = cmd->slot_idx;
    if (slot >= CFG_TUD_XINPUT) {
        return;
    }

    uni_hid_device_t* d = g_slot_devices[slot];
    if (!d) {
        return;
    }

    if (cmd->cmd_type == PICO_HUB_OUT_CMD_LED) {
        uint8_t xbox_user = cmd->arg0;
        if (xbox_user < CFG_TUD_XINPUT) {
            g_assigned_xbox_user[slot] = xbox_user;
            apply_player_indicator_to_device((int)slot, xbox_user);
        }
    } else if (cmd->cmd_type == PICO_HUB_OUT_CMD_RUMBLE) {
        uint8_t strong = cmd->arg0;
        uint8_t weak   = cmd->arg1;
        if (d->report_parser.play_dual_rumble != NULL) {
            if (strong == g_last_rumble_strong[slot] && weak == g_last_rumble_weak[slot]) {
                return;
            }
            uint32_t now_ms = to_ms_since_boot(get_absolute_time());
            if (strong == 0 && weak == 0) {
                g_last_rumble_strong[slot] = 0;
                g_last_rumble_weak[slot]   = 0;
                g_last_rumble_ms[slot]     = now_ms;
                d->report_parser.play_dual_rumble(d, 0, 0, 0, 0);
            } else if ((now_ms - g_last_rumble_ms[slot]) >= 32u) {
                g_last_rumble_strong[slot] = strong;
                g_last_rumble_weak[slot]   = weak;
                g_last_rumble_ms[slot]     = now_ms;
                d->report_parser.play_dual_rumble(d, 0, 250, weak, strong);
            }
        }
    }
}
