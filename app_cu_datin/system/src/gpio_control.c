#include "gpio_control.h"
#include "audio_play_api.h"
#include "key_diag.h"
#include "gpio_api.h"
#include "layout_base.h"
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <time.h>

#define PASSWORD_PULSE_MS 900
#define CARD_PULSE_MS 1000
#define INTERCOM_LIMIT_MS 5000
#define LOCK_RETRY_MS 50

static pthread_mutex_t door_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t door_changed;
static bool door_worker_started;
/* B3 revokes only the intercom grant. A lost B3 must not hold the relay. */
static int64_t intercom_until_ms;
/* Neither timed source has an explicit end: their union ends at the latest deadline. */
static int64_t pulse_until_ms;
static int lock_level;  /* 0: unknown, including after a failed write */
static int camera_power_state = 0;

/*************************************************************************
 * @brief  获取camera的状态
 * @date   2022-08-17 21:11
 * @author
 * @return camera_power_state   1->LOW 2>HIGH
 **************************************************************************/
int get_camera_power_state(void)
{
    pthread_mutex_lock(&door_mutex);
    int state = camera_power_state;
    pthread_mutex_unlock(&door_mutex);
    return state;
}

bool back_light_gpio_control(bool status)
{
    bool ret = false;
    if (status == true)
    {
        ret = gpio_set(IO_BACK_LIGHT_CTRL, GPIO_LEVEL_HIGH);
    }
    else
    {
        ret = gpio_set(IO_BACK_LIGHT_CTRL, GPIO_LEVEL_LOW);
    }
    return ret;
}

/* Called under door_mutex. Never write HIGH a second time on overlapping requests:
 * gpio_set also reconfigures the pin direction, which could glitch an active pulse. */
static bool door_set_level(GPIO_LEVEL level)
{
    if (lock_level == level)
        return true;
    if (!gpio_set(IO_LOCK_CTRL, level))
    {
        lock_level = 0;
        return false;
    }
    lock_level = level;
    return true;
}

static int64_t door_now_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return -1;
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Only on IO/wait errors. Re-read ownership under the mutex before retrying. */
static void door_retry_backoff(void)
{
    const struct timespec delay = {0, LOCK_RETRY_MS * 1000000L};
    pthread_mutex_unlock(&door_mutex);
    nanosleep(&delay, NULL);
    pthread_mutex_lock(&door_mutex);
}

static void *door_release_worker(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&door_mutex);
    for (;;)
    {
        if (pulse_until_ms || intercom_until_ms)
        {
            int64_t now = door_now_ms();
            if (now < 0 || now >= pulse_until_ms)
                pulse_until_ms = 0;
            if (now < 0 || now >= intercom_until_ms)
                intercom_until_ms = 0;

            /* Retire each owner on time, even if the other one keeps the pin HIGH. */
            int64_t next = pulse_until_ms;
            if (intercom_until_ms && (!next || intercom_until_ms < next))
                next = intercom_until_ms;
            if (next)
            {
                struct timespec until = {next / 1000, (next % 1000) * 1000000L};
                int err = pthread_cond_timedwait(&door_changed, &door_mutex, &until);
                if (err == 0 || err == ETIMEDOUT)
                    continue;
                /* Cannot enforce a cutoff without a working clock/wait. */
                pulse_until_ms = intercom_until_ms = 0;
            }
        }
        if (!door_set_level(GPIO_LEVEL_LOW))
        {
            door_retry_backoff();
            continue;
        }
        if (pthread_cond_wait(&door_changed, &door_mutex) != 0)
            door_retry_backoff();
    }
    return NULL;
}

/* Lazy, serialized initialization; a transient failure is retryable by the next request. */
static bool door_start_worker(void)
{
    pthread_condattr_t attr;
    pthread_t thread;
    if (door_worker_started)
        return true;
    if (pthread_condattr_init(&attr) != 0)
        return false;
    int err = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    if (!err)
        err = pthread_cond_init(&door_changed, &attr);
    pthread_condattr_destroy(&attr);
    if (err)
        return false;
    if (pthread_create(&thread, NULL, door_release_worker, NULL) != 0)
    {
        pthread_cond_destroy(&door_changed);
        return false;
    }
    pthread_detach(thread);
    door_worker_started = true;
    return true;
}

/* Called with door_mutex held. Publish a working cutoff before asserting HIGH. */
static bool door_grant_locked(int64_t *until_ms, int duration_ms)
{
    if (!door_start_worker())
        return false;
    int64_t now = door_now_ms();
    if (now < 0)
        return false;
    int64_t previous = *until_ms;
    if (now + duration_ms > previous)
        *until_ms = now + duration_ms;
    if (pthread_cond_signal(&door_changed) != 0 || !door_set_level(GPIO_LEVEL_HIGH))
    {
        *until_ms = previous;
        return false;
    }
    return true;
}

static bool door_open_pulse(int duration_ms)
{
    pthread_mutex_lock(&door_mutex);
    bool ok = door_grant_locked(&pulse_until_ms, duration_ms);
    pthread_mutex_unlock(&door_mutex);
    return ok;
}

bool password_open_door_pulse(void)
{
    return door_open_pulse(PASSWORD_PULSE_MS);
}

bool card_open_door_pulse(void)
{
    return door_open_pulse(CARD_PULSE_MS);
}

/* Keep the camera gate and immediate release. Repeated B2 never renews the hold. */
bool intercom_open_door(bool status)
{
    bool ok;
    pthread_mutex_lock(&door_mutex);
    if (status && camera_power_state == GPIO_LEVEL_LOW)
    {
        pthread_mutex_unlock(&door_mutex);
        LOG_WHITE("unlock fail because camera not open \n");
        return false;
    }
    if (status)
    {
        ok = intercom_until_ms != 0 || door_grant_locked(&intercom_until_ms, INTERCOM_LIMIT_MS);
    }
    else
    {
        intercom_until_ms = 0;
        ok = pulse_until_ms != 0 || door_set_level(GPIO_LEVEL_LOW);
        /* Recompute the next deadline; also retry a failed boot-time LOW. */
        if (door_worker_started || (!ok && door_start_worker()))
            pthread_cond_signal(&door_changed);
    }
    pthread_mutex_unlock(&door_mutex);
    return ok;
}

bool camera_led_gpio_control(bool status)
{
    bool ret = false;
    if (status == true)
    {
        ret = gpio_set(IO_CAMERA_LED_CTRL, GPIO_LEVEL_HIGH);
    }
    else
    {
        ret = gpio_set(IO_CAMERA_LED_CTRL, GPIO_LEVEL_LOW);
    }
    return ret;
}

bool camera_power_gpio_control(bool status)
{
    GPIO_LEVEL level = status ? GPIO_LEVEL_HIGH : GPIO_LEVEL_LOW;
    bool ret = gpio_set(IO_CAMERA_POWER_CTRL, level);
    pthread_mutex_lock(&door_mutex);
    camera_power_state = level;
    pthread_mutex_unlock(&door_mutex);
    return ret;
}

bool mute_34118_gpio_control(bool status)
{
    bool ret = false;
    if (status == true)
    {
        ret = gpio_set(IO_34118_MUTE_CTRL, GPIO_LEVEL_LOW);
    }
    else
    {
        ret = gpio_set(IO_34118_MUTE_CTRL, GPIO_LEVEL_HIGH);
    }
    return ret;
}

#define AMP_STANDBY_MS 300u
#define AMP_SETTLE_MS 20u

static pthread_mutex_t amp_mutex = PTHREAD_MUTEX_INITIALIZER;
static int amp_level; /* 0 means unknown, including after a failed write. */
static uint32_t amp_opened_ms, standby_started_ms;
static bool standby_off_pending;

static bool amplifier_set_locked(bool on)
{
    GPIO_LEVEL level = on ? GPIO_LEVEL_LOW : GPIO_LEVEL_HIGH;
    if (amp_level == level)
    {
        KD_INC(KD_AMP_REUSE);
        return true;
    }
    bool ok = gpio_set(IO_AMPLIFIER_CTRL, level);
    amp_level = ok ? level : 0;
    if (on && ok)
        amp_opened_ms = os_get_ms();
#if KEY_DIAG
    key_diag_amplifier(on, ok);
#endif
    return ok;
}

/* Explicit control (including monitor start/reopen) supersedes an old idle timer. */
bool amplifier_gpio_control(bool status)
{
    pthread_mutex_lock(&amp_mutex);
    if (standby_off_pending)
    {
        standby_off_pending = false;
        KD_INC(KD_AMP_CANCEL);
    }
    bool ok = amplifier_set_locked(status);
    pthread_mutex_unlock(&amp_mutex);
    return ok;
}

/* The UI may have opened the amp just before the click worker got here. */
void amplifier_prepare_click(void)
{
    pthread_mutex_lock(&amp_mutex);
    bool ok = amplifier_set_locked(true);
    uint32_t elapsed = (uint32_t)os_get_ms() - amp_opened_ms;
    pthread_mutex_unlock(&amp_mutex);
    if (ok && elapsed < AMP_SETTLE_MS)
    {
        struct timespec delay = {0, (AMP_SETTLE_MS - elapsed) * 1000000L};
        while (nanosleep(&delay, &delay) != 0 && errno == EINTR)
            ;
    }
}

void amplifier_standby_begin(void)
{
    pthread_mutex_lock(&amp_mutex);
    standby_started_ms = os_get_ms();
    standby_off_pending = Intercom.status == INT_IDLE;
    pthread_mutex_unlock(&amp_mutex);
}

void amplifier_standby_poll(void)
{
    pthread_mutex_lock(&amp_mutex);
    /* Playback callbacks run outside the audio request lock. Hold the GPIO
     * lock across the idle check so a concurrent start always wins. */
    if (standby_off_pending && (uint32_t)os_get_ms() - standby_started_ms >= AMP_STANDBY_MS &&
        Intercom.status == INT_IDLE && !audio_play_busy_or_tail() && amplifier_set_locked(false))
        standby_off_pending = false;
    pthread_mutex_unlock(&amp_mutex);
}

/*************************************************************************
 * @brief  控制mic的 打开与关闭
 * @date   2022-09-21 14:34
 * @author xiaoele
 * @param  true 高电平
 * @param  false 低电平
 * @return ret
 **************************************************************************/
bool mic_mute_gpio_control(bool status)
{
    return gpio_set(GPIO_MIC_MUTE_PIN, status == true ? GPIO_LEVEL_HIGH : GPIO_LEVEL_LOW);
}

bool volume_gpio_control(char volume)
{
    bool ret = false;
    switch (volume)
    {
    case 1:
        ret = gpio_set(IO_VOLUME1_CTRL, GPIO_LEVEL_HIGH);
        ret = gpio_set(IO_VOLUME2_CTRL, GPIO_LEVEL_HIGH);
        break;
    case 2:
        ret = gpio_set(IO_VOLUME1_CTRL, GPIO_LEVEL_HIGH);
        ret = gpio_set(IO_VOLUME2_CTRL, GPIO_LEVEL_LOW);
        break;
    case 3:
        ret = gpio_set(IO_VOLUME1_CTRL, GPIO_LEVEL_LOW);
        ret = gpio_set(IO_VOLUME2_CTRL, GPIO_LEVEL_HIGH);
        break;
    case 4:
        ret = gpio_set(IO_VOLUME1_CTRL, GPIO_LEVEL_LOW);
        ret = gpio_set(IO_VOLUME2_CTRL, GPIO_LEVEL_LOW);
        break;
    }

    return ret;
}
