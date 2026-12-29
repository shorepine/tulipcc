// Works around a startup race in ESP-IDF 5.4.1 that makes some builds crash on
// every boot, usually in esp_clk_init(). Upstream fixed it in espressif/esp-idf
// c8447b51e2; once we build with an IDF that has that commit, delete this file
// and the --wrap options in the two esp32_common.cmake files.
//
// Early in startup, IDF changes the flash and PSRAM clock from code in IRAM. If
// a cache line is still loading from flash then, a garbled copy stays in the
// cache and the CPU later runs it. A load can still be going because the CPU
// fetches past a function's return, into the next line. So whether it happens
// depends on where the functions called just before end up: a change anywhere
// can set it off.
//
// These run in place of the two functions that make those changes, through the
// linker's --wrap. Both are called before the second core starts, so once these
// are running from IRAM nothing new starts to load. A load measured under 150
// CPU cycles on an AMYboard, so 20 us leaves plenty of room.

#include <stdbool.h>
#include "esp_attr.h"
#include "esp_rom_sys.h"

#define CACHE_LOAD_WAIT_US 20

void __real_mspi_timing_flash_tuning(void);
void __real_mspi_timing_enter_low_speed_mode(bool control_spi1);

// Called by call_start_cpu0(), after esp_rtc_init(), which is in flash. IDF's
// version is empty unless flash timing needs tuning, as it does at 120 MHz.
void IRAM_ATTR __wrap_mspi_timing_flash_tuning(void) {
    esp_rom_delay_us(CACHE_LOAD_WAIT_US);
    __real_mspi_timing_flash_tuning();
}

// Called by esp_psram_impl_enable(), after esp_psram_init(), which is in flash.
// This one changes the clock at 80 MHz too. Calls from inside
// mspi_timing_tuning.c, as for sleep, don't come through here.
void IRAM_ATTR __wrap_mspi_timing_enter_low_speed_mode(bool control_spi1) {
    esp_rom_delay_us(CACHE_LOAD_WAIT_US);
    __real_mspi_timing_enter_low_speed_mode(control_spi1);
}
