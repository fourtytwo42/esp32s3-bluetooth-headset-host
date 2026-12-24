// SPDX-License-Identifier: AGPL-3.0-or-later
// The lab by default. Without CONFIG_BR_HEADSET_LAB, a small application that uses br_headset.h.
#include "esp_log.h"
#include "sdr_os.h"
#include "lab_shell.h"
#include "lab.h"
#include "example.h"

#ifdef CONFIG_BR_HEADSET_LAB
static void worker(void *arg){
    static const struct lab_shell lab={"Classic-Headset-1",br_headset_lab_run};
    lab_shell_run(&lab);
}
#endif
void app_main(void){
    sdr_os_init();
    esp_log_set_vprintf(sdr_console_vprintf);
#ifdef CONFIG_BR_HEADSET_LAB
    if(xTaskCreatePinnedToCore(worker,"inquiry",16384,NULL,5,NULL,1)!=pdPASS)
        sdr_console_printf("RAW allocation failed\n");
#else
    example_run();
#endif
}
