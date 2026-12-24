#pragma once
#include <string.h>
enum { ESP_MAC_BT };
static inline int esp_read_mac(uint8_t *m,int type){(void)type;memcpy(m,(uint8_t[6]){2,0,0,0,0,1},6);return 0;}
