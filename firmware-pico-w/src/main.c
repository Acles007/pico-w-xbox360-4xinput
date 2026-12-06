#include <stdlib.h>
#include <string.h>

#include <btstack_run_loop.h>
#include <hardware/sync.h>
#include <pico/async_context.h>
#include <pico/cyw43_arch.h>
#include <pico/platform.h>
#include <pico/stdlib.h>
#include <uni.h>

#include "tusb.h"
#include "xinput_device.h"
#include "bluepad32_xinput_bridge.h"
#include "sdkconfig.h"

static btstack_timer_source_t g_usb_poll_timer;
static btstack_timer_source_t g_usb_reconnect_timer;
static uint32_t               g_last_xinput_send_ms   = 0;
static uint32_t               g_last_usb_reconnect_ms = 0;
static bool                   g_usb_reconnecting      = false;

static void __not_in_flash_func(send_keepalive_hub_report)(void) {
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

static void trigger_clean_usb_replug(uint32_t disconnect_ms, uint32_t now_ms) {
    g_last_usb_reconnect_ms = now_ms;
    g_usb_reconnecting      = true;
    tud_disconnect();
    btstack_run_loop_remove_timer(&g_usb_reconnect_timer);
    btstack_run_loop_set_timer_handler(&g_usb_reconnect_timer, usb_reconnect_timer_handler);
    btstack_run_loop_set_timer(&g_usb_reconnect_timer, disconnect_ms);
    btstack_run_loop_add_timer(&g_usb_reconnect_timer);
}

//--------------------------------------------------------------------+
// Callback USB de TinyUSB: reenvío inmediato si quedó cambio pendiente
//--------------------------------------------------------------------+
void __not_in_flash_func(tud_xinput_n_tx_complete_cb)(uint8_t instance) {
    (void)instance;
    bp32_xinput_flush_dirty_hub();
}

//--------------------------------------------------------------------+
// Timer de mantenimiento (keepalive 500 Hz + Watchdog USB compatible con xbGuard)
//--------------------------------------------------------------------+
static void usb_poll_timer_handler(btstack_timer_source_t* ts) {
    tud_pico_service_usb_nonblocking();
    bp32_xinput_flush_dirty_hub();

    uint32_t const now_ms = to_ms_since_boot(get_absolute_time());

    // Mantener refresco continuo de estado a 500 Hz (2 ms) cuando no hay cambios intermedios;
    // los cambios reales se empujan al instante en < 1 ms (1000 Hz pico).
    if (now_ms - g_last_xinput_send_ms >= 2u) {
        g_last_xinput_send_ms = now_ms;
        send_keepalive_hub_report();
    }

    // Máquina de recuperación USB inmune a pausas de red/XOSC/reinicios suaves de xbGuard:
    // 1) Nunca interrumpe una enumeración activa (espera >= 3500 ms tras el último descriptor/reset).
    // 2) Mientras está configurado (SET_CONFIGURATION recibido), tolera pausas largas de xbGuard (hasta 9 s)
    //    sin autodesconectarse prematuramente.
    // 3) Usa pulsos de desconexión de 650..750 ms para que el Root Hub OHCI de Xbox 360 detecte siempre
    //    un desenchufado/enchufado limpio equivalente al físico, sin límite fijo de 30 intentos.
    static uint16_t unconfigured_retries = 0;

    if (tud_pico_hub_configured()) {
        unconfigured_retries = 0;

        // Watchdog de último recurso: si el host lleva > 9 s sin leer EP IN (pipe OHCI detenido sin reset),
        // simular reconexión física limpia de 750 ms.
        if (!tud_suspended() && !g_usb_reconnecting) {
            uint32_t last_xfer = tud_xinput_last_host_activity_ms();
            if (last_xfer != 0 &&
                (now_ms - last_xfer) >= 9000u &&
                (now_ms - g_last_usb_reconnect_ms) >= 15000u) {
                trigger_clean_usb_replug(750u, now_ms);
            }
        }
    } else if (tud_pico_bus_enumerated() && !tud_suspended() && !g_usb_reconnecting) {
        uint32_t cooldown_ms = (unconfigured_retries < 25u) ? 4500u : 8000u;
        if (now_ms >= 5000u &&
            (now_ms - tud_pico_last_enum_ms()) >= 3500u &&
            (now_ms - g_last_usb_reconnect_ms) >= cooldown_ms) {
            if (unconfigured_retries < 0xFFFEu) {
                unconfigured_retries++;
            }
            trigger_clean_usb_replug(650u, now_ms);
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
// Core 0: Bucle reactivo por interrupción (__wfe) < 1 us + TinyUSB 1000 Hz + BTstack
//--------------------------------------------------------------------+
int main(void) {
    bp32_xinput_bridge_init();

    tusb_rhport_init_t dev_init = {
        .role  = TUSB_ROLE_DEVICE,
        .speed = TUSB_SPEED_AUTO
    };
    tusb_init(0, &dev_init);
    tud_pico_service_usb_nonblocking();

    if (cyw43_arch_init()) {
        while (1) {
            tud_pico_service_usb_nonblocking();
        }
    }

    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);

    uni_platform_set_custom(bp32_xinput_get_platform());
    uni_init(0, NULL);

    btstack_run_loop_set_timer_handler(&g_usb_poll_timer, usb_poll_timer_handler);
    btstack_run_loop_set_timer(&g_usb_poll_timer, 1);
    btstack_run_loop_add_timer(&g_usb_poll_timer);

    // Despachar eventos USB al instante tras cada IRQ de hardware (__wfe despierta en < 1 us)
    // bajo el candado async_context de Core 0 para sincronización 100% libre de carreras con BTstack.
    async_context_t* ctx = cyw43_arch_async_context();
    while (true) {
        if (tud_task_event_ready() || (bp32_xinput_is_dirty() && tud_pico_hub_ready())) {
            async_context_acquire_lock_blocking(ctx);
            tud_pico_service_usb_nonblocking();
            bp32_xinput_flush_dirty_hub();
            async_context_release_lock(ctx);
        }
        __wfe();
    }

    return 0;
}
