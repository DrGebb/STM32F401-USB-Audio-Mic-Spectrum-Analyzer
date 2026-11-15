#include "app_main.h"
#include "audio_thread.h"
 
#define AUDIO_SAMPLES_PER_MS   16U
// Буфер 512, старт при 256. Цель между ними и кратна 16 (без неполных записей).
#define AUDIO_QUEUE_TARGET     (24U * AUDIO_SAMPLES_PER_MS)   // 384 сэмпла = 24 мс

// 1 кГц, 16 кГц дискретизации, амплитуда 16000: ровно один период на 16 сэмплов.
static const int16_t tone_1khz[AUDIO_SAMPLES_PER_MS] = {
        0,   6123,  11314,  14782,  16000,  14782,  11314,   6123,
        0,  -6123, -11314, -14782, -16000, -14782, -11314,  -6123,
};
 
volatile audio_dbg_t audio_dbg;
 
static volatile bool g_audio_recording = false;
 
void audio_on_record_start(void)
{
    g_audio_recording = true;
    audio_dbg.recording = 1U;
    audio_dbg.start_cnt++;
    audio_dbg.pending_min = 0xFFFFFFFFU;     // restart min/max statistics
    audio_dbg.pending_max = 0U;
}
 
void audio_on_record_stop(void)
{
    g_audio_recording = false;
    audio_dbg.recording = 0U;
    audio_dbg.stop_cnt++;
}
 
static void audio_thread(void *arg)
{
    (void)arg;
 
    audio_dbg.init_status    = (int32_t)USBD_Initialize(0);
    audio_dbg.connect_status = (int32_t)USBD_Connect(0);
 
    for (;;) {
        audio_dbg.loops++;
        audio_dbg.tick       = osKernelGetTickCount();
        audio_dbg.configured = USBD_Configured(0) ? 1U : 0U;
        audio_dbg.pending    = USBD_ADC_WrittenSamplesPending(0);
 
        if (audio_dbg.configured && g_audio_recording) {
            uint32_t p = audio_dbg.pending;
            if (p < audio_dbg.pending_min) { audio_dbg.pending_min = p; }
            if (p > audio_dbg.pending_max) { audio_dbg.pending_max = p; }
 
            // Top up the queue; host drains 48 samples/ms.
            while (USBD_ADC_WrittenSamplesPending(0) < AUDIO_QUEUE_TARGET) {
                int32_t r = USBD_ADC_WriteSamples(0, tone_1khz, (int32_t)AUDIO_SAMPLES_PER_MS);
                audio_dbg.last_write_ret = r;
                audio_dbg.write_calls++;
                if (r <= 0) {
                    audio_dbg.write_errors++;
                    break;                   // buffer full or error
                }
                audio_dbg.write_samples += (uint32_t)r;
            }
        }
        osDelay(1);
    }
}
 
void audio_thread_start(void)
{
    const osThreadAttr_t attr = {
        .name       = "audio",
        .stack_size = 1024,
        .priority   = osPriorityNormal,
    };
    osThreadNew(audio_thread, NULL, &attr);
}
 
void Task_EventRecord(void *arg) {

    (void) arg;


    while (1) {

        
        osDelay(100);
    
    }


}


void app_main() {

  NVIC_SetPriorityGrouping (3);

  //HSE_SetPLLI2S_16kHz();
 // I2S_Init();
 
  osKernelInitialize();
  audio_thread_start();
  osThreadNew(Task_EventRecord, NULL, NULL);
  
  osKernelStart();
    
  while (1) {
    
  } 
        
}
  
