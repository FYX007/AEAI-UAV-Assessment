/**
 * @file    esp8266.c
 * @brief   ESP8266 AT 状态机（非阻塞）——WiFi-TCP Client
 *
 * 状态流：RESET -> WAIT_READY -> ATE0 -> CWMODE=1 -> CWJAP -> CIPMUX=0 -> CIPSTART -> READY
 * 发送：READY 下走 AT+CIPSEND=<len> 流程（等待 '>' 再灌原始数据，等 "SEND OK"）
 * 接收：非透传模式下数据以 "+IPD,<len>:<payload>" 形式出现，本文件解析出 payload
 *       并通过回调交给 protocol 层（协议层完全不知道底层是 WiFi 还是串口）。
 *
 * TODO（接硬件后按实际固件版本微调）：
 *   1. AT 固件版本不同，回显/回包顺序可能差异，注意看 dbg 串口打印；
 *   2. 断线重连：检测到 "CLOSED"/"WIFI DISCONNECT" 时回 CIPSTART 重新连；
 *   3. 若改用透传模式（CIPMODE=1），把 send 分支改成直接写串口即可。
 */
#include "esp8266.h"
#include "app_config.h"
#include "uart_port.h"
#include "delay.h"
#include <string.h>
#include <stdio.h>

#define ESP_CMD_TIMEOUT_MS      3000U
#define ESP_CMD_GAP_MS          60U      /* 命令间隔：避免 "busy p..." */
#define ESP_MAX_RETRY           8U
#define ESP_LINE_MAX            96U

typedef void (*esp_rx_cb_t)(const uint8_t *data, uint16_t len);

static esp_state_t s_state;
static uint32_t    s_state_ms;
static uint8_t     s_cmd_sent;
static uint8_t     s_retry;
static char        s_line[ESP_LINE_MAX];
static uint16_t    s_line_len;
static esp_rx_cb_t s_rx_cb;
static uint32_t    s_rx_bytes;
static char        s_server_ip[20] = TCP_SERVER_IP;
static uint8_t     s_transparent;   /* 1 = 已进入透传模式 */
static uint8_t     s_tail[16];      /* 透传断链检测的滚动窗口 */
static uint8_t     s_tail_len;

/* +IPD 解析 */
static uint8_t  s_ipd_mode;      /* 0=普通文本 1=读长度 2=读数据 */
static uint16_t s_ipd_len;
static uint16_t s_ipd_got;

/* 发送流水线 */
static uint8_t  s_tx_stage;      /* 0=空闲 1=命令已发 2=等 '>' 后灌数据 3=等 SEND OK */
static uint8_t  s_tx_buf[PROTO_MAX_FRAME];
static uint16_t s_tx_len;
static uint16_t s_tx_drop;

static void esp_goto(esp_state_t st)
{
    if (st != s_state)
    {
        uart_port_printf("[esp] state %u -> %u\r\n", (unsigned)s_state, (unsigned)st);
    }
    if (st != ESP_ST_READY) { s_transparent = 0; }
    s_state    = st;
    s_state_ms = millis();
    s_cmd_sent = 0;
}

static void esp_send_cmd(const char *cmd)
{
    (void)uart_port_write(UART_ESP, (const uint8_t *)cmd, (uint16_t)strlen(cmd));
    s_cmd_sent = 1;
    s_state_ms = millis();
}

static uint8_t line_has(const char *token)
{
    return (strstr(s_line, token) != 0) ? 1U : 0U;
}

void esp_set_rx_callback(esp_rx_cb_t cb)
{
    s_rx_cb = cb;
}

void esp_init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Pin   = ESP_RST_PIN | ESP_CHPD_PIN;
    GPIO_Init(ESP_CHPD_PORT, &gpio);

    GPIO_SetBits(ESP_CHPD_PORT, ESP_CHPD_PIN);     /* 使能模块 */
    delay_ms(10);

    s_line_len = 0;
    s_state    = ESP_ST_RESET;
    s_state_ms = millis();
    s_cmd_sent = 0;
    s_retry    = 0;
    s_ipd_mode = 0;
    s_tx_stage = 0;
    s_transparent = 0;
    s_tail_len = 0;
    s_tail[0] = '\0';
}

uint8_t esp_get_state(void) { return (uint8_t)s_state; }
uint8_t esp_is_ready(void)  { return (s_state == ESP_ST_READY) ? 1U : 0U; }
uint32_t esp_rx_frame_count(void) { return s_rx_bytes; }

/* 把一行 AT 响应交给状态机判断 */
static void esp_handle_line(void)
{
    if (s_line_len == 0U) { return; }

    /* 非 READY 状态把模块的 AT 响应原样打出来：定位 ERROR/FAIL/busy 的最快方式 */
    if (s_state != ESP_ST_READY)
    {
        uart_port_printf("[esp%u] %s\r\n", (unsigned)s_state, s_line);
    }

    /* "busy p..."：模块还在处理上一条命令。不推进状态、也不计入失败重试，稍后重发。 */
    if (strstr(s_line, "busy") != 0)
    {
        s_cmd_sent = 0;
        s_state_ms = millis();
        s_line_len = 0;
        s_line[0]  = '\0';
        return;
    }

    switch (s_state)
    {
    case ESP_ST_WAIT_READY:
        /* "ready" 只在模块被复位后打印；若 RST 直接接 3.3 V，模块不会复位，
         * 这时靠主动发 "AT" 得到 "OK" 来确认它活着（两种接线都能起来）。 */
        if (line_has("ready") || line_has("OK") || line_has("ERROR"))
        {
            esp_goto(ESP_ST_ATE0);
        }
        break;

    case ESP_ST_ATE0:
        if (line_has("OK") || line_has("ERROR")) { esp_goto(ESP_ST_GMR); }
        break;

    case ESP_ST_GMR:
        /* AT 固件版本：响应行会由 esp_handle_line 的日志原样打印出来 */
        if (line_has("OK") || line_has("ERROR")) { esp_goto(ESP_ST_CWMODE); }
        break;

    case ESP_ST_CWMODE:
        if (line_has("OK") || line_has("no change"))
        {
#if ESP_WIFI_AP
            esp_goto(ESP_ST_CWSAP);
#else
            esp_goto(ESP_ST_CWJAP);
#endif
        }
        break;

    case ESP_ST_CWSAP:
        /* AT+CWSAP 成功或"参数已设置"都会回 OK；回 ERROR 也继续，
         * 因为热点可能已由上次运行配置好（AT+CWMODE=2 后即可用）。 */
        if (line_has("OK") || line_has("ERROR")) { esp_goto(ESP_ST_CIPMUX); }
        break;

#if !ESP_WIFI_AP
    case ESP_ST_CWJAP:
        if (line_has("WIFI GOT IP") || line_has("OK")) { esp_goto(ESP_ST_CIPMUX); }
        else if (line_has("FAIL") || line_has("ERROR")) { esp_goto(ESP_ST_ERROR); }
        break;
#endif

    case ESP_ST_CIPMUX:
        if (line_has("OK")) { esp_goto(ESP_ST_CIPMODE); }
        break;

    case ESP_ST_CIPSTART:
        if (line_has("CONNECT") || line_has("OK") || line_has("ALREADY"))
        {
            esp_goto(ESP_ST_CIPSEND_ENTER);
        }
        else if (line_has("ERROR") || line_has("FAIL")) { esp_goto(ESP_ST_ERROR); }
        break;

    case ESP_ST_CIPMODE:
        if (line_has("OK") || line_has("no change")) { esp_goto(ESP_ST_CIPSTART); }
        else if (line_has("ERROR")) { esp_goto(ESP_ST_ERROR); }
        break;

    case ESP_ST_READY:
        /* 发送流水线的握手 */
        if (s_tx_stage == 1U && line_has(">"))
        {
            (void)uart_port_write(UART_ESP, s_tx_buf, s_tx_len);
            s_tx_stage = 3;
            s_state_ms = millis();
        }
        else if (s_tx_stage == 3U && line_has("SEND OK"))
        {
            s_tx_stage = 0;
        }
        else if (s_tx_stage == 3U && (line_has("ERROR") || line_has("SEND FAIL")))
        {
            s_tx_stage = 0;
        }
        /* 断线：回 CIPSTART 重连 */
        else if (line_has("CLOSED") || line_has("WIFI DISCONNECT"))
        {
            esp_goto(ESP_ST_CIPSTART);
        }
        break;

    default:
        break;
    }
    s_line_len = 0;
    s_line[0]  = '\0';
}

/* 逐字节解析：普通 AT 文本 / +IPD 数据 */
/* 透传模式下，断链时模块会打印 "CLOSED"/"WIFI DISCONNECT"。
 * 在原始字节流里做个简单的滚动匹配，命中就回 CIPSTART 重连。 */
static void transparent_scan_close(const uint8_t *data, uint16_t len)
{
    uint16_t k;

    for (k = 0; k < len; k++)
    {
        uint8_t c = data[k];
        if (c >= 0x20U && c < 0x7FU)
        {
            if (s_tail_len >= (uint8_t)(sizeof(s_tail) - 1U))
            {
                memmove(s_tail, s_tail + 1, sizeof(s_tail) - 2U);
                s_tail_len = (uint8_t)(sizeof(s_tail) - 2U);
            }
            s_tail[s_tail_len++] = c;
            s_tail[s_tail_len]   = '\0';
            if (strstr((const char *)s_tail, "CLOSED") != 0 ||
                strstr((const char *)s_tail, "WIFI DISCONNECT") != 0)
            {
                s_tail_len = 0;
                s_tail[0]  = '\0';
                s_transparent = 0;
                esp_goto(ESP_ST_CIPSTART);
                return;
            }
        }
        else
        {
            s_tail_len = 0;
            s_tail[0]  = '\0';
        }
    }
}

void esp_feed_rx(const uint8_t *data, uint16_t len)
{
    uint16_t i;

    if (data == 0) { return; }
    s_rx_bytes += len;

    if (s_state == ESP_ST_READY && s_transparent != 0U)
    {
        if (s_rx_cb != 0) { s_rx_cb(data, len); }
        transparent_scan_close(data, len);
        return;
    }

    for (i = 0; i < len; i++)
    {
        char ch = (char)data[i];

        /* AT 固件对 AT+CIPSEND 的 ">" 提示符不带换行，按行解析永远碰不到它。
         * 这里在字节流上直接识别，立刻灌入待发数据。 */
        if (ch == '>' && s_state == ESP_ST_CIPSEND_ENTER)
        {
            esp_goto(ESP_ST_READY);
            s_transparent = 1;
            s_line_len = 0;
            s_line[0]  = '\0';
            continue;
        }

        if (ch == '>' && s_tx_stage == 1U && s_state == ESP_ST_READY && s_ipd_mode == 0U)
        {
            (void)uart_port_write(UART_ESP, s_tx_buf, s_tx_len);
            s_tx_stage = 3;
            s_state_ms = millis();
            s_line_len = 0;
            s_line[0]  = '\0';
            continue;
        }

        if (s_ipd_mode == 0U)
        {
            /* 检测 "+IPD,<len>:"；先累计到行缓冲，遇到 '\n' 收尾 */
            if (ch == '\n')
            {
                esp_handle_line();
                continue;
            }
            if (ch == '\r') { continue; }

            if (s_line_len < ESP_LINE_MAX - 1U)
            {
                s_line[s_line_len++] = ch;
                s_line[s_line_len]   = '\0';
            }
            else
            {
                /* 行太长：截断，防止溢出 */
                esp_handle_line();
            }

            /* 发现 +IPD 头：切到长度解析 */
            if (s_line_len >= 5U && strncmp(s_line, "+IPD,", 5) == 0)
            {
                s_line_len = 0;
                s_line[0]  = '\0';
                s_ipd_mode = 1;
                s_ipd_len  = 0;
                s_ipd_got  = 0;
            }
        }
        else if (s_ipd_mode == 1U)
        {
            if (ch >= '0' && ch <= '9')
            {
                s_ipd_len = (uint16_t)(s_ipd_len * 10U + (uint16_t)(ch - '0'));
            }
            else if (ch == ':')
            {
                s_ipd_mode = 2;
            }
            else if (ch != ' ')
            {
                s_ipd_mode = 0;     /* 格式异常，放弃 */
            }
        }
        else /* s_ipd_mode == 2 */
        {
            static uint8_t payload[PROTO_MAX_FRAME];
            if (s_ipd_got < PROTO_MAX_FRAME)
            {
                payload[s_ipd_got] = (uint8_t)ch;
            }
            s_ipd_got++;
            if (s_ipd_got >= s_ipd_len)
            {
                if (s_rx_cb != 0)
                {
                    s_rx_cb(payload, (s_ipd_len < PROTO_MAX_FRAME) ? s_ipd_len : PROTO_MAX_FRAME);
                }
                s_ipd_mode = 0;
            }
        }
    }
}

void esp_poll(uint32_t now_ms)
{
    uint32_t elapsed = now_ms - s_state_ms;

    /* 命令间隔：上一条命令刚发出去/刚收到响应时不要立刻发下一条，否则模块回 "busy p..." */
    if (s_cmd_sent == 0U && s_state != ESP_ST_READY && s_state != ESP_ST_WAIT_READY
        && elapsed < ESP_CMD_GAP_MS)
    {
        return;
    }

    /* 超时处理：重试 or 复位 */
    if (s_cmd_sent != 0U && elapsed > ESP_CMD_TIMEOUT_MS)
    {
        s_retry++;
        if (s_retry > ESP_MAX_RETRY)
        {
            s_retry = 0;
            esp_goto(ESP_ST_RESET);
        }
        else
        {
            s_cmd_sent = 0;     /* 重新发同一条命令 */
            s_state_ms = now_ms;
        }
    }

    if (s_cmd_sent != 0U) { return; }

    switch (s_state)
    {
    case ESP_ST_RESET:
        GPIO_ResetBits(ESP_RST_PORT, ESP_RST_PIN);
        delay_ms(20);
        GPIO_SetBits(ESP_RST_PORT, ESP_RST_PIN);
        s_state_ms = millis();
        s_cmd_sent = 1;                 /* 等模块自己发 ready */
        s_state    = ESP_ST_WAIT_READY;
        break;

    case ESP_ST_WAIT_READY:
        /* 每 500 ms 主动探一次；超时/重试由函数顶部的统一逻辑处理 */
        if (elapsed > 500U)
        {
            esp_send_cmd("AT\r\n");
        }
        else
        {
            s_cmd_sent = 1;
        }
        break;

    case ESP_ST_ATE0:
        esp_send_cmd("ATE0\r\n");
        break;

    case ESP_ST_GMR:
        esp_send_cmd("AT+GMR\r\n");
        break;

    case ESP_ST_CWMODE:
#if ESP_WIFI_AP
        esp_send_cmd("AT+CWMODE=2\r\n");     /* AP 模式：自己开热点 */
#else
        esp_send_cmd("AT+CWMODE=1\r\n");     /* STA 模式：加入已有热点 */
#endif
        break;

    case ESP_ST_CWSAP:
        {
            char cmd[96];
            sprintf(cmd, "AT+CWSAP=\"%s\",\"%s\",5,3\r\n", WIFI_SSID, WIFI_PASSWORD);
            esp_send_cmd(cmd);
        }
        break;

#if !ESP_WIFI_AP
    case ESP_ST_CWJAP:
        {
            char cmd[96];
            if (sizeof(WIFI_PASSWORD) <= 1U)
            {
                /* 开放网络：AT 固件不接受空密码参数，要省略它 */
                sprintf(cmd, "AT+CWJAP=\"%s\"\r\n", WIFI_SSID);
            }
            else
            {
                sprintf(cmd, "AT+CWJAP=\"%s\",\"%s\"\r\n", WIFI_SSID, WIFI_PASSWORD);
            }
            esp_send_cmd(cmd);
        }
        break;
#endif

    case ESP_ST_CIPMUX:
        esp_send_cmd("AT+CIPMUX=0\r\n");
        break;

    case ESP_ST_CIPSTART:
        {
            char cmd[80];
            sprintf(cmd, "AT+CIPSTART=\"TCP\",\"%s\",%u\r\n", s_server_ip, (unsigned)TCP_SERVER_PORT);
            esp_send_cmd(cmd);
        }
        break;

    case ESP_ST_CIPMODE:
        esp_send_cmd("AT+CIPMODE=1\r\n");     /* 1 = 透传 */
        break;

    case ESP_ST_CIPSEND_ENTER:
        esp_send_cmd("AT+CIPSEND\r\n");       /* 等 '>' 进透传（'>' 在字节流里处理） */
        break;

    case ESP_ST_READY:
        s_cmd_sent = 1;                 /* 数据态：无需再发命令 */
        if (s_transparent != 0U) { break; }   /* 透传模式：由 esp_send 直接写串口 */
        if (s_tx_stage == 1U && elapsed > 2000U)
        {
            s_tx_stage = 0;             /* 2 s 没等到 '>'：放弃这帧，避免流水线卡死 */
            s_tx_drop++;
        }
        if (s_tx_stage == 3U && elapsed > 500U)
        {
            s_tx_stage = 0;             /* 没等到 SEND OK 也不死等 */
        }
        break;

    case ESP_ST_ERROR:
        if (elapsed > ESP_CMD_TIMEOUT_MS)
        {
            s_retry++;
            /* 解 AP 模式（ESP_WIFI_AP=1）：不复位模块 —— 一复位热点就消失，PC 会掉线。
             * 直接回到 CIPSTART 重试，热点保持在线。
             * STA 模式（ESP_WIFI_AP=0）才走复位重连。 */
#if ESP_WIFI_AP
            if (s_retry > ESP_MAX_RETRY) { s_retry = 0; }
            esp_goto(ESP_ST_CIPSTART);
#else
            if (s_retry > ESP_MAX_RETRY) { s_retry = 0; esp_goto(ESP_ST_RESET); }
            else                         { esp_goto(ESP_ST_CIPSTART); }
#endif
        }
        break;

    default:
        break;
    }
}

uint16_t esp_send(const uint8_t *data, uint16_t len)
{
    char cmd[24];

    if (!esp_is_ready() || data == 0 || len == 0U) { return 0; }
    if (s_transparent != 0U)
    {
        /* 透传模式：直接写串口，数据即达 TCP */
        return uart_port_write(UART_ESP, data, len);
    }
    if (s_tx_stage != 0U)
    {
        s_tx_drop++;                    /* 上一帧还没发完：丢弃，遥测可以丢，不能堵 */
        return 0;
    }
    if (len > PROTO_MAX_FRAME) { len = PROTO_MAX_FRAME; }

    memcpy(s_tx_buf, data, len);
    s_tx_len = len;

    sprintf(cmd, "AT+CIPSEND=%u\r\n", (unsigned)len);
    (void)uart_port_write(UART_ESP, (const uint8_t *)cmd, (uint16_t)strlen(cmd));

    s_tx_stage = 1;
    s_state_ms = millis();
    return len;
}


void esp_dump_status(void)
{
    uart_port_printf("[esp] state=%u ready=%u retry=%u rxbytes=%lu txdrop=%u txstage=%u\r\n",
                     (unsigned)s_state, (unsigned)esp_is_ready(),
                     (unsigned)s_retry, (unsigned long)s_rx_bytes,
                     (unsigned)s_tx_drop, (unsigned)s_tx_stage);
    uart_port_printf("[esp] states: 0=RESET 1=WAIT_READY 2=ATE0 3=GMR 4=CWSAP 5=CWMODE "
                     "6=CWJAP 7=CIPMUX 8=CIPSTART 9=CIPMODE 10=CIPSEND_ENTER "
                     "11=READY 12=ERROR  transparent=%u\r\n", (unsigned)s_transparent);
}

void esp_set_server_ip(const char *ip)
{
    uint8_t i = 0;

    if (ip == 0) { return; }
    while (ip[i] != '\0' && i < (sizeof(s_server_ip) - 1U))
    {
        s_server_ip[i] = ip[i];
        i++;
    }
    s_server_ip[i] = '\0';
    uart_port_printf("[esp] server -> %s (reconnect)\r\n", s_server_ip);
    esp_goto(ESP_ST_RESET);               /* 复位重连，重新走一遍状态机 */
}
