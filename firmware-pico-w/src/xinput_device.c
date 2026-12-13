#include "xinput_device.h"
#include <string.h>
#include <pico/platform.h>
#include <pico/time.h>

typedef struct {
    uint8_t itf_num;
    uint8_t ep_in;
    uint8_t ep_out;
    CFG_TUSB_MEM_ALIGN uint8_t ep_in_buf[CFG_TUD_XINPUT_EP_BUFSIZE];
    CFG_TUSB_MEM_ALIGN uint8_t ep_out_buf[32];
} pico_hub_itf_t;

CFG_TUSB_MEM_SECTION static pico_hub_itf_t _hub_itf;
static volatile bool     _hub_configured      = false;
static volatile bool     _host_polled_ep_in   = false;
static volatile bool     _xinput_host_active  = false;
static volatile bool     _usb_bus_enumerated  = false;
static volatile uint32_t _usb_last_enum_ms    = 0;
static volatile uint32_t _xinput_last_xfer_ms = 0;
static volatile bool     _in_tud_task         = false;

void __not_in_flash_func(tud_pico_service_usb_nonblocking)(void) {
    if (_in_tud_task) {
        return;
    }
    _in_tud_task = true;
    tud_task_ext(0, false);
    _in_tud_task = false;
}

bool __not_in_flash_func(tud_pico_hub_ready)(void) {
    uint8_t const rhport = 0;
    uint8_t const ep_in  = _hub_itf.ep_in;
    return tud_ready() && (ep_in != 0) && !usbd_edpt_busy(rhport, ep_in);
}

bool __not_in_flash_func(tud_pico_hub_send)(const pico_hub_report64_t* report) {
    if (!report || !tud_pico_hub_ready()) {
        return false;
    }
    uint8_t const rhport = 0;
    if (!usbd_edpt_claim(rhport, _hub_itf.ep_in)) {
        return false;
    }
    memcpy(_hub_itf.ep_in_buf, report, sizeof(pico_hub_report64_t));
    return usbd_edpt_xfer(rhport, _hub_itf.ep_in, _hub_itf.ep_in_buf, sizeof(pico_hub_report64_t));
}

bool tud_pico_hub_configured(void) {
    return _hub_configured && tud_mounted();
}

bool tud_pico_host_polled_ep_in(void) {
    return _host_polled_ep_in;
}

bool tud_xinput_host_active(void) {
    if (!_xinput_host_active) {
        return false;
    }
    uint32_t now_ms = to_ms_since_boot(get_absolute_time());
    return (uint32_t)(now_ms - _xinput_last_xfer_ms) < 8500u;
}

bool tud_pico_bus_enumerated(void) {
    return _usb_bus_enumerated;
}

uint32_t tud_pico_last_enum_ms(void) {
    return _usb_last_enum_ms;
}

void tud_pico_note_bus_enumeration(void) {
    _usb_bus_enumerated = true;
    _usb_last_enum_ms   = to_ms_since_boot(get_absolute_time());
}

uint32_t tud_xinput_last_host_activity_ms(void) {
    return _xinput_last_xfer_ms;
}

void tud_umount_cb(void) {
    _hub_configured     = false;
    _host_polled_ep_in  = false;
    _xinput_host_active = false;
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
// Callbacks del Class Driver Custom HID Hub 4P (usbd_class_driver_t)
//--------------------------------------------------------------------+
static void pico_hub_init(void) {
    tu_memclr(&_hub_itf, sizeof(_hub_itf));
    _hub_itf.itf_num     = 0xFF;
    _hub_configured      = false;
    _host_polled_ep_in   = false;
    _xinput_host_active  = false;
    _xinput_last_xfer_ms = 0;
}

static void pico_hub_reset(uint8_t rhport) {
    (void) rhport;
    pico_hub_init();
    _usb_last_enum_ms = to_ms_since_boot(get_absolute_time());
}

static uint16_t pico_hub_open(uint8_t rhport, tusb_desc_interface_t const * itf_desc, uint16_t max_len) {
    TU_VERIFY(itf_desc->bInterfaceClass    == TUSB_CLASS_HID &&
              itf_desc->bInterfaceSubClass == 0x00 &&
              itf_desc->bInterfaceProtocol == 0x00, 0);

    _hub_itf.itf_num = itf_desc->bInterfaceNumber;

    uint16_t drv_len = sizeof(tusb_desc_interface_t);
    uint8_t const * p_desc = tu_desc_next(itf_desc);

    // Saltar descriptor HID (0x21 de 9 bytes) hasta llegar a los descriptores de Endpoint
    while (tu_desc_type(p_desc) != TUSB_DESC_ENDPOINT && drv_len < max_len) {
        drv_len += tu_desc_len(p_desc);
        p_desc   = tu_desc_next(p_desc);
    }

    TU_ASSERT(usbd_open_edpt_pair(rhport, p_desc, 2, TUSB_XFER_INTERRUPT, &_hub_itf.ep_out, &_hub_itf.ep_in), 0);
    drv_len += 2 * sizeof(tusb_desc_endpoint_t);

    uint32_t now_ms      = to_ms_since_boot(get_absolute_time());
    _hub_configured      = true;
    _xinput_host_active  = true;
    _xinput_last_xfer_ms = now_ms;
    _usb_last_enum_ms    = now_ms;

    if (_hub_itf.ep_out != 0) {
        usbd_edpt_xfer(rhport, _hub_itf.ep_out, _hub_itf.ep_out_buf, sizeof(_hub_itf.ep_out_buf));
    }

    return drv_len;
}

static bool pico_hub_control_xfer_cb(uint8_t rhport, uint8_t stage, tusb_control_request_t const * request) {
    if (stage != CONTROL_STAGE_SETUP) {
        return true;
    }

    _xinput_last_xfer_ms = to_ms_since_boot(get_absolute_time());

    if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_STANDARD &&
        request->bRequest == TUSB_REQ_GET_DESCRIPTOR) {
        uint8_t const desc_type = (uint8_t)(request->wValue >> 8);
        if (desc_type == 0x22) { // HID Report Descriptor
            uint16_t desc_len = 0;
            uint8_t const* desc_ptr = tud_pico_get_hid_report_desc(&desc_len);
            return tud_control_xfer(rhport, request, (void*)(uintptr_t)desc_ptr, desc_len);
        }
        return false;
    }

    if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_CLASS) {
        switch (request->bRequest) {
            case 0x01: // HID_REQ_CONTROL_GET_REPORT
                return tud_control_xfer(rhport, request, _hub_itf.ep_in_buf, sizeof(pico_hub_report64_t));
            case 0x09: // HID_REQ_CONTROL_SET_REPORT
            case 0x0A: // HID_REQ_CONTROL_SET_IDLE
            case 0x0B: // HID_REQ_CONTROL_SET_PROTOCOL
                return tud_control_status(rhport, request);
            default:
                return false;
        }
    }

    return false;
}

static bool __not_in_flash_func(pico_hub_xfer_cb)(uint8_t rhport, uint8_t ep_addr, xfer_result_t result, uint32_t xferred_bytes) {
    if (ep_addr != _hub_itf.ep_in && ep_addr != _hub_itf.ep_out) {
        return false;
    }

    if (result == XFER_RESULT_SUCCESS) {
        _xinput_host_active  = true;
        _xinput_last_xfer_ms = to_ms_since_boot(get_absolute_time());
        if (ep_addr == _hub_itf.ep_in) {
            _host_polled_ep_in = true;
        }
    }

    if (ep_addr == _hub_itf.ep_in) {
        tud_xinput_n_tx_complete_cb(0);
    } else if (ep_addr == _hub_itf.ep_out) {
        tud_xinput_n_receive_cb(0, _hub_itf.ep_out_buf, (uint16_t)xferred_bytes);
        usbd_edpt_xfer(rhport, _hub_itf.ep_out, _hub_itf.ep_out_buf, sizeof(_hub_itf.ep_out_buf));
    }

    return true;
}

const usbd_class_driver_t tud_xinput_driver = {
#if CFG_TUSB_DEBUG >= 2
    .name             = "PICO_HUB_4P",
#endif
    .init             = pico_hub_init,
    .reset            = pico_hub_reset,
    .open             = pico_hub_open,
    .control_xfer_cb  = pico_hub_control_xfer_cb,
    .xfer_cb          = pico_hub_xfer_cb,
    .sof              = NULL
};

usbd_class_driver_t const* usbd_app_driver_get_cb(uint8_t* driver_count) {
    *driver_count = 1;
    return &tud_xinput_driver;
}
