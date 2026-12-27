#pragma once

#include <stdint.h>

typedef enum : uint32_t {
    USB_MODE_DFU = 0u,
    USB_MODE_RECOVERY = 1u,
} usb_mode_t;

typedef enum : uint32_t {
    USB_SPEED_NONE = 0u,
    USB_SPEED_FULL = 1u,
    USB_SPEED_HIGH = 2u,
} usb_speed_t;

typedef struct {
    bool (*on_vendor_cmd)(uint16_t cmd_id, const char *cmd, bool blind, void *ctx);
    const char *(*on_get_cmd_result)(uint16_t cmd_id, void *ctx);
    void (*on_bulk_rx_start)(void *ctx, uint32_t *out_addr, uint32_t *out_cap);
    void (*on_bulk_rx_done)(uint32_t bytes, bool err_pkt, void *ctx);
    void (*on_serial_rx)(const uint8_t *data, uint32_t len, void *ctx);
    void (*on_serial_state)(bool active, void *ctx);
    void (*on_dfu_dnload_start)(uint32_t len, bool *ok, uint8_t *err_code, void *ctx);
    void (*on_dfu_dnload_chunk)(const uint8_t *data,
                                uint32_t len,
                                bool *ok,
                                uint8_t *err_code,
                                void *ctx);
    bool (*on_dfu_eof)(void *ctx);
    uint8_t (*on_dfu_getstatus)(uint32_t *poll_ms, uint8_t *out_status, void *ctx);
    uint8_t (*on_dfu_getstate)(void *ctx);
    void (*on_dfu_reset_state)(bool abort, void *ctx);
    bool (*on_string_req)(uint8_t idx,
                          uint16_t lang_id,
                          uint16_t w_len,
                          const char **override_str,
                          void *ctx);
    void (*on_dfu_partial_abort)(const uint8_t *data,
                                 uint32_t got,
                                 uint32_t expected,
                                 void *ctx);
    void (*on_bus_reset)(void *ctx);
    void (*on_event)(const char *msg, void *ctx);
} usb_callbacks_t;

void usb_init(usb_mode_t mode,
              const char *serial_str,
              const char *nonce_str,
              const usb_callbacks_t *cb,
              void *ctx);
void usb_poll();
void usb_quiesce();
void usb_serial_write(const void *data, uint32_t len);
bool usb_serial_active();
bool usb_cable_connected();
bool usb_is_configured();
usb_speed_t usb_get_speed();
uint32_t usb_core_rev();
