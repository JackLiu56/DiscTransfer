/* MIPS smoke test for an isolated emulator with a synthetic wlan0, a
 * temporary card mount and no LCD. This binary is never packaged. */
#define BATTERY_SYSFS "/tmp/disc-test-gauge"
#include "../src/home.c"
#include <assert.h>
#define channel radio_fd
#define line radio_line
#include "../src/wifi.c"
#undef channel
#undef line

static lv_color_t pixels[360 * 360];
static lv_color_t framebuffer[360 * 360];
void app_exit(void) { abort(); }
static void flush(lv_disp_drv_t *drv, const lv_area_t *a, lv_color_t *p)
{
    unsigned w = a->x2 - a->x1 + 1;
    for (int y = a->y1; y <= a->y2; y++) {
        memcpy(framebuffer + y * 360 + a->x1, p, w * sizeof(*p));
        p += w;
    }
    lv_disp_flush_ready(drv);
}

static void capture(const char *file)
{
    lv_tick_inc(400);
    lv_timer_handler();
    lv_refr_now(NULL);
    FILE *f = fopen(file, "wb");
    assert(f);
    for (int y = 0; y < 360; ++y)
        for (int x = 0; x < 360; ++x) {
            lv_color_t pixel = framebuffer[y * 360 + x];
            int dx = x - 180, dy = y - 180;
            unsigned char rgba[] = {pixel.ch.red, pixel.ch.green, pixel.ch.blue,
                                     dx * dx + dy * dy <= 180 * 180 ? 255 : 0};
            fwrite(rgba, 1, 4, f);
        }
    fclose(f);
}

static lv_indev_drv_t touch;
static lv_indev_data_t sample;

static void read_pointer(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
    (void)drv;
    *data = sample;
}

static void press(int x, int y, unsigned ms)
{
    sample.point.x = x;
    sample.point.y = y;
    sample.state = LV_INDEV_STATE_PRESSED;
    for (unsigned dt = 0; dt <= ms; dt += 20) {
        lv_tick_inc(20);
        lv_indev_read_timer_cb(touch.read_timer);
    }
    sample.state = LV_INDEV_STATE_RELEASED;
    lv_tick_inc(20);
    lv_indev_read_timer_cb(touch.read_timer);
}

static void wait_for_save(void)
{
    for (unsigned i = 0; i < 1000 && saving; i++) {
        usleep(20000);
        lv_tick_inc(20);
        poll_login();
    }
    assert(!saving && lv_scr_act() == home);
}

static void fixture(const char *name, const char *data)
{
    if (!data) {
        assert(unlink(name) == 0 || errno == ENOENT);
        return;
    }
    FILE *file = fopen(name, "w");
    assert(file);
    assert(fputs(data, file) >= 0);
    assert(fclose(file) == 0);
}

static void gauge(const char *capacity, const char *current)
{
    fixture(BATTERY_SYSFS "/capacity", capacity);
    fixture(BATTERY_SYSFS "/current_now", current);
}

static void check_battery(const char *text, int color)
{
    assert(!strcmp(lv_label_get_text(battery), text));
    lv_color_t fg = lv_obj_get_style_text_color(battery, LV_PART_MAIN);
    assert(fg.full == lv_color_hex(color).full);
    assert(lv_obj_get_parent(battery) == lv_layer_top());
    assert(!lv_obj_has_flag(battery, LV_OBJ_FLAG_CLICKABLE));
    lv_obj_update_layout(battery);
    assert(lv_obj_get_y(battery) + lv_obj_get_height(battery) <= 34);
    assert(lv_obj_get_width(battery) <= 90);
}

static void test_battery(void)
{
    check_battery(LV_SYMBOL_BATTERY_EMPTY "  --", MUTED);
    gauge("100\n", "82000\n");
    lv_tick_inc(BATTERY_REFRESH_MS - 1);
    lv_timer_handler();
    check_battery(LV_SYMBOL_BATTERY_EMPTY "  --", MUTED);
    lv_tick_inc(1);
    lv_timer_handler();
    check_battery(LV_SYMBOL_CHARGE " " LV_SYMBOL_BATTERY_FULL "  100%", MINT);
    capture("full.rgba");
    gauge("16\n", NULL);
    refresh_battery(NULL);
    check_battery(LV_SYMBOL_BATTERY_EMPTY "  16%", TEXT);
    gauge("15\n", "-50000\n");
    refresh_battery(NULL);
    check_battery(LV_SYMBOL_BATTERY_EMPTY "  15%", STOP);
    gauge("15\n", "1000\n");
    refresh_battery(NULL);
    check_battery(LV_SYMBOL_CHARGE " " LV_SYMBOL_BATTERY_EMPTY "  15%", MINT);
    gauge("0\n", NULL);
    refresh_battery(NULL);
    check_battery(LV_SYMBOL_BATTERY_EMPTY "  0%", STOP);
    gauge("80\n", "0\n");
    refresh_battery(NULL);
    check_battery(LV_SYMBOL_BATTERY_3 "  80%", TEXT);
    gauge("101\n", "10\n");
    refresh_battery(NULL);
    check_battery(LV_SYMBOL_BATTERY_EMPTY "  --", MUTED);
    gauge("32x\n", "10\n");
    refresh_battery(NULL);
    check_battery(LV_SYMBOL_BATTERY_EMPTY "  --", MUTED);
    gauge("76\n", "-56000\n");
    refresh_battery(NULL);
    check_battery(LV_SYMBOL_BATTERY_3 "  76%", TEXT);
    puts("PASS: gauge timer, level, charging, low, missing, invalid and recovery");
}

int main(void)
{
    lv_init();
    lv_disp_draw_buf_t buffer;
    lv_disp_draw_buf_init(&buffer, pixels, NULL, 360 * 360);
    lv_disp_drv_t display;
    lv_disp_drv_init(&display);
    display.draw_buf = &buffer;
    display.flush_cb = flush;
    display.hor_res = 360;
    display.ver_res = 360;
    assert(lv_disp_drv_register(&display));
    lv_indev_drv_init(&touch);
    touch.type = LV_INDEV_TYPE_POINTER;
    touch.read_cb = read_pointer;
    assert(lv_indev_drv_register(&touch));
    assert(mkdir(BATTERY_SYSFS, 0700) == 0);
    home_create();
    test_battery();
    capture("offline.rgba");

    /* Populate only the view, without enabling the hardware radio. */
    child_pid = getpid();
    wifi_open(home, NULL);
    char a[] = "02:00:00:00:00:01\t[WPA2-PSK-CCMP][ESS]\tStudio 5";
    char b[] = "02:00:00:00:00:02\t[WPA2-PSK-CCMP][ESS]\tHome Audio";
    char c[] = "02:00:00:00:00:03\t[ESS]\tGuest";
    add_row(a);
    add_row(b);
    add_row(c);
    set_busy(false);
    lv_label_set_text(status, "Select a network");
    capture("list.rgba");
    lv_event_send(lv_obj_get_child(list, 0), LV_EVENT_CLICKED, NULL);
    capture("keyboard.rgba");
    press(82, 261, 1200);
    assert(lv_keyboard_get_mode(password_keyboard) == LV_KEYBOARD_MODE_SPECIAL);
    press(37, 143, 40);
    assert(!strcmp(lv_textarea_get_text(password_field), "1"));
    press(277, 83, 70);
    assert(!lv_textarea_get_password_mode(password_field));
    assert(!strcmp(lv_textarea_get_text(password_field), "1"));
    capture("numbers.rgba");
    press(277, 83, 70);
    assert(lv_textarea_get_password_mode(password_field));
    press(72, 261, 1500);
    assert(lv_keyboard_get_mode(password_keyboard) == LV_KEYBOARD_MODE_TEXT_LOWER);
    press(82, 261, 40);
    assert(lv_keyboard_get_mode(password_keyboard) == LV_KEYBOARD_MODE_SPECIAL);
    press(72, 261, 40);
    assert(lv_keyboard_get_mode(password_keyboard) == LV_KEYBOARD_MODE_TEXT_LOWER);
    assert(!strcmp(lv_textarea_get_text(password_field), "1"));
    close_editor();
    puts("PASS: short taps, 1.2s / 1.5s holds, password visibility");
    lv_event_send(lv_obj_get_child(list, 1), LV_EVENT_CLICKED, NULL);
    capture("saved.rgba");
    assert(has_saved);
    close_editor();
    lv_scr_load(radio_screen);
    strcpy(connected, entries[0].address);
    back_clicked(NULL);
    assert(wifi_linked());
    check_network();
    assert(ip[0] && mounted);
    paint();
    capture("online.rgba");
    lv_event_send(edit_password, LV_EVENT_CLICKED, NULL);
    assert(lv_textarea_get_password_mode(password_field));
    lv_textarea_set_text(password_field, "Only a test 123");
    lv_event_send(submit, LV_EVENT_CLICKED, NULL);
    wait_for_save();
    assert(custom);
    lv_event_send(edit_password, LV_EVENT_CLICKED, NULL);
    capture("credential.rgba");
    close_editor();
    start_stop(NULL);
    for (int i = 0; i < 500 && server && !ready; i++) {
        usleep(20000);
        lv_tick_inc(20);
        home_poll(lv_tick_get());
    }
    if (!ready) fprintf(stderr, "Service error %s\n", error);
    assert(ready && custom);
    gauge("12\n", "-60000\n");
    refresh_battery(NULL);
    capture("custom.rgba");
    transfer_stop();
    paint();
    lv_event_send(edit_password, LV_EVENT_CLICKED, NULL);
    lv_event_send(erase, LV_EVENT_CLICKED, NULL);
    wait_for_save();
    assert(!custom);
    puts("PASS: stored SFTP password, custom listener and reset");
    assert(!server && wifi_linked());
    /* Mock the visible session only after the real server has stopped. */
    server = 1;
    strcpy(bound, "192.168.1.26");
    strcpy(line, "READY\tK7PY-34MD-QWRA\tSHA256:0123456789abcdeFGHIJKLMNOPQRS123456789abcde");
    record();
    assert(ready);
    rate = 2516582;
    clients = 1;
    strcpy(space, "86.2 GiB free");
    paint();
    gauge("64\n", "60000\n");
    refresh_battery(NULL);
    capture("running.rgba");
    lv_event_send(right, LV_EVENT_CLICKED, NULL);
    gauge(NULL, NULL);
    lv_tick_inc(BATTERY_REFRESH_MS);
    lv_timer_handler();
    check_battery(LV_SYMBOL_BATTERY_EMPTY "  --", MUTED);
    capture("key.rgba");
    assert(rmdir(BATTERY_SYSFS) == 0);
    puts("PASS: UI, IPC, listener start and stop");
    return 0;
}

