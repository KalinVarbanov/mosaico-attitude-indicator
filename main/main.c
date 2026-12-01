// SPDX-License-Identifier: Apache-2.0
#include "app_config.h"
#include "app_display.h"
#include "app_attitude.h"
#include "app_motion.h"
#include "esp_iris.h"
#include "esp_log.h"
#include "iris_ota_support.h"
#include "iris_screen_mirror.h"
#include "mbedtls/platform_util.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "ui_bundle.h"

static const char *TAG = "attitude";

/* The instrument's own NVS namespace; never touches Vibe Mode settings. */
#define SETTINGS_NAMESPACE  "attitude"
#define SETTINGS_KEY        "setup"
#define SETTINGS_VERSION    1

typedef struct {
    uint8_t version;
    uint8_t style;
    uint8_t night;
    uint8_t worn;
} stored_settings_t;

/* The composition root retains owned handles, never controller internals. */
static struct {
    esp_gsp_handle_t ui;
    app_attitude_handle_t controller;
} application;

static bool settings_load(app_attitude_settings_t *out, void *ctx)
{
    (void)ctx;
    nvs_handle_t nvs;
    if (nvs_open(SETTINGS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return false;
    }
    stored_settings_t stored = { 0 };
    size_t size = sizeof(stored);
    const esp_err_t err = nvs_get_blob(nvs, SETTINGS_KEY, &stored, &size);
    nvs_close(nvs);
    if (err != ESP_OK || size != sizeof(stored) || stored.version != SETTINGS_VERSION ||
            stored.style >= APP_ATTITUDE_STYLE_COUNT) {
        return false;
    }
    *out = (app_attitude_settings_t) {
        .style = (app_attitude_style_t)stored.style,
        .night = stored.night != 0,
        .worn = stored.worn != 0,
    };
    return true;
}

static void settings_save(const app_attitude_settings_t *settings, void *ctx)
{
    (void)ctx;
    const stored_settings_t stored = {
        .version = SETTINGS_VERSION,
        .style = (uint8_t)settings->style,
        .night = settings->night ? 1u : 0u,
        .worn = settings->worn ? 1u : 0u,
    };
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(SETTINGS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_set_blob(nvs, SETTINGS_KEY, &stored, sizeof(stored));
        if (err == ESP_OK) {
            err = nvs_commit(nvs);
        }
        nvs_close(nvs);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Settings not saved (%s)", esp_err_to_name(err));
    }
}

void app_main(void)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_iris_boot_probe());
    ESP_ERROR_CHECK(nvs_flash_init());
    /* Recovery must remain reachable even when the UI bundle cannot be loaded. */
    iris_ota_support_start();

    /* Provision shared credentials in Vibe Mode; consume them through app_config.
     * This example reads saved configuration. Networking owns connection policy. */
    app_config_wifi_t wifi;
    const esp_err_t wifi_err = app_config_load_wifi(&wifi);
    if (wifi_err == ESP_OK) {
        ESP_LOGI(TAG, "Shared Wi-Fi configuration available");
        /* A device networking component can consume wifi here before it is cleared. */
    } else if (wifi_err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "Wi-Fi unconfigured; set it up in Vibe Mode");
    } else {
        ESP_LOGW(TAG, "Shared Wi-Fi configuration unavailable (%s); check Vibe Mode settings",
                 esp_err_to_name(wifi_err));
    }
    mbedtls_platform_zeroize(&wifi, sizeof(wifi));

    esp_gsp_config_t config;
    const esp_err_t err = ui_bundle_open(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GSP UI unavailable (0x%x); Recovery RPC remains active", err);
        return;
    }
    esp_gsp_esp_lcd_config_t display;
    const esp_err_t display_err = app_display_init(&display);
    if (display_err != ESP_OK) {
        ESP_LOGE(TAG, "Display unavailable (0x%x); Recovery RPC remains active", display_err);
        return;
    }
    ESP_ERROR_CHECK(iris_screen_mirror_init());
    ESP_ERROR_CHECK(esp_gsp_esp_lcd_start(&config, &display, &application.ui));
    ESP_ERROR_CHECK(iris_screen_mirror_attach(application.ui));
    const app_attitude_hooks_t hooks = {
        .haptic = app_motion_haptic,
        .load_settings = settings_load,
        .save_settings = settings_save,
    };
    ESP_ERROR_CHECK(app_attitude_create(application.ui, &hooks, &application.controller));
    const esp_err_t motion_err = app_motion_start(application.controller);
    if (motion_err != ESP_OK) {
        /* Keep the instrument (with its GYRO flag) and Recovery available. */
        ESP_LOGE(TAG, "Motion sensing unavailable (%s)", esp_err_to_name(motion_err));
    }
    /* GSP retains the callback context. Device UI/controller live until reboot;
     * teardown requires quiescing GSP before app_attitude_destroy(), then closing UI. */
    ESP_LOGI(TAG, "Attitude indicator ready");
}
