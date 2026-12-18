/*
 * desktop_radio.c — the HAL's NFC, infrared and network parts for Almanac Desktop: a PC has
 * neither chip, so both report "none" (the shared beaming code, os/nfcbeam.c and
 * os/irbeam.c, then stays idle), and the device's own connections (Mail, Terminal, Weather,
 * hal_net_*) are not used by the desktop app, so they answer "no network". It replaces the board's NFC file, which became the real
 * ST25R3916B driver (FreeRTOS, Pico SDK) and no longer builds on a PC.
 */
#include "hal.h"

bool hal_nfc_present(void)
{
    return false;
}

int hal_nfc_poll(unsigned techs, hal_nfc_target_t *out)
{
    (void)techs;
    (void)out;
    return HAL_NFC_E_NOCHIP;
}

int hal_nfc_transceive(const uint8_t *tx, int tx_bits, uint8_t *rx, int rx_cap, unsigned flags,
                       int timeout_ms)
{
    (void)tx;
    (void)tx_bits;
    (void)rx;
    (void)rx_cap;
    (void)flags;
    (void)timeout_ms;
    return HAL_NFC_E_NOCHIP;
}

bool hal_nfc_listen(const hal_nfc_target_t *as, hal_nfc_responder_t fn, void *ctx)
{
    (void)as;
    (void)fn;
    (void)ctx;
    return false;
}

void hal_nfc_off(void)
{
}

void hal_nfc_set_wake(bool on)
{
    (void)on;
}

bool hal_irda_present(void)
{
    return false;
}

void hal_irda_power(bool on)
{
    (void)on;
}

bool hal_irda_send(const uint8_t *data, int len)
{
    (void)data;
    (void)len;
    return false;
}

int hal_irda_read(uint8_t *out, int cap)
{
    (void)out;
    (void)cap;
    return 0;
}

uint8_t *hal_irda_buffer(void)
{
    return NULL;
}

/* ---- Network connections: none (the desktop app syncs files; it doesn't fetch mail) ---- */

int hal_net_open(const char *host, uint16_t port, unsigned flags)
{
    (void)host;
    (void)port;
    (void)flags;
    return HAL_NET_E_NO_NET;
}

int hal_net_starttls(int h)
{
    (void)h;
    return HAL_NET_E_NO_NET;
}

int hal_net_write(int h, const void *data, int len)
{
    (void)h;
    (void)data;
    (void)len;
    return HAL_NET_E_NO_NET;
}

int hal_net_read(int h, void *buf, int cap)
{
    (void)h;
    (void)buf;
    (void)cap;
    return HAL_NET_E_NO_NET;
}

void hal_net_close(int h)
{
    (void)h;
}

/* The device's Wi-Fi sync listener (HAL 7): not on a PC, which is the other end. */
int hal_net_listen(uint16_t port)
{
    (void)port;
    return HAL_NET_E_NO_NET;
}

void hal_net_unlisten(void) {}

bool hal_net_peer(int h, char *out, int cap)
{
    (void)h;
    (void)out;
    (void)cap;
    return false;
}

void hal_net_advertise(const char *name, const char *service, uint16_t port, const char *txt)
{
    (void)name;
    (void)service;
    (void)port;
    (void)txt;
}

int hal_net_cert(int h, uint8_t hash[32], bool *trusted)
{
    (void)h;
    (void)hash;
    *trusted = false;
    return HAL_NET_E_CLOSED; /* no connections, so none has a certificate */
}
