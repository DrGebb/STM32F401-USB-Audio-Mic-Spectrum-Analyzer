#ifndef APP_MAIN_H
#define APP_MAIN_H

#include "RTE_Components.h"
#include CMSIS_device_header
#include "cmsis_os2.h"
//#include "usb_otg.h"
#include "rl_usb.h"
#include <stdio.h>
#include <string.h>

#include <stdint.h>
#include <stdbool.h>
#include "rl_usb.h"
#include "i2s_LL.h"
#include "mic_fft.h"


#include "ssd1306.h"
#include "ssd1306_fonts.h"
#include "mic_fft.h"
#include "spectrum_ui.h"



void app_main(void);

#endif