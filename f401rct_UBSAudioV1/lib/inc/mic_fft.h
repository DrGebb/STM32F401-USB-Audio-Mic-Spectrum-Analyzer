#ifndef MIC_FFT_H
#define MIC_FFT_H

#include <stdint.h>
#include <stdbool.h>

#define OLED_SPEC_BANDS     32U
#define OLED_DB_MIN         (-66.0f)    /* Noise floor mapped to 0 px   */
#define OLED_DB_MAX         (-6.0f)     /* Upper limit mapped to 100%   */

typedef struct {
    uint8_t  bins[OLED_SPEC_BANDS];     /* 32 log bands (100 Hz..8 kHz), 0..255 */
    float    peak_freq_hz;              /* Interpolated peak freq (0 = silence) */
    int16_t  peak_db;                   /* Peak level in dBFS (-99..0)          */
    uint32_t lost_overrun;              /* Sum of lost + overrun counters       */
    uint32_t seq;                       /* Incrementing FFT frame counter       */
} oled_spec_frame_t;

bool mic_fft_take_oled_frame(oled_spec_frame_t *out);


/* ---- Parameters ------------------------------------------------------- */
#define FFT_N              512U       /* window length, power of two (512 -> 31.25 Hz per bin)   */
#define FFT_FS_HZ          16000.0f   /* sample rate of the mic stream                           */
#define FFT_BLOCK_SAMPLES  64U        /* mono samples per mic block (= MONO_PER_BUF)             */
#define FFT_HOP_BLOCKS     4U         /* new FFT every 4 blocks = 256 samples = 16 ms (50% overlap) */
#define FFT_HOP_SAMPLES    (FFT_HOP_BLOCKS * FFT_BLOCK_SAMPLES)

#define FFT_MIN_BIN        3U         /* ignore bins below this (DC / rumble): 3 * 31.25 = ~94 Hz */
#define FFT_MIN_AMP        100.0f     /* peak amplitude (int16 counts) below which freq_hz = 0   */

/* ---- Result, watch it in Live Watch ------------------------------------ */
typedef struct {
    float    freq_hz;   /* dominant frequency, Hz (0 = too quiet)                      */
    float    amp;       /* approx. amplitude of the peak, int16 counts                 */
    uint32_t bin;       /* index of the peak bin                                       */
    uint32_t frames;    /* number of computed frames                                   */
    uint32_t lost;      /* frames skipped because the FFT thread was late              */
    uint32_t overrun;   /* frames discarded because the ring was overwritten mid-copy  */
    uint32_t cycles;    /* CPU cycles spent on one frame (copy + FFT + peak search)    */
} fft_result_t;

extern volatile fft_result_t g_fft;

/* Create the FFT thread. Call once, before the mic thread starts pushing blocks. */
void mic_fft_start(void);

/* Call from the mic thread for every processed mono block (n = FFT_BLOCK_SAMPLES).
   Copies the block into the ring and wakes the FFT thread every FFT_HOP_BLOCKS blocks. */
void mic_fft_push_block(const int16_t *s, uint32_t n);

#endif /* MIC_FFT_H */