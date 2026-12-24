# lab_wifi: a small Wi-Fi station, traffic for tests, and an experiment with frames held by the access point.
idf_component_register(SRCS "wifi_link.c" "wifi_hold.c" INCLUDE_DIRS "include"
                       PRIV_REQUIRES nvs_flash sdr_os esp_timer esp_wifi esp_netif esp_event lwip)
if(CONFIG_BR_HEADSET_LAB)
    # wifi_hold.c has its own, stricter version of one check in the Wi-Fi library.
    target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--allow-multiple-definition"
        "-Wl,--wrap=esp_wifi_internal_tx" "-Wl,--wrap=esp_wifi_internal_tx_by_ref")
endif()
