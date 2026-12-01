// SPDX-License-Identifier: Apache-2.0
#include "app_motion.h"

#include <math.h>
#include <stdbool.h>

#include "bsp/esp_mosaico.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "iot_button.h"

static const char *TAG = "app_motion";

#define SAMPLE_PERIOD_MS        5
#define SENSOR_TASK_STACK       4096
#define SENSOR_TASK_PRIO        6
#define MOTOR_TASK_STACK        2560
#define MOTOR_TASK_PRIO         4
#define MOTOR_QUEUE_LEN         4

#define ACCEL_FULL_SCALE_G      4.0f
#define GYRO_FULL_SCALE_DPS     500.0f
#define RAW_FULL_SCALE          32768.0f

/* Startup gyro bias estimate while the board is held still (the GYRO flag shows). */
#define BIAS_WINDOW_S           1.5f
#define BIAS_MAX_WAIT_S         6.0f
#define BIAS_STILL_DPS          3.0f
#define BIAS_STILL_ACCEL_G      0.05f

#define AXIS_LOG_PERIOD_US      2000000
#define AXIS_LOG_COUNT          10

/* Panel frame (x right, y up, z toward the viewer) from BMI270 axes:
 * panel[i] = sign[i] * imu[axis[i]]. Verified on hardware; see README. */
static const int mount_axis[3] = { 0, 1, 2 };
static const float mount_sign[3] = { 1.0f, 1.0f, 1.0f };

static struct {
    app_attitude_handle_t attitude;
    QueueHandle_t motor_queue;
    button_handle_t button;
} motion;

static void map_axes(const float imu[3], float panel[3])
{
    for (int i = 0; i < 3; ++i) {
        panel[i] = mount_sign[i] * imu[mount_axis[i]];
    }
}

static esp_err_t read_sample(struct bmi2_dev *dev, float accel[3], float gyro[3])
{
    struct bmi2_sens_data data = { 0 };
    const int8_t rc = bmi2_get_sensor_data(&data, dev);
    if (rc != BMI2_OK) {
        return ESP_FAIL;
    }
    const float a_scale = ACCEL_FULL_SCALE_G / RAW_FULL_SCALE;
    const float g_scale = GYRO_FULL_SCALE_DPS / RAW_FULL_SCALE;
    const float a[3] = { data.acc.x * a_scale, data.acc.y * a_scale, data.acc.z * a_scale };
    const float g[3] = { data.gyr.x * g_scale, data.gyr.y * g_scale, data.gyr.z * g_scale };
    map_axes(a, accel);
    map_axes(g, gyro);
    return ESP_OK;
}

static void sensor_task(void *arg)
{
    (void)arg;
    struct bmi2_dev *dev = bsp_imu_get_handle();
    float bias[3] = { 0 };
    float bias_sum[3] = { 0 };
    float bias_time = 0.0f;
    float run_time = 0.0f;
    bool bias_ready = false;
    int axis_logs = 0;
    int64_t last_log = 0;
    int64_t last = esp_timer_get_time();
    TickType_t wake = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(SAMPLE_PERIOD_MS) ? pdMS_TO_TICKS(SAMPLE_PERIOD_MS) : 1;
    uint32_t failures = 0;

    for (;;) {
        vTaskDelayUntil(&wake, period);
        float accel[3];
        float gyro[3];
        if (read_sample(dev, accel, gyro) != ESP_OK) {
            if ((++failures % 200u) == 1u) {
                ESP_LOGW(TAG, "BMI270 read failed (%u)", (unsigned)failures);
            }
            continue;
        }
        const int64_t now = esp_timer_get_time();
        const float dt = (float)(now - last) * 1e-6f;
        last = now;
        run_time += dt;

        if (!bias_ready) {
            const float a_norm = sqrtf(accel[0] * accel[0] + accel[1] * accel[1] + accel[2] * accel[2]);
            const bool still = fabsf(gyro[0]) < BIAS_STILL_DPS && fabsf(gyro[1]) < BIAS_STILL_DPS &&
                               fabsf(gyro[2]) < BIAS_STILL_DPS && fabsf(a_norm - 1.0f) < BIAS_STILL_ACCEL_G;
            if (still) {
                for (int i = 0; i < 3; ++i) {
                    bias_sum[i] += gyro[i] * dt;
                }
                bias_time += dt;
            } else {
                bias_sum[0] = bias_sum[1] = bias_sum[2] = 0.0f;
                bias_time = 0.0f;
            }
            if (bias_time >= BIAS_WINDOW_S || run_time >= BIAS_MAX_WAIT_S) {
                if (bias_time > 0.2f) {
                    for (int i = 0; i < 3; ++i) {
                        bias[i] = bias_sum[i] / bias_time;
                    }
                }
                bias_ready = true;
                ESP_LOGI(TAG, "gyro bias %.2f %.2f %.2f dps (still %.1fs)",
                         (double)bias[0], (double)bias[1], (double)bias[2], (double)bias_time);
            }
        }
        if (axis_logs < AXIS_LOG_COUNT && now - last_log >= AXIS_LOG_PERIOD_US) {
            last_log = now;
            ++axis_logs;
            ESP_LOGI(TAG, "panel accel %.2f %.2f %.2f g, gyro %.1f %.1f %.1f dps",
                     (double)accel[0], (double)accel[1], (double)accel[2],
                     (double)(gyro[0] - bias[0]), (double)(gyro[1] - bias[1]),
                     (double)(gyro[2] - bias[2]));
        }

        app_attitude_imu_sample_t sample = { .dt_s = dt };
        for (int i = 0; i < 3; ++i) {
            sample.gyro_dps[i] = gyro[i] - bias[i];
            sample.accel_g[i] = accel[i];
        }
        app_attitude_submit_imu(motion.attitude, &sample);
    }
}

static void motor_pulse(uint8_t strength, uint32_t on_ms)
{
    if (bsp_motor_set_strength(strength) != ESP_OK) {
        (void)bsp_motor_set(true);
    }
    vTaskDelay(pdMS_TO_TICKS(on_ms));
    (void)bsp_motor_set(false);
}

static void motor_task(void *arg)
{
    (void)arg;
    app_attitude_haptic_t pattern;
    for (;;) {
        if (xQueueReceive(motion.motor_queue, &pattern, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (pattern == APP_ATTITUDE_HAPTIC_BANK_WARNING) {
            motor_pulse(90, 160);
        } else if (pattern == APP_ATTITUDE_HAPTIC_CLICK) {
            motor_pulse(60, 22);
        } else {
            motor_pulse(70, 60);
            vTaskDelay(pdMS_TO_TICKS(90));
            motor_pulse(70, 60);
        }
    }
}

void app_motion_haptic(app_attitude_haptic_t pattern, void *ctx)
{
    (void)ctx;
    if (motion.motor_queue) {
        (void)xQueueSend(motion.motor_queue, &pattern, 0);
    }
}

static void on_ai_long_press(void *button, void *ctx)
{
    (void)button;
    (void)ctx;
    app_attitude_request_level(motion.attitude);
}

esp_err_t app_motion_start(app_attitude_handle_t attitude)
{
    ESP_RETURN_ON_FALSE(attitude, ESP_ERR_INVALID_ARG, TAG, "attitude is null");
    ESP_RETURN_ON_FALSE(!motion.attitude, ESP_ERR_INVALID_STATE, TAG, "already started");
    motion.attitude = attitude;

    /* Feedback and input are optional: the instrument works without them. */
    if (bsp_motor_init() == ESP_OK) {
        motion.motor_queue = xQueueCreate(MOTOR_QUEUE_LEN, sizeof(app_attitude_haptic_t));
        if (motion.motor_queue &&
                xTaskCreate(motor_task, "motor", MOTOR_TASK_STACK, NULL, MOTOR_TASK_PRIO, NULL) != pdPASS) {
            vQueueDelete(motion.motor_queue);
            motion.motor_queue = NULL;
        }
    }
    if (!motion.motor_queue) {
        ESP_LOGW(TAG, "vibration motor unavailable");
    }
    button_handle_t buttons[BSP_BUTTON_NUM] = { 0 };
    int count = 0;
    if (bsp_iot_button_create(buttons, &count, BSP_BUTTON_NUM) == ESP_OK && count > BSP_BUTTON_AI) {
        motion.button = buttons[BSP_BUTTON_AI];
        if (iot_button_register_cb(motion.button, BUTTON_LONG_PRESS_START, NULL,
                                   on_ai_long_press, NULL) != ESP_OK) {
            ESP_LOGW(TAG, "AI button long-press unavailable");
        }
    } else {
        ESP_LOGW(TAG, "AI button unavailable");
    }

    ESP_RETURN_ON_ERROR(bsp_imu_init(), TAG, "BMI270 init");
    bsp_imu_config_t config = BSP_IMU_CONFIG_DEFAULT();
    config.accel_odr = BMI2_ACC_ODR_200HZ;
    config.accel_range = BMI2_ACC_RANGE_4G;
    config.gyro_odr = BMI2_GYR_ODR_200HZ;
    config.gyro_range = BMI2_GYR_RANGE_500;
    ESP_RETURN_ON_ERROR(bsp_imu_start(&config), TAG, "BMI270 start");
    ESP_RETURN_ON_FALSE(bsp_imu_get_handle(), ESP_ERR_INVALID_STATE, TAG, "BMI270 handle");
    ESP_RETURN_ON_FALSE(xTaskCreate(sensor_task, "imu", SENSOR_TASK_STACK, NULL,
                                    SENSOR_TASK_PRIO, NULL) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "sensor task");
    ESP_LOGI(TAG, "IMU sampling every %d ms", SAMPLE_PERIOD_MS);
    return ESP_OK;
}
