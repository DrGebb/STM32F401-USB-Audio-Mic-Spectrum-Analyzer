#include "mic_fft.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>

#include "cmsis_os2.h"
#include "stm32f4xx.h"      /* DWT, CoreDebug, __DMB, __get_PRIMASK */
#include "arm_math.h"       /* CMSIS-DSP: arm_rfft_fast_f32, arm_cmplx_mag_f32, arm_cos_f32 */

#define FFT_PI      3.14159265f
#define RING_LEN    1024U                   /* power of two, 2 * FFT_N */
#define RING_MASK   (RING_LEN - 1U)

/* ---- Data -------------------------------------------------------------- */
static int16_t           g_ring[RING_LEN];  /* last 1024 mono samples                    */
static volatile uint32_t g_ring_head;       /* total samples written (wraps at 2^32)     */
static uint32_t          g_blk_cnt;         /* blocks pushed, used for the hop counter   */
static osThreadId_t      g_fft_tid;

static float32_t g_window[FFT_N];           /* Hann window (periodic)                    */
static float32_t g_in[FFT_N];               /* windowed input (arm_rfft_fast modifies it) */
static float32_t g_out[FFT_N];              /* packed complex spectrum                   */
static float32_t g_mag[FFT_N / 2U];         /* magnitude per bin                         */
static arm_rfft_fast_instance_f32 g_rfft;

volatile fft_result_t g_fft;

/* ---- OLED spectrum mapping & thread-safe handoff ----------------------- */
typedef struct {
    uint16_t  b0;
    uint16_t  b1;
    float32_t frac; /* >= 0: linear interp between b0 & b1; < 0: max over [b0..b1] */
} oled_band_map_t;

static oled_band_map_t   s_band_map[OLED_SPEC_BANDS];
static oled_spec_frame_t s_oled_accum;
static float32_t         s_oled_accum_amp;
static volatile bool     s_oled_has_data = false;

static void oled_init_band_map(void)
{
    const float32_t df      = (float32_t)FFT_FS_HZ / (float32_t)FFT_N;
    const uint16_t  max_bin = (uint16_t)((FFT_N / 2U) - 1U);
    const float32_t f_min   = 100.0f;
    const float32_t f_max   = 8000.0f;
    const float32_t ratio   = f_max / f_min;

    for (uint32_t i = 0U; i < OLED_SPEC_BANDS; i++) {
        float32_t exp_c  = (float32_t)i / (float32_t)(OLED_SPEC_BANDS - 1U);
        float32_t exp_lo = ((float32_t)i - 0.5f) / (float32_t)(OLED_SPEC_BANDS - 1U);
        float32_t exp_hi = ((float32_t)i + 0.5f) / (float32_t)(OLED_SPEC_BANDS - 1U);

        if (exp_lo < 0.0f) { exp_lo = 0.0f; }
        if (exp_hi > 1.0f) { exp_hi = 1.0f; }

        float32_t bin_c  = (f_min * powf(ratio, exp_c))  / df;
        float32_t bin_lo = (f_min * powf(ratio, exp_lo)) / df;
        float32_t bin_hi = (f_min * powf(ratio, exp_hi)) / df;

        if ((bin_hi - bin_lo) < 1.2f) {
            if (bin_c < 0.0f) { bin_c = 0.0f; }
            uint16_t  b0   = (uint16_t)bin_c;
            float32_t frac = bin_c - (float32_t)b0;
            if (b0 >= max_bin) {
                b0   = (uint16_t)(max_bin - 1U);
                frac = 1.0f;
            }
            s_band_map[i].b0   = b0;
            s_band_map[i].b1   = (uint16_t)(b0 + 1U);
            s_band_map[i].frac = frac;
        } else {
            int32_t b0 = (int32_t)floorf(bin_lo + 0.5f);
            int32_t b1 = (int32_t)floorf(bin_hi);
            if (b0 < 1)                { b0 = 1; }
            if (b1 < b0)               { b1 = b0; }
            if (b0 > (int32_t)max_bin) { b0 = (int32_t)max_bin; }
            if (b1 > (int32_t)max_bin) { b1 = (int32_t)max_bin; }
            s_band_map[i].b0   = (uint16_t)b0;
            s_band_map[i].b1   = (uint16_t)b1;
            s_band_map[i].frac = -1.0f;
        }
    }
}

static void oled_pack_and_push_frame(float32_t peak_freq, float32_t peak_amp)
{
    /* Full-scale int16 sine (A = 32768) gives Hann FFT magnitude = 32768 * FFT_N / 4 */
    const float32_t mag_fs  = 8192.0f * (float32_t)FFT_N;
    const float32_t db_span = OLED_DB_MAX - OLED_DB_MIN;
    uint8_t band_vals[OLED_SPEC_BANDS];

    for (uint32_t i = 0U; i < OLED_SPEC_BANDS; i++) {
        const oled_band_map_t *m = &s_band_map[i];
        float32_t mag;

        if (m->frac >= 0.0f) {
            mag = g_mag[m->b0] * (1.0f - m->frac) + g_mag[m->b1] * m->frac;
        } else {
            mag = g_mag[m->b0];
            for (uint16_t b = (uint16_t)(m->b0 + 1U); b <= m->b1; b++) {
                if (g_mag[b] > mag) {
                    mag = g_mag[b];
                }
            }
        }

        float32_t db   = 20.0f * log10f((mag + 1e-6f) / mag_fs);
        float32_t norm = (db - OLED_DB_MIN) / db_span;
        if (norm < 0.0f) { norm = 0.0f; }
        if (norm > 1.0f) { norm = 1.0f; }
        band_vals[i] = (uint8_t)(norm * 255.0f + 0.5f);
    }

    float32_t peak_db_f = 20.0f * log10f((peak_amp + 1e-3f) / 32768.0f);
    if (peak_db_f < -99.0f) { peak_db_f = -99.0f; }
    if (peak_db_f >   0.0f) { peak_db_f =   0.0f; }
    int16_t peak_db = (int16_t)peak_db_f;

    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (!s_oled_has_data) {
        for (uint32_t i = 0U; i < OLED_SPEC_BANDS; i++) {
            s_oled_accum.bins[i] = band_vals[i];
        }
        s_oled_accum.peak_freq_hz = peak_freq;
        s_oled_accum.peak_db      = peak_db;
        s_oled_accum_amp          = peak_amp;
        s_oled_has_data           = true;
    } else {
        for (uint32_t i = 0U; i < OLED_SPEC_BANDS; i++) {
            if (band_vals[i] > s_oled_accum.bins[i]) {
                s_oled_accum.bins[i] = band_vals[i];
            }
        }
        if (peak_amp >= s_oled_accum_amp) {
            s_oled_accum_amp          = peak_amp;
            s_oled_accum.peak_db      = peak_db;
            s_oled_accum.peak_freq_hz = peak_freq;
        }
    }
    s_oled_accum.lost_overrun = g_fft.lost + g_fft.overrun;
    s_oled_accum.seq++;
    __set_PRIMASK(primask);
}

bool mic_fft_take_oled_frame(oled_spec_frame_t *out)
{
    if (out == NULL) {
        return false;
    }

    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    bool ready = s_oled_has_data;
    if (ready) {
        *out = s_oled_accum;
        s_oled_has_data = false;
    }
    __set_PRIMASK(primask);

    return ready;
}

/* ---- Called from the mic thread ---------------------------------------- */
void mic_fft_push_block(const int16_t *s, uint32_t n)
{
    uint32_t h = g_ring_head;

    for (uint32_t i = 0U; i < n; i++) {
        g_ring[(h + i) & RING_MASK] = s[i];
    }
    __DMB();                                /* data first, then publish the new head */
    g_ring_head = h + n;

    g_blk_cnt++;
    if (((g_blk_cnt % FFT_HOP_BLOCKS) == 0U) && (g_fft_tid != NULL)) {
        (void)osThreadFlagsSet(g_fft_tid, 1U);
    }
}

/* ---- FFT thread -------------------------------------------------------- */
static void mic_fft_thread(void *arg)
{
    (void)arg;

    uint32_t last_head = 0U;
    bool     primed    = false;

    /* cycle counter for the cycles field */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT       = 0U;
    DWT->CTRL        |= DWT_CTRL_CYCCNTENA_Msk;

    (void)arm_rfft_fast_init_f32(&g_rfft, FFT_N);
    oled_init_band_map();

    for (uint32_t i = 0U; i < FFT_N; i++) {
        g_window[i] = 0.5f - 0.5f * arm_cos_f32(2.0f * FFT_PI * (float32_t)i / (float32_t)FFT_N);
    }

    for (;;) {
        (void)osThreadFlagsWait(1U, osFlagsWaitAny, osWaitForever);

        uint32_t head = g_ring_head;
        __DMB();

        if (!primed) {                      /* wait until a full window exists */
            if (head < FFT_N) { continue; }
            primed    = true;
            last_head = head - FFT_HOP_SAMPLES;
        }

        if ((head - last_head) > FFT_HOP_SAMPLES) {
            g_fft.lost++;                   /* thread was late, at least one frame skipped */
        }
        last_head = head;

        uint32_t t0    = DWT->CYCCNT;
        uint32_t start = head - FFT_N;      /* oldest sample of the window */

        /* copy the last FFT_N samples and apply the window in one pass */
        for (uint32_t i = 0U; i < FFT_N; i++) {
            g_in[i] = (float32_t)g_ring[(start + i) & RING_MASK] * g_window[i];
        }

        /* the writer may overwrite the window start only after FFT_N more samples */
        __DMB();
        if ((g_ring_head - head) > FFT_N) {
            g_fft.overrun++;
            continue;
        }

        arm_rfft_fast_f32(&g_rfft, g_in, g_out, 0U);
        g_out[1] = 0.0f;                    /* packed format: out[1] is the Nyquist real part, drop it */
        arm_cmplx_mag_f32(g_out, g_mag, FFT_N / 2U);

        /* peak search, skipping low bins, leaving room for k-1 and k+1 */
        uint32_t  k = FFT_MIN_BIN;
        float32_t m = g_mag[k];
        for (uint32_t i = FFT_MIN_BIN + 1U; i < ((FFT_N / 2U) - 1U); i++) {
            if (g_mag[i] > m) {
                m = g_mag[i];
                k = i;
            }
        }

        /* Hann window: a sine of amplitude A gives a peak of about A * N / 4 */
        float32_t amp  = 4.0f * m / (float32_t)FFT_N;
        float32_t freq = 0.0f;

        if (amp >= FFT_MIN_AMP) {
            /* parabolic interpolation on the log magnitude of bins k-1, k, k+1 */
            float32_t a   = logf(g_mag[k - 1U] + 1e-9f);
            float32_t b   = logf(g_mag[k]      + 1e-9f);
            float32_t c   = logf(g_mag[k + 1U] + 1e-9f);
            float32_t den = a - 2.0f * b + c;
            float32_t d   = 0.0f;

            if (den < -1e-9f) {
                d = 0.5f * (a - c) / den;
            }
            if (d >  0.5f) { d =  0.5f; }
            if (d < -0.5f) { d = -0.5f; }

            freq = ((float32_t)k + d) * FFT_FS_HZ / (float32_t)FFT_N;
        }

        g_fft.freq_hz = freq;
        g_fft.amp     = amp;
        g_fft.bin     = k;
        g_fft.cycles  = DWT->CYCCNT - t0;
        g_fft.frames++;

        oled_pack_and_push_frame(freq, amp);
    }
}

void mic_fft_start(void)
{
    const osThreadAttr_t attr = {
        .name       = "fft",
        .priority   = osPriorityNormal,     /* below the mic thread (osPriorityHigh) */
        .stack_size = 2048U
    };
    g_fft_tid = osThreadNew(mic_fft_thread, NULL, &attr);
}