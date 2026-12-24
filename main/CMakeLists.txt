idf_component_register(SRCS "app_main.c" "lab_shell.c" "example.c" INCLUDE_DIRS "."
                       REQUIRES bootloader_support br_headset lab_wifi sdr_os esp_timer nvs_flash)
