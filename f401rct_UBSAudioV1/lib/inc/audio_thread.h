#ifndef AUDIO_THREAD_H
#define AUDIO_THREAD_H

#include <stdint.h>

// Debug snapshot: add `audio_dbg` to Live Watch / Variables and look at it while running.
typedef struct {
    // lifecycle
    int32_t  init_status;        // return of USBD_Initialize(0): 0 = usbOK
    int32_t  connect_status;     // return of USBD_Connect(0):    0 = usbOK
    uint32_t start_cnt;          // USBD_ADC0_RecordStart calls
    uint32_t stop_cnt;           // USBD_ADC0_RecordStop calls
    uint32_t recording;          // 1 between RecordStart and RecordStop
    // thread
    uint32_t loops;              // thread iterations (should grow ~1000/s)
    uint32_t tick;               // osKernelGetTickCount() at last iteration
    uint32_t configured;         // USBD_Configured(0) at last iteration
    // data path
    uint32_t pending;            // USBD_ADC_WrittenSamplesPending(0) at last iteration
    uint32_t pending_min;        // min/max of pending seen at loop start while recording
    uint32_t pending_max;        //   (min going to 0 = host drains faster than we fill)
    int32_t  last_write_ret;     // last return of USBD_ADC_WriteSamples (48 = ok, <0 = -usbStatus)
    uint32_t write_calls;
    uint32_t write_samples;      // total samples accepted
    uint32_t write_errors;       // calls that returned <= 0
} audio_dbg_t;

extern volatile audio_dbg_t audio_dbg;

void audio_thread_start(void);
void audio_on_record_start(void);   // call from USBD_ADC0_RecordStart
void audio_on_record_stop(void);    // call from USBD_ADC0_RecordStop

#endif