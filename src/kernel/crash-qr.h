#ifndef GINT_CRASH_QR_INTERNAL
#define GINT_CRASH_QR_INTERNAL
#include <stdbool.h>
#include <stdint.h>

/* Assembly layout: 24 words followed by a validity marker. */
extern volatile uint32_t gint_crash_context[25];
bool gint_crash_draw(uint32_t code);
#endif
