#pragma once
#include <stdlib.h>
static inline void esp_fill_random(void *to,size_t n){for(size_t i=0;i<n;i++)((uint8_t *)to)[i]=rand();}
