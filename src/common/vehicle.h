#ifndef LAB_VEHICLE_H
#define LAB_VEHICLE_H

#include <arpa/inet.h>
#include <linux/can.h>
#include <stdint.h>
#include <string.h>

/*
 * CAN IDs and signal layout used by ecusim, canmon and canlat.
 * Multi-byte values are big endian.
 */
#define CAN_ID_ENGINE     0x100 /* rpm:u16, throttle %:u8         10 ms */
#define CAN_ID_SPEED      0x101 /* speed km/h x100:u16            20 ms */
#define CAN_ID_COOLANT    0x102 /* temperature C + 40:u8          100 ms */
#define CAN_ID_DIAG_REQ   0x7DF /* diagnostic request, seq:u32 */
#define CAN_ID_DIAG_RESP  0x7E8 /* diagnostic response, echoes request */

/* What one CAN frame looks like inside a UDP datagram between gateways. */
#define WIRE_MAGIC 0x4c414243u /* "LABC" */

struct wire_frame {
    uint32_t magic;
    uint32_t can_id;
    uint8_t len;
    uint8_t reserved[3];
    uint8_t data[CAN_MAX_DLEN];
};

static inline void wire_pack(const struct can_frame *cf, struct wire_frame *w)
{
    memset(w, 0, sizeof(*w));
    w->magic = htonl(WIRE_MAGIC);
    w->can_id = htonl(cf->can_id);
    w->len = cf->len;
    memcpy(w->data, cf->data, CAN_MAX_DLEN);
}

static inline int wire_unpack(const struct wire_frame *w, struct can_frame *cf)
{
    if (ntohl(w->magic) != WIRE_MAGIC || w->len > CAN_MAX_DLEN)
        return -1;
    memset(cf, 0, sizeof(*cf));
    cf->can_id = ntohl(w->can_id);
    cf->len = w->len;
    memcpy(cf->data, w->data, CAN_MAX_DLEN);
    return 0;
}

static inline void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static inline uint16_t get_be16(const uint8_t *p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}

static inline void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static inline uint32_t get_be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
           (uint32_t)p[2] << 8 | p[3];
}

#endif
