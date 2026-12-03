#include "xinput_device.h"
#include <string.h>
#include <pico/time.h>

// Estructura de estado interno por cada interfaz XInput (Player 1 a Player 4)
typedef struct {
    uint8_t itf_num;
    uint8_t ep_in;
    uint8_t ep_out;
    CFG_TUSB_MEM_ALIGN uint8_t ep_in_buf[CFG_TUD_XINPUT_EP_BUFSIZE];
    CFG_TUSB_MEM_ALIGN uint8_t ep_out_buf[CFG_TUD_XINPUT_EP_BUFSIZE];
} xinputd_interface_t;

CFG_TUSB_MEM_SECTION static xinputd_interface_t _xinputd_itf[CFG_TUD_XINPUT];
static volatile bool     _xinput_host_active = false;
static volatile uint32_t _xinput_last_xfer_ms = 0;

//--------------------------------------------------------------------+
// Funciones auxiliares e interfaz pública
//--------------------------------------------------------------------+
static inline xinputd_interface_t* get_itf_by_ep(uint8_t ep_addr) {
    for (uint8_t i = 0; i < CFG_TUD_XINPUT; i++) {
        if (_xinputd_itf[i].ep_in == ep_addr || _xinputd_itf[i].ep_out == ep_addr) {
            return &_xinputd_itf[i];
        }
    }
    return NULL;
}

bool tud_xinput_n_ready(uint8_t instance) {
    if (instance >= CFG_TUD_XINPUT) return false;
    uint8_t const rhport = 0;
    uint8_t const ep_in = _xinputd_itf[instance].ep_in;
    return tud_ready() && (ep_in != 0) && !usbd_edpt_busy(rhport, ep_in);
}

bool tud_xinput_n_report(uint8_t instance, const void* report, uint16_t len) {
    if (instance >= CFG_TUD_XINPUT) return false;
    if (len > CFG_TUD_XINPUT_EP_BUFSIZE) return false;
    if (!tud_xinput_n_ready(instance)) return false;

    uint8_t const rhport = 0;
    xinputd_interface_t* p_itf = &_xinputd_itf[instance];

    if (!usbd_edpt_claim(rhport, p_itf->ep_in)) return false;

    memcpy(p_itf->ep_in_buf, report, len);
    return usbd_edpt_xfer(rhport, p_itf->ep_in, p_itf->ep_in_buf, len);
}

bool tud_xinput_host_active(void) {
    if (!_xinput_host_active) {
        return false;
    }
    uint32_t now_ms = to_ms_since_boot(get_absolute_time());
    return (uint32_t)(now_ms - _xinput_last_xfer_ms) < 2500u;
}

uint32_t tud_xinput_last_host_activity_ms(void) {
    return _xinput_last_xfer_ms;
}

TU_ATTR_WEAK void tud_xinput_n_tx_complete_cb(uint8_t instance) {
    (void) instance;
}

TU_ATTR_WEAK void tud_xinput_n_receive_cb(uint8_t instance, const uint8_t* buffer, uint16_t len) {
    (void) instance;
    (void) buffer;
    (void) len;
}

//--------------------------------------------------------------------+
// Callbacks del Class Driver Custom de TinyUSB (usbd_class_driver_t)
//--------------------------------------------------------------------+
static void xinputd_init(void) {
    tu_memclr(_xinputd_itf, sizeof(_xinputd_itf));
    _xinput_host_active  = false;
    _xinput_last_xfer_ms = 0;
    for (uint8_t i = 0; i < CFG_TUD_XINPUT; i++) {
        _xinputd_itf[i].itf_num = 0xFF;
    }
}

static void xinputd_reset(uint8_t rhport) {
    (void) rhport;
    xinputd_init();
}

static uint16_t xinputd_open(uint8_t rhport, tusb_desc_interface_t const * itf_desc, uint16_t max_len) {
    // Validar que sea una interfaz XInput:
    // bInterfaceClass = 0xFF, bInterfaceSubClass = 0x5D, bInterfaceProtocol = 0x01
    TU_VERIFY(itf_desc->bInterfaceClass    == 0xFF &&
              itf_desc->bInterfaceSubClass == 0x5D &&
              itf_desc->bInterfaceProtocol == 0x01, 0);

    uint8_t const instance = itf_desc->bInterfaceNumber;
    TU_VERIFY(instance < CFG_TUD_XINPUT, 0);

    xinputd_interface_t* p_itf = &_xinputd_itf[instance];
    p_itf->itf_num = instance;

    uint16_t drv_len = sizeof(tusb_desc_interface_t);
    uint8_t const * p_desc = tu_desc_next(itf_desc);

    // Saltar el descriptor específico XInput (0x21 de 17 bytes) y otros descriptores vendor
    while (tu_desc_type(p_desc) != TUSB_DESC_ENDPOINT && drv_len < max_len) {
        drv_len += tu_desc_len(p_desc);
        p_desc   = tu_desc_next(p_desc);
    }

    // Abrir el par de Endpoints (1 IN y 1 OUT) asignados a esta interfaz
    TU_ASSERT(usbd_open_edpt_pair(rhport, p_desc, 2, TUSB_XFER_INTERRUPT, &p_itf->ep_out, &p_itf->ep_in), 0);
    drv_len += 2 * sizeof(tusb_desc_endpoint_t);

    // Preparar recepción asíncrona de paquetes OUT (LED de jugador / Rumble)
    if (p_itf->ep_out != 0) {
        usbd_edpt_xfer(rhport, p_itf->ep_out, p_itf->ep_out_buf, CFG_TUD_XINPUT_EP_BUFSIZE);
    }

    return drv_len;
}

static bool xinputd_control_xfer_cb(uint8_t rhport, uint8_t stage, tusb_control_request_t const * request) {
    (void) rhport;
    (void) stage;
    (void) request;
    return true;
}

static bool xinputd_xfer_cb(uint8_t rhport, uint8_t ep_addr, xfer_result_t result, uint32_t xferred_bytes) {
    xinputd_interface_t* p_itf = get_itf_by_ep(ep_addr);
    TU_VERIFY(p_itf != NULL);

    if (result == XFER_RESULT_SUCCESS) {
        _xinput_host_active  = true;
        _xinput_last_xfer_ms = to_ms_since_boot(get_absolute_time());
    }

    if (ep_addr == p_itf->ep_in) {
        tud_xinput_n_tx_complete_cb(p_itf->itf_num);
    } else if (ep_addr == p_itf->ep_out) {
        // Notificar paquete recibido del Host (por ejemplo comandos de vibración o LED)
        tud_xinput_n_receive_cb(p_itf->itf_num, p_itf->ep_out_buf, (uint16_t) xferred_bytes);

        // Re-armar el Endpoint OUT para el siguiente paquete
        usbd_edpt_xfer(rhport, p_itf->ep_out, p_itf->ep_out_buf, CFG_TUD_XINPUT_EP_BUFSIZE);
    }

    return true;
}

const usbd_class_driver_t tud_xinput_driver = {
#if CFG_TUSB_DEBUG >= 2
    .name             = "XINPUT_4P",
#endif
    .init             = xinputd_init,
    .reset            = xinputd_reset,
    .open             = xinputd_open,
    .control_xfer_cb  = xinputd_control_xfer_cb,
    .xfer_cb          = xinputd_xfer_cb,
    .sof              = NULL
};

// Registrar el driver custom en la pila de aplicación de TinyUSB
usbd_class_driver_t const* usbd_app_driver_get_cb(uint8_t* driver_count) {
    *driver_count = 1;
    return &tud_xinput_driver;
}
