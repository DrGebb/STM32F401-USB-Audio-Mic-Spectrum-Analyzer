# STM32F401 I2S Microphone → USB Audio Device + Real-Time FFT Spectrum on OLED

A USB Audio Class (UAC1) microphone on a Black Pill (STM32F401): a digital I2S MEMS microphone is captured with DMA and streamed to the PC as a mono, 16 kHz, 16-bit isochronous IN stream. In parallel, the same audio feeds a real-time 512-point FFT whose spectrum is drawn on a 128×64 SSD1306 OLED. Bare-metal peripheral setup (LL, no HAL init code), CMSIS-RTX5 for threading, Arm MDK-Middleware for the USB stack.

## Toolchain & Environment

* **Environment:** VS Code (Keil Studio)
* **Toolchain:** Arm Compiler 6.24 (Keil MDK v6)
* **Build System:** CMSIS-Toolbox (`csolution` / `cbuild`)
* **Target MCU:** STM32F401RCT6 (LQFP64, 256 KB Flash, 64 KB RAM, hardware FPU ON)
* **RTOS:** RTX5 (CMSIS-RTOS2)
* **USB Stack:** Arm MDK-Middleware USB Device (ADC class) + project copy of `USBD_STM32.c/.h` (driver set to *Custom*)
* **DSP:** CMSIS-DSP (`arm_rfft_fast_f32`, `arm_cmplx_mag_f32`, `arm_cos_f32`)
* **Audio Sensor:** INMP441 (24-bit I2S MEMS Microphone, configured at 16 kHz mono)
* **Display:** SSD1306 128×64 OLED (I2C, `Font_6x8` for header/axis labels, `11x18` bitmap font for large text)
* **Indicator:** Onboard LED (`PC13`, active-low)

### Program size

```
Program Size: Code=31408  RO-data=10280  RW-data=200  ZI-data=32192
```

| Memory | Used | Available | Share |
|---|---|---|---|
| Flash (Code + RO-data + RW-data) | 41 888 B (~40.9 KB) | 256 KB | ~16 % |
| RAM (RW-data + ZI-data) | 32 392 B (~31.6 KB) | 64 KB | ~49 % |

RAM usage looks high because several threads (and the USB/FFT/OLED buffers) were given generous stack and buffer margins during development. It can be trimmed once the real worst-case stack usage of each thread is measured.

## Features

- Mono, 16-bit, **16 kHz** USB microphone (enumerates as a standard audio recording device, no driver needed on Windows)
- I2S master RX on SPI2, hardware double-buffered DMA, no CPU involvement in sampling
- DC-offset removal and fixed software gain with saturation (compile-time constants)
- Real-time 512-point `float32` FFT (CMSIS-DSP) with Hann windowing and log-parabolic sub-bin peak frequency estimation (runs continuously, independent of USB recording state)
- 128×64 OLED spectrum visualizer (100 Hz – 8 kHz log scale) with 32 bands, gravity peak-hold caps, threshold trigger, and optional 4×4 Bayer-dithered waterfall modes
- Three-tier RTX5 threading (`mic` > `fft` > `oled`) so blocking I2C display updates never disturb audio capture or DSP. Interrupt handlers only signal threads

## Hardware

| Item | Value |
|---|---|
| MCU | STM32F401 (Black Pill), HSE 25 MHz, SYSCLK 84 MHz |
| Microphone | I2S MEMS microphone, 24-bit data left-justified in a 32-bit slot (INMP441-class) |
| I2S peripheral | SPI2, master receive, Philips standard |
| I2S pins | PB12 = WS (LRCK), PB13 = CK (BCLK), PB15 = SD (data in), all AF5, very high speed |
| Mic L/R pin | tied to GND, so the mic drives the **left** slot |
| USB | OTG_FS, PA11 (D−) / PA12 (D+), device mode |
| DMA | DMA1 Stream 3, channel 0 (SPI2_RX) |
| OLED display | 128×64 monochrome SSD1306 on `I2C1` (7-bit addr `0x3C`, LL polling) |
| I2C1 pins & config | PB8 = SCL, PB9 = SDA, AF4, Open-Drain, internal pull-up, high speed, 400 kHz (`DUTYCYCLE_2`), analog filter ON, digital filter = 1 |

## Software stack

- Arm **MDK-Middleware USB** (Device, ADC class) + **CMSIS-RTX5**, built with CMSIS-Toolbox in VS Code
- USB Device driver: the project uses its own copy of `USBD_STM32.c/.h` (driver set to *Custom*), patched; the original pack files are left untouched
- Peripheral setup with **LL** (register-level style)
- **CMSIS-DSP** for the 512-point FFT pipeline
- **SSD1306 driver** (`afiskon/stm32-ssd1306` adapted to custom STM32 LL I2C)

## Threading and priority model

| Thread | Priority | Stack | Purpose |
|---|---|---|---|
| `mic_thread` | `osPriorityHigh` | 1024 B | Drains SPI2 DMA half-buffers, filters/gains audio, feeds USB and FFT ring |
| `mic_fft_thread` | `osPriorityNormal` | 2048 B | Runs 512-pt RFFT every 16 ms, tracks dominant peak, packs OLED frames |
| `oled_tread` | `osPriorityBelowNormal` | 1024 B | Renders spectrum/waterfall into RAM framebuffer and pushes it over `I2C1` |

Because `oled_tread` has the lowest priority, `mic_thread` and `mic_fft_thread` preempt blocking `I2C1` polling transfers whenever new audio arrives. As I2C master, the STM32 simply pauses `SCL` during preemption, which is fully compliant with I2C and the SSD1306 controller. The USB middleware thread uses a 4 KB stack (see Known issues).

## Clocks and the 16 kHz derivation

```
HSE 25 MHz
 ├─ main PLL : /25 (M) → 1 MHz × 336 (N) / 4 (P) = 84 MHz SYSCLK
 └─ PLLI2S   : /25 (M) → 1 MHz × 256 (N) / 5 (R) = 51.2 MHz I2SCLK
```

The M divider is shared by the main PLL and PLLI2S on the F401, so both must use the same value.

I2S with MCLK output disabled, data format `16B_EXTENDED` (16-bit data in a 32-bit channel frame):

```
Fs = I2SCLK / (64 · (2·I2SDIV + ODD))
   = 51.2 MHz / (64 · (2·25 + 0)) = 16 000 Hz
```

- `I2SDIV = 25`, `ODD = 0` (set manually with `LL_I2S_SetPrescalerLinear` / `LL_I2S_SetPrescalerParity`; this replaces `LL_I2S_AUDIOFREQ_16K`, which only exists as an input to `LL_I2S_Init`)
- Resulting bit clock CK = 16 000 × 64 = 1.024 MHz, WS = 16 kHz

## Data path

```
MEMS mic (24-bit ADC, 32-bit slot)
   │  SD / CK / WS
   ▼
SPI2 in I2S master RX  ── keeps the top 16 bits of each 32-bit slot ──► SPI2->DR (L, R, L, R ...)
   │  DMA request per half-word (32 000 per second, half of them useful)
   ▼
DMA1 Stream3, circular + double buffer
   ├─ buffer_dma_A [128 half-words = 64 frames = 4 ms]
   └─ buffer_dma_B [128 half-words = 64 frames = 4 ms]
   │  transfer-complete IRQ every 4 ms (CT bit says which buffer just finished)
   ▼
DMA1_Stream3_IRQHandler  → osThreadFlagsSet(mic thread, A or B)
   ▼
mic_thread (osPriorityHigh, stack 1 KB)
   · take even half-words (left channel)
   · remove DC (1st-order high-pass, ~20 Hz)
   · apply gain (MIC_GAIN = 14.0f), saturate to int16
   · 64 mono samples (4 ms)
   ├──────────────────────────────────────────────┐
   ▼ (only when g_audio_recording == true)        ▼ (always active)
USBD_ADC_WriteSamples()                    mic_fft_push_block()
   │  USB record buffer (512 samples = 32 ms)     │  lock-free ring (1024 int16 = 2 * FFT_N, __DMB())
   ▼                                              │  signals every 4 blocks (256 samples = 16 ms)
MDK-Middleware, every 1 ms:                       ▼
16 samples (32 bytes) → OTG_FS TX FIFO     mic_fft_thread (osPriorityNormal, stack 2 KB)
(no USB DMA on F401)                              · copy & apply Hann window (512 samples = 32 ms)
   │                                              · arm_rfft_fast_f32() + arm_cmplx_mag_f32() → 256 bins
   ▼                                              · log-parabolic peak interpolation → g_fft
Host IN token (isochronous)                       · map 256 bins → 32 log bands (100 Hz – 8 kHz) in dBFS
→ PC audio driver → application                   · peak-accumulate into oled_spec_frame_t
                                                  │
                                                  ▼  mic_fft_take_oled_frame() (~1.5 µs PRIMASK guard)
                                           oled_tread (osPriorityBelowNormal, stack 1 KB)
                                                  · update peak-hold caps (+ optional waterfall ring)
                                                  · render 128×64 framebuffer in RAM
                                                  · ssd1306_UpdateScreen() over I2C1 @ 400 kHz
```

Timing summary:

| Stage | Size | Duration |
|---|---|---|
| One DMA half-buffer | 128 half-words → 64 mono samples | 4 ms |
| USB frame | 16 samples = 32 bytes | 1 ms |
| USB record buffer | 512 samples | 32 ms |
| Start-up prefill (silence) | 384 samples | 24 ms |
| FFT window (`FFT_N`) | 512 samples (31.25 Hz/bin) | 32 ms |
| FFT hop (`FFT_HOP_BLOCKS = 4`) | 256 samples (50 % overlap) | 16 ms (62.5 Hz rate) |
| FFT compute (`g_fft.cycles`) | measured via `DWT->CYCCNT` | ~30k–45k cycles (~0.35–0.55 ms @ 84 MHz) |
| OLED frame (128×64) | ~1 130 bytes over `I2C1` @ 400 kHz + `osDelay(15)` | ~27 ms I2C + 15 ms delay (~23–24 FPS) |

The USB record buffer is the boundary between two independent time bases: samples are produced at the I2S rate (crystal-derived) and consumed at the USB frame rate (host-derived).

## USB audio configuration

| Parameter | Value |
|---|---|
| Class | USB Audio 1.0, microphone (ADC) |
| Channels / resolution | 1 (mono), 16 bit |
| Sampling rate | 16 000 Hz (exactly 16 samples per 1 ms frame) |
| ISO IN max packet size | 32 bytes |
| Record buffer (`USBD_ADC0_IN_BUF_SIZE`) | 512 samples |
| ISO OUT (speaker) | disabled |

Rules that come from the middleware behaviour:

- Transmission starts only when the record buffer holds at least **half** of its size (256 samples). The start-up prefill must therefore be above half and below the full size (here 384).
- Keep each write a multiple of the frame size (here 64 samples, a divisor of the buffer size and of the prefill). Writes that do not divide the buffer evenly produce partial writes, and if the source restarts from index 0 after a partial write the result is a distorted waveform.
- Keep `DMA_BUF_LEN` a multiple of 32 half-words so every half-buffer is a whole number of milliseconds.

## Real-time FFT (`mic_fft`)

- **Lock-free ring buffer:** `g_ring[1024]` (`2 * FFT_N`) decouples the 4 ms microphone producer (`mic_thread`) from the 16 ms FFT consumer (`mic_fft_thread`). Memory ordering between sample writes and `g_ring_head` updates is enforced with `__DMB()`, and mid-copy overwrites are caught via `g_fft.overrun`.
- **Spectral estimation:**
  - Every `FFT_HOP_BLOCKS = 4` blocks (256 samples = 16 ms, 50 % overlap), the latest 512 samples (32 ms, 31.25 Hz/bin) are multiplied by a precomputed periodic Hann window and transformed via `arm_rfft_fast_f32()`.
  - `g_out[1]` (packed Nyquist real component) is cleared before `arm_cmplx_mag_f32()` so bin 0 (DC) is not polluted.
  - Dominant peak search skips bins below `FFT_MIN_BIN = 3` (~94 Hz DC/rumble cutoff). When peak amplitude `4 * mag / FFT_N >= FFT_MIN_AMP` (`100.0f` int16 counts), 3-point parabolic interpolation on `log(g_mag[k-1..k+1])` refines `g_fft.freq_hz` to sub-bin accuracy.
- **32-band logarithmic packing (100 Hz – 8 kHz):**
  - `oled_init_band_map()` precomputes a 32-band log map (`100 * 80^(i/31)` Hz) at startup.
  - Low bands narrower than 31.25 Hz linearly interpolate adjacent FFT bins; wider mid/high bands take the **maximum** bin magnitude in the band so narrow high-frequency tones are not attenuated by averaging.
  - Band magnitudes are converted to dBFS relative to a full-scale 16-bit sine (`32768 * FFT_N / 4`) and scaled from `[OLED_DB_MIN .. OLED_DB_MAX]` (−66.0 to −6.0 dBFS) into `uint8_t` (0..255).
- **Peak-accumulating handoff:** because the FFT runs at 62.5 Hz while the OLED updates at ~23–24 Hz, `oled_pack_and_push_frame()` keeps the per-band maximum across intermediate FFT frames in `s_oled_accum`. `oled_tread` atomically consumes and resets it via `mic_fft_take_oled_frame()` inside a ~1.5 µs `PRIMASK` critical section, preventing torn frames and ensuring short transients are not lost between screen refreshes.

## OLED spectrum display (`oled_tread`)

- **Display setup:** SSD1306 128×64 monochrome OLED on `I2C1` (`0x3C`, 400 kHz), contrast initialized to `0x50`.
- **Screen layout (`Font_6x8`):**
  - **Header (`y = 0..8`):** 21-char status line showing the interpolated peak frequency (`---` when below `FFT_MIN_AMP`, `Hz` or `kHz`), peak level in dBFS, active mode tag (`[SPEC]` / `[DUAL]` / `[WATR]`), and `!` when any band exceeds `TRIGGER_THRESHOLD` (185/255).
  - **Plot area (`y = 10..54`):** 32 bands × 4 px pitch (3 px bar + 1 px gap).
  - **Frequency axis (`y = 55..63`):** logarithmic ticks and labels (`100`, `400`, `1k`, `2k`, `4k`, `8k`).
- **Modes & visual features:**
  - Currently fixed to `DEMO_MODE_SPECTRUM` (32 bars + per-band peak-hold caps with 10-frame hold and accelerating gravity fall + dashed threshold line + dominant-band marker).
  - `DEMO_MODE_DUAL` (21 px spectrum + 22-row waterfall) and `DEMO_MODE_WATERFALL` (45-row circular-buffer waterfall with 4×4 Bayer ordered dithering) are built in and can be enabled by switching the mode argument or restoring the 8 s `osKernelGetTickCount()` rotation.
- **Stack discipline:** `s_wf_buf`, peak arrays, and `s_band_map` are `static`, and header formatting uses integer-only `snprintf` (no `%f`), keeping `oled_tread` safely within its 1024-byte stack.

## Tuning the gain

The microphone is quiet by design (about −26 dBFS at 94 dB SPL), so normal speech arrives around −40 to −55 dBFS. Gain is set with one constant in `audio_thread.c`:

```c
#define MIC_GAIN        14.0f     // 1.0 = unchanged, 8.0 ≈ +18 dB, 14.0 ≈ +23 dB, 16.0 ≈ +24 dB
#define MIC_DC_SHIFT    7         // high-pass corner ≈ 16000 / (2π · 2^SHIFT) ≈ 20 Hz
```

- Gain is stored internally as Q8 (`MIC_GAIN * 256`) and valid in the range 0 to 128.
- The DC filter runs before the gain so the offset is not amplified.
- Results are saturated with `__SSAT(v, 16)`; the `mic_clip` counter shows how often limiting occurs.
- Procedure: record speech at normal distance, check peaks in an audio editor. Aim for about −6 to −3 dBFS on the loudest parts. If `mic_clip` grows during normal speech, lower the gain.
- Higher gain also raises the microphone's own noise floor.
- The gain is applied **before** both the USB path and the FFT ring, so changing `MIC_GAIN` also shifts the OLED scale and `FFT_MIN_AMP` threshold.

## Tuning the OLED dBFS range

In `mic_fft.h`, `OLED_DB_MIN` and `OLED_DB_MAX` adjust the visual dynamic range (applied **after** `MIC_GAIN = 14.0f`):

```c
#define OLED_DB_MIN     (-66.0f)    /* Noise floor mapped to 0 px */
#define OLED_DB_MAX     (-6.0f)     /* Upper limit mapped to 100 % */
```

- Raise `OLED_DB_MIN` (e.g. `-54.0f`) if room/mic noise keeps the bottom pixels active in silence.
- Lower `OLED_DB_MAX` (e.g. `-18.0f`) if normal speech rarely reaches the top of the bars.

## Debug counters

| Counter | Meaning | Expected |
|---|---|---|
| `mic_overrun` | both half-buffers flagged at once (thread was late) | 0 |
| `mic_dropped` | `USBD_ADC_WriteSamples` accepted fewer samples than requested | 0 |
| `mic_clip` | samples limited by saturation | 0 in normal use |
| `audio_dbg.pending_min/max` | min/max fill level of the USB queue during a recording | stable around the prefill ± one write |
| `isr_countA/B` | DMA interrupts per buffer | equal, ~250 per second each |
| `g_fft.frames` | completed 512-pt FFT frames | ~62.5 per second (every 16 ms) |
| `g_fft.lost` | FFT hops skipped because `mic_fft_thread` was late | 0 |
| `g_fft.overrun` | frames discarded because `g_ring` was overwritten mid-copy | 0 |
| `g_fft.cycles` | CPU cycles per FFT pass (copy + window + RFFT + mag + peak) | ~30k–45k @ 84 MHz |
| `g_fft.freq_hz` | latest log-parabolic peak frequency (`0` below `FFT_MIN_AMP`) | tracks dominant tone |
| `g_fft.amp` / `bin` | peak amplitude (int16 counts) and peak FFT bin index | `amp < 100` in silence |

## Known issues and notes

- **Isochronous IN incomplete transfers:** after an incomplete ISO IN transfer the endpoint was not re-armed. Fixed in the project copy of `USBD_STM32.c`: `HAL_PCD_ISOINIncompleteCallback` now notifies the middleware with `ARM_USBD_EVENT_IN`. Roughly 1 % of ISO IN transfers were still incomplete (audible as clicks) with the synthetic test tone; re-check with the microphone source.
- **Clock drift:** microphone clock and USB frame clock are independent, so the queue level slowly drifts. Watch `pending_min/max` on long recordings. The planned fix is to measure the hardware SOF with a timer capture (TIM2) and add or drop one sample occasionally. Not implemented yet.
- **Windows code 43 / failed enumeration:** fixed by running at 84 MHz and giving the USB thread a 4 KB stack.
- **VID/PID:** the defaults are the Keil example values. Change them before sharing the device, and note that Windows caches descriptors per VID/PID. After changing sample rate or packet size, change the PID or remove the old device and driver in Device Manager, otherwise the host may keep using the old format.
- **Channel selection:** with the mic L/R pin on GND the data is in the even half-words of the DMA buffer and the odd ones are empty. If L/R is tied to VDD, use the odd indices.
- **Sample-rate mismatch:** a test tone generated for 48 kHz (48 samples per 1 kHz period) plays as 333 Hz at 16 kHz. Generate the table for the configured rate: for 16 kHz, 16 samples per 1 kHz period.
- **Host volume control:** the volume slider in the PC sound settings is inactive because the descriptor has no Feature Unit with a volume control. Gain is currently a compile-time constant.
- **OLED I2C polling & timeouts:** `I2C_LL_Master_Transmit_SSD1306` runs in blocking polling mode (~27 ms per frame at 400 kHz). Keep global interrupts enabled during polling and avoid short cycle-counter timeouts inside the I2C loop, since `mic_fft_thread` can preempt `oled_tread` for ~0.4 ms mid-transfer.
- **OLED stack size:** `oled_tread` uses a 1024-byte stack; keep display history buffers (`s_wf_buf`) `static` and avoid `%f` in `snprintf`.
- **RAM headroom:** ZI-data is ~32 KB mainly because thread stacks and buffers were sized with extra margin; measure real stack high-water marks before shrinking them.

## Possible next steps

- SOF-based drift compensation (TIM2 input capture on the SOF signal)
- Feature Unit with host volume control, wired to the same gain coefficient
- Re-measure the share of incomplete ISO IN transfers with the microphone source
- Replace default VID/PID
- `I2C1_TX` DMA + semaphore for `ssd1306_UpdateScreen()` (wait for `BTF` before `STOP`; avoid `DMA1 Stream 3` used by `SPI2_RX`) if low-power sleep or heavy `osPriorityNormal` tasks are added later
- Button or USB HID/CDC command to switch between `SPEC`, `DUAL`, and `WATR` OLED modes at runtime
- Trim RAM by measuring per-thread stack usage

## License

Copyright (c) 2026 DrGebb

My original code and documentation in this repository (the LL drivers, audio capture, FFT processing, spectrum UI, application code and this README) are released under the **MIT License**, see [LICENSE](LICENSE).

### Third-party files

These files are not relicensed under MIT:

- `USB/USBD_STM32.c/.h`: Arm, Apache-2.0, see [LICENSE-APACHE](LICENSE-APACHE). `USBD_STM32.c` is modified to fix re-arming after an incomplete isochronous IN transfer.
- `USB/USBD_User_ADC_Audio_0.c` and `RTE/USB/`: based on Arm MDK-Middleware templates and configuration files, see file headers.
- `ssd1306_LL/`: the display driver is based on [afiskon/stm32-ssd1306](https://github.com/afiskon/stm32-ssd1306) (MIT), adapted to LL. Fonts keep the notices in their headers.
- `STM32CubeMX/` and the other files in `RTE/`: see file headers.

MDK-Middleware and other CMSIS Packs are not included and are downloaded at build time under their own licenses.

### Toolchain notice

Built with Keil MDK v6 (CMSIS-Toolbox, Arm Compiler 6.24) and MDK-Middleware under the MDK-Community (non-commercial) license. Commercial use requires a paid Arm license (MDK Essential / Professional), see [Keil MDK](https://www.keil.arm.com/keil-mdk).

No prebuilt firmware is distributed.
