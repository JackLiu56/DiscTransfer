#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>
#include "lvgl/lvgl.h"

void app_exit(void);
pid_t start_child(const char *name, const char *arg, int *fd);
void draw_accent(lv_obj_t *screen);
#define PROFILE_DIR "/usr/data/fiio/disctransfer"
#define CUSTOM_FILE PROFILE_DIR "/sftp.bcrypt"
void credentials_open(lv_obj_t *parent, const lv_font_t *font);
void credentials_changed(void);
void wifi_open(lv_obj_t *parent, const lv_font_t *font);
void wifi_close(void);
void wifi_poll(void);
bool wifi_linked(void);
void transfer_stop(void);
void home_create(void);
void home_poll(uint32_t now);

