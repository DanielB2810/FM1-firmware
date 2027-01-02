#pragma once
#include <stdint.h>
#include "plat.h"
#define APP_NAME "CZ-101"
#define APP_SPLASH_RGB RGB(150, 190, 120)
#define APP_BLOCK 256u
#define APP_BLE_AT_BOOT 1
#define APP_SYSEX
#define APP_SPLASH                        /* eigen opstartscherm (app.c app_splash) */
#define APP_OVERLOAD                      /* v2: vangnet voor de sequencer (app.c app_overload) */
void app_overload(void);
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_BLE, OBJ_SEQ, OBJ_NOBJ };   /* OBJ_SEQ: nieuw in v2, de rest ongewijzigd */
#define APP_STORE_MAP {0xFC000u, 0xDC000u, 0xDE000u, 0xDA000u}
void app_splash(void);
void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);
int app_sysex(const uint8_t *p, uint32_t n);
#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
