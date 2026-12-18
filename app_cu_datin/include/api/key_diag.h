#ifndef KEY_DIAG_H
#define KEY_DIAG_H

/* Test builds only. Never pass key codes, input buffers or card data here. */
#ifndef KEY_DIAG
#define KEY_DIAG 0
#endif

struct key_trace;

#if KEY_DIAG
#include <stdint.h>
#include "os_sys_api.h"

enum key_metric {
    KD_POLL_US, KD_GPIO_FAIL, KD_READ, KD_READ_US, KD_READ_FAIL, KD_UNKNOWN, KD_NO_RELEASE,
    KD_DOWN, KD_UP, KD_LONG, KD_POST_US, KD_DEPTH, KD_FULL, KD_CLEARED, KD_PAGE_RESET,
    KD_DISPATCH, KD_QUEUE_US, KD_GLOBAL_US, KD_PAGE_US, KD_FB, KD_NO_FB, KD_FB_FAIL,
    KD_WAIT_FB_US, KD_FB_US, KD_TOTAL_US,
    KD_MUTED_CALL, KD_MUTED_CARD, KD_REQUEST, KD_LOCK_US, KD_REPLACED, KD_STOPPED,
    KD_WORK, KD_WAKE_US, KD_OPEN_US, KD_OPEN_FAIL, KD_FRAME, KD_WRITE_FAIL,
    KD_SEND_BYTES, KD_ZERO_LEN, KD_SHORT, KD_BYTES, KD_FIRST_US, KD_END, KD_END_US,
    KD_COMPLETE, KD_INTERRUPTED, KD_TAIL_CUT, KD_FLUSH, KD_FLUSH_FAIL,
    KD_DEL_DROP, KD_DEL_EXTRA, KD_X_DOWN, KD_X_UP, KD_SWITCH_US, KD_SLOW_DROP,
    KD_AO_OPEN, KD_AO_UP, KD_AO_DOWN, KD_AO_REUSE, KD_AO_OTHER, KD_AO_FAIL,
    KD_AO_OPEN_US, KD_AO_UP_US, KD_AO_DOWN_US, KD_AO_REUSE_US, KD_AO_OTHER_US,
    KD_AO_LOCK_US, KD_AO_FORMAT_US, KD_AO_SETTINGS_US,
    KD_SCAN_WORK_US, KD_SCAN_SLEEP_US, KD_GPIO_US, KD_HOLD_DROP,
    KD_PROTECTED_PROMPT, KD_YIELD_PROMPT,
    KD_RESET_DOWN, KD_RESET_UP, KD_RESET_LONG, KD_RESET_OTHER,
    KD_AMP_REUSE, KD_AMP_CANCEL, KD_AMP_DROP,
    KD_COUNT
};

struct key_scan {
    uint32_t gap_us, read_us, work_us, sleep_us, down_gap_us;
    unsigned unknown, press;
};

enum key_stage {
    KD_QUIT, KD_LAYER, KD_ENTER, KD_ICON, KD_FONT, KD_WIDGET, KD_COMMAND,
    KD_CARD_DRAW, KD_USER_SAVE, KD_CONFIG_SAVE, KD_BACKGROUND, KD_CLOCK, KD_STAGE_COUNT
};

struct key_fb {
    uint32_t lock, get, draw, put;
};

struct key_ao {
    unsigned from_hz, to_hz;
    uint32_t lock_us, format_us, settings_us;
    bool change, ok;
};

void key_diag_start(int tone_index);
const char *key_diag_page(const layout *page);
void key_diag_poll(uint32_t gap_us, uint32_t sleep_us);
void key_diag_dial_active(bool active);
/* Only these two shortcuts can be named. Never pass the panel's raw data. */
enum dial_shortcut { KD_OTHER, KD_X, KD_OK };
void key_diag_scan_down(enum dial_shortcut key);
void key_diag_scan_long(void);
void key_diag_scan_change(enum dial_shortcut key);
void key_diag_scan_up(const char *reason);
void key_diag_dial_hold(const char *key, const char *state, long elapsed_ms);
void key_diag_password_enter(const char *mode);
void key_diag_stage(enum key_stage stage, uint32_t start_us);
void key_diag_read(uint32_t read_us, bool unknown);
struct key_scan key_diag_take_scan(void);
void key_diag_dispatch_begin(uint32_t posted_us, uint32_t queued_us, struct key_scan scan,
                             const char *page, const char *phase);
void key_diag_callback(enum key_metric field, uint32_t start_us);
void key_diag_switch(const char *to, uint32_t elapsed_us);
struct key_trace *key_diag_audio_request(uint32_t request_us);
void key_diag_audio_wake(struct key_trace *trace, uint32_t wake_us);
void key_diag_audio_config(struct key_trace *trace, const struct key_ao *config);
void key_diag_audio_send(struct key_trace *trace, uint32_t start_us, uint32_t end_us,
                         int total, int remain, uint32_t query_us, bool ok);
void key_diag_amplifier(bool on, bool ok);
void key_diag_audio_done(struct key_trace *trace, const char *result, bool sent);
void key_diag_dispatched(void);
void key_diag_dial_digit(int full);
void key_diag_dial_delete(unsigned before);
void key_diag_dial_reset(void);
void key_diag_display(uint32_t start_us, int result, struct key_fb fb);
uint32_t key_diag_us(void);
void key_diag_add(enum key_metric field, unsigned value);
void key_diag_max(enum key_metric field, unsigned value);
extern int key_diag_tone;
#define KD_STAGE(stage, action) do { \
    uint32_t kd_start_us = key_diag_us(); \
    action; \
    key_diag_stage(stage, kd_start_us); \
} while (0)
#define KD_INC(field) key_diag_add(field, 1)
#define KD_BEGIN(name) uint32_t name = key_diag_us()
#define KD_ELAPSED(field, name) key_diag_max(field, key_diag_us() - (name))
#else
#define KD_STAGE(stage, action) do { action; } while (0)
#define KD_INC(field) ((void)0)
#define KD_BEGIN(name) ((void)0)
#define KD_ELAPSED(field, name) ((void)0)
#endif
#endif
