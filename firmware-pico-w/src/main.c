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
static btstack_data_source_t  g_usb_poll_ds;
static uint32_t               g_last_xinput_send_ms = 0;
static uint32_t               g_last_usb_reconnect_ms = 0;
static bool                   g_usb_reconnecting = false;

static void flush_all_dirty_xinput_reports(void) {
    for (uint8_t player = 0; player < CFG_TUD_XINPUT; player++) {
        bp32_xinput_flush_dirty_slot(player);
    }
}

static void send_ready_xinput_reports(void) {
    for (uint8_t player = 0; player < CFG_TUD_XINPUT; player++) {
        if (tud_xinput_n_ready(player)) {
            xinput_report_t report;
            bp32_xinput_get_report(player, &report);
            tud_xinput_n_report(player, &report, sizeof(xinput_report_t));
        }
    }
}

static void usb_reconnect_timer_handler(btstack_timer_source_t* ts) {
    (void)ts;
    g_usb_reconnecting = false;
    tud_connect();
}

//--------------------------------------------------------------------+
// Callbacks USB de TinyUSB: reenvío instantáneo sin colas atrasadas
//--------------------------------------------------------------------+
void tud_xinput_n_tx_complete_cb(uint8_t instance) {
    bp32_xinput_flush_dirty_slot(instance);
}

//--------------------------------------------------------------------+
// Data source de BTstack: atiende TinyUSB en cuanto llega tráfico BT/CYW43
//--------------------------------------------------------------------+
static void usb_poll_ds_handler(btstack_data_source_t* ds, btstack_data_source_callback_type_t callback_type) {
    (void)ds;
    (void)callback_type;
    tud_task_ext(0, false);
    flush_all_dirty_xinput_reports();
}

//--------------------------------------------------------------------+
// Timer periódico en Core 0: atiende TinyUSB, cambios pendientes y keepalive suave
//--------------------------------------------------------------------+
static void usb_poll_timer_handler(btstack_timer_source_t* ts) {
    // Procesar eventos pendientes de TinyUSB (enumeración, EP0, EP OUT, TX done)
    tud_task_ext(0, false);
    flush_all_dirty_xinput_reports();

    uint32_t const now_ms = to_ms_since_boot(get_absolute_time());

    // Keepalive poco frecuente (16 ms) cuando no hubo cambios, para dejar EP IN libre ante eventos BT
    if (now_ms - g_last_xinput_send_ms >= 16) {
        g_last_xinput_send_ms = now_ms;
        send_ready_xinput_reports();
    }

    // Recuperación USB acotada (máx. 8 reintentos en los primeros ~45 s) si estaba enchufada en Retail antes de ABadAvatar
    static uint8_t usb_reconnect_attempts = 0;
    if (tud_mounted() && !tud_xinput_host_active() && !tud_suspended() && !g_usb_reconnecting &&
        usb_reconnect_attempts < 8u) {
        if (now_ms >= 8000u && (now_ms - g_last_usb_reconnect_ms) >= 5000u) {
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

// Callback cuando la Xbox 360 / PC envía Rumble o LEDs (EP OUT 0x01..0x04)
void tud_xinput_n_receive_cb(uint8_t instance, const uint8_t* buffer, uint16_t len) {
    bp32_xinput_on_usb_out_packet(instance, buffer, len);
}

//--------------------------------------------------------------------+
// Core 0: TinyUSB 4-XInput + CYW43439 + BTstack + Bluepad32
//--------------------------------------------------------------------+
int main(void) {
    stdio_init_all();

    bp32_xinput_bridge_init();

    // Inicializar pila USB Device (4 interfaces XInput compuestas)
    tusb_rhport_init_t dev_init = {
        .role  = TUSB_ROLE_DEVICE,
        .speed = TUSB_SPEED_AUTO
    };
    tusb_init(0, &dev_init);
    tud_task_ext(0, false);

    // Inicializar CYW43439 + BTstack + TLV Flash Bank
    if (cyw43_arch_init()) {
        while (1) {
            tud_task_ext(0, false);
        }
    }

    // Encender LED mientras arranca Bluepad32
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);

    // Registrar plataforma custom de 4 jugadores en Bluepad32
    uni_platform_set_custom(bp32_xinput_get_platform());

    // Inicializar Bluepad32 (Xbox, PlayStation, Nintendo y Genéricos)
    uni_init(0, NULL);

    // Registrar data source + timer USB dentro del run loop de BTstack (todo en Core 0)
    btstack_run_loop_set_data_source_handler(&g_usb_poll_ds, usb_poll_ds_handler);
    btstack_run_loop_enable_data_source_callbacks(&g_usb_poll_ds, DATA_SOURCE_CALLBACK_POLL);
    btstack_run_loop_add_data_source(&g_usb_poll_ds);

    btstack_run_loop_set_timer_handler(&g_usb_poll_timer, usb_poll_timer_handler);
    btstack_run_loop_set_timer(&g_usb_poll_timer, 1);
    btstack_run_loop_add_timer(&g_usb_poll_timer);

    // Bucle principal de BTstack (no retorna)
    btstack_run_loop_execute();

    return 0;
}
