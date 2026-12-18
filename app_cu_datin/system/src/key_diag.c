#include "key_diag.h"

#if KEY_DIAG
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

/* Independent counters: a request and its completion can straddle reports.
 * No I/O or diagnostic mutex in the sampler, UI or playback thread. */
static unsigned metrics[KD_COUNT];
int key_diag_tone = -1;

uint32_t key_diag_us(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    /* Durations use unsigned subtraction, including across wraparound. */
    return (uint32_t)now.tv_sec * 1000000u + now.tv_nsec / 1000u;
}

void key_diag_add(enum key_metric field, unsigned value)
{
    __atomic_fetch_add(&metrics[field], value, __ATOMIC_RELAXED);
}

void key_diag_max(enum key_metric field, unsigned value)
{
    unsigned old = __atomic_load_n(&metrics[field], __ATOMIC_RELAXED);
    while (old < value && !__atomic_compare_exchange_n(&metrics[field], &old, value,
                                                       0, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
        ;
}

/* Snapshot the poll that produced the event, not a peak from an earlier idle period. */
static struct key_scan scan;

void key_diag_poll(uint32_t gap_us, uint32_t sleep_us)
{
    scan = (struct key_scan){ .gap_us = gap_us, .sleep_us = sleep_us,
                              .work_us = gap_us - sleep_us };
    key_diag_max(KD_POLL_US, gap_us);
    key_diag_max(KD_SCAN_WORK_US, scan.work_us);
    key_diag_max(KD_SCAN_SLEEP_US, sleep_us);
}

void key_diag_read(uint32_t read_us, bool unknown)
{
    scan.read_us = read_us;
    scan.unknown = unknown;
    key_diag_max(KD_READ_US, read_us);
    if (unknown) KD_INC(KD_UNKNOWN);
}

struct key_scan key_diag_take_scan(void)
{
    return scan;
}

/* The UI reserves a slot until the next display pass. A queued click owns a
 * second reference until the first frame or cancellation, in either order.
 * Only the last owner publishes. A blocked AO cannot hold up other traces. */
enum { RESPONSE_SLOTS = 64, SLOT_FREE = 0, SLOT_BUSY, SLOT_READY };
struct key_trace {
    unsigned owners, id, batch, level;
    const char *page, *to, *phase, *audio;
    struct key_scan scan;
    struct key_fb display;
    uint32_t stage[KD_STAGE_COUNT];
    uint32_t posted, post, queue, global, page_us, switch_us, done, wait, fb, ui;
    int rc;
    bool requested, sent;
    uint32_t request, wake, audio_us, request_gap_us;
    uint32_t send_end, send_us, send_gap_us, query_us;
    int buf_total, buf_remain;
    bool send_measured;
    struct key_ao ao;
};
static struct key_trace responses[RESPONSE_SLOTS];
static unsigned slot_state[RESPONSE_SLOTS];
static struct key_trace *batch[RESPONSE_SLOTS];
static unsigned batch_size, batch_events, event_id, next_slot;
/* Page switches and audio unrelated to this thread must not attach to a key. */
static __thread struct key_trace *current;

void key_diag_stage(enum key_stage stage, uint32_t start_us)
{
    if (current) current->stage[stage] += key_diag_us() - start_us;
}

/* Scanner and UI publish only shortcut milestones. The reporter owns UART I/O.
 * A press number follows the original DOWN through the event queue and across
 * the password page change. A release can arrive after the dial page quits. */
enum { HOLD_SLOTS = 128 };
struct hold_record {
    unsigned press, id, ms;
    const char *source, *key, *state, *detail;
};
static struct hold_record holds[HOLD_SLOTS];
static unsigned hold_state[HOLD_SLOTS], hold_next, dial_active;
static unsigned press_number;
static struct {
    unsigned press;
    uint32_t start;
    enum dial_shortcut key, changed_to;
    bool long_seen, three_seconds, changed;
} held; /* Scanner only. */

static void record_hold(struct hold_record record)
{
    unsigned slot = __atomic_fetch_add(&hold_next, 1, __ATOMIC_RELAXED) % HOLD_SLOTS;
    unsigned free = SLOT_FREE;
    if (!__atomic_compare_exchange_n(&hold_state[slot], &free, SLOT_BUSY, 0,
                                     __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        KD_INC(KD_HOLD_DROP);
        return;
    }
    holds[slot] = record;
    __atomic_store_n(&hold_state[slot], SLOT_READY, __ATOMIC_RELEASE);
}

void key_diag_dial_active(bool active)
{
    __atomic_store_n(&dial_active, active, __ATOMIC_RELEASE);
}

static const char *shortcut_name(enum dial_shortcut key)
{
    return key == KD_X ? "X" : key == KD_OK ? "OK" : "OTHER";
}

static void scan_hold(const char *state, const char *detail)
{
    record_hold((struct hold_record){held.press, 0, (key_diag_us() - held.start) / 1000,
                                    "scan", shortcut_name(held.key), state, detail});
}

void key_diag_scan_down(enum dial_shortcut key)
{
    static uint32_t last_down;
    held = (typeof(held)){.start = key_diag_us()};
    scan.down_gap_us = last_down ? held.start - last_down : 0;
    last_down = held.start;
    if (key == KD_OTHER || !__atomic_load_n(&dial_active, __ATOMIC_ACQUIRE)) return;
    held.key = key;
    scan.press = held.press = ++press_number;
    scan_hold("DOWN", "-");
}

void key_diag_scan_long(void)
{
    if (!held.press) return;
    scan.press = held.press;
    if (!held.long_seen) {
        held.long_seen = true;
        scan_hold("LONG_START", "-");
    }
    if (!held.three_seconds && key_diag_us() - held.start >= 3000000u) {
        held.three_seconds = true;
        scan_hold("HELD_3S", "-");
    }
}

void key_diag_scan_change(enum dial_shortcut key)
{
    if (!__atomic_load_n(&dial_active, __ATOMIC_ACQUIRE)) return;
    if (held.key == KD_OTHER && key == KD_OTHER) return;
    /* The scanner may see the same mismatch on every poll. Log it once. */
    if (held.changed && held.changed_to == key) return;
    held.changed = true;
    held.changed_to = key;
    scan_hold("NO_RELEASE", shortcut_name(key));
}

void key_diag_scan_up(const char *reason)
{
    if (held.press) {
        scan.press = held.press;
        scan_hold("UP", reason);
    }
    held.press = 0;
}

void key_diag_dial_hold(const char *key, const char *state, long elapsed_ms)
{
    record_hold((struct hold_record){current ? current->scan.press : 0, current ? current->id : 0,
                                    elapsed_ms > 0 ? (unsigned)elapsed_ms : 0, "dial", key, state, "-"});
}

void key_diag_password_enter(const char *mode)
{
    record_hold((struct hold_record){current ? current->scan.press : 0, current ? current->id : 0,
                                    0, "password", NULL, NULL, mode});
}

static void report_holds(unsigned window)
{
    unsigned start = __atomic_load_n(&hold_next, __ATOMIC_RELAXED);
    for (unsigned i = 0; i < HOLD_SLOTS; ++i) {
        unsigned slot = (start + i) % HOLD_SLOTS;
        if (__atomic_load_n(&hold_state[slot], __ATOMIC_ACQUIRE) != SLOT_READY) continue;
        struct hold_record r = holds[slot];
        __atomic_store_n(&hold_state[slot], SLOT_FREE, __ATOMIC_RELEASE);
        if (!r.key)
            printf("[KDIAG] w=%u password_enter mode=%s press=%u id=%u\n", window, r.detail, r.press, r.id);
        else
            printf("[KDIAG] w=%u hold press=%u id=%u src=%s key=%s state=%s hold_ms=%u detail=%s\n",
                   window, r.press, r.id, r.source, r.key, r.state, r.ms, r.detail);
    }
}

static struct key_trace *reserve_trace(void)
{
    for (unsigned i = 0; i < RESPONSE_SLOTS; ++i) {
        unsigned slot = next_slot++ % RESPONSE_SLOTS;
        if (__atomic_load_n(&slot_state[slot], __ATOMIC_ACQUIRE) != SLOT_FREE) continue;
        __atomic_store_n(&slot_state[slot], SLOT_BUSY, __ATOMIC_RELAXED);
        return &responses[slot];
    }
    KD_INC(KD_SLOW_DROP);
    return NULL;
}

static bool slow_detail(const struct key_trace *t)
{
    return t->level || t->rc < 0 || t->scan.unknown || (t->requested && !t->sent);
}

static void finish_trace(struct key_trace *t)
{
    if (__atomic_sub_fetch(&t->owners, 1, __ATOMIC_ACQ_REL)) return;
    uint32_t peak = t->ui;
    /* The poll gap is context, not an estimate to add to UI latency. */
    if (t->scan.gap_us > peak) peak = t->scan.gap_us;
    if (t->scan.read_us > peak) peak = t->scan.read_us;
    if (t->requested) {
        uint32_t audio = t->request - t->posted + t->audio_us;
        if (audio > peak) peak = audio;
    }
    t->level = peak >= 200000 ? 200 : peak >= 100000 ? 100 : peak >= 50000 ? 50 : 0;
    /* A fast click following a late one can also have an abnormal interval. */
    bool detail = t->requested || slow_detail(t);
    __atomic_store_n(&slot_state[t - responses], detail ? SLOT_READY : SLOT_FREE, __ATOMIC_RELEASE);
}

void key_diag_callback(enum key_metric field, uint32_t start_us)
{
    uint32_t elapsed = key_diag_us() - start_us;
    key_diag_max(field, elapsed);
    if (!current) return;
    if (field == KD_GLOBAL_US) current->global = elapsed;
    if (field == KD_PAGE_US) current->page_us = elapsed;
}

void key_diag_switch(const char *to, uint32_t elapsed_us)
{
    key_diag_max(KD_SWITCH_US, elapsed_us);
    if (!current) return;
    current->to = to;
    current->switch_us = elapsed_us; /* Included in the page callback. */
}

struct key_trace *key_diag_audio_request(uint32_t request_us)
{
    /* Called under the playback request mutex. */
    static uint32_t last_request;
    uint32_t gap = last_request ? request_us - last_request : 0;
    last_request = request_us;
    if (!current || current->requested) return NULL;
    current->request_gap_us = gap;
    current->buf_total = current->buf_remain = -1;
    current->requested = true;
    current->request = request_us;
    ++current->owners; /* Still private until audio_play releases its request lock. */
    return current;
}

void key_diag_audio_wake(struct key_trace *t, uint32_t wake_us)
{
    key_diag_max(KD_WAKE_US, wake_us);
    if (t) t->wake = wake_us;
}

void key_diag_audio_config(struct key_trace *t, const struct key_ao *c)
{
    enum key_metric count, duration;
    if (!c->from_hz) {
        count = KD_AO_OPEN; duration = KD_AO_OPEN_US;
    } else if (!c->change) {
        count = KD_AO_REUSE; duration = KD_AO_REUSE_US;
    } else if (c->from_hz == 8000 && c->to_hz == 16000) {
        count = KD_AO_UP; duration = KD_AO_UP_US;
    } else if (c->from_hz == 16000 && c->to_hz == 8000) {
        count = KD_AO_DOWN; duration = KD_AO_DOWN_US;
    } else {
        count = KD_AO_OTHER; duration = KD_AO_OTHER_US;
    }
    KD_INC(count);
    if (!c->ok) KD_INC(KD_AO_FAIL);
    key_diag_max(duration, c->lock_us + c->format_us + c->settings_us);
    key_diag_max(KD_AO_LOCK_US, c->lock_us);
    key_diag_max(KD_AO_FORMAT_US, c->format_us);
    key_diag_max(KD_AO_SETTINGS_US, c->settings_us);
    if (t) t->ao = *c;
}

/* Capture the AO return separately from the diagnostic query. Neither timestamp
 * is a measurement of when the speaker becomes audible. */
void key_diag_audio_send(struct key_trace *t, uint32_t start_us, uint32_t end_us,
                         int total, int remain, uint32_t query_us, bool ok)
{
    static uint32_t last_send; /* Playback worker only. */
    t->send_measured = true;
    t->send_us = end_us - start_us;
    t->send_end = end_us;
    t->buf_total = total;
    t->buf_remain = remain;
    t->query_us = query_us;
    if (ok) {
        t->send_gap_us = last_send ? end_us - last_send : 0;
        last_send = end_us;
        key_diag_max(KD_FIRST_US, end_us - t->request);
    }
}

void key_diag_audio_done(struct key_trace *t, const char *result, bool sent)
{
    if (!t) return;
    t->audio_us = (t->send_measured ? t->send_end : key_diag_us()) - t->request;
    t->audio = result;
    t->sent = sent;
    finish_trace(t);
}

static void report_responses(unsigned window)
{
    for (unsigned i = 0; i < RESPONSE_SLOTS; ++i) {
        if (__atomic_load_n(&slot_state[i], __ATOMIC_ACQUIRE) != SLOT_READY) continue;
        const struct key_trace *t = &responses[i];
        if (t->requested) {
            printf("[KDIAG] w=%u click id=%u page=%s down_gap_us=%u req_gap_us=%u send_gap_us=%u "
                   "ao_at_us=%u send_us=%u buf_total=%d buf_remain=%d query_us=%u result=%s\n",
                   window, t->id, t->page, t->scan.down_gap_us, t->request_gap_us, t->send_gap_us,
                   t->send_end, t->send_us, t->buf_total, t->buf_remain, t->query_us, t->audio);
        }
        if (!slow_detail(t)) {
            __atomic_store_n(&slot_state[i], SLOT_FREE, __ATOMIC_RELEASE);
            continue;
        }
        const struct key_ao *c = &t->ao;
        printf("[KDIAG] w=%u slow id=%u level_ms=%u age_ms=%u page=%s to=%s phase=%s "
               "poll_us=%u read_us=%u unknown=%u post_us=%u queue_us=%u global_us=%u "
               "page_us=%u switch_us=%u display=%s batch=%u wait_us=%u fb_us=%u ui_us=%u "
               "audio=%s wake_us=%u from_hz=%u to_hz=%u ao_lock_us=%u format_us=%u "
               "settings_us=%u first_us=%u audio_us=%u\n",
               window, t->id, t->level, (key_diag_us() - t->posted) / 1000,
               t->page, t->to, t->phase, t->scan.gap_us, t->scan.read_us, t->scan.unknown,
               t->post, t->queue, t->global, t->page_us, t->switch_us,
               t->rc > 0 ? "idle" : t->rc < 0 ? "error" : "submit", t->batch,
               t->wait, t->fb, t->ui, t->audio, t->wake, c->from_hz, c->to_hz,
               c->lock_us, c->format_us, c->settings_us, t->sent ? t->audio_us : 0,
               t->requested ? t->request - t->posted + t->audio_us : 0);
        if (t->ui >= 50000 || t->scan.gap_us >= 50000 || t->rc < 0) {
            printf("[KDIAG] w=%u stages id=%u press=%u work_us=%u sleep_us=%u "
                   "quit_us=%u layer_us=%u enter_us=%u icon_us=%u font_us=%u widget_us=%u "
                   "command_us=%u card_draw_us=%u user_save_us=%u config_save_us=%u "
                   "bg_us=%u clock_us=%u fb_lock_us=%u fb_get_us=%u fb_draw_us=%u fb_put_us=%u\n",
                   window, t->id, t->scan.press, t->scan.work_us, t->scan.sleep_us,
                   t->stage[KD_QUIT], t->stage[KD_LAYER], t->stage[KD_ENTER],
                   t->stage[KD_ICON], t->stage[KD_FONT], t->stage[KD_WIDGET],
                   t->stage[KD_COMMAND], t->stage[KD_CARD_DRAW], t->stage[KD_USER_SAVE],
                   t->stage[KD_CONFIG_SAVE], t->stage[KD_BACKGROUND], t->stage[KD_CLOCK],
                   t->display.lock, t->display.get,
                   t->display.draw, t->display.put);
        }
        __atomic_store_n(&slot_state[i], SLOT_FREE, __ATOMIC_RELEASE);
    }
}

/* Only the event loop writes delete traces. Publish completed records to the
 * reporter in batches; never wait for the UART or print from a callback. */
enum { TRACE_CAPACITY = 32, DIAL_WIDTH = 4 };
struct delete_trace {
    unsigned run, step, extra, superseded;
    uint32_t down_cb, post, queue, callback, wait, fb, total;
    int result;
};
static struct delete_trace traces[TRACE_CAPACITY];
static unsigned published, consumed, staged;
static unsigned run, extra, remaining;
static int pending, tracing;
static uint32_t first_post, first_done, posted, queued, dispatched;

static struct delete_trace *trace_at(unsigned index)
{
    return &traces[index % TRACE_CAPACITY];
}

/* The next edit or leaving the page can overwrite a drawing before a flip. */
static void supersede_previous(void)
{
    if (staged != 0) trace_at(published + staged - 1)->superseded = 1;
}

void key_diag_dial_reset(void)
{
    supersede_previous();
    extra = remaining = 0;
}

void key_diag_dial_digit(int full)
{
    if (!full) {
        key_diag_dial_reset();
        return;
    }
    ++extra;
    KD_INC(KD_DEL_EXTRA);
}

void key_diag_dial_delete(unsigned before)
{
    KD_INC(KD_X_DOWN);
    if (before == 0) return;
    supersede_previous();
    if (before == DIAL_WIDTH) {
        ++run;
        remaining = before;
    }
    /* Only follow a consecutive run starting from a full dial box. */
    if (remaining != before) return;
    --remaining;
    if (published + staged - __atomic_load_n(&consumed, __ATOMIC_ACQUIRE) >= TRACE_CAPACITY) {
        KD_INC(KD_DEL_DROP);
        return;
    }
    struct delete_trace *t = trace_at(published + staged++);
    *t = (struct delete_trace){
        .run = run, .step = DIAL_WIDTH - remaining, .extra = extra,
        .down_cb = key_diag_us() - dispatched,
        .post = queued - posted, .queue = dispatched - queued,
        .callback = dispatched, .total = posted
    };
    tracing = 1;
}

void key_diag_dispatch_begin(uint32_t posted_us, uint32_t queued_us, struct key_scan sample,
                             const char *page, const char *phase)
{
    posted = posted_us;
    queued = queued_us;
    dispatched = key_diag_us();
    KD_INC(KD_DISPATCH);
    key_diag_max(KD_QUEUE_US, dispatched - queued);
    ++event_id;
    ++batch_events;
    current = reserve_trace();
    if (current) {
        *current = (struct key_trace){
            .owners = 1, .id = event_id, .page = page, .to = page, .phase = phase,
            .scan = sample, .posted = posted, .post = queued - posted,
            .queue = dispatched - queued, .audio = "none"
        };
    }
}

void key_diag_dispatched(void)
{
    uint32_t done = key_diag_us();
    if (current) {
        current->done = done;
        batch[batch_size++] = current;
        current = NULL;
    }
    if (tracing) {
        struct delete_trace *t = trace_at(published + staged - 1);
        t->callback = done - dispatched;
        t->wait = done;
        tracing = 0;
    }
    if (pending) return;
    first_post = posted;
    first_done = done;
    pending = 1;
}

void key_diag_display(uint32_t start_us, int result, struct key_fb fb)
{
    if (!pending) return;
    pending = 0;
    uint32_t end = key_diag_us();
    for (unsigned i = 0; i < batch_size; ++i) {
        struct key_trace *t = batch[i];
        t->rc = result;
        t->batch = batch_events;
        /* With no dirty buffer, the only observed UI work ends at dispatch. */
        if (result <= 0) {
            t->display = fb;
            t->wait = start_us - t->done;
            t->fb = end - start_us;
        }
        t->ui = (result > 0 ? t->done : end) - t->posted;
        finish_trace(t);
    }
    batch_size = batch_events = 0;
    for (unsigned i = 0; i < staged; ++i) {
        struct delete_trace *t = trace_at(published + i);
        t->result = result;
        t->wait = start_us - t->wait;
        t->fb = end - start_us;
        t->total = end - t->total;
    }
    if (staged) {
        __atomic_store_n(&published, published + staged, __ATOMIC_RELEASE);
        staged = 0;
    }
    if (result > 0) {
        KD_INC(KD_NO_FB);
        return;
    }
    key_diag_max(KD_WAIT_FB_US, start_us - first_done);
    key_diag_max(KD_FB_US, end - start_us);
    if (result < 0) {
        KD_INC(KD_FB_FAIL);
        return;
    }
    KD_INC(KD_FB);
    key_diag_max(KD_TOTAL_US, end - first_post);
}

/* GPIO writers are serialized by the amplifier mutex. The reporter never
 * takes that lock, even while the UART is blocked. */
enum { AMP_SLOTS = 32 };
struct amp_event { uint32_t at; bool on, ok; };
static struct amp_event amp_events[AMP_SLOTS];
static unsigned amp_written, amp_read;

void key_diag_amplifier(bool on, bool ok)
{
    unsigned n = __atomic_load_n(&amp_written, __ATOMIC_RELAXED);
    if (n - __atomic_load_n(&amp_read, __ATOMIC_ACQUIRE) >= AMP_SLOTS) {
        KD_INC(KD_AMP_DROP);
        return;
    }
    amp_events[n % AMP_SLOTS] = (struct amp_event){key_diag_us(), on, ok};
    __atomic_store_n(&amp_written, n + 1, __ATOMIC_RELEASE);
}

static void report_amplifier(unsigned window)
{
    unsigned limit = __atomic_load_n(&amp_written, __ATOMIC_ACQUIRE);
    unsigned n = __atomic_load_n(&amp_read, __ATOMIC_RELAXED);
    while (n != limit) {
        struct amp_event e = amp_events[n++ % AMP_SLOTS];
        __atomic_store_n(&amp_read, n, __ATOMIC_RELEASE);
        printf("[KDIAG] w=%u amp at_us=%u on=%u ok=%u\n", window, e.at, e.on, e.ok);
    }
}

static void report(unsigned window)
{
    unsigned m[KD_COUNT];
    int active = 0;
    for (int i = 0; i < KD_COUNT; ++i) {
        m[i] = __atomic_exchange_n(&metrics[i], 0, __ATOMIC_RELAXED);
        if (i != KD_POLL_US && i != KD_SCAN_WORK_US && i != KD_SCAN_SLEEP_US &&
            i != KD_GPIO_US && m[i]) active = 1;
    }
    unsigned limit = __atomic_load_n(&published, __ATOMIC_ACQUIRE);
    unsigned next = __atomic_load_n(&consumed, __ATOMIC_RELAXED);
    /* A late audio result or release can arrive in an otherwise idle window. */
    report_amplifier(window);
    report_holds(window);
    report_responses(window);
    if (next == limit && !active && m[KD_POLL_US] < 30000) {
        fflush(stdout);
        return;
    }

    printf("[KDIAG] w=%u scan poll_us=%u gpio_err=%u reads=%u read_us=%u i2c_err=%u unknown=%u no_release=%u down=%u up=%u long=%u "
           "work_us=%u sleep_us=%u gpio_us=%u hold_drop=%u\n"
           "[KDIAG] w=%u ui post_us=%u depth=%u full=%u cleared=%u reset_slots=%u dispatched=%u queue_us=%u global_us=%u page_us=%u fb=%u idle=%u fb_err=%u wait_fb_us=%u fb_us=%u total_us=%u switch_us=%u slow_drop=%u\n"
           "[KDIAG] w=%u audio mute_call=%u mute_card=%u req=%u lock_us=%u replaced=%u stopped=%u work=%u wake_us=%u open_us=%u open_err=%u send_ok=%u write_err=%u submitted=%u zero_len=%u short=%u reported=%u first_us=%u end=%u end_us=%u complete=%u interrupted=%u tail_cut=%u flush_ok=%u flush_err=%u "
           "protected_prompt=%u yield_prompt=%u\n",
           window, m[KD_POLL_US], m[KD_GPIO_FAIL], m[KD_READ], m[KD_READ_US], m[KD_READ_FAIL],
           m[KD_UNKNOWN], m[KD_NO_RELEASE], m[KD_DOWN], m[KD_UP], m[KD_LONG],
           m[KD_SCAN_WORK_US], m[KD_SCAN_SLEEP_US], m[KD_GPIO_US], m[KD_HOLD_DROP],
           window, m[KD_POST_US], m[KD_DEPTH], m[KD_FULL], m[KD_CLEARED], m[KD_PAGE_RESET],
           m[KD_DISPATCH], m[KD_QUEUE_US], m[KD_GLOBAL_US], m[KD_PAGE_US], m[KD_FB],
           m[KD_NO_FB], m[KD_FB_FAIL], m[KD_WAIT_FB_US], m[KD_FB_US], m[KD_TOTAL_US],
           m[KD_SWITCH_US], m[KD_SLOW_DROP],
           window, m[KD_MUTED_CALL], m[KD_MUTED_CARD], m[KD_REQUEST], m[KD_LOCK_US],
           m[KD_REPLACED], m[KD_STOPPED], m[KD_WORK], m[KD_WAKE_US], m[KD_OPEN_US],
           m[KD_OPEN_FAIL], m[KD_FRAME], m[KD_WRITE_FAIL], m[KD_SEND_BYTES], m[KD_ZERO_LEN],
           m[KD_SHORT], m[KD_BYTES], m[KD_FIRST_US], m[KD_END], m[KD_END_US],
           m[KD_COMPLETE], m[KD_INTERRUPTED], m[KD_TAIL_CUT], m[KD_FLUSH], m[KD_FLUSH_FAIL],
           m[KD_PROTECTED_PROMPT], m[KD_YIELD_PROMPT]);
    if (m[KD_AMP_REUSE] || m[KD_AMP_CANCEL] || m[KD_AMP_DROP])
        printf("[KDIAG] w=%u amp_stats reuse=%u cancel=%u drop=%u\n",
               window, m[KD_AMP_REUSE], m[KD_AMP_CANCEL], m[KD_AMP_DROP]);
    if (m[KD_PAGE_RESET] || m[KD_RESET_DOWN] || m[KD_RESET_UP] || m[KD_RESET_LONG] || m[KD_RESET_OTHER])
        printf("[KDIAG] w=%u reset down=%u up=%u long=%u other=%u\n",
               window, m[KD_RESET_DOWN], m[KD_RESET_UP], m[KD_RESET_LONG], m[KD_RESET_OTHER]);
    if (m[KD_AO_OPEN] || m[KD_AO_UP] || m[KD_AO_DOWN] || m[KD_AO_REUSE] || m[KD_AO_OTHER] || m[KD_AO_FAIL])
        printf("[KDIAG] w=%u ao open=%u open_us=%u up_8_16=%u up_us=%u down_16_8=%u down_us=%u "
               "reuse=%u reuse_us=%u other=%u other_us=%u config_err=%u ao_lock_us=%u format_us=%u settings_us=%u\n",
               window, m[KD_AO_OPEN], m[KD_AO_OPEN_US], m[KD_AO_UP], m[KD_AO_UP_US],
               m[KD_AO_DOWN], m[KD_AO_DOWN_US], m[KD_AO_REUSE], m[KD_AO_REUSE_US],
               m[KD_AO_OTHER], m[KD_AO_OTHER_US], m[KD_AO_FAIL], m[KD_AO_LOCK_US],
               m[KD_AO_FORMAT_US], m[KD_AO_SETTINGS_US]);
    if (m[KD_DEL_EXTRA] || m[KD_DEL_DROP] || m[KD_X_DOWN] || m[KD_X_UP])
        printf("[KDIAG] w=%u dial extra=%u x_down=%u x_up=%u trace_drop=%u\n",
               window, m[KD_DEL_EXTRA], m[KD_X_DOWN], m[KD_X_UP], m[KD_DEL_DROP]);
    while (next != limit) {
        const struct delete_trace *t = trace_at(next++);
        /* A successful flip may show only the last edit in a batch. */
        printf("[KDIAG] w=%u del run=%u step=%u extra=%u down_cb_us=%u "
               "post_us=%u queue_us=%u cb_us=%u wait_us=%u fb_us=%u down_to_fb_us=%u rc=%d merged=%u\n",
               window, t->run, t->step, t->extra, t->down_cb,
               t->post, t->queue, t->callback, t->wait, t->fb, t->total, t->result, t->superseded);
        __atomic_store_n(&consumed, next, __ATOMIC_RELEASE);
    }
    fflush(stdout);
}

static void *report_task(void *unused)
{
    unsigned window = 0;
    (void)unused;
    for (;;) {
        unsigned remaining = 3;
        while (remaining) remaining = sleep(remaining);
        report(++window);
    }
    return NULL;
}

void key_diag_start(int tone_index)
{
    pthread_t thread;
    key_diag_tone = tone_index;
    if (pthread_create(&thread, NULL, report_task, NULL) != 0) {
        puts("[KDIAG] reporter failed");
        return;
    }
    pthread_detach(thread);
    puts("[KDIAG] TABA window=3s durations=max_us del_trace=v7 slow_ms=50/100/200 prompts_hz=16000");
    fflush(stdout);
}
#endif
