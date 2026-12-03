/**
 * @file    protocol.c
 * @brief   协议实现：CRC16-CCITT-FALSE + 逐字节接收状态机
 *
 * 与 PC 端 groundstation/app/protocol.py 必须逐字节一致；
 * 一致性由 groundstation/tools/protocol_selftest.py 检查（可用已知向量交叉验证）。
 */
#include "protocol.h"
#include <string.h>

static uint8_t  s_seq;
static uint32_t s_err_cnt;
static uint32_t s_frame_cnt;

/* 接收状态机 */
static uint8_t  s_state;
static uint8_t  s_len;
static uint8_t  s_type;
static uint8_t  s_frame_seq;
static uint8_t  s_payload[PROTO_MAX_PAYLOAD];
static uint8_t  s_idx;
static uint8_t  s_crc_lo;

#define PARSER_WAIT_AA      0U
#define PARSER_WAIT_55      1U
#define PARSER_LEN          2U
#define PARSER_TYPE         3U
#define PARSER_SEQ          4U
#define PARSER_PAYLOAD      5U
#define PARSER_CRC_L        6U
#define PARSER_CRC_H        7U

uint16_t proto_crc16(const uint8_t *data, uint16_t len)
{
    uint16_t crc = 0xFFFFU;
    uint16_t i, b;

    for (i = 0; i < len; i++)
    {
        crc ^= (uint16_t)data[i] << 8;
        for (b = 0; b < 8U; b++)
        {
            if (crc & 0x8000U) { crc = (uint16_t)((crc << 1) ^ 0x1021U); }
            else               { crc = (uint16_t)(crc << 1); }
        }
    }
    return crc;
}

uint8_t proto_next_seq(void)
{
    return s_seq++;
}

uint16_t proto_encode(uint8_t type, uint8_t seq,
                      const uint8_t *payload, uint8_t plen,
                      uint8_t *out)
{
    uint16_t crc;
    uint8_t  len;

    if (out == 0 || plen > PROTO_MAX_PAYLOAD) { return 0; }

    len = (uint8_t)(plen + 2U);             /* TYPE + SEQ + PAYLOAD */
    out[0] = PROTO_SOF0;
    out[1] = PROTO_SOF1;
    out[2] = len;
    out[3] = type;
    out[4] = seq;
    if (plen > 0U)
    {
        memcpy(&out[5], payload, plen);
    }

    /* CRC 覆盖 LEN..PAYLOAD 末尾 */
    crc = proto_crc16(&out[2], (uint16_t)(len + 1U));
    out[5U + plen] = (uint8_t)(crc & 0xFFU);
    out[6U + plen] = (uint8_t)((crc >> 8) & 0xFFU);

    return (uint16_t)(5U + plen + 2U);
}

void proto_parser_reset(void)
{
    s_state     = PARSER_WAIT_AA;
    s_len       = 0;
    s_type      = 0;
    s_frame_seq = 0;
    s_idx       = 0;
    s_err_cnt   = 0;
    s_frame_cnt = 0;
    s_seq       = 0;
}

static void parser_error(void)
{
    s_err_cnt++;
    s_state = PARSER_WAIT_AA;
    s_idx   = 0;
}

void proto_parser_feed(const uint8_t *data, uint16_t len, proto_frame_cb_t cb)
{
    uint16_t i;

    if (data == 0) { return; }

    for (i = 0; i < len; i++)
    {
        uint8_t b = data[i];

        switch (s_state)
        {
        case PARSER_WAIT_AA:
            if (b == PROTO_SOF0) { s_state = PARSER_WAIT_55; }
            break;

        case PARSER_WAIT_55:
            s_state = (b == PROTO_SOF1) ? PARSER_LEN : PARSER_WAIT_AA;
            break;

        case PARSER_LEN:
            /* LEN = TYPE+SEQ+PAYLOAD 长度，合法 2..64 */
            if (b < 2U || b > (PROTO_MAX_PAYLOAD + 2U)) { parser_error(); }
            else { s_len = b; s_state = PARSER_TYPE; }
            break;

        case PARSER_TYPE:
            s_type  = b;
            s_state = PARSER_SEQ;
            break;

        case PARSER_SEQ:
            s_frame_seq = b;
            s_idx = 0;
            s_state = (s_len > 2U) ? PARSER_PAYLOAD : PARSER_CRC_L;
            break;

        case PARSER_PAYLOAD:
            s_payload[s_idx++] = b;
            if (s_idx >= (uint8_t)(s_len - 2U)) { s_state = PARSER_CRC_L; }
            break;

        case PARSER_CRC_L:
            s_crc_lo = b;
            s_state  = PARSER_CRC_H;
            break;

        case PARSER_CRC_H:
            {
                uint8_t  buf[3U + PROTO_MAX_PAYLOAD];
                uint16_t crc_calc;
                uint16_t crc_recv;

                buf[0] = s_len;
                buf[1] = s_type;
                buf[2] = s_frame_seq;
                if (s_len > 2U) { memcpy(&buf[3], s_payload, (uint16_t)(s_len - 2U)); }

                crc_calc = proto_crc16(buf, (uint16_t)(s_len + 1U));
                crc_recv = (uint16_t)(s_crc_lo | ((uint16_t)b << 8));

                if (crc_calc == crc_recv)
                {
                    proto_frame_t f;
                    f.type = s_type;
                    f.seq  = s_frame_seq;
                    f.len  = (uint8_t)(s_len - 2U);
                    if (f.len > 0U) { memcpy(f.payload, s_payload, f.len); }
                    s_frame_cnt++;
                    if (cb != 0) { cb(&f); }
                }
                else
                {
                    s_err_cnt++;
                }
                s_state = PARSER_WAIT_AA;
                s_idx   = 0;
            }
            break;

        default:
            parser_error();
            break;
        }
    }
}

uint32_t proto_error_count(void) { return s_err_cnt; }
uint32_t proto_frame_count(void) { return s_frame_cnt; }

/* ---------- 大端读写 ---------- */

void proto_put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)((v >> 8) & 0xFFU);
    p[1] = (uint8_t)(v & 0xFFU);
}

void proto_put_i16(uint8_t *p, int16_t v)
{
    proto_put_u16(p, (uint16_t)v);
}

void proto_put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)((v >> 24) & 0xFFU);
    p[1] = (uint8_t)((v >> 16) & 0xFFU);
    p[2] = (uint8_t)((v >> 8) & 0xFFU);
    p[3] = (uint8_t)(v & 0xFFU);
}

void proto_put_i32(uint8_t *p, int32_t v)
{
    proto_put_u32(p, (uint32_t)v);
}

uint16_t proto_get_u16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

int16_t proto_get_i16(const uint8_t *p)
{
    return (int16_t)proto_get_u16(p);
}

uint32_t proto_get_u32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

int32_t proto_get_i32(const uint8_t *p)
{
    return (int32_t)proto_get_u32(p);
}
