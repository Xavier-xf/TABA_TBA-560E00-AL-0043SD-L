/* Host integration test: real playback worker and output cache, no device or threads. */
#include <assert.h>
#include <errno.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ak_mem.h"
#include "ak_thread.h"
#include "audio_play_api.h"
#include "mad.h"
#include "key_diag.h"
#if KEY_DIAG
#include "key_diag.c"
#endif

enum { KEY, CARD, WARN, EXACT, SMALL, OTHER_RATE, COUNT };
enum { MP3_SAMPLES = 576, MP3_BLOCKS = 2 };
static unsigned char rom[8884];
unsigned char *rom_base_addres = rom;
static audio_info tones[] = {
    [KEY]   = {0, 8000, AUDIO_CHANNEL_MONO, AK_AUDIO_SAMPLE_RATE_16000, AK_AUDIO_TYPE_PCM},
    [CARD]  = {0, 1,    AUDIO_CHANNEL_MONO, AK_AUDIO_SAMPLE_RATE_8000,  AK_AUDIO_TYPE_MP3},
    [WARN]  = {0, 8884, AUDIO_CHANNEL_MONO, AK_AUDIO_SAMPLE_RATE_8000,  AK_AUDIO_TYPE_PCM},
    [EXACT] = {0, 4096, AUDIO_CHANNEL_MONO, AK_AUDIO_SAMPLE_RATE_16000, AK_AUDIO_TYPE_PCM},
    [SMALL] = {0, 692,  AUDIO_CHANNEL_MONO, AK_AUDIO_SAMPLE_RATE_16000, AK_AUDIO_TYPE_PCM},
    [OTHER_RATE] = {0, 692, AUDIO_CHANNEL_MONO, AK_AUDIO_SAMPLE_RATE_32000, AK_AUDIO_TYPE_PCM},
};

static enum ak_audio_sample_rate output_rate(int index)
{
    return index == OTHER_RATE ? AK_AUDIO_SAMPLE_RATE_32000 : AK_AUDIO_SAMPLE_RATE_16000;
}

static int output_bytes(int index)
{
    if (index == CARD) return 4 * MP3_BLOCKS * MP3_SAMPLES;
    if (index == WARN) return 2 * tones[index].size;
    return tones[index].size;
}

static int source_sample(int i)
{
    return ((i * 997) & 65535) - 32768;
}

static int read_sample(const unsigned char *p)
{
    return (short)(p[0] | (p[1] << 8));
}

enum { OPEN=1, RESET=2, CLOSE=4, GAIN=8, VOL=16, SPEAKER=32, START=64, FRAME=128, FINISH=256,
       FLUSH=512, SETTINGS=GAIN|VOL|SPEAKER, PLAYED=START|FRAME|FINISH };
static int tone, fail, expected_ops, live = -1, next_id;
static int offset, frames, flushes;
enum { NORMAL, PREEMPT_FRAME, PREEMPT_TAIL };
static int preempt;
static bool replaced;
static enum ak_audio_sample_rate rate;
#define EXPECT_CALL(op) do { assert(expected_ops & (op)); expected_ops &= ~(op); } while (0)

static void check_format(const struct ak_audio_out_param *p)
{
    assert(p->dev_id == DEV_DAC && p->pcm_data_attr.sample_bits == AK_AUDIO_SMPLE_BIT_16);
    assert(p->pcm_data_attr.channel_num == tones[tone].ch && p->pcm_data_attr.sample_rate == output_rate(tone));
}

int ak_ao_open(const struct ak_audio_out_param *p, int *id)
{
    EXPECT_CALL(OPEN);
    assert(live == -1);
    check_format(p);
    if (fail == OPEN) return -1;
    *id = live = ++next_id;
    rate = p->pcm_data_attr.sample_rate;
    return 0;
}

int ak_ao_reset_params(int id, struct ak_audio_out_param *p)
{
    EXPECT_CALL(RESET);
    assert(id == live && id >= 0);
    check_format(p);
    /* The SDK rejects identical parameters. A failed reset may leave the old format active. */
    if (rate == p->pcm_data_attr.sample_rate || fail == RESET) return -1;
    rate = p->pcm_data_attr.sample_rate;
    return 0;
}

int ak_ao_close(int id) { EXPECT_CALL(CLOSE); assert(id == live && id >= 0); live = -1; return 0; }
int ak_ao_set_gain(int id, int n) { EXPECT_CALL(GAIN); assert(id == live && id >= 0); return 0; }
int ak_ao_set_volume(int id, int n) { EXPECT_CALL(VOL); assert(id == live && id >= 0); return 0; }
int ak_ao_set_speaker(int id, int n) { EXPECT_CALL(SPEAKER); assert(id == live && id >= 0 && n == 1); return 0; }

static bool testing_prompt;

/* A click that gets queued here would either cancel the prompt or replay later. */
static void click_during_prompt(void)
{
    assert(is_audio_play_ing());
    audio_play_with_policy(KEY, 70, abort, abort, AUDIO_PLAY_CLICK);
}

static void start(void) { EXPECT_CALL(START); assert(expected_ops == (FRAME|FINISH)); }
static void finish(void)
{
    EXPECT_CALL(FINISH);
    assert(expected_ops == 0);
    if (testing_prompt) click_during_prompt();
    if (preempt != NORMAL) {
        assert(is_audio_play_ing() && flushes == 1);
        assert(offset == (preempt == PREEMPT_FRAME ? 4096 : tones[tone].size));
        offset = 0;
        expected_ops = PLAYED;
    }
}
static void next_start(void) { assert(!replaced); replaced = true; start(); }
static void next_finish(void) { assert(replaced && offset == 8000); EXPECT_CALL(FINISH); }
static void replace_sound(void)
{
    /* Only the last pending request should run. Neither call can wait on AO. */
    audio_play(KEY, 70, abort, abort);
    audio_play(KEY, 70, next_start, next_finish);
}
int ak_ao_clear_frame_buffer(int id)
{
    assert(id == live && id >= 0 && preempt && !replaced);
    ++flushes;
    return fail == FLUSH ? -1 : 0;
}
int ak_ao_get_buf_status(int id, struct ak_dev_buf_status *buf)
{
    assert(KEY_DIAG && id == live && id >= 0 && frames == 1 && tone == KEY);
    *buf = (struct ak_dev_buf_status){16384, 4096};
    return 0;
}
int ak_ao_send_frame(int id, unsigned char *data, int len, int *played)
{
    if (!offset) EXPECT_CALL(FRAME);
    assert(expected_ops == FINISH && live == id && id >= 0 && rate == output_rate(tone));
    ++frames;
    int left = output_bytes(tone) - offset;
    int limit = tone == CARD ? 4 * MP3_SAMPLES : 4096;
    assert(data && left > 0 && len == (left > limit ? limit : left));
    if (tone == CARD || tone == WARN) {
        for (int j = 0; j < len; j += 4) {
            int i = (offset + j) / 4;
            int sample = source_sample(i);
            int prev = i ? source_sample(i - 1) : sample;
            assert(read_sample(data + j) == (prev + sample) / 2);
            assert(read_sample(data + j + 2) == sample);
        }
    } else {
        assert(data == rom + offset);  /* Leave the original click untouched. */
    }
    if (testing_prompt) click_during_prompt();
    if (fail == FRAME) return -1;
    offset += len;
    *played = tone == KEY ? 0 : len;  /* Real device reports zero on successful writes. */
    if (preempt == PREEMPT_FRAME && frames == 1) replace_sound();
    return 0;
}

/* Feed consecutive 8 kHz mono blocks through the production MP3 output callback. */
void mad_decoder_init(struct mad_decoder *d, void *data, __typeof__(d->input_func) input,
    __typeof__(d->header_func) header, __typeof__(d->filter_func) filter, __typeof__(d->output_func) output,
    __typeof__(d->error_func) error, __typeof__(d->message_func) message)
{
    d->cb_data = data;
    d->output_func = output;
}
int mad_decoder_run(struct mad_decoder *d, enum mad_decoder_mode mode)
{
    struct mad_pcm pcm = {.samplerate = 8000, .channels = 1, .length = MP3_SAMPLES};
    for (int block = 0; block < MP3_BLOCKS; ++block) {
        for (int i = 0; i < MP3_SAMPLES; ++i)
            pcm.samples[0][i] = source_sample(block * MP3_SAMPLES + i) * (MAD_F_ONE / 32768);
        assert(d->output_func(d->cb_data, NULL, &pcm) == MAD_FLOW_CONTINUE);
    }
    return 0;
}
int mad_decoder_finish(struct mad_decoder *d) { return 0; }
void mad_stream_buffer(struct mad_stream *s, const unsigned char *p, unsigned long n) { abort(); }

/* Drive the actual worker up to the next idle wait, without sleeping. */
static thread_func worker;
static jmp_buf driver;
int ak_thread_create(ak_pthread_t *id, thread_func f, void *arg, int stack, int priority) { worker = f; return 0; }
int ak_thread_mutex_lock(ak_mutex_t *m) { assert(pthread_mutex_trylock(m) == 0); return 0; }
int ak_thread_mutex_unlock(ak_mutex_t *m) { return pthread_mutex_unlock(m); }
int ak_thread_cond_signal(ak_cond_t *c) { return 0; }
int ak_thread_cond_timedwait(ak_cond_t *c, ak_mutex_t *m, const struct timespec *until)
{
    assert(frames && fail != FRAME);
    assert(tone == CARD || tones[tone].size > 4096);  /* No tail timer for a click. */
    if (testing_prompt) {
        ak_thread_mutex_unlock(m);
        click_during_prompt();
        ak_thread_mutex_lock(m);
        return ETIMEDOUT;
    }
    if (preempt != PREEMPT_TAIL || replaced) return ETIMEDOUT;
    ak_thread_mutex_unlock(m);
    replace_sound();
    ak_thread_mutex_lock(m);
    return 0;
}
int ak_thread_cond_wait(ak_cond_t *c, ak_mutex_t *m)
{
    ak_thread_mutex_unlock(m);
    longjmp(driver, 1);
}
long ak_get_os_timestamp(void) { return 0; }
void *ak_mem_alloc_(int module, unsigned int size, const char *fn, long time) { return malloc(size); }
int ak_mem_free(void *ptr) { free(ptr); return 0; }

static void play(int index, int failure, int expected)
{
    tone = index;
    fail = failure;
    expected_ops = expected;
    offset = frames = flushes = 0;
    replaced = false;
#if KEY_DIAG
    uint32_t now = key_diag_us();
    key_diag_dispatch_begin(now, now, (struct key_scan){0}, "dial", "down");
    struct key_trace *trace = current;
#endif
    if (testing_prompt) {
        audio_play_with_policy(tone, 70, start, finish, AUDIO_PLAY_PROTECTED);
        click_during_prompt();  /* Before the worker takes the request. */
    } else if (tone == EXACT) {
        audio_play_with_policy(tone, 70, start, finish, AUDIO_PLAY_CLICK);
    } else {
        audio_play(tone, 70, start, finish);
    }
#if KEY_DIAG
    key_diag_dispatched();
    key_diag_display(key_diag_us(), 1, (struct key_fb){0});
#endif
    assert(is_audio_play_ing());
    if (setjmp(driver) == 0) {
        worker(NULL);
        abort();
    }
    assert(!is_audio_play_ing() && expected_ops == 0);
#if KEY_DIAG
    assert(trace && !trace->owners && trace->requested == (tone == key_diag_tone));
    if (trace->requested) {
        const char *result = failure == FRAME ? "write_err" :
                             failure == OPEN || failure == RESET ? "open_err" : "submitted";
        assert(!strcmp(trace->audio, result) && trace->ao.to_hz == output_rate(tone));
        assert(trace->sent == (offset != 0));
        assert(trace->send_measured == !!(expected & FRAME));
        assert(trace->buf_total == (trace->sent ? 16384 : -1));
        assert(trace->buf_remain == (trace->sent ? 4096 : -1));
        if (expected & RESET) assert(trace->ao.from_hz == output_rate(OTHER_RATE) && trace->ao.change);
        if (expected & OPEN) assert(!trace->ao.from_hz && trace->ao.change);
    }
#endif
    if (failure == FRAME) assert(frames == 1 && offset == 0);
    else if (expected & FRAME) assert(offset == output_bytes(tone));
    if (preempt) assert(replaced && flushes == 1 && frames == (preempt == PREEMPT_FRAME ? 3 : 4));
}

int main(void)
{
    for (int i = 0; i < tones[WARN].size / 2; ++i) {
        unsigned short sample = (unsigned short)source_sample(i);
        rom[2 * i] = sample & 0xff;
        rom[2 * i + 1] = sample >> 8;
    }
#if KEY_DIAG
    key_diag_tone = KEY;
#endif
    assert(audio_play_init(tones, COUNT) && worker);
    play(CARD, OPEN, OPEN);                     /* No start, frame or finish on failure. */
    play(KEY, 0, OPEN|SETTINGS|PLAYED);
#if KEY_DIAG
    assert(metrics[KD_COMPLETE] == 1 && metrics[KD_FRAME] == 2);
    assert(metrics[KD_SEND_BYTES] == 8000 && metrics[KD_ZERO_LEN] == 2);
#endif
    /* All local prompts reuse AO. Check duration as well as every sample. */
    play(CARD, 0, PLAYED);
    assert(frames == MP3_BLOCKS && offset * 8000 == 2 * MP3_BLOCKS * MP3_SAMPLES * 16000);
    play(EXACT, 0, PLAYED);
    play(WARN, 0, PLAYED);
    assert(frames == 5 && offset * 8000 == tones[WARN].size * 16000);
    play(EXACT, 0, PLAYED);
    assert(frames == 1 && offset == 4096 && !flushes);
#if KEY_DIAG
    assert(!metrics[KD_AO_UP] && !metrics[KD_AO_DOWN] && metrics[KD_AO_REUSE] == 4);
#endif
    /* A card result supersedes a queued click. Further clicks during the
     * prompt must never run, and the first new click afterwards must play. */
    for (int prompt = CARD; prompt <= WARN; ++prompt) {
        audio_play_with_policy(EXACT, 70, abort, abort, AUDIO_PLAY_CLICK);
        testing_prompt = true;
        play(prompt, 0, PLAYED);
        assert(!flushes);
        testing_prompt = false;
        play(EXACT, 0, PLAYED);
        assert(frames == 1 && offset == 4096 && !flushes);
    }
#if KEY_DIAG
    assert(metrics[KD_PROTECTED_PROMPT] == 2);
    /* One queued click, one per frame, one in tail wait and one at finish. */
    assert(metrics[KD_YIELD_PROMPT] == (3 + MP3_BLOCKS) + (3 + 5));
#endif
    puts("PASS: card result priority, no delayed clicks, first subsequent click plays");
    /* Use an unrelated rate to exercise reset failure and recovery. */
    play(OTHER_RATE, RESET, RESET|CLOSE);
    play(KEY, 0, OPEN|SETTINGS|PLAYED);
    play(KEY, 0, PLAYED);
    play(OTHER_RATE, RESET, RESET|CLOSE);
    play(OTHER_RATE, 0, OPEN|SETTINGS|PLAYED);
    play(KEY, 0, RESET|SETTINGS|PLAYED);
    play(EXACT, 0, PLAYED);
    assert(frames == 1 && offset == 4096 && !flushes);
    play(SMALL, 0, PLAYED);
    play(KEY, FRAME, PLAYED);
    preempt = PREEMPT_FRAME;
    play(KEY, 0, PLAYED);
    preempt = PREEMPT_TAIL;
    play(KEY, FLUSH, PLAYED);
#if KEY_DIAG
    assert(metrics[KD_WRITE_FAIL] == 1 && metrics[KD_REPLACED] == 2);
    assert(metrics[KD_INTERRUPTED] == 1 && metrics[KD_TAIL_CUT] == 1);
    assert(metrics[KD_FLUSH] == 1 && metrics[KD_FLUSH_FAIL] == 1);
    assert(metrics[KD_COMPLETE] == 7 && metrics[KD_WORK] == metrics[KD_END]);
#endif
    puts("PASS: PCM lengths, AO recovery, zero reports, interruption and callback order");
    return 0;
}
