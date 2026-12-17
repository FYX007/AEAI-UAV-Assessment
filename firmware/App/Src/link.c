/**
 * @file    link.c
 * @brief   链路层实现
 *
 * 数据流：
 *   USART2(ESP8266) --DMA--> uart_port 环形缓冲 --esp_feed_rx--> 去 +IPD 头
 *      --> proto_parser_feed --> link_on_frame --> 指令分派（control/fsm/param）
 *
 *   20 Hz: 采集 pose/mode/flags --> 组 0x01 遥测帧 --> esp_send（AT+CIPSEND）
 *
 * 安全兜底：link_poll 里检查心跳，超过 LINK_TIMEOUT_MS 未收到任何帧 -> 急停。
 */
#include "link.h"
#include "app_config.h"
#include "uart_port.h"
#include "esp8266.h"
#include "control.h"
#include "odom.h"
#include "fsm.h"
#include "imu.h"
#include "encoder.h"
#include "cli.h"
#include "delay.h"
#include <string.h>

static uint32_t s_last_rx_ms;
static uint32_t s_last_heartbeat_ms;
static uint8_t  s_seq;
static uint32_t s_hb_lost_cnt;   /* 心跳超时次数（诊断用） */

/* ESP8266 收到的 TCP 载荷 -> 协议解析 */
static void link_feed_proto(const uint8_t *data, uint16_t len)
{
    proto_parser_feed(data, len, link_on_frame);
}

uint32_t link_last_rx_ms(void) { return s_last_rx_ms; }
uint32_t link_hb_lost_count(void) { return s_hb_lost_cnt; }

uint8_t link_is_alive(void)
{
    if (s_last_rx_ms == 0U) { return 0U; }
    return ((millis() - s_last_rx_ms) < LINK_TIMEOUT_MS) ? 1U : 0U;
}

uint16_t link_send_frame(uint8_t type, const uint8_t *payload, uint8_t plen)
{
    uint8_t  buf[PROTO_MAX_FRAME];
    uint16_t n;

    n = proto_encode(type, s_seq++, payload, plen, buf);
    if (n == 0U) { return 0; }
    return esp_send(buf, n);
}

void link_send_ack(uint8_t ack_type, uint8_t ack_seq, uint8_t status)
{
    uint8_t p[3];
    p[0] = ack_type;
    p[1] = ack_seq;
    p[2] = status;
    (void)link_send_frame(PROTO_TYPE_ACK, p, 3);
}

/* ---------- 指令分派 ---------- */
void link_on_frame(const proto_frame_t *f)
{
    if (f == 0) { return; }

    s_last_rx_ms = millis();

    switch (f->type)
    {
    case PROTO_TYPE_TARGET:
        if (f->len != 6U) { link_send_ack(f->type, f->seq, PROTO_ACK_BAD_PARAM); break; }
        {
            float x = (float)proto_get_i16(&f->payload[0]);
            float y = (float)proto_get_i16(&f->payload[2]);
            float vmax = (float)proto_get_u16(&f->payload[4]);

            if (x > 20000.0f || x < -20000.0f || y > 20000.0f || y < -20000.0f)
            {
                link_send_ack(f->type, f->seq, PROTO_ACK_OUT_OF_RANGE);
                break;
            }
            control_set_target(x, y, vmax);
            link_send_ack(f->type, f->seq, PROTO_ACK_OK);
        }
        break;

    case PROTO_TYPE_PARAM:
        if (f->len != 5U) { link_send_ack(f->type, f->seq, PROTO_ACK_BAD_PARAM); break; }
        control_set_param(f->payload[0], proto_get_i32(&f->payload[1]));
        link_send_ack(f->type, f->seq, PROTO_ACK_OK);
        break;

    case PROTO_TYPE_STOP:
        control_stop();
        (void)fsm_set(FSM_IDLE);
        link_send_ack(f->type, f->seq, PROTO_ACK_OK);
        break;

    case PROTO_TYPE_HEARTBEAT:
        /* 收包即刷新 s_last_rx_ms；链路恢复时解除急停 */
        if (fsm_is(FSM_EMERGENCY)) { fsm_on_link_ok(); }
        break;

    default:
        break;
    }
}

void link_init(void)
{
    s_last_rx_ms = 0;
    s_last_heartbeat_ms = 0;
    s_seq = 0;

    proto_parser_reset();
    esp_set_rx_callback(link_feed_proto);
}

void link_poll(void)
{
    uint8_t  buf[64];
    uint16_t n;
    uint32_t now = millis();

    uart_port_poll();

    /* 1) ESP8266 -> 协议层 */
    n = uart_port_read(UART_ESP, buf, sizeof(buf));
    if (n > 0U) { esp_feed_rx(buf, n); }

    /* 2) 调试串口 -> 命令行（桌面联调/标定用，见 cli.c） */
    n = uart_port_read(UART_DBG, buf, sizeof(buf));
    if (n > 0U) { cli_feed(buf, n); }

    /* 3) ESP AT 状态机 */
    esp_poll(now);

    /* 重新取时间：上面 uart 处理里 link_on_frame() 可能刚把 s_last_rx_ms 更新为
     * 比函数开头取的 now 更大的值（同一毫秒边界），用旧 now 做无符号相减会下溢成
     * 0xFFFFFFFF -> 被误判为心跳超时（EMERGENCY 之谜的根因）。 */
    now = millis();

    /* 4) 心跳超时保护（仅在有 ESP 就绪、且曾收到过数据时生效） */
    if (!debug_mode_is_on() &&
        s_last_rx_ms != 0U &&
        (int32_t)(now - s_last_rx_ms) > (int32_t)LINK_TIMEOUT_MS)
    {
        if (!fsm_is(FSM_EMERGENCY))
        {
            fsm_on_link_lost();
            control_stop();
            s_hb_lost_cnt++;
            uart_port_printf("[link] heartbeat lost #%lu, emergency stop\r\n",
                             (unsigned long)s_hb_lost_cnt);
        }
    }

    /* 5) 主动心跳：1 s 一次，保证对端也知道我们还活着 */
    if ((now - s_last_heartbeat_ms) >= 1000U)
    {
        s_last_heartbeat_ms = now;
        (void)link_send_frame(PROTO_TYPE_HEARTBEAT, 0, 0);
    }
}

void link_task_20hz(void)
{
    uint8_t p[12];
    pose_t  pose;
    uint8_t flags = 0;

    odom_get(&pose);

    p[0] = (uint8_t)0;                      /* 先清零，再按大端写入 */
    proto_put_i16(&p[0],  (int16_t)pose.x_mm);
    proto_put_i16(&p[2],  (int16_t)pose.y_mm);
    proto_put_i16(&p[4],  (int16_t)(pose.yaw_deg * 100.0f));
    proto_put_i16(&p[6],  (int16_t)pose.v_mmps);
    proto_put_i16(&p[8],  (int16_t)(pose.w_dps * 100.0f));
    p[10] = fsm_mode();
    if (fsm_is(FSM_GOTO))       { flags |= PROTO_FLAG_GOTO_ACTIVE; }
    if (control_is_arrived())   { flags |= PROTO_FLAG_ARRIVED; }
    if (!link_is_alive())       { flags |= PROTO_FLAG_LINK_LOST; }
    if (imu_is_ok())            { flags |= PROTO_FLAG_IMU_OK; }
    if (encoder_is_moving())    { flags |= PROTO_FLAG_ENC_OK; }
    if (fsm_is(FSM_EMERGENCY))  { flags |= PROTO_FLAG_EMERGENCY; }
    p[11] = flags;

    (void)link_send_frame(PROTO_TYPE_TELEMETRY, p, 12);
}
