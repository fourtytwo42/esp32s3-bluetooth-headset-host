# br_headset: a two-way voice call with a Bluetooth Classic headset. See include/br_headset.h.
set(TC "$ENV{IDF_PATH}/components/bt/common/tinycrypt")
idf_component_register(SRCS "src/headset_call.c" "src/br_headset.c" "src/wifi_air.c" "src/code_lock.c" "src/central.c" "src/pairing_check.c" "src/ssp.c" "src/br_auth.c" "src/br_cipher.c" "src/headset_sdp.c" "src/headset_rf.c" "src/music_link.c" "src/hfp_ag.c" "src/cvsd.c" "src/msbc.c" "src/bond_store.c"
                            "${TC}/src/hmac.c" "${TC}/src/sha256.c" "${TC}/src/aes_encrypt.c" "${TC}/src/ccm_mode.c" "${TC}/src/ecc.c" "${TC}/src/ecc_dh.c" "${TC}/src/utils.c"
                       INCLUDE_DIRS "include" "lab"
                       PRIV_INCLUDE_DIRS "src"
                       PRIV_REQUIRES bootloader_support nvs_flash esp_sdr sdr_os esp_timer bt_br esp_wifi esp_netif
                       LDFRAGMENTS linker.lf)
include("${CMAKE_CURRENT_LIST_DIR}/settings.cmake")
br_headset_settings()
# A voice frame leaves 3.75 ms for everything.
set_source_files_properties(src/headset_call.c src/br_cipher.c src/cvsd.c src/msbc.c PROPERTIES COMPILE_OPTIONS "-O2")

target_include_directories(${COMPONENT_LIB} PRIVATE "${TC}/include" "${TC}/port")
target_compile_definitions(${COMPONENT_LIB} PRIVATE uECC_SUPPORTS_secp192r1=1 BRLAB_SSP_TRIAL=1)

if(CONFIG_BR_HEADSET_LAB)
    idf_component_get_property(lab_wifi lab_wifi COMPONENT_LIB)
    target_link_libraries(${COMPONENT_LIB} PRIVATE ${lab_wifi})
    # Optional speech for the 'mix' command: signed 16-bit little-endian mono, 8 kHz, at most 10 s.
    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/lab/voice_clip.raw")
        target_add_binary_data(${COMPONENT_LIB} "lab/voice_clip.raw" BINARY)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE BRLAB_VOICE_CLIP=1)
    endif()
endif()

# Generate a unique development key outside the source tree.
idf_build_get_property(project_dir PROJECT_DIR)
if(NOT BR_HEADSET_KEY_DIR)
    set(BR_HEADSET_KEY_DIR "${project_dir}/.local")
endif()
execute_process(COMMAND "${PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/local_key.py" "${BR_HEADSET_KEY_DIR}" COMMAND_ERROR_IS_FATAL ANY)
target_include_directories(${COMPONENT_LIB} PRIVATE "${BR_HEADSET_KEY_DIR}")
