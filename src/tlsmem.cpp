// Puts the secure connection's memory in PSRAM, for boards short of internal memory.
// The update check to GitHub fails there otherwise ("No answer (-1)"). A board turns
// this on with -Wl,--wrap=esp_mbedtls_mem_calloc in platformio.ini; without that
// flag nothing here is used.
#include <esp_heap_caps.h>
#include <stddef.h>

extern "C" void* __wrap_esp_mbedtls_mem_calloc(size_t count, size_t size) {
    return heap_caps_calloc_prefer(count, size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                   MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
