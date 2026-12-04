#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <btstack_run_loop.h>
#include <pico/cyw43_arch.h>
#include <pico/stdlib.h>
#include <uni.h>

#include "tusb.h"
#include "xinput_device.h"
#include "bluepad32_xinput_bridge.h"
#include "sdkconfig.h"

static btstack_timer_source_t g_usb_poll_timer;
static btstack_timer_source_t g_usb_reconnect_timer;
static uint32_t               g_last_xinput_send_ms = 0;
static uint32_t               g_last_usb_reconnect_ms = 0;
static bool                   g_usb_reconnecting = false;

static void send_keepalive_hub_report(void) {
    if (tud_pico_hub_ready()) {
        pico_hub_report64_t report;
        bp32_xinput_get_hub_report(&report);
        tud_pico_hub_send(&report);
    }
}

static void usb_reconnect_timer_handler(btstack_timer_source_t* ts) {
    (void)ts;
    g_usb_reconnecting = false;
    tud_connect();
}

//--------------------------------------------------------------------+
// Callback USB de TinyUSB: reenvío inmediato si quedó cambio pendiente
//--------------------------------------------------------------------+
void tud_xinput_n_tx_complete_cb(uint8_t instance) {
    (void)instance;
    bp32_xinput_flush_dirty_hub();
}

//--------------------------------------------------------------------+
// Timer periódico en Core 0: atiende TinyUSB (1 ms) y trama 64B cada 4 ms (250 Hz)
//--------------------------------------------------------------------+
static void usb_poll_timer_handler(btstack_timer_source_t* ts) {
    tud_task_ext(0, false);
    bp32_xinput_flush_dirty_hub();

    uint32_t const now_ms = to_ms_since_boot(get_absolute_time());

    // Mantener refresco USB a 250 Hz (4 ms, bInterval=4) con los 4 slots atómicos
    if (now_ms - g_last_xinput_send_ms >= 4) {
        g_last_xinput_send_ms = now_ms;
        send_keepalive_hub_report();
    }

    // Recuperación USB suave (máx. 30 intentos en ~140 s) si fue conectada antes de cargar el plugin en ABadAvatar.
    // Usa tud_pico_bus_enumerated() para actuar aunque el kernel sin parchear no haya enviado SET_CONFIGURATION,
    // sin hacer nada cuando se alimenta desde un cargador de pared.
    static uint8_t usb_reconnect_attempts = 0;
    if (tud_pico_bus_enumerated() && !tud_xinput_host_active() && !tud_suspended() && !g_usb_reconnecting &&
        usb_reconnect_attempts < 30u) {
        if (now_ms >= 6000u && (now_ms - g_last_usb_reconnect_ms) >= 4500u) {
            g_last_usb_reconnect_ms = now_ms;
            usb_reconnect_attempts++;
            g_usb_reconnecting = true;
            tud_disconnect();
            btstack_run_loop_set_timer_handler(&g_usb_reconnect_timer, usb_reconnect_timer_handler);
            btstack_run_loop_set_timer(&g_usb_reconnect_timer, 150);
            btstack_run_loop_add_timer(&g_usb_reconnect_timer);
        }
    }

    btstack_run_loop_set_timer(ts, 1);
    btstack_run_loop_add_timer(ts);
}

// Callback cuando la Xbox 360 envía comando de LED de jugador o Rumble (EP OUT 0x01)
void tud_xinput_n_receive_cb(uint8_t instance, const uint8_t* buffer, uint16_t len) {
    (void)instance;
    bp32_xinput_on_usb_out_packet(buffer, len);
}

//--------------------------------------------------------------------+
// Core 0: TinyUSB 4P HID Hub + CYW43439 + BTstack + Bluepad32
//--------------------------------------------------------------------+
int main(void) {
    stdio_init_all();

    bp32_xinput_bridge_init();

    tusb_rhport_init_t dev_init = {
        .role  = TUSB_ROLE_DEVICE,
        .speed = TUSB_SPEED_AUTO
    };
    tusb_init(0, &dev_init);
    tud_task_ext(0, false);

    if (cyw43_arch_init()) {
        while (1) {
            tud_task_ext(0, false);
        }
    }

    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);

    uni_platform_set_custom(bp32_xinput_get_platform());
    uni_init(0, NULL);

    btstack_run_loop_set_timer_handler(&g_usb_poll_timer, usb_poll_timer_handler);
    btstack_run_loop_set_timer(&g_usb_poll_timer, 1);
    btstack_run_loop_add_timer(&g_usb_poll_timer);

    btstack_run_loop_execute();

    return 0;
}
