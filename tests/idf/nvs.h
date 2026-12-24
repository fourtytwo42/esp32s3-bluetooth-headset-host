// SPDX-License-Identifier: AGPL-3.0-or-later
// Just enough of ESP-IDF to test bond_store.c on a computer. nvs_* keep their data in bond_test.c.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef int esp_err_t;
typedef int nvs_handle_t;
typedef struct { size_t free_entries; } nvs_stats_t;
enum { ESP_OK=0,ESP_ERR_INVALID_SIZE=0x104,ESP_ERR_NVS_NOT_FOUND=0x1102 };
enum { NVS_READONLY,NVS_READWRITE };
esp_err_t nvs_open(const char *space,int mode,nvs_handle_t *out);
void nvs_close(nvs_handle_t h);
esp_err_t nvs_commit(nvs_handle_t h);
esp_err_t nvs_get_blob(nvs_handle_t h,const char *key,void *out,size_t *len);
esp_err_t nvs_set_blob(nvs_handle_t h,const char *key,const void *in,size_t len);
esp_err_t nvs_get_str(nvs_handle_t h,const char *key,char *out,size_t *len);
esp_err_t nvs_set_str(nvs_handle_t h,const char *key,const char *in);
esp_err_t nvs_get_u8(nvs_handle_t h,const char *key,uint8_t *out);
esp_err_t nvs_set_u8(nvs_handle_t h,const char *key,uint8_t in);
esp_err_t nvs_erase_key(nvs_handle_t h,const char *key);
esp_err_t nvs_get_stats(const char *part,nvs_stats_t *out);
