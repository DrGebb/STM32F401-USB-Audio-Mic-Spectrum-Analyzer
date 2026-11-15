#include "app_main.h"
#include "audio_thread.h"
#include "cmsis_os2.h"
 
osThreadId_t              g_mic_tid;
static volatile bool      g_audio_recording = false;
static volatile bool      g_prefill_req     = false;
volatile uint32_t         mic_overrun, mic_dropped;
volatile audio_dbg_t      audio_dbg;

// Gain: 1.0f = no change, 8.0f ≈ +18 dB, 16.0f ≈ +24 dB. Fractional values ​​are permitted.
#define MIC_GAIN            14.0f
#define MIC_GAIN_Q8         ((int32_t)(MIC_GAIN * 256.0f))

// High-pass filter cutoff for the DC component: fc ≈ 16000 / (2π · 2^SHIFT)
// 7 → ~20 Гц, 8 → ~10 Гц, 6 → ~40 Гц
#define MIC_DC_SHIFT        7

_Static_assert(MIC_GAIN_Q8 > 0 && MIC_GAIN_Q8 <= 32768, "MIC_GAIN must be in 0..128");

static int32_t       g_dc_q8;                 //estimation of the DC component, Q8 format
static bool          g_dc_init;
volatile uint32_t    mic_clip;                // how many times the limit was triggered


void audio_on_record_start(void)
{
    g_audio_recording = true;
    g_prefill_req     = true;           // mic_thread will place the silence into the queue
    audio_dbg.recording = 1U;
    audio_dbg.start_cnt++;
    audio_dbg.pending_min = 0xFFFFFFFFU;
    audio_dbg.pending_max = 0U;
}

void audio_on_record_stop(void)
{
    g_audio_recording = false;
    audio_dbg.recording = 0U;
    audio_dbg.stop_cnt++;
}

//MIC Task
osThreadAttr_t mic_attr = {
    .name = "mic",
    .priority = osPriorityHigh,
    .stack_size = 1024 
};

static void mic_thread(void *arg)
{
    (void)arg;
    static const int16_t silence[MONO_PER_BUF] = {0};
    int16_t mono[MONO_PER_BUF];

    g_mic_tid = osThreadGetId();                       //before starting I2S, so that there’s someone for the IRQ to send flags to

    audio_dbg.init_status    = (int32_t)USBD_Initialize(0);
    audio_dbg.connect_status = (int32_t)USBD_Connect(0);

    I2S_Init();                                       

    for (;;) {
        uint32_t f = osThreadFlagsWait(FLAG_BUF_A | FLAG_BUF_B, osFlagsWaitAny, osWaitForever);
        if (f & osFlagsError) { continue; }            //most significant bit = error code

        if ((f & FLAG_BUF_A) && (f & FLAG_BUF_B)) { mic_overrun++; }

        audio_dbg.configured = USBD_Configured(0) ? 1U : 0U;
        audio_dbg.pending    = USBD_ADC_WrittenSamplesPending(0);

        if (g_audio_recording && g_prefill_req) {
            g_prefill_req = false;
            for (uint32_t n = 0; n < PREFILL_SAMPLES; n += MONO_PER_BUF) {
                (void)USBD_ADC_WriteSamples(0, silence, (int32_t)MONO_PER_BUF);
            }
        }

        for (int b = 0; b < 2; b++) {
            if (!(f & (b ? FLAG_BUF_B : FLAG_BUF_A))) { continue; }

            const volatile int16_t *src = b ? buffer_dma_B : buffer_dma_A;

            //for (uint32_t i = 0; i < MONO_PER_BUF; i++) { mono[i] = src[2U * i]; }   //even = L

            for (uint32_t i = 0; i < MONO_PER_BUF; i++) {
                int32_t s = src[2U * i];                       // even = L, int16 → int32

                if (!g_dc_init) { g_dc_q8 = s << 8; g_dc_init = true; }
                g_dc_q8 += ((s << 8) - g_dc_q8) >> MIC_DC_SHIFT;   // slowly keeping an eye on DC
                s -= (g_dc_q8 >> 8);                               // DC was removed

                int32_t v = (s * MIC_GAIN_Q8) >> 8;                // gain
                int32_t o = __SSAT(v, 16);                         // saturation instead of overflow
                if (o != v) { mic_clip++; }
                mono[i] = (int16_t)o;
            }


            mic_fft_push_block(mono, MONO_PER_BUF);

            if (g_audio_recording) {
                int32_t r = USBD_ADC_WriteSamples(0, mono, (int32_t)MONO_PER_BUF);
                audio_dbg.write_calls++;
                if (r < (int32_t)MONO_PER_BUF) { mic_dropped++; audio_dbg.write_errors++; }
                else                           { audio_dbg.write_samples += (uint32_t)r; }

                uint32_t p = audio_dbg.pending;
                if (p < audio_dbg.pending_min) { audio_dbg.pending_min = p; }
                if (p > audio_dbg.pending_max) { audio_dbg.pending_max = p; }
            }
        }
    }
}



//OLED Task
     const osThreadAttr_t oled_attr = {
        .name       = "oled",
        .priority   = osPriorityBelowNormal,
        .stack_size = 1024
    };

void oled_tread(void *argument) {
    (void)argument;

    I2C_LL_Init_test();
    ssd1306_Init();
    ssd1306_Fill(Black);
    ssd1306_UpdateScreen();
    ssd1306_SetContrast(0x50);

    oled_spec_frame_t fft_frame;
    const uint32_t ticks_per_mode = 8u * osKernelGetTickFreq(); // Switch mode every 8 s

    while (1) {
        if (mic_fft_take_oled_frame(&fft_frame)) {
            //DemoMode_t mode = (DemoMode_t)((osKernelGetTickCount() / ticks_per_mode) % DEMO_MODE_COUNT);
            Spectrum_ProcessAndDraw(&fft_frame, DEMO_MODE_SPECTRUM);
            osDelay(15); // ~20-25 FPS together with ~27 ms I2C transfer at 400 kHz
        } else {
            osDelay(10);
        }
    }
}





void app_main() {

    NVIC_SetPriorityGrouping (3);

    HSE_SetPLLI2S_16kHz();

    osKernelInitialize();
    mic_fft_start();
    osThreadNew(mic_thread, NULL, &mic_attr);
    osThreadNew( oled_tread, NULL, &oled_attr);
  
    osKernelStart();
    
    while (1) {
        
    } 
        
}
  
