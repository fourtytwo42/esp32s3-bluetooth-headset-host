set(TC "$ENV{IDF_PATH}/components/bt/common/tinycrypt")
idf_component_register(SRCS "app_main.c" "central.c" "pairing_check.c" "ssp.c" "${TC}/src/hmac.c" "${TC}/src/sha256.c" "br_auth.c" "br_cipher.c" "headset_sdp.c" "headset_rf.c" "hfp_ag.c" "cvsd.c" "bond_store.c" "${TC}/src/aes_encrypt.c" "${TC}/src/ccm_mode.c" "${TC}/src/ecc.c" "${TC}/src/ecc_dh.c" "${TC}/src/utils.c" "lab_shell.c" "wifi_link.c" "wifi_hold.c"
                       INCLUDE_DIRS "."
                       REQUIRES bootloader_support nvs_flash esp_sdr sdr_os esp_timer bt_br esp_wifi esp_netif esp_event lwip
                       LDFRAGMENTS linker.lf)
# A voice frame leaves 3.75 ms for everything.
set_source_files_properties(app_main.c br_cipher.c cvsd.c PROPERTIES COMPILE_OPTIONS "-O2")

# wifi_hold.c has its own, stricter version of one check in the Wi-Fi library.
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--allow-multiple-definition"
    "-Wl,--wrap=esp_wifi_internal_tx" "-Wl,--wrap=esp_wifi_internal_tx_by_ref")

target_include_directories(${COMPONENT_LIB} PRIVATE "${TC}/include" "${TC}/port")
target_compile_definitions(${COMPONENT_LIB} PRIVATE uECC_SUPPORTS_secp192r1=1 BRLAB_SSP_TRIAL=1)

# Optional speech for the 'mix' command: signed 16-bit little-endian mono, 8 kHz, at most 10 s.
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/voice_clip.raw")
    target_add_binary_data(${COMPONENT_LIB} "voice_clip.raw" BINARY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE BRLAB_VOICE_CLIP=1)
endif()

# Generate a unique development key outside the source tree.
set(KEY_DIR "${CMAKE_CURRENT_LIST_DIR}/../.local")
execute_process(COMMAND "${PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/../tools/local_key.py" "${KEY_DIR}" COMMAND_ERROR_IS_FATAL ANY)
target_include_directories(${COMPONENT_LIB} PRIVATE "${KEY_DIR}")
# The radio loop has to answer within a few hundred microseconds.
set_source_files_properties(app_main.c PROPERTIES COMPILE_OPTIONS "-O2")
