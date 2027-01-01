/*
 * Packets on the USB link between the Jog3K (jog3k_host build) and the S3 bridge.
 *
 * Jog3K_Firmware and Modulus-Firmware each have a copy of this file. Keep them the same, and raise
 * USB_PACKET_VERSION when the two ends no longer understand each other.
 *
 *   start 0xF5, type, number, length, data, CRC-16 (high byte first, over everything but the start)
 *
 * The Jog3K sends a Realtime or Line packet again, with the same number, until the number comes back
 * in a Text packet. Text packets are not confirmed.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static const uint8_t  USB_PACKET_VERSION = 1;
static const uint8_t  USB_PACKET_START = 0xF5;
static const size_t   USB_PACKET_MAX_DATA = 64;
static const size_t   USB_PACKET_OVERHEAD = 6;
static const size_t   USB_PACKET_MAX_SIZE = USB_PACKET_MAX_DATA + USB_PACKET_OVERHEAD;
static const uint32_t USB_PACKET_INCOMPLETE_MS = 10;

enum UsbPacketType : uint8_t {
    USB_PACKET_HELLO = 'H',     /* Jog3K: start a session. Data: version */
    USB_PACKET_REALTIME = 'R',  /* Jog3K: realtime characters */
    USB_PACKET_LINE = 'L',      /* Jog3K: one line with its newline */
    USB_PACKET_WELCOME = 'W',   /* Bridge: answer to Hello. Data: version */
    USB_PACKET_TEXT = 'T'       /* Bridge: last Realtime number, last Line number, output of grblHAL */
};

struct UsbPacket {
    uint8_t type;
    uint8_t number;             /* 1 to 255. 0 is "none yet", and is used by Hello and Welcome */
    uint8_t len;
    uint8_t data[USB_PACKET_MAX_DATA];
};

static inline uint8_t usbPacketNext(uint8_t number)
{
    return number == 255 ? 1 : number + 1;
}

/* CRC-16/CCITT-FALSE */
static inline uint16_t usbPacketCrc(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFF;
    while (len--) {
        crc ^= (uint16_t)(*data++ << 8);
        for (int i = 0; i < 8; i++) crc = (uint16_t)(crc & 0x8000 ? (crc << 1) ^ 0x1021 : crc << 1);
    }
    return crc;
}

/* Writes a packet to out, which has room for USB_PACKET_MAX_SIZE. Returns its size. */
static inline size_t usbPacketBuild(uint8_t *out, UsbPacketType type, uint8_t number, const uint8_t *data, size_t len)
{
    out[0] = USB_PACKET_START;
    out[1] = type;
    out[2] = number;
    out[3] = (uint8_t)len;
    if (len) memcpy(out + 4, data, len);
    const uint16_t crc = usbPacketCrc(out + 1, len + 3);
    out[len + 4] = (uint8_t)(crc >> 8);
    out[len + 5] = (uint8_t)crc;
    return len + USB_PACKET_OVERHEAD;
}

/* Finds packets in the received bytes. After each byte, and regularly without one, call next()
 * until it returns false. */
class UsbPacketReader {
public:
    void add(uint8_t c, uint32_t now_ms)
    {
        if (now_ms - last_ms_ >= USB_PACKET_INCOMPLETE_MS) len_ = 0;    /* the rest will not come */
        buf_[len_++] = c;
        last_ms_ = now_ms;
    }

    /* Returns true if p is a complete, undamaged packet. */
    bool next(UsbPacket &p, uint32_t now_ms)
    {
        while (len_) {
            if (buf_[0] == USB_PACKET_START && (len_ < 4 || buf_[3] <= USB_PACKET_MAX_DATA)) {
                const size_t size = len_ < 4 ? USB_PACKET_MAX_SIZE : buf_[3] + USB_PACKET_OVERHEAD;
                if (len_ < size) {
                    if (now_ms - last_ms_ < USB_PACKET_INCOMPLETE_MS) return false;
                } else if (usbPacketCrc(buf_ + 1, size - 3) == (uint16_t)(buf_[size - 2] << 8 | buf_[size - 1])) {
                    p.type = buf_[1];
                    p.number = buf_[2];
                    p.len = buf_[3];
                    memcpy(p.data, buf_ + 4, p.len);
                    drop(size);
                    return true;
                }
            }
            drop(1);            /* damaged: an undamaged packet may start inside it */
        }
        return false;
    }

private:
    void drop(size_t n)
    {
        len_ -= n;
        memmove(buf_, buf_ + n, len_);
    }

    uint8_t  buf_[USB_PACKET_MAX_SIZE];
    size_t   len_ = 0;
    uint32_t last_ms_ = 0;
};

/* The bridge's side of the numbers. */
struct UsbPacketNumbers {
    uint8_t realtime = 0;
    uint8_t line = 0;

    /* Returns false if the packet is a repeat, which is confirmed again but not acted on. */
    bool accept(const UsbPacket &p)
    {
        uint8_t &last = p.type == USB_PACKET_LINE ? line : realtime;
        if (p.number == last) return false;
        last = p.number;
        return true;
    }
};
