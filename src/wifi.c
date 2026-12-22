/* Wi-Fi view and keyboard adapted from the DISC Wooden Fish example (aebf97f). */
#include "app.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define RADIO_MAX_ROWS 32
#define RADIO_TIMEOUT_MS 65000
#define RADIO_STOP_MS 5000

typedef struct {
    char address[18];
    char ssid_hex[65];
    char name[192];
    const char *security;
    lv_obj_t *subtitle;
} radio_entry;

static lv_obj_t *radio_screen;
static lv_obj_t *parent_screen;
static lv_obj_t *title;
static lv_obj_t *toggle;
static lv_obj_t *refresh;
static lv_obj_t *list;
static lv_obj_t *spinner;
static lv_obj_t *status;
static lv_obj_t *password_screen;
static lv_obj_t *password_title;
static lv_obj_t *password_field;
static lv_obj_t *password_status;
static lv_obj_t *password_keyboard;
static const lv_font_t *name_font;
static radio_entry entries[RADIO_MAX_ROWS];
static size_t entry_count;
static radio_entry *password_entry;
static lv_obj_t *reveal, *submit, *erase, *editor_back;
static pid_t saving;
static uint32_t save_at;
static bool has_saved;
static void make_screens(void);
static char connected[18];
static bool busy;
static bool stopping;
static bool timed_out;
static pid_t child_pid;
static int channel = -1;
static uint32_t operation_at;
static char line[768];
static size_t line_length;
static bool oversized_line;

static const char *password_lower_keys[] = {
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    " ", "a", "s", "d", "f", "g", "h", "j", "k", "l", " ", "\n",
    " ", "ABC", "z", "x", "c", "v", "b", "n", "m", LV_SYMBOL_BACKSPACE, " ", "\n",
    " ", "1#", "-", "_", " ", ".", " ", ""
};

static const char *password_upper_keys[] = {
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    " ", "A", "S", "D", "F", "G", "H", "J", "K", "L", " ", "\n",
    " ", "abc", "Z", "X", "C", "V", "B", "N", "M", LV_SYMBOL_BACKSPACE, " ", "\n",
    " ", "1#", "-", "_", " ", ".", " ", ""
};

/* Do not change the layout under a finger that is still down.
 * Mode changes fire once on release, even after a long press. */
#define MODE_KEY (LV_BTNMATRIX_CTRL_CLICK_TRIG | LV_BTNMATRIX_CTRL_NO_REPEAT | 4)
#define KEY_GAP(width) (LV_BTNMATRIX_CTRL_HIDDEN | (width))

static const lv_btnmatrix_ctrl_t password_letter_widths[] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    KEY_GAP(1), 2, 2, 2, 2, 2, 2, 2, 2, 2, KEY_GAP(1),
    KEY_GAP(1), MODE_KEY, 2, 2, 2, 2, 2, 2, 2, 3, KEY_GAP(1),
    KEY_GAP(2), MODE_KEY, 2, 2, 8, 2, KEY_GAP(2)
};

static const char *password_symbol_keys[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "+", "=", "\n",
    "~", "`", "[", "]", "{", "}", "/", "\\", "|", "<", ">", "?", "\n",
    " ", "abc", ",", ":", ";", "'", "\"", " ", LV_SYMBOL_BACKSPACE, " ", ""
};

static const lv_btnmatrix_ctrl_t password_symbol_widths[] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    KEY_GAP(2), MODE_KEY, 2, 2, 2, 2, 2, 5, 4, KEY_GAP(2)
};

static void scan(void);
static void enable_radio(void);

static uint32_t now_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint32_t)((uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000);
}

static void set_busy(bool active)
{
    busy = active;
    operation_at = now_ms();
    lv_label_set_text(lv_obj_get_child(toggle, 0), child_pid ? "Turn Wi-Fi off" : "Turn Wi-Fi on");
    if (active) {
        lv_obj_add_state(refresh, LV_STATE_DISABLED);
        lv_obj_clear_flag(spinner, LV_OBJ_FLAG_HIDDEN);
    } else {
        if (child_pid && !stopping)
            lv_obj_clear_state(refresh, LV_STATE_DISABLED);
        lv_obj_add_flag(spinner, LV_OBJ_FLAG_HIDDEN);
    }
}

static void clear_rows(void)
{
    lv_obj_clean(list);
    entry_count = 0;
}

static void stop_radio(const char *message)
{
    if (!child_pid || stopping)
        return;
    transfer_stop();
    kill(child_pid, SIGTERM);
    stopping = true;
    set_busy(true);
    lv_obj_add_state(toggle, LV_STATE_DISABLED);
    lv_label_set_text(status, message);
}

static bool send_command(const char *command, const radio_entry *entry, const char *password)
{
    if (strcmp(command, "scan") && strcmp(command, "forget")) {
        transfer_stop();
        connected[0] = 0;
        for (size_t i = 0; i < entry_count; ++i)
            lv_label_set_text(entries[i].subtitle, entries[i].security);
    }
    char request[180];
    int size = snprintf(request, sizeof(request), "%s\t%s\t%s\t%s\n", command,
                        entry ? entry->address : "", entry ? entry->ssid_hex : "",
                        password ? password : "");
    if (size < 0 || (size_t)size >= sizeof(request)) {
        explicit_bzero(request, sizeof(request));
        lv_label_set_text(status, "Wireless request too long");
        return false;
    }
    ssize_t sent = send(channel, request, (size_t)size, MSG_NOSIGNAL);
    explicit_bzero(request, sizeof(request));
    if (sent != size) {
        stop_radio("Wireless service unavailable");
        return false;
    }
    set_busy(true);
    return true;
}

static void scan(void)
{
    if (!send_command("scan", NULL, NULL))
        return;
    clear_rows();
    lv_label_set_text(status, "Searching...");
}

static bool remembered(const radio_entry *entry)
{
    char file[160];
    snprintf(file, sizeof(file), PROFILE_DIR "/wifi-%s", entry->ssid_hex);
    return !strcmp(entry->security, "WPA/WPA2 Personal") && access(file, F_OK) == 0;
}

static void show_entry_state(radio_entry *entry)
{
    if (strcmp(connected, entry->address) == 0)
        lv_label_set_text(entry->subtitle, "Connected / Disconnect");
    else if (remembered(entry))
        lv_label_set_text(entry->subtitle, "Saved / WPA personal");
    else
        lv_label_set_text(entry->subtitle, entry->security);
}

static void set_mask(bool masked)
{
    int cursor = lv_textarea_get_cursor_pos(password_field);
    lv_textarea_set_password_mode(password_field, masked);
    lv_textarea_set_cursor_pos(password_field, cursor);
    lv_label_set_text(lv_obj_get_child(reveal, 0), masked ? "Show" : "Hide");
}

static void toggle_mask(lv_event_t *event)
{
    (void)event;
    set_mask(!lv_textarea_get_password_mode(password_field));
}

static void close_editor(void)
{
    lv_textarea_set_text(password_field, "");
    set_mask(true);
    lv_scr_load(password_entry ? radio_screen : parent_screen);
    password_entry = NULL;
}

static void prepare_editor(radio_entry *entry)
{
    password_entry = entry;
    has_saved = entry ? remembered(entry) : access(CUSTOM_FILE, F_OK) == 0;
    lv_label_set_text(password_title, entry ? entry->name : "SFTP password");
    lv_textarea_set_text(password_field, "");
    set_mask(true);
    lv_textarea_set_placeholder_text(password_field,
        entry ? (has_saved ? "Use saved key" : "Wi-Fi password") : "New password");
    lv_label_set_text(password_status, entry ?
        (has_saved ? "Leave blank to connect or type a new key" : "Saved after connection") :
        "10-64 characters");
    lv_label_set_text(lv_obj_get_child(submit, 0), entry ? "Connect" : "Save");
    lv_label_set_text(lv_obj_get_child(erase, 0), entry ? "Forget" : "Random");
    lv_obj_set_width(submit, has_saved ? 108 : 154);
    lv_obj_align(submit, LV_ALIGN_TOP_MID, has_saved ? 49 : 0, 285);
    if (has_saved) lv_obj_clear_flag(erase, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(erase, LV_OBJ_FLAG_HIDDEN);
    lv_keyboard_set_mode(password_keyboard, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_scr_load(password_screen);
}

void credentials_open(lv_obj_t *parent, const lv_font_t *font)
{
    if (!radio_screen) {
        name_font = font;
        make_screens();
    }
    parent_screen = parent;
    prepare_editor(NULL);
}

static void lock_editor(bool lock)
{
    lv_obj_t *items[] = {editor_back, password_field, password_keyboard, reveal, submit, erase};
    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); i++) {
        if (lock) lv_obj_add_state(items[i], LV_STATE_DISABLED);
        else lv_obj_clear_state(items[i], LV_STATE_DISABLED);
    }
}

/* bcrypt runs in a short-lived child so the touchscreen remains responsive. */
static void save_login(const char *value)
{
    int fd;
    pid_t pid = start_child("disc-sftp", value ? "--password" : "--temporary", &fd);
    if (pid <= 0) {
        lv_label_set_text(password_status, "Cannot start helper");
        return;
    }
    size_t n = value ? strlen(value) : 0;
    if (n && send(fd, value, n, MSG_NOSIGNAL) != (ssize_t)n)
        kill(pid, SIGTERM);
    shutdown(fd, SHUT_WR);
    close(fd);
    saving = pid;
    save_at = now_ms();
    lv_textarea_set_text(password_field, "");
    set_mask(true);
    lv_label_set_text(password_status, "Saving...");
    lock_editor(true);
}

static void poll_login(void)
{
    int result = 0;
    pid_t done = waitpid(saving, &result, WNOHANG);
    if (!done || (done < 0 && errno == EINTR)) {
        if (now_ms() - save_at > 20000)
            kill(saving, SIGKILL);
        return;
    }
    saving = 0;
    lock_editor(false);
    if (done > 0 && WIFEXITED(result) && WEXITSTATUS(result) == 0) {
        credentials_changed();
        close_editor();
    } else {
        lv_label_set_text(password_status, "Cannot save. Check device storage.");
    }
}

static void remove_saved(lv_event_t *event)
{
    (void)event;
    if (saving) return;
    if (!password_entry) {
        save_login(NULL);
    } else if (child_pid && !busy && send_command("forget", password_entry, NULL)) {
        close_editor();
    }
}

static void password_event(lv_event_t *event)
{
    if (saving) return;
    if (lv_event_get_code(event) != LV_EVENT_READY) {
        close_editor();
        return;
    }
    const char *value = lv_textarea_get_text(password_field);
    size_t length = strlen(value);
    size_t printable = 0;
    while (value[printable] >= ' ' && value[printable] <= '~')
        ++printable;
    if (!password_entry) {
        if (length < 10 || length > 64 || printable != length) {
            lv_label_set_text(password_status, "Use 10-64 printable characters");
            return;
        }
        save_login(value);
        return;
    }
    bool recall = has_saved && !length;
    if (!recall && (length < 8 || length > 64 || printable != length ||
        (length == 64 && strspn(value, "0123456789abcdefABCDEF") != length))) {
        lv_label_set_text(password_status, "Use 8-63 ASCII or 64 hex digits");
        return;
    }
    if (child_pid && !busy && send_command(recall ? "recall" : "connect", password_entry, value))
        lv_label_set_text(status, "Connecting...");
    close_editor();
}

static void password_connect(lv_event_t *event)
{
    (void)event;
    lv_event_send(password_field, LV_EVENT_READY, NULL);
}

static void password_changed(lv_event_t *event)
{
    (void)event;
    lv_label_set_text(password_status, "");
}

static void entry_clicked(lv_event_t *event)
{
    radio_entry *entry = lv_event_get_user_data(event);
    if (busy || !child_pid)
        return;
    if (strcmp(connected, entry->address) == 0) {
        if (send_command("disconnect", entry, NULL))
            lv_label_set_text(status, "Disconnecting...");
    } else if (strcmp(entry->security, "Open") == 0) {
        if (send_command("connect", entry, NULL)) {
            lv_label_set_text(status, "Connecting...");
        }
    } else if (strcmp(entry->security, "WPA/WPA2 Personal") == 0) {
        prepare_editor(entry);
    } else {
        lv_label_set_text(status, "Security type unsupported");
    }
}

static bool valid_address(const char *address)
{
    if (strlen(address) != 17)
        return false;
    for (size_t index = 0; index < 17; ++index) {
        if (index % 3 == 2 ? address[index] != ':' : !isxdigit((unsigned char)address[index]))
            return false;
    }
    return true;
}

static unsigned char decode_ssid_byte(const char **name)
{
    const char *cursor = *name;
    unsigned char value = *cursor++;
    if (value == '\\' && *cursor) {
        value = *cursor++;
        if (value == 'x' && isxdigit((unsigned char)cursor[0]) && isxdigit((unsigned char)cursor[1])) {
            char hex[] = {cursor[0], cursor[1], '\0'};
            value = (unsigned char)strtoul(hex, NULL, 16);
            cursor += 2;
        } else if (value == 'n') {
            value = '\n';
        } else if (value == 'r') {
            value = '\r';
        } else if (value == 't') {
            value = '\t';
        } else if (value == 'e') {
            value = 27;
        }
    }
    *name = cursor;
    return value;
}

/* SSIDs are octets. Keep their original hex bytes for wpa_supplicant
 * and replace invalid UTF-8 before passing the display copy to LVGL. */
static void sanitize_name(char *name)
{
    unsigned char *s = (unsigned char *)name;
    while (*s) {
        if (*s < 128) {
            ++s;
            continue;
        }
        unsigned n = *s < 0xc2 ? 0 : *s < 0xe0 ? 2 : *s < 0xf0 ? 3 : *s <= 0xf4 ? 4 : 0;
        if ((*s == 0xe0 && s[1] < 0xa0) || (*s == 0xed && s[1] >= 0xa0) ||
            (*s == 0xf0 && s[1] < 0x90) || (*s == 0xf4 && s[1] >= 0x90))
            n = 0;
        for (unsigned i = 1; i < n; i++)
            if ((s[i] & 0xc0) != 0x80)
                n = 0;
        if (n)
            s += n;
        else
            *s++ = '?';
    }
}

static void add_row(char *record)
{
    char *flags = strchr(record, '\t');
    if (!flags || entry_count >= RADIO_MAX_ROWS)
        return;
    *flags++ = '\0';
    char *name = strchr(flags, '\t');
    if (!name || !valid_address(record) || !name[1])
        return;
    *name++ = '\0';
    for (size_t index = 0; index < entry_count; ++index) {
        if (strcmp(entries[index].address, record) == 0)
            return;
    }

    radio_entry *entry = &entries[entry_count++];
    strcpy(entry->address, record);
    entry->ssid_hex[0] = '\0';
    {
        size_t length = 0;
        const char *encoded = name;
        while (*encoded && length < 32) {
            unsigned char value = decode_ssid_byte(&encoded);
            snprintf(entry->ssid_hex + length * 2, 3, "%02x", (unsigned int)value);
            entry->name[length++] = value < 32 || value == 127 ? '?' : (char)value;
        }
        entry->name[length] = '\0';
        sanitize_name(entry->name);
        if (strstr(flags, "PSK"))
            entry->security = "WPA/WPA2 Personal";
        else if (strstr(flags, "[ESS]") && !strstr(flags, "WPA") && !strstr(flags, "RSN") &&
                 !strstr(flags, "WEP") && !strstr(flags, "OWE"))
            entry->security = "Open";
        else
            entry->security = "Unsupported security";
    }

    lv_obj_t *row = lv_btn_create(list);
    lv_obj_set_size(row, lv_pct(100), 52);
    lv_obj_set_style_bg_color(row, lv_color_hex(0x1a2936), 0);
    lv_obj_set_style_shadow_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_add_event_cb(row, entry_clicked, LV_EVENT_CLICKED, entry);
    lv_obj_t *icon = lv_label_create(row);
    lv_label_set_text(icon, LV_SYMBOL_WIFI);
    lv_obj_align(icon, LV_ALIGN_LEFT_MID, 12, 0);
    lv_obj_t *label = lv_label_create(row);
    lv_obj_set_size(label, 214, 24);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    if (name_font)
        lv_obj_set_style_text_font(label, name_font, 0);
    lv_label_set_text(label, entry->name);
    lv_obj_set_pos(label, 39, 4);
    entry->subtitle = lv_label_create(row);
    lv_obj_set_style_text_color(entry->subtitle, lv_color_hex(0xa0b5c5), 0);
    lv_obj_set_pos(entry->subtitle, 39, 29);
    show_entry_state(entry);
}

static void handle_line(void)
{
    char *payload = strchr(line, '\t');
    if (!payload || stopping)
        return;
    *payload++ = '\0';
    if (strcmp(line, "READY") == 0) {
        scan();
    } else if (strcmp(line, "ROW") == 0) {
        add_row(payload);
    } else if (strcmp(line, "LINK") == 0) {
        snprintf(connected, sizeof(connected), "%s", payload);
        for (size_t index = 0; index < entry_count; ++index)
            show_entry_state(&entries[index]);
    } else if (strcmp(line, "STATUS") == 0) {
        if (!entry_count && strcmp(payload, "Select a network") == 0)
            payload = "No Wi-Fi networks found";
        lv_label_set_text(status, payload);
    } else if (strcmp(line, "DONE") == 0) {
        set_busy(false);
        for (size_t i = 0; i < entry_count; ++i)
            show_entry_state(&entries[i]);
    }
}

static void read_channel(void)
{
    char buffer[1024];
    ssize_t length;
    while ((length = recv(channel, buffer, sizeof(buffer), 0)) > 0) {
        for (ssize_t index = 0; index < length; ++index) {
            if (buffer[index] == '\n') {
                line[line_length] = '\0';
                if (!oversized_line)
                    handle_line();
                line_length = 0;
                oversized_line = false;
            } else if (line_length < sizeof(line) - 1) {
                line[line_length++] = buffer[index];
            } else {
                oversized_line = true;
            }
        }
    }
}

void wifi_poll(void)
{
    if (saving) poll_login();
    if (!child_pid)
        return;
    read_channel();
    uint32_t elapsed = now_ms() - operation_at;
    if (stopping && elapsed >= RADIO_STOP_MS) {
        kill(-child_pid, SIGKILL);
    } else if (!stopping && busy && elapsed >= RADIO_TIMEOUT_MS) {
        timed_out = true;
        stop_radio("Wireless operation timed out");
    }

    pid_t finished = waitpid(child_pid, NULL, WNOHANG);
    if (!finished || (finished < 0 && errno == EINTR))
        return;
    read_channel();
    close(channel);
    channel = -1;
    child_pid = 0;
    if (password_entry && lv_scr_act() == password_screen)
        close_editor();
    connected[0] = '\0';
    clear_rows();
    set_busy(false);
    lv_obj_clear_state(toggle, LV_STATE_CHECKED | LV_STATE_DISABLED);
    lv_obj_add_state(refresh, LV_STATE_DISABLED);
    transfer_stop();
    if (stopping && !timed_out)
        lv_label_set_text(status, "Off");
    else if (!stopping && strcmp(lv_label_get_text(status), "Starting...") == 0)
        lv_label_set_text(status, "Wireless service failed to start");
}


static bool launch_radio(void)
{
    child_pid = start_child("wifi.sh", NULL, &channel);
    if (child_pid <= 0) {
        child_pid = 0;
        return false;
    }
    stopping = false;
    timed_out = false;
    line_length = 0;
    oversized_line = false;
    return true;
}

static void enable_radio(void)
{
    if (launch_radio()) {
        lv_obj_add_state(toggle, LV_STATE_CHECKED);
        lv_label_set_text(status, "Starting...");
        set_busy(true);
    } else {
        lv_obj_clear_state(toggle, LV_STATE_CHECKED);
        lv_label_set_text(status, "Cannot start Wi-Fi");
    }
}

static void toggle_clicked(lv_event_t *event)
{
    (void)event;
    if (lv_obj_has_state(toggle, LV_STATE_CHECKED)) {
        if (!child_pid)
            enable_radio();
    } else {
        stop_radio("Turning off...");
    }
}

static void refresh_clicked(lv_event_t *event)
{
    (void)event;
    if (child_pid && !busy)
        scan();
}


static void back_clicked(lv_event_t *event)
{
    (void)event;
    /* Navigation leaves the application-owned radio session intact. */
    lv_scr_load(parent_screen);
}

static lv_obj_t *wifi_button(lv_obj_t *parent, const char *text, lv_coord_t x, lv_coord_t y,
                        lv_event_cb_t callback, lv_event_code_t code)
{
    lv_obj_t *object = lv_btn_create(parent);
    lv_obj_set_size(object, 42, 40);
    lv_obj_set_style_pad_all(object, 0, 0);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_style_radius(object, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(object, lv_color_hex(0x1a2936), 0);
    lv_obj_set_style_shadow_width(object, 0, 0);
    lv_obj_t *label = lv_label_create(object);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    lv_obj_add_event_cb(object, callback, code, NULL);
    return object;
}

static lv_obj_t *screen(void)
{
    lv_obj_t *object = lv_obj_create(NULL);
    lv_obj_clear_flag(object, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(object, lv_color_hex(0x0c141d), 0);
    lv_obj_set_style_text_color(object, lv_color_white(), 0);
    return object;
}

static void make_screens(void)
{
    radio_screen = screen();
    draw_accent(radio_screen);
    lv_arc_set_bg_angles(lv_obj_get_child(radio_screen, 0), 243, 297);
    wifi_button(radio_screen, LV_SYMBOL_LEFT, 76, 31, back_clicked, LV_EVENT_CLICKED);
    title = lv_label_create(radio_screen);
    lv_label_set_text(title, "Wi-Fi");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 38);


    toggle = wifi_button(radio_screen, "Wi-Fi off", 106, 283, toggle_clicked, LV_EVENT_VALUE_CHANGED);
    lv_obj_set_size(toggle, 148, 42);
    lv_obj_add_flag(toggle, LV_OBJ_FLAG_CHECKABLE);
    lv_obj_set_style_bg_color(toggle, lv_color_hex(0x244d47), LV_STATE_CHECKED);
    refresh = wifi_button(radio_screen, LV_SYMBOL_REFRESH, 242, 32, refresh_clicked, LV_EVENT_CLICKED);
    lv_obj_add_state(refresh, LV_STATE_DISABLED);
    status = lv_label_create(radio_screen);

    lv_obj_set_width(status, 234);
    lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(status, lv_color_hex(0xa0b5c5), 0);
    lv_obj_align(status, LV_ALIGN_TOP_MID, 0, 79);
    spinner = lv_spinner_create(radio_screen, 900, 80);
    lv_obj_set_size(spinner, 24, 24);

    lv_obj_set_pos(spinner, 268, 78);
    lv_obj_set_style_arc_color(spinner, lv_color_hex(0x62ebc0), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(spinner, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_width(spinner, 3, LV_PART_INDICATOR);
    lv_obj_add_flag(spinner, LV_OBJ_FLAG_HIDDEN);

    list = lv_obj_create(radio_screen);
    lv_obj_remove_style_all(list);

    lv_obj_set_size(list, 270, 165);
    lv_obj_set_pos(list, 45, 106);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 4, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_AUTO);

    password_screen = screen();
    editor_back = wifi_button(password_screen, LV_SYMBOL_LEFT, 76, 24, password_event, LV_EVENT_CLICKED);
    password_title = lv_label_create(password_screen);
    lv_obj_set_width(password_title, 147);
    lv_label_set_long_mode(password_title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(password_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_height(password_title, 24);
    if (name_font)
        lv_obj_set_style_text_font(password_title, name_font, 0);
    lv_obj_align(password_title, LV_ALIGN_TOP_MID, 13, 33);
    password_field = lv_textarea_create(password_screen);
    lv_obj_set_style_bg_color(password_field, lv_color_hex(0x1a2936), 0);
    lv_obj_set_style_border_color(password_field, lv_color_hex(0x62ebc0), 0);
    lv_obj_set_style_text_color(password_field, lv_color_white(), 0);
    lv_obj_set_style_text_color(password_field, lv_color_hex(0xa0b5c5), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_size(password_field, 191, 41);
    lv_obj_align(password_field, LV_ALIGN_TOP_MID, -34, 64);
    reveal = wifi_button(password_screen, "Show", 248, 64, toggle_mask, LV_EVENT_CLICKED);
    lv_obj_set_size(reveal, 62, 41);
    lv_obj_set_style_text_color(lv_obj_get_child(reveal, 0), lv_color_hex(0x62ebc0), 0);
    lv_textarea_set_one_line(password_field, true);
    lv_textarea_set_password_mode(password_field, true);
    lv_textarea_set_password_show_time(password_field, 0);
    lv_textarea_set_max_length(password_field, 64);
    lv_textarea_set_placeholder_text(password_field, "Wi-Fi password");
    password_status = lv_label_create(password_screen);
    lv_label_set_text(password_status, "");
    lv_obj_set_width(password_status, 300);
    lv_obj_set_style_text_font(password_status, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_align(password_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(password_status, lv_color_hex(0xb4c9d8), 0);
    lv_obj_align(password_status, LV_ALIGN_TOP_MID, 0, 108);

    password_keyboard = lv_keyboard_create(password_screen);
    lv_obj_set_size(password_keyboard, 316, 152);
    lv_obj_align(password_keyboard, LV_ALIGN_TOP_MID, 0, 127);
    lv_obj_set_style_bg_opa(password_keyboard, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(password_keyboard, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(password_keyboard, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_gap(password_keyboard, 4, LV_PART_MAIN);
    lv_obj_set_style_text_font(password_keyboard, &lv_font_montserrat_20, LV_PART_ITEMS);
    lv_obj_set_style_text_color(password_keyboard, lv_color_white(), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(password_keyboard, lv_color_hex(0x1a2936), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(password_keyboard, lv_color_hex(0x246854), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_radius(password_keyboard, 6, LV_PART_ITEMS);
    lv_keyboard_set_map(password_keyboard, LV_KEYBOARD_MODE_TEXT_LOWER, password_lower_keys, password_letter_widths);
    lv_keyboard_set_map(password_keyboard, LV_KEYBOARD_MODE_TEXT_UPPER, password_upper_keys, password_letter_widths);
    lv_keyboard_set_map(password_keyboard, LV_KEYBOARD_MODE_SPECIAL, password_symbol_keys, password_symbol_widths);
    lv_keyboard_set_textarea(password_keyboard, password_field);

    erase = wifi_button(password_screen, "Forget", 77, 285, remove_saved, LV_EVENT_CLICKED);
    lv_obj_set_size(erase, 92, 42);
    submit = wifi_button(password_screen, "Connect", 0, 0, password_connect, LV_EVENT_CLICKED);
    lv_obj_set_size(submit, 154, 42);
    lv_obj_set_style_bg_color(submit, lv_color_hex(0x62ebc0), 0);
    lv_obj_set_style_bg_color(submit, lv_color_hex(0x79ffde), LV_STATE_PRESSED);
    lv_obj_t *connect_label = lv_obj_get_child(submit, 0);
    lv_obj_set_style_text_color(connect_label, lv_color_hex(0x0c141d), 0);
    lv_obj_set_style_text_font(connect_label, &lv_font_montserrat_20, 0);
    lv_obj_add_event_cb(password_field, password_event, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(password_field, password_changed, LV_EVENT_VALUE_CHANGED, NULL);
}


bool wifi_linked(void)
{
    return child_pid && !stopping && connected[0];
}

void wifi_open(lv_obj_t *parent, const lv_font_t *font)
{
    if (!radio_screen) {
        name_font = font;
        make_screens();
    }
    parent_screen = parent;
    lv_scr_load(radio_screen);
    if (!child_pid)
        enable_radio();
}

void wifi_close(void)
{
    if (saving) {
        kill(saving, SIGTERM);
        while (waitpid(saving, NULL, 0) < 0 && errno == EINTR) {}
        saving = 0;
    }
    stop_radio("Turning off...");
    while (child_pid) {
        wifi_poll();
        usleep(10000);
    }
}
