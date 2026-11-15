#ifndef SPECTRUM_UI_H
#define SPECTRUM_UI_H

#include <stdint.h>
#include "ssd1306_conf.h"
#include "ssd1306.h"
#include "ssd1306_fonts.h"
#include "mic_fft.h" // For the oled_spec_frame_t type

#ifdef __cplusplus
extern "C" {
#endif

// Trigger indicator threshold (0–255, ~72% of height)
#ifndef TRIGGER_THRESHOLD
#define TRIGGER_THRESHOLD   185
#endif

typedef enum {
DEMO_MODE_SPECTRUM  = 0,
DEMO_MODE_DUAL      = 1,
DEMO_MODE_WATERFALL = 2,
DEMO_MODE_COUNT
} DemoMode_t;

/**
* @brief Resets internal buffers (peak hold and waterfall history). 
*/
void Spectrum_Reset(void);

/**
* @brief Updates peak/waterfall state and draws a frame on the SSD1306. 
* @param frame Pointer to the prepared spectrum frame from mic_fft. 
* @param mode  Display mode (spectrum / dual / waterfall). 
*/
void Spectrum_ProcessAndDraw(const oled_spec_frame_t *frame, DemoMode_t mode);

#ifdef __cplusplus
}
#endif

#endif // SPECTRUM_UI_H