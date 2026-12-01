idf_component_register(SRCS "app_attitude.c" "attitude_filter.c" "attitude_render.c"
         "attitude_draw.c" "attitude_style.c" "attitude_settings.c"
    INCLUDE_DIRS "include"
    REQUIRES esp-gsp
    PRIV_REQUIRES esp_timer log)
include("${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/gsp_bundle.cmake")
mosaico_gsp_add_ui_bundle(${COMPONENT_LIB} "ui/main.json")
