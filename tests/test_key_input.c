// Run the production scan loop against samples, not /dev or /sys.
#include <assert.h>
#include <setjmp.h>
#include <stdlib.h>
#include <unistd.h>

static off_t sample_seek(int fd, off_t off, int whence) { return off; }
static ssize_t sample_gpio(int fd, void *buf, size_t size);
#define read sample_gpio
#define lseek sample_seek
#include "../app_cu_datin/system/src/iic_touch_key.c"
#undef read
#undef lseek
// The queue test never runs an OS shell command, even if the loop is reached by mistake.
static int unexpected_command(const char *command) { (void)command; abort(); }
#define system unexpected_command
#include "../app_cu_datin/os_lib/os_sys.c"
#undef system

enum { IDLE = -1, I2C_ERROR = -2, GPIO_ERROR = -3, UNKNOWN = -4 };
static jmp_buf stop;
static int input[512], samples, pos, ms, dispatch_at;
static event_t output[512];
static int events;
int ak_thread_mutex_lock(ak_mutex_t *m) { return pthread_mutex_lock(m); }
int ak_thread_mutex_unlock(ak_mutex_t *m) { return pthread_mutex_unlock(m); }

static ssize_t sample_gpio(int fd, void *data, size_t bytes)
{
    if (input[pos] == GPIO_ERROR) return -1;
    *(char *)data = input[pos] == IDLE ? '1' : '0';
    return 1;
}

bool i2c_read(I2C_DEVICES device, unsigned short addr, i2c_data *d)
{
    assert(device == I2C_DEVICES_4 && addr == TOUCH_KEY_ADDRES && d->addres == 0);
    assert(input[pos] != IDLE && input[pos] != GPIO_ERROR);
    if (input[pos] == I2C_ERROR) return false;
    d->data = input[pos] == UNKNOWN ? 0xff : TouchKeyValue[input[pos]];
    return true;
}

void ak_get_ostime(struct ak_timeval *t) { t->sec = ms / 1000; t->usec = ms % 1000 * 1000; }
long ak_diff_ms_time(const struct ak_timeval *a, const struct ak_timeval *b)
{
    return ((long)a->sec - (long)b->sec) * 1000 + ((long)a->usec - (long)b->usec) / 1000;
}

static void drain(void)
{
    while (os_event_total) {
        assert(events < 512 && os_event_get(&output[events]));
        assert(output[events++].type == EVENT_TYPE_KEY);
    }
}

void ak_sleep_ms(const int t)
{
    assert(t == 10);
    ms += t;
    if (ms >= dispatch_at) drain();
    if (++pos >= samples) longjmp(stop, 1);
}

static void key(int k, int n) { while (n--) input[samples++] = k; }
static void run(int delay)
{
    pos = ms = events = 0;
    dispatch_at = delay;
    if (!setjmp(stop)) iic_touch_key_task(NULL);
    drain();
    samples = 0;
}

static void pair(int i, int k)
{
    assert(events >= i + 2 && output[i].arg1 == k && output[i+1].arg1 == k);
    assert(output[i].arg2 == KEY_STATE_DOWN && output[i+1].arg2 == KEY_STATE_UP);
}

int main(void)
{
    assert(!pthread_mutex_init(&os_mutex, NULL));
    for (int mode = 0; mode < 5; ++mode) {
        key(1,7);
        if (mode != 2) key(IDLE,3);
        if (mode == 3) key(I2C_ERROR,1);
        if (mode == 4) key(GPIO_ERROR,1);
        key(2,8); key(IDLE,2);
        run(mode == 1 ? 130 : 0);
        assert(events == 4);
        pair(0,1); pair(2,2);
    }
    key(KEY_INDEX_GUARD,4); key(1,1); key(KEY_INDEX_GUARD,3);
    key(UNKNOWN,1); key(I2C_ERROR,1); key(KEY_INDEX_GUARD,2); key(IDLE,1);
    run(0);
    assert(events == 2); pair(0,KEY_INDEX_GUARD); // valid code 0 and one-sample noise
    key(KEY_INDEX_STAR,3); key(I2C_ERROR,15); key(KEY_INDEX_STAR,4); key(IDLE,1);
    run(0);
    assert(events == 2); pair(0,KEY_INDEX_STAR); // no repeat after forced release
    key(KEY_INDEX_POUND,4); key(GPIO_ERROR,12);
    run(0);
    assert(events == 2); pair(0,KEY_INDEX_POUND);

    key(KEY_INDEX_STAR,330); key(IDLE,1);
    run(0);
    assert(events > 200 && output[0].arg2 == KEY_STATE_DOWN && output[events-1].arg2 == KEY_STATE_UP);
    assert(output[1].arg2 == KEY_STATE_LONG_DOWN && output[events-2].arg2 == KEY_STATE_LONG_DOWN);
    key(KEY_INDEX_POUND,330); key(IDLE,1);
    run(4000); // a busy UI needs only one pending LONG, but must receive UP
    assert(events == 3 && output[1].arg2 == KEY_STATE_LONG_DOWN && output[2].arg2 == KEY_STATE_UP);

    events = 0;
    assert(touch_key_event(KEY_INDEX_STAR, KEY_STATE_DOWN));
    drain();
    assert(touch_key_event(KEY_INDEX_STAR, KEY_STATE_UP));
    assert(touch_key_event(2, KEY_STATE_DOWN));
    assert(touch_key_event(2, KEY_STATE_UP));
    drain();
    pair(0,KEY_INDEX_STAR); pair(2,2);

    // Leave one slot for UP even if other event sources saturate the queue.
    assert(touch_key_event(3, KEY_STATE_DOWN));
    event_t other = {.type=EVENT_TYPE_RECORD};
    for (int i = 0; i < EVENT_QUEUE_MAX-2; ++i) assert(os_event_set(&other));
    assert(!os_event_set(&other));
    assert(touch_key_event(3, KEY_STATE_UP));
    assert(!touch_key_event(2, KEY_STATE_DOWN));
    os_event_release(); // actual page switch
    assert(!os_event_total);
    puts("PASS: quick and held keys, no-release switch, failed samples, queue pressure and page reset");
}
