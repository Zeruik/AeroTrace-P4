idf_component_register(
    SRCS "main.c" "radio.c" "panel.c" "panel_art.c" "wind_scene.c" "wind_model.c" "scene_player.c" "board_services.c" "motion_preview.c"
        "fonts/wifi_ssid.c" "fonts/ui18.c" "fonts/ui22.c" "fonts/ui32.c" "fonts/field_small.c"
        "fonts/field_clock.c" "fonts/field_mono.c" "fonts/field_digits.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_netif esp_event esp_wifi lwip app_update bootloader_support nvs_flash esp_timer spi_flash esp_driver_usb_serial_jtag esp_driver_jpeg esp_driver_ppa
)
set_source_files_properties(wind_scene.c wind_model.c PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math")
if(WIND_PANEL_ACCEPTANCE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE WIND_PANEL_ACCEPTANCE=1)
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE=1)
