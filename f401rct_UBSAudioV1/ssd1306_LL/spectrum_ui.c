#include "spectrum_ui.h"

#include <stdio.h>
#include <string.h>

#define SPEC_BANDS          OLED_SPEC_BANDS
#define WF_MAX_ROWS         45      // Max history rows for full-screen waterfall

// 4x4 Bayer ordered dithering matrix for grayscale rendering on 1-bit OLED
static const uint8_t kBayer4x4[4][4] = {
    {  0, 128,  32, 160 },
    {192,  64, 224,  96 },
    { 48, 176,  16, 144 },
    {240, 112, 208,  80 }
};

// Static buffers to avoid overflowing the 2 KB thread stack
static uint8_t  s_peak_val[SPEC_BANDS];
static uint8_t  s_peak_hold[SPEC_BANDS];
static uint8_t  s_peak_fall[SPEC_BANDS];
static uint8_t  s_wf_buf[WF_MAX_ROWS][SPEC_BANDS];
static uint8_t  s_wf_head = 0;

static void Draw_FreqAxis(void) {
    ssd1306_Line(0, 55, 127, 55, White);

    // Ticks aligned with bands: 100 Hz (0), 1 kHz (16), 4 kHz (26), 8 kHz (31)
    ssd1306_Line(1,   55, 1,   57, White);
    ssd1306_Line(65,  55, 65,  57, White);
    ssd1306_Line(105, 55, 105, 57, White);
    ssd1306_Line(125, 55, 125, 57, White);

    ssd1306_SetCursor(0, 56);
    ssd1306_WriteString("100", Font_6x8, White);

    ssd1306_SetCursor(35, 56);
    ssd1306_WriteString("400", Font_6x8, White);

    ssd1306_SetCursor(60, 56);
    ssd1306_WriteString("1k", Font_6x8, White);

    ssd1306_SetCursor(82, 56);
    ssd1306_WriteString("2k", Font_6x8, White);

    ssd1306_SetCursor(100, 56);
    ssd1306_WriteString("4k", Font_6x8, White);

    ssd1306_SetCursor(115, 56);
    ssd1306_WriteString("8k", Font_6x8, White);
}

static void Draw_WaterfallArea(uint8_t y_start, uint8_t y_end, uint8_t dom_idx) {
    uint8_t rows = (uint8_t)(y_end - y_start + 1);
    if (rows > WF_MAX_ROWS) rows = WF_MAX_ROWS;

    for (uint8_t r = 0; r < rows; r++) {
        uint8_t wf_idx = (uint8_t)((s_wf_head + r) % WF_MAX_ROWS);
        uint8_t py = (uint8_t)(y_start + r);

        for (uint8_t i = 0; i < SPEC_BANDS; i++) {
            uint8_t val = s_wf_buf[wf_idx][i];
            if (val < 20) continue; // Noise floor gate

            uint8_t x0 = (uint8_t)(i * 4);
            for (uint8_t dx = 0; dx < 4; dx++) {
                uint8_t px = (uint8_t)(x0 + dx);
                if (val > kBayer4x4[py & 3u][px & 3u]) {
                    ssd1306_DrawPixel(px, py, White);
                }
            }
        }
    }

    // Dominant frequency cursor on the newest (top) row
    uint8_t mx = (uint8_t)(dom_idx * 4 + 1);
    ssd1306_DrawPixel(mx,     y_start, White);
    ssd1306_DrawPixel(mx + 1, y_start, White);
}

void Spectrum_Reset(void) {
    memset(s_peak_val,  0, sizeof(s_peak_val));
    memset(s_peak_hold, 0, sizeof(s_peak_hold));
    memset(s_peak_fall, 0, sizeof(s_peak_fall));
    memset(s_wf_buf,    0, sizeof(s_wf_buf));
    s_wf_head = 0;
}

void Spectrum_ProcessAndDraw(const oled_spec_frame_t *frame, DemoMode_t mode) {
    if (frame == NULL) {
        return;
    }

    uint8_t dom_idx = 0;
    uint8_t max_val = 0;

    // Update peak-hold caps (hold delay + accelerating gravity) and find dominant band
    for (uint8_t i = 0; i < SPEC_BANDS; i++) {
        uint8_t v = frame->bins[i];
        if (v > max_val) {
            max_val = v;
            dom_idx = i;
        }

        if (v >= s_peak_val[i]) {
            s_peak_val[i]  = v;
            s_peak_hold[i] = 10;
            s_peak_fall[i] = 2;
        } else if (s_peak_hold[i] > 0) {
            s_peak_hold[i]--;
        } else {
            if (s_peak_val[i] > s_peak_fall[i]) {
                s_peak_val[i] = (uint8_t)(s_peak_val[i] - s_peak_fall[i]);
            } else {
                s_peak_val[i] = 0;
            }
            if (s_peak_fall[i] < 20) s_peak_fall[i] += 2;
        }
    }

    // Push current frame into the circular waterfall buffer
    s_wf_head = (s_wf_head == 0) ? (WF_MAX_ROWS - 1) : (uint8_t)(s_wf_head - 1);
    memcpy(s_wf_buf[s_wf_head], frame->bins, SPEC_BANDS);

    int16_t db = frame->peak_db;
    if (db < -99) db = -99;
    if (db > 0)   db = 0;
    uint8_t triggered = (max_val >= TRIGGER_THRESHOLD) ? 1 : 0;

    ssd1306_Fill(Black);

    // Header bar: strictly 21 chars (126 px), e.g. "P:1.85k -12dB [SPEC]!"
    char hdr[24];
    char freq_str[8];
    uint32_t hz = (frame->peak_freq_hz >= 0.5f) ? (uint32_t)(frame->peak_freq_hz + 0.5f) : 0u;

    if (hz == 0u) {
        snprintf(freq_str, sizeof(freq_str), "---  ");
    } else if (hz < 1000u) {
        snprintf(freq_str, sizeof(freq_str), "%3uHz", (unsigned)hz);
    } else {
        if (hz > 9990u) hz = 9990u;
        uint32_t k100 = (hz + 5u) / 10u;
        snprintf(freq_str, sizeof(freq_str), "%u.%02uk",
                 (unsigned)(k100 / 100u), (unsigned)(k100 % 100u));
    }

    const char *tag = (mode == DEMO_MODE_SPECTRUM) ? "SPEC" :
                      (mode == DEMO_MODE_DUAL)     ? "DUAL" : "WATR";

    snprintf(hdr, sizeof(hdr), "P:%s %3ddB [%s]%c",
             freq_str, (int)db, tag, triggered ? '!' : ' ');

    ssd1306_SetCursor(0, 0);
    ssd1306_WriteString(hdr, Font_6x8, White);
    ssd1306_Line(0, 9, 127, 9, White);

    if (mode == DEMO_MODE_SPECTRUM) {
        const uint8_t y_base = 54;
        const uint8_t max_h  = 43;
        uint8_t trig_y = (uint8_t)(y_base - ((uint16_t)TRIGGER_THRESHOLD * max_h) / 255u);

        for (uint8_t i = 0; i < SPEC_BANDS; i++) {
            uint8_t x  = (uint8_t)(i * 4);
            uint8_t h  = (uint8_t)(((uint16_t)frame->bins[i] * max_h) / 255u);
            uint8_t ph = (uint8_t)(((uint16_t)s_peak_val[i] * max_h) / 255u);

            if (h > 0) {
                ssd1306_FillRectangle(x, (uint8_t)(y_base - h + 1), (uint8_t)(x + 2), y_base, White);
            }
            if (ph > 0) {
                uint8_t py = (uint8_t)(y_base - ph + 1);
                ssd1306_Line(x, py, (uint8_t)(x + 2), py, White);
            }

            // Dashed threshold line in the 1 px gaps between bars
            ssd1306_DrawPixel((uint8_t)(x + 3), trig_y, White);
        }

        // Dominant peak indicator above the loudest band
        uint8_t mx = (uint8_t)(dom_idx * 4);
        ssd1306_Line(mx, 10, (uint8_t)(mx + 2), 10, White);
        ssd1306_DrawPixel((uint8_t)(mx + 1), 11, White);

    } else if (mode == DEMO_MODE_DUAL) {
        // Top half: spectrum bars (y = 11..31)
        const uint8_t y_base = 31;
        const uint8_t max_h  = 21;

        for (uint8_t i = 0; i < SPEC_BANDS; i++) {
            uint8_t x  = (uint8_t)(i * 4);
            uint8_t h  = (uint8_t)(((uint16_t)frame->bins[i] * max_h) / 255u);
            uint8_t ph = (uint8_t)(((uint16_t)s_peak_val[i] * max_h) / 255u);

            if (h > 0) {
                ssd1306_FillRectangle(x, (uint8_t)(y_base - h + 1), (uint8_t)(x + 2), y_base, White);
            }
            if (ph > 0) {
                uint8_t py = (uint8_t)(y_base - ph + 1);
                ssd1306_Line(x, py, (uint8_t)(x + 2), py, White);
            }
        }

        // Bottom half: waterfall (y = 33..54)
        ssd1306_Line(0, 32, 127, 32, White);
        Draw_WaterfallArea(33, 54, dom_idx);

    } else {
        Draw_WaterfallArea(10, 54, dom_idx);
    }

    Draw_FreqAxis();

    ssd1306_UpdateScreen();
}