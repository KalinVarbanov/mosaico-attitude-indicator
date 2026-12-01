// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_gsp.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Opaque attitude-indicator controller; contracts in ../README.md. */
typedef struct app_attitude *app_attitude_handle_t;

typedef enum {
    APP_ATTITUDE_THEME_STANDARD = 0,
    APP_ATTITUDE_THEME_NIGHT,
} app_attitude_theme_t;

typedef enum {
    APP_ATTITUDE_STYLE_VINTAGE = 0,     /**< 1940s bakelite, radium paint. */
    APP_ATTITUDE_STYLE_COLD_WAR,        /**< Military jet sphere instrument. */
    APP_ATTITUDE_STYLE_SOVIET,          /**< Soviet convention: the aircraft symbol banks. */
    APP_ATTITUDE_STYLE_MODERN,          /**< Western standby instrument. */
    APP_ATTITUDE_STYLE_GLASS,           /**< EFIS primary flight display. */
    APP_ATTITUDE_STYLE_HUD,             /**< Head-up display symbology. */
    APP_ATTITUDE_STYLE_COUNT,
} app_attitude_style_t;

/** User choices made on the INSTRUMENT SETUP placard. */
typedef struct {
    app_attitude_style_t style;
    bool night;
    bool worn;          /**< USED finish; ignored by GLASS and HUD. */
} app_attitude_settings_t;

typedef enum {
    APP_ATTITUDE_HAPTIC_BANK_WARNING = 0,   /**< Bank passed 45 degrees. */
    APP_ATTITUDE_HAPTIC_LEVEL_SET,          /**< Level reference captured. */
    APP_ATTITUDE_HAPTIC_CLICK,              /**< A control was operated. */
} app_attitude_haptic_t;

/** Optional platform hooks, called on the UI (render) task. Any may be NULL.
 *  haptic must not block; save_settings runs only on user actions. */
typedef struct {
    void (*haptic)(app_attitude_haptic_t pattern, void *ctx);
    /** Fill out with stored settings; return false when none are stored. */
    bool (*load_settings)(app_attitude_settings_t *out, void *ctx);
    void (*save_settings)(const app_attitude_settings_t *settings, void *ctx);
    void *ctx;
} app_attitude_hooks_t;

/** One IMU sample in the panel frame: x right, y up, z toward the viewer. */
typedef struct {
    float gyro_dps[3];
    float accel_g[3];
    float dt_s;         /**< Time since the previous sample. */
} app_attitude_imu_sample_t;

/** Value copy for diagnostics. */
typedef struct {
    float roll_deg;
    float pitch_deg;
    float slip;
    bool erected;
    app_attitude_theme_t theme;
    app_attitude_settings_t settings;
    bool setup_open;            /**< INSTRUMENT SETUP placard shown. */
    uint32_t frames;            /**< Canvas repaints requested. */
    esp_gsp_err_t last_error;
} app_attitude_snapshot_t;

/** Create the controller for ui (must outlive it); hooks may be NULL and are copied. */
esp_gsp_err_t app_attitude_create(esp_gsp_handle_t ui, const app_attitude_hooks_t *hooks,
                                  app_attitude_handle_t *out_handle);

/** Feed one sample. Single producer, any task; never blocks. */
void app_attitude_submit_imu(app_attitude_handle_t handle, const app_attitude_imu_sample_t *sample);

/** Capture the current attitude as level at the next sample. Any task. */
void app_attitude_request_level(app_attitude_handle_t handle);

/** Copy diagnostics; call on the UI task or after dispatch stops. */
esp_gsp_err_t app_attitude_read(app_attitude_handle_t handle, app_attitude_snapshot_t *out);

/** Detach callbacks, stop the canvas and free the controller. Quiesce the producer first. */
esp_gsp_err_t app_attitude_destroy(app_attitude_handle_t *handle);

#ifdef __cplusplus
}
#endif
