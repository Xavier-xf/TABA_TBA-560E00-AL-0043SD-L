/* Host integration test: real playback worker and output cache, no device or threads. */
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include "ak_mem.h"
#include "ak_thread.h"
#include "audio_play_api.h"
#include "mad.h"

enum { KEY, CARD };
static unsigned char rom[2048];
unsigned char *rom_base_addres = rom;
static audio_info tones[] = {
    [KEY]  = {0, sizeof(rom), AUDIO_CHANNEL_MONO, AK_AUDIO_SAMPLE_RATE_16000, AK_AUDIO_TYPE_PCM},
    [CARD] = {0, 1,           AUDIO_CHANNEL_MONO, AK_AUDIO_SAMPLE_RATE_8000,  AK_AUDIO_TYPE_MP3},
};

enum { OPEN=1, RESET=2, CLOSE=4, GAIN=8, VOL=16, SPEAKER=32, START=64, FRAME=128, FINISH=256,
       SETTINGS=GAIN|VOL|SPEAKER, PLAYED=START|FRAME|FINISH };
static int tone, fail, pending, live = -1, next_id;
static enum ak_audio_sample_rate rate;
#define EXPECT_CALL(op) do { assert(pending & (op)); pending &= ~(op); } while (0)

static void check_format(const struct ak_audio_out_param *p)
{
    assert(p->dev_id == DEV_DAC && p->pcm_data_attr.sample_bits == AK_AUDIO_SMPLE_BIT_16);
    assert(p->pcm_data_attr.channel_num == tones[tone].ch && p->pcm_data_attr.sample_rate == tones[tone].rate);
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

static void start(void) { EXPECT_CALL(START); assert(pending == (FRAME|FINISH)); }
static void finish(void) { EXPECT_CALL(FINISH); assert(pending == 0); }
int ak_ao_send_frame(int id, unsigned char *data, int len, int *played)
{
    EXPECT_CALL(FRAME);
    assert(pending == FINISH && live == id && id >= 0 && rate == tones[tone].rate);
    if (tone == KEY) assert(data == rom && len == (int)sizeof(rom));
    else assert(data && len == 2);
    *played = len;
    return 0;
}

/* Decode the synthetic card tone to one mono sample via the real MP3 output callback. */
void mad_decoder_init(struct mad_decoder *d, void *data, __typeof__(d->input_func) input,
    __typeof__(d->header_func) header, __typeof__(d->filter_func) filter, __typeof__(d->output_func) output,
    __typeof__(d->error_func) error, __typeof__(d->message_func) message)
{
    d->cb_data = data;
    d->output_func = output;
}
int mad_decoder_run(struct mad_decoder *d, enum mad_decoder_mode mode)
{
    struct mad_pcm pcm = {.channels = 1, .length = 1};
    assert(d->output_func(d->cb_data, NULL, &pcm) == MAD_FLOW_CONTINUE);
    return 0;
}
int mad_decoder_finish(struct mad_decoder *d) { return 0; }
void mad_stream_buffer(struct mad_stream *s, const unsigned char *p, unsigned long n) { abort(); }

/* Capture the actual worker. Give it one request wake and one idle wake (no replay),
 * then yield back to the driver at the next wait. No scheduler or wall-clock sleeps. */
static thread_func worker;
static jmp_buf driver;
static int wakes;
int ak_thread_create(ak_pthread_t *id, thread_func f, void *arg, int stack, int priority) { worker = f; return 0; }
int ak_thread_mutex_init(ak_mutex_t *m, ak_mutexattr_t *a) { return pthread_mutex_init(m, a); }
int ak_thread_mutex_lock(ak_mutex_t *m) { assert(pthread_mutex_trylock(m) == 0); return 0; }
int ak_thread_mutex_unlock(ak_mutex_t *m) { return pthread_mutex_unlock(m); }
int ak_thread_cond_init(ak_cond_t *c) { return 0; }
int ak_thread_cond_signal(ak_cond_t *c) { return 0; }
int ak_thread_cond_timedwait(ak_cond_t *c, ak_mutex_t *m, const struct timespec *until)
{
    if (wakes-- > 0) return 0;
    ak_thread_mutex_unlock(m);
    longjmp(driver, 1);
}
void ak_sleep_ms(const int ms) {}
long ak_get_os_timestamp(void) { return 0; }
void *ak_mem_alloc_(int module, unsigned int size, const char *fn, long time) { return malloc(size); }

static void play(int index, int failure, int expected)
{
    tone = index;
    fail = failure;
    pending = expected;
    wakes = 2;
    audio_play(tone, 70, start, finish);
    assert(is_audio_play_ing());
    if (setjmp(driver) == 0) {
        worker(NULL);
        abort();
    }
    assert(!is_audio_play_ing() && pending == 0);
}

int main(void)
{
    assert(audio_play_init(tones, sizeof(tones)/sizeof(tones[0])) && worker);
    play(CARD, OPEN, OPEN);                     /* No start, frame or finish on failure. */
    play(KEY, 0, OPEN|SETTINGS|PLAYED);
    play(CARD, RESET, RESET|CLOSE);
    play(KEY, 0, OPEN|SETTINGS|PLAYED);         /* Recover the old format by opening anew. */
    play(KEY, 0, PLAYED);                       /* Same key: frame without reconfiguration. */
    play(CARD, RESET, RESET|CLOSE);
    play(CARD, 0, OPEN|SETTINGS|PLAYED);        /* Recover the failed target by opening anew. */
    play(KEY, 0, RESET|SETTINGS|PLAYED);        /* Normal format switch on the live handle. */
    play(KEY, 0, PLAYED);
    puts("PASS: audio callbacks, reset failure recovery and repeated key frames");
    return 0;
}
