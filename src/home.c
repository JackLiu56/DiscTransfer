#include "app.h"
#include <arpa/inet.h>
#include <errno.h>
#include <net/if.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

#define BG 0x0c141d
#define PANEL 0x1a2936
#define MINT 0x62ebc0
#define TEXT 0xf0f7ff
#define MUTED 0xa0b5c5
#define STOP 0xff9385
#define SMALL (&lv_font_montserrat_14)
#define BODY (&lv_font_montserrat_20)
#define LARGE (&lv_font_montserrat_24)
#define TF "/tmp/sdcard"
#ifndef BATTERY_SYSFS
#define BATTERY_SYSFS "/sys/class/power_supply/cw221X-bat"
#endif
#define BATTERY_REFRESH_MS 3000
#define BATTERY_LOW 15

static lv_obj_t *home, *details, *state, *endpoint, *card, *password, *summary;
static lv_obj_t *action, *left, *right, *caption, *description, *hash, *notice;
static const lv_font_t *name_font;
static lv_obj_t *edit_password, *login_caption, *battery;
static bool custom;
static char ip[INET_ADDRSTRLEN], bound[INET_ADDRSTRLEN], error[80], space[40];
static bool mounted, ready;
static int clients, channel = -1;
static unsigned long rate;
static pid_t server;
static uint32_t launched, last_poll;
static char line[192], fingerprint[64];
static size_t used;

static void update(lv_obj_t *obj, const char *s)
{
    if (strcmp(lv_label_get_text(obj), s))
        lv_label_set_text(obj, s);
}

static lv_obj_t *label(lv_obj_t *parent, int y, const char *text,
                       const lv_font_t *font, int color)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(obj, text);
    lv_obj_align(obj, LV_ALIGN_TOP_MID, 0, y);
    return obj;
}

/* The CW221X gauge exposes capacity and signed current, but no status node.
 * Only read the gauge. Firmware keeps control of USB power and charging. */
static bool gauge_value(const char *path, long *value)
{
    FILE *file = fopen(path, "r");
    if (!file)
        return false;
    char data[32];
    bool ok = fgets(data, sizeof(data), file) != NULL;
    fclose(file);
    if (!ok)
        return false;
    char *end;
    errno = 0;
    long n = strtol(data, &end, 10);
    if (errno || end == data || (*end && strcmp(end, "\n")))
        return false;
    *value = n;
    return true;
}

static void refresh_battery(lv_timer_t *timer)
{
    (void)timer;
    long percent, current;
    char text[32] = LV_SYMBOL_BATTERY_EMPTY "  --";
    int color = MUTED;
    if (gauge_value(BATTERY_SYSFS "/capacity", &percent) && percent >= 0 && percent <= 100) {
        bool charging = gauge_value(BATTERY_SYSFS "/current_now", &current) && current > 0;
        const char *icon = percent >= 95 ? LV_SYMBOL_BATTERY_FULL :
                           percent >= 70 ? LV_SYMBOL_BATTERY_3 :
                           percent >= 45 ? LV_SYMBOL_BATTERY_2 :
                           percent >= 20 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
        snprintf(text, sizeof(text), "%s%s  %ld%%",
                 charging ? LV_SYMBOL_CHARGE " " : "", icon, percent);
        color = charging ? MINT : percent <= BATTERY_LOW ? STOP : TEXT;
    }
    if (strcmp(lv_label_get_text(battery), text)) {
        lv_label_set_text(battery, text);
        lv_obj_set_style_text_color(battery, lv_color_hex(color), 0);
    }
}

static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h,
                        const char *text, bool primary, lv_event_cb_t cb)
{
    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, w, h);
    lv_obj_align(btn, LV_ALIGN_TOP_MID, x, y);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(primary ? MINT : BG), 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(primary ? 0x46b59e : PANEL), LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *txt = label(btn, 0, text, primary ? BODY : SMALL, primary ? BG : TEXT);
    lv_obj_center(txt);
    return btn;
}

void draw_accent(lv_obj_t *parent)
{
    lv_obj_t *arc = lv_arc_create(parent);
    lv_obj_remove_style_all(arc);
    lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(arc, 346, 346);
    lv_obj_center(arc);
    lv_arc_set_bg_angles(arc, 228, 312);
    lv_obj_set_style_arc_width(arc, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(MINT), LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_INDICATOR);
}

static void style(lv_obj_t *screen)
{
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(screen, lv_color_hex(BG), 0);
    draw_accent(screen);
}

static void paint(void)
{
    char buf[96], speed[24], stats[64];
    bool online = ip[0] && wifi_linked();
    if (ready) {
        if (clients)
            snprintf(buf, sizeof(buf), "SFTP   /   %d connected", clients);
        else
            strcpy(buf, "SFTP   /   Waiting for client");
    } else if (server) {
        strcpy(buf, "Starting SFTP...");
    } else {
        strcpy(buf, online ? "Wi-Fi connected   /   SFTP off" : "SFTP   /   Offline");
    }
    update(state, buf);
    lv_obj_set_style_text_color(state, lv_color_hex(ready ? MINT : MUTED), 0);
    if (ready) {
        snprintf(buf, sizeof(buf), "%s : 2222", bound);
        lv_obj_align(endpoint, LV_ALIGN_TOP_MID, 0, 98);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_HIDDEN);
        if (rate >= 1048576)
            snprintf(speed, sizeof(speed), "%.1f MiB/s", rate / 1048576.0);
        else
            snprintf(speed, sizeof(speed), "%lu KiB/s", rate / 1024);
        snprintf(stats, sizeof(stats), "%s   /   %.28s", speed, space);
        update(summary, stats);
    } else {
        if (online)
            snprintf(buf, sizeof(buf), "%s", ip);
        else
            strcpy(buf, "Connect Wi-Fi");
        lv_obj_align(endpoint, LV_ALIGN_TOP_MID, 0, 97);
        lv_obj_add_flag(card, LV_OBJ_FLAG_HIDDEN);
        update(summary, space);
    }
    lv_obj_set_style_text_font(endpoint, strlen(buf) > 19 ? BODY : LARGE, 0);
    update(endpoint, buf);
    update(notice, error[0] ? error : space);
    lv_obj_set_style_text_color(notice, lv_color_hex(error[0] ? STOP : MUTED), 0);
    if (ready) {
        lv_obj_add_flag(notice, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(summary, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(notice, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(summary, LV_OBJ_FLAG_HIDDEN);
    }
    if (server) lv_obj_add_flag(edit_password, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(edit_password, LV_OBJ_FLAG_HIDDEN);
    update(lv_obj_get_child(edit_password, 0), custom ? "Password   /   Custom" : "Password   /   Random");
    update(lv_obj_get_child(action, 0), server ? "Stop SFTP" : online ? "Start SFTP" : "Find networks");
    lv_obj_set_style_bg_color(action, lv_color_hex(server ? STOP : MINT), 0);
    update(lv_obj_get_child(left, 0), online ? "Wi-Fi" : "About");
    update(lv_obj_get_child(right, 0), ready ? "Key" : "Exit");
}

static void clear_service(void)
{
    if (channel >= 0) close(channel);
    channel = -1;
    server = 0;
    ready = false;
    clients = 0;
    rate = 0;
    used = 0;
    explicit_bzero(line, sizeof(line));
    fingerprint[0] = bound[0] = 0;
    if (password) update(password, "");
    if (details && lv_scr_act() == details)
        lv_scr_load(home);
}

void transfer_stop(void)
{
    if (!server) return;
    shutdown(channel, SHUT_WR);
    for (unsigned i = 0; i < 80; ++i) {
        pid_t done = waitpid(server, NULL, WNOHANG);
        if (done == server || (done < 0 && errno == ECHILD)) {
            clear_service();
            return;
        }
        usleep(10000);
    }
    kill(server, SIGKILL);
    while (waitpid(server, NULL, 0) < 0 && errno == EINTR) {}
    clear_service();
}

static void check_network(void)
{
    struct ifreq req = {.ifr_name = "wlan0"};
    ip[0] = 0;
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd >= 0) {
        if (wifi_linked() && ioctl(fd, SIOCGIFFLAGS, &req) == 0 &&
            (req.ifr_flags & IFF_RUNNING) && ioctl(fd, SIOCGIFADDR, &req) == 0) {
            struct sockaddr_in addr;
            memcpy(&addr, &req.ifr_addr, sizeof(addr));
            if (addr.sin_addr.s_addr)
                inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof(ip));
        }
        close(fd);
    }
    struct stat sd, tmp;
    struct statvfs st;
    mounted = !stat("/tmp", &tmp) && !lstat(TF, &sd) && S_ISDIR(sd.st_mode) &&
              sd.st_dev != tmp.st_dev && !statvfs(TF, &st);
    if (mounted) {
        double bytes = (double)st.f_bavail * st.f_frsize;
        if (bytes < 1073741824.0)
            snprintf(space, sizeof(space), "%.0f MiB free", bytes / 1048576.0);
        else
            snprintf(space, sizeof(space), "%.1f GiB free", bytes / 1073741824.0);
    } else {
        strcpy(space, "TF card unavailable");
    }
    if (server && (!mounted || strcmp(bound, ip))) {
        transfer_stop();
        strcpy(error, mounted ? "Network changed. Restart SFTP." : "Check TF card");
    }
}

static void record(void)
{
    char token[16], key[64];
    if (sscanf(line, "READY\t%15s\t%63s", token, key) == 2 &&
        (strlen(token) == 14 || !strcmp(token, "CUSTOM")) && strlen(key) == 50 && !strncmp(key, "SHA256:", 7)) {
        custom = !strcmp(token, "CUSTOM");
        update(login_caption, custom ? "User  disc   /   SFTP" : "User  disc   /   Temporary password");
        update(password, custom ? "Custom password" : token);
        strcpy(fingerprint, key + 7);
        ready = true;
    } else if (!strncmp(line, "ERROR\t", 6)) {
        snprintf(error, sizeof(error), "%.75s", line + 6);
    } else if (ready && !strncmp(line, "STAT\t", 5)) {
        if (sscanf(line + 5, "%d%lu", &clients, &rate) != 2)
            rate = 0;
    }
    explicit_bzero(token, sizeof(token));
}

void home_poll(uint32_t now)
{
    bool dirty = false;
    if (server) {
        char block[256];
        ssize_t n;
        while ((n = recv(channel, block, sizeof(block), 0)) > 0) {
            for (ssize_t i = 0; i < n; i++) {
                if (block[i] == '\n') {
                    line[used] = 0;
                    record();
                    explicit_bzero(line, sizeof(line));
                    used = 0;
                    dirty = true;
                } else if (used < sizeof(line) - 1)
                    line[used++] = block[i];
            }
            explicit_bzero(block, sizeof(block));
        }
        if (waitpid(server, NULL, WNOHANG) == server) {
            clear_service();
            if (!error[0]) strcpy(error, "SFTP service unavailable");
            dirty = true;
        } else if (!ready && lv_tick_elaps(launched) > 20000) {
            transfer_stop();
            strcpy(error, "SFTP startup timed out");
            dirty = true;
        }
    }
    if (now - last_poll >= 1000) {
        check_network();
        last_poll = now;
        dirty = true;
    }
    if (dirty)
        paint();
}

static void start_stop(lv_event_t *event)
{
    (void)event;
    error[0] = 0;
    if (server) {
        transfer_stop();
    } else {
        check_network();
        if (!ip[0]) {
            wifi_open(home, name_font);
        } else if (!mounted) {
            strcpy(error, "Check TF card");
        } else {
            strcpy(bound, ip);
            server = start_child("disc-sftp", bound, &channel);
            launched = lv_tick_get();
            if (server < 0) {
                clear_service();
                strcpy(error, "Cannot start SFTP");
            }
        }
    }
    paint();
}

static void back(lv_event_t *event)
{
    (void)event;
    lv_scr_load(home);
}

static void leave(lv_event_t *event)
{
    (void)event;
    app_exit();
}

static void more(lv_event_t *event)
{
    if (lv_event_get_target(event) == left && ip[0] && wifi_linked()) {
        error[0] = 0;
        wifi_open(home, name_font);
        return;
    }
    if (lv_event_get_target(event) == right && !ready) {
        app_exit();
        return;
    }
    update(caption, ready ? "Host key" : "DiscTransfer");
    update(description, ready ? "Verify Ed25519 / SHA256" : DISC_VERSION "   /   SFTP");
    if (ready) {
        char value[80];
        snprintf(value, sizeof(value), "%.15s\n%.14s\n%.14s",
                 fingerprint, fingerprint + 15, fingerprint + 29);
        update(hash, value);
    } else {
        update(hash, "TF card root\nPort 2222\nUser  disc");
    }
    lv_scr_load(details);
}

void credentials_changed(void)
{
    custom = access(CUSTOM_FILE, F_OK) == 0;
    error[0] = 0;
    paint();
}

static void edit_login(lv_event_t *event)
{
    (void)event;
    if (!server)
        credentials_open(home, name_font);
}

void home_create(void)
{
    static lv_ft_info_t font = {.name = "/usr/project/config/fonts/SourceHanSans-Regular.ttc", .weight = 17};
    if (!access(font.name, R_OK) && lv_ft_font_init(&font))
        name_font = font.font;
    home = lv_scr_act();
    style(home);
    /* A single non-interactive overlay stays above every screen. */
    battery = label(lv_layer_top(), 17, "", SMALL, MUTED);
    lv_obj_clear_flag(battery, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    refresh_battery(NULL);
    lv_timer_create(refresh_battery, BATTERY_REFRESH_MS, NULL);
    label(home, 35, "DiscTransfer", BODY, TEXT);
    state = label(home, 68, "", SMALL, MUTED);
    endpoint = label(home, 120, "", LARGE, TEXT);
    custom = access(CUSTOM_FILE, F_OK) == 0;
    edit_password = button(home, 0, 146, 220, 46, "", false, edit_login);
    lv_obj_set_style_bg_color(edit_password, lv_color_hex(PANEL), 0);
    lv_obj_set_style_bg_color(edit_password, lv_color_hex(0x246854), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(lv_obj_get_child(edit_password, 0), lv_color_hex(MINT), 0);
    notice = label(home, 208, "", SMALL, MUTED);
    lv_obj_set_width(notice, 300);
    card = lv_obj_create(home);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 284, 66);
    lv_obj_align(card, LV_ALIGN_TOP_MID, 0, 138);
    lv_obj_set_style_bg_color(card, lv_color_hex(PANEL), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 18, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    login_caption = label(card, 7, "User  disc   /   Temporary password", SMALL, MUTED);
    password = label(card, 30, "", BODY, MINT);
    summary = label(home, 213, "", SMALL, MUTED);
    action = button(home, 0, 241, 208, 48, "", true, start_stop);
    left = button(home, -43, 292, 82, 40, "", false, more);
    right = button(home, 43, 292, 82, 40, "", false, more);
    details = lv_obj_create(NULL);
    style(details);
    caption = label(details, 49, "", BODY, TEXT);
    description = label(details, 90, "", SMALL, MUTED);
    hash = label(details, 130, "", BODY, MINT);
    lv_obj_set_style_text_line_space(hash, 7, 0);
    button(details, 0, 240, 174, 46, "Back", true, back);
    button(details, 0, 291, 100, 42, "Exit app", false, leave);
    check_network();
    paint();
}

