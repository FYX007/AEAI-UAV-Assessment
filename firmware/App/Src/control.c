/**
 * @file    control.c
 * @brief   三层串级控制实现
 *
 * 结构（从外到内）：
 *   [位置环 20~50 Hz] 到点判据 + 期望航向 + 期望速度
 *        ↓
 *   [航向环 50 Hz] 航向误差 -> 差速修正量（增量式 PID）
 *        ↓
 *   [速度环 50 Hz] 速度误差 -> 左右轮占空比（PI）
 *        ↓
 *   motor_set() -> motor_update()（1 kHz 斜坡）-> PWM
 *
 * GOTO 控制律：先转向目标方位角，再按距离衰减限速前进；
 *              距离 < SLOW_RADIUS 时减速，剩差 < ARRIVE_TOL_MM 停车。
 */
#include "control.h"
#include "app_config.h"
#include "motor.h"
#include "encoder.h"
#include "pid.h"
#include "odom.h"
#include "fsm.h"
#include "imu_fusion.h"
#include <math.h>

#define DEG2RAD(d)  ((d) * 0.017453293f)
#define RAD2DEG(r)  ((r) * 57.29578f)

#define SLOW_RADIUS_MM      400.0f      /* 进入减速区半径 */
#define MIN_SPEED_MMPS      90.0f       /* 最小爬行速度（60->90，末段推力更大） */
#define STALL_KICK_DUTY     150.0f      /* 低速卡滞补偿：额外占空比 */
#define TURN_TOL_DEG        1.5f        /* 误差小于此值不再原地转 */
#define TURN_RATE_KP        2.0f        /* 航向误差(deg) -> 期望角速率(deg/s) */
#define TURN_RATE_MAX       60.0f       /* 最大原地转速 deg/s */
#define TURN_DUTY_KP        12.0f       /* 角速率误差(deg/s) -> 占空比 */
#define TURN_DUTY_FF        160.0f      /* 原地转向动摩擦前馈占空比 */
#define HDG_DUTY_GAIN       1.2f        /* 行驶中航向修正直接叠加到 duty 的增益 */
#define STALL_KICK_MS       300U        /* 卡滞判定时间 */
#define TURN_IN_PLACE_DEG   12.0f       /* 25->12：更早进入原地转向 */       /* 航向偏差大于此值先原地转 */

static pid_t s_spd_l;       /* 左轮速度 PI */
static pid_t s_spd_r;       /* 右轮速度 PI */
static pid_t s_hdg;         /* 航向环 PID */

static float s_target_x;    /* GOTO 目标 */
static float s_target_y;
static float s_v_max;
static float s_manual_v;    /* MANUAL 指令 */
static float s_manual_w;
static uint8_t s_arrived;
static uint32_t s_stall_ms;     /* 低速卡滞计时 */

static float s_cur_v_l;     /* 当前轮速（mm/s） */
static float s_cur_v_r;
static float s_cur_yaw;

static float wrap180f(float d)
{
    while (d > 180.0f)  { d -= 360.0f; }
    while (d < -180.0f) { d += 360.0f; }
    return d;
}

static float absf(float v) { return (v < 0.0f) ? -v : v; }

static float clampf(float v, float lo, float hi)
{
    if (v < lo) { return lo; }
    if (v > hi) { return hi; }
    return v;
}

void control_init(void)
{
    /* Q8.8 定点参数 -> 浮点：占空比输出，速度单位 mm/s */
    pid_init(&s_spd_l, (float)SPD_KP_Q8 / 256.0f, (float)SPD_KI_Q8 / 256.0f, 0.0f, 400.0f, 1000.0f);
    pid_init(&s_spd_r, (float)SPD_KP_Q8 / 256.0f, (float)SPD_KI_Q8 / 256.0f, 0.0f, 400.0f, 1000.0f);
    pid_init(&s_hdg,   (float)HDG_KP_Q8 / 256.0f, (float)HDG_KI_Q8 / 256.0f,
                       (float)HDG_KD_Q8 / 256.0f, 30.0f, 600.0f);

    s_target_x = 0.0f;
    s_target_y = 0.0f;
    s_v_max = DEFAULT_CRUISE_MMPS;
    s_manual_v = 0.0f;
    s_manual_w = 0.0f;
    s_arrived = 0;
    s_stall_ms = 0;
}

void control_set_target(float x_mm, float y_mm, float v_max_mmps)
{
    s_target_x = x_mm;
    s_target_y = y_mm;
    s_v_max = (v_max_mmps > 1.0f) ? v_max_mmps : DEFAULT_CRUISE_MMPS;
    if (s_v_max > MAX_SPEED_MMPS) { s_v_max = MAX_SPEED_MMPS; }
    s_arrived = 0;
    s_stall_ms = 0;
    pid_reset(&s_hdg);
    pid_reset(&s_spd_l);
    pid_reset(&s_spd_r);      /* 三个环一起复位，避免带着旧积分起跑 */
    (void)fsm_set(FSM_GOTO);
}

void control_set_manual(float v_mmps, float w_dps)
{
    s_manual_v = v_mmps;
    s_manual_w = w_dps;
}

void control_stop(void)
{
    s_manual_v = 0.0f;
    s_manual_w = 0.0f;
    s_stall_ms   = 0;
    motor_stop();
    pid_reset(&s_spd_l);
    pid_reset(&s_spd_r);
    pid_reset(&s_hdg);
}

void control_set_param(uint8_t id, int32_t value)
{
    float v = (float)value / 256.0f;
    switch (id)
    {
    case 1: s_spd_l.kp = v; s_spd_r.kp = v; break;
    case 2: s_spd_l.ki = v; s_spd_r.ki = v; break;
    case 3: s_hdg.kp = v; break;
    case 4: s_hdg.ki = v; break;
    case 5: s_v_max = (float)value; if (s_v_max > MAX_SPEED_MMPS) { s_v_max = MAX_SPEED_MMPS; } break;
    default: break;
    }
}

float control_target_x(void) { return s_target_x; }
float control_target_y(void) { return s_target_y; }
uint8_t control_is_arrived(void) { return s_arrived; }

void control_tick(float dt)
{
    pose_t pose;
    float  v_cmd = 0.0f;
    float  yaw_cmd;
    float  hdg_out;
    float  hdg_err = 0.0f;

    if (dt <= 0.0f) { return; }

    /* 调试模式：完全不跑闭环，电机只由 motor test/dead/raw 接管 */
    if (debug_mode_is_on()) { return; }

    s_cur_v_l = encoder_speed_mmps(ENC_LEFT);
    s_cur_v_r = encoder_speed_mmps(ENC_RIGHT);
    s_cur_yaw = fusion_yaw_deg();
    odom_get(&pose);

    /* 空闲/急停必须彻底关断：
     * 否则 IMU 航向的微小漂移会经航向环放大成差速指令，速度环积分再把占空比顶到饱和，
     * 一抬起车（无负载、无摩擦）轮子就会自己转起来（表现为"抬起后某轮回转"）。 */
    if (fsm_is(FSM_IDLE) || fsm_is(FSM_EMERGENCY))
    {
        /* 自检（motor test / motor dead / motor raw）接管电机时不能 motor_stop()：
         * 那是每 20 ms 执行一次的硬清零，会把自检给的占空比立刻抹掉 -> 轮子不转。 */
        if (motor_test_active() == 0U)
        {
            motor_stop();
        }
        pid_reset(&s_spd_l);
        pid_reset(&s_spd_r);
        pid_reset(&s_hdg);
        return;
    }

    /* ---------- 1) 位置环：给出期望航向与期望线速度 ---------- */
    switch (fsm_mode())
    {
    case FSM_GOTO:
        {
            float dx = s_target_x - pose.x_mm;
            float dy = s_target_y - pose.y_mm;
            float dist = (float)sqrt((double)(dx * dx + dy * dy));
            float bear = RAD2DEG((float)atan2((double)dy, (double)dx));

            yaw_cmd = bear;

            if (dist < ARRIVE_TOL_MM)
            {
                v_cmd = 0.0f;
                s_arrived = 1;
                fsm_on_arrived();
            }
            else if (absf(wrap180f(bear - pose.yaw_deg)) > TURN_IN_PLACE_DEG)
            {
                v_cmd = 0.0f;                   /* 先原地对准，避免走弧线 */
            }
            else
            {
                /* 距离衰减限速 */
                float scale = clampf(dist / SLOW_RADIUS_MM, 0.0f, 1.0f);
                v_cmd = MIN_SPEED_MMPS + (s_v_max - MIN_SPEED_MMPS) * scale;
            }
        }
        break;

    case FSM_MANUAL:
        yaw_cmd = pose.yaw_deg + s_manual_w * dt;   /* 手动角速度直接给航向环当斜坡 */
        v_cmd = s_manual_v;
        break;

    case FSM_EMERGENCY:
    case FSM_IDLE:
    default:
        yaw_cmd = pose.yaw_deg;
        v_cmd = 0.0f;
        break;
    }

    /* ---------- 2) 航向环：输出差速修正量 ---------- */
    {
        float err = wrap180f(yaw_cmd - s_cur_yaw);
        float limit;

        /* 原地转时允许更大差速 */
        hdg_err = err;
        limit = (absf(err) > TURN_IN_PLACE_DEG) ? 600.0f : 300.0f;
        s_hdg.out_limit = limit;
        hdg_out = pid_update(&s_hdg, err, dt);
    }

    /* ---------- 3) 速度环：左右轮目标速度 -> 占空比 ---------- */
    if (fsm_mode() == FSM_EMERGENCY)
    {
        motor_stop();
        return;
    }

    {
        float v_l_t = v_cmd - hdg_out * 0.5f;
        float v_r_t = v_cmd + hdg_out * 0.5f;
        float duty_l = pid_update(&s_spd_l, v_l_t - s_cur_v_l, dt);
        float duty_r = pid_update(&s_spd_r, v_r_t - s_cur_v_r, dt);
        int   turning = (v_cmd < 1.0f && absf(hdg_err) > TURN_TOL_DEG) ? 1 : 0;

        /* 低速卡滞计时：要求运动但两轮实测几乎为 0 */
        if (absf(s_cur_v_l) < 8.0f && absf(s_cur_v_r) < 8.0f &&
            (absf(v_cmd) > 15.0f || absf(hdg_err) > TURN_TOL_DEG))
        {
            s_stall_ms += (uint32_t)(dt * 1000.0f);
        }
        else
        {
            s_stall_ms = 0U;
        }

        if (turning)
        {
            /* 原地转向：陀螺角速率闭环 + 摩擦前馈 + 卡滞助推。
             * 旧版给固定下限 300 的开环占空比：静摩擦下卡十几秒，突破后又以
             * 40~90 deg/s 猛冲，直接越过目标 -> 过头、反向、再过头来回摆。
             * 现在按 期望角速率-实测角速率 来给占空比：转快了自动收力，转不动才加助推。 */
            float w_meas = fusion_yaw_rate_dps();
            float w_tgt  = clampf(hdg_err * TURN_RATE_KP, -TURN_RATE_MAX, TURN_RATE_MAX);
            float dir    = (w_tgt >= 0.0f) ? 1.0f : -1.0f;
            float mag    = TURN_DUTY_KP * (w_tgt - w_meas) + dir * TURN_DUTY_FF;
            if (s_stall_ms >= STALL_KICK_MS)
            {
                mag += dir * STALL_KICK_DUTY;
            }
            mag = clampf(mag, -1000.0f, 1000.0f);
            duty_l = -mag;
            duty_r =  mag;
        }
        else
        {
            /* 行驶中：编码器测速分辨率约 15 mm/s/count，靠"差速 mm/s"做小角度修正会被
             * 量化吃掉（表现为"走一段才调一下方向"）。这里把航向差速直接叠加到占空比。 */
            duty_l -= hdg_out * HDG_DUTY_GAIN;
            duty_r += hdg_out * HDG_DUTY_GAIN;
            duty_l = clampf(duty_l, -1000.0f, 1000.0f);
            duty_r = clampf(duty_r, -1000.0f, 1000.0f);

            if (s_stall_ms >= STALL_KICK_MS)
            {
                if (duty_l > 0.0f)      { duty_l += STALL_KICK_DUTY; }
                else if (duty_l < 0.0f) { duty_l -= STALL_KICK_DUTY; }
                if (duty_r > 0.0f)      { duty_r += STALL_KICK_DUTY; }
                else if (duty_r < 0.0f) { duty_r -= STALL_KICK_DUTY; }
                duty_l = clampf(duty_l, -1000.0f, 1000.0f);
                duty_r = clampf(duty_r, -1000.0f, 1000.0f);
            }
        }

        motor_set((int16_t)duty_l, (int16_t)duty_r);
    }
}
