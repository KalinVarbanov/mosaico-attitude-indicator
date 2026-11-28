// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_attitude.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Device adapter: BMI270 sampling, AI-button level and vibration feedback.
 * Call once after app_attitude_create(); attitude must live until reboot.
 * Returns ESP_OK, or an error if the IMU cannot start (the UI keeps running). */
esp_err_t app_motion_start(app_attitude_handle_t attitude);

/** app_attitude haptic hook; ctx is unused. Non-blocking, any task. */
void app_motion_haptic(app_attitude_haptic_t pattern, void *ctx);

#ifdef __cplusplus
}
#endif
