/**
 * @file    protocol.h
 * @brief   通信协议：帧编解码 + CRC16，协议规范见 docs/通信协议.md（唯一事实来源）
 */
#ifndef __PROTOCOL_H
#define __PROTOCOL_H

#include "stm32f10x.h"

/* ---------- 帧格式常量 ---------- */
#define PROTO_SOF0              0xAAU
#define PROTO_SOF1              0x55U
#define PROTO_MAX_PAYLOAD       62U
#define PROTO_MAX_FRAME         (5U + PROTO_MAX_PAYLOAD + 2U)   /* SOF*2 + LEN + TYPE + SEQ + PAYLOAD + CRC */

/* ---------- 帧类型 ---------- */
#define PROTO_TYPE_TELEMETRY    0x01U
#define PROTO_TYPE_TARGET       0x02U
#define PROTO_TYPE_PARAM        0x03U
#define PROTO_TYPE_ACK          0x04U
#define PROTO_TYPE_HEARTBEAT    0x05U
#define PROTO_TYPE_STOP         0x06U

/* ---------- ACK 状态码 ---------- */
#define PROTO_ACK_OK            0x00U
#define PROTO_ACK_CRC_ERR       0x01U
#define PROTO_ACK_BAD_PARAM     0x02U
#define PROTO_ACK_BAD_STATE     0x03U
#define PROTO_ACK_OUT_OF_RANGE  0x04U

/* ---------- 遥测 flags ---------- */
#define PROTO_FLAG_GOTO_ACTIVE  (1U << 0)
#define PROTO_FLAG_ARRIVED      (1U << 1)
#define PROTO_FLAG_LINK_LOST    (1U << 2)
#define PROTO_FLAG_IMU_OK       (1U << 3)
#define PROTO_FLAG_ENC_OK       (1U << 4)
#define PROTO_FLAG_EMERGENCY    (1U << 5)

/* ---------- 运行模式 ---------- */
#define MODE_IDLE               0U
#define MODE_MANUAL             1U
#define MODE_GOTO               2U
#define MODE_EMERGENCY          3U

typedef struct
{
    uint8_t type;
    uint8_t seq;
    uint8_t len;                                /* payload 长度 */
    uint8_t payload[PROTO_MAX_PAYLOAD];
} proto_frame_t;

typedef void (*proto_frame_cb_t)(const proto_frame_t *frame);

/* ---------- CRC / 编解码 ---------- */
uint16_t proto_crc16(const uint8_t *data, uint16_t len);
/* 返回写入 out 的总字节数（含 CRC）；out 至少 PROTO_MAX_FRAME 字节 */
uint16_t proto_encode(uint8_t type, uint8_t seq,
                      const uint8_t *payload, uint8_t plen,
                      uint8_t *out);
uint8_t  proto_next_seq(void);

/* ---------- 接收状态机 ---------- */
void     proto_parser_reset(void);
void     proto_parser_feed(const uint8_t *data, uint16_t len, proto_frame_cb_t cb);
uint32_t proto_error_count(void);               /* CRC/长度错误计数 */
uint32_t proto_frame_count(void);               /* 成功解出的帧数 */

/* ---------- 载荷组包/解包（大端） ---------- */
void proto_put_u16(uint8_t *p, uint16_t v);
void proto_put_i16(uint8_t *p, int16_t v);
void proto_put_u32(uint8_t *p, uint32_t v);
void proto_put_i32(uint8_t *p, int32_t v);
uint16_t proto_get_u16(const uint8_t *p);
int16_t  proto_get_i16(const uint8_t *p);
uint32_t proto_get_u32(const uint8_t *p);
int32_t  proto_get_i32(const uint8_t *p);

#endif
