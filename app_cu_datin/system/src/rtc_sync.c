#include "rtc_sync.h"
#include "ak_thread.h"
#include "ak_common.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/rtc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#if TABA_CLOCK_AGING
#include <sys/timex.h>
#endif
#include <time.h>
#include <unistd.h>

#define RTC_CHECK_SEC 60
#define RTC_THRESHOLD_SEC 2
/* 开机已从 RTC 对时。相差超过一分钟时无法确定哪边可信，留给手动设置。 */
#define RTC_MAX_SKEW_SEC 60

static pthread_mutex_t sync_lock = PTHREAD_MUTEX_INITIALIZER;
static bool time_editing;
static bool sync_ready;
static int pending_offset;

#if TABA_CLOCK_AGING
/* 仅老化板：hwclock -s 后一次性设置 Linux 走时速率，不调整当前时间或 RTC。 */
static void apply_aging_frequency(void)
{
	const long ppm = -91;
	const long target = ppm * 65536L; /* adjtimex 的单位为 1/65536 ppm */
	struct timex current = {0};

	/* 离线设备会返回 TIME_ERROR (5, UNSYNC)，只有负值表示调用失败。 */
	if (adjtimex(&current) < 0)
	{
		printf("[rtc_sync] SYS freq read failed: %d\n", errno);
		return;
	}
	if (current.freq == target)
	{
		printf("[rtc_sync] SYS freq=%ld (%ld ppm) already set\n", target, ppm);
		return;
	}
	/* 只从实测的未校准状态启动，保留其他校时服务、手工调频和非默认 tick。 */
	if (current.freq != 0 || current.status != STA_UNSYNC || current.tick != 10000)
	{
		printf("[rtc_sync] SYS freq skipped: freq=%ld status=%d tick=%ld\n",
			   current.freq, current.status, current.tick);
		return;
	}

	struct timex request = {.modes = ADJ_FREQUENCY, .freq = target};
	struct timex check = {0};
	if (adjtimex(&request) < 0)
		printf("[rtc_sync] SYS freq set failed: %d\n", errno);
	else if (adjtimex(&check) < 0)
		printf("[rtc_sync] SYS freq readback failed: %d\n", errno);
	else if (check.freq != target)
		printf("[rtc_sync] SYS freq mismatch: expected=%ld actual=%ld\n", target, check.freq);
	else
		printf("[rtc_sync] SYS freq=%ld (%ld ppm) verified\n", check.freq, ppm);
}
#endif

static bool valid_year(int tm_year)
{
	return tm_year >= RTC_YEAR_MIN - 1900 && tm_year <= RTC_YEAR_MAX - 1900;
}

void rtc_sync_load(void)
{
	// 只在开机调用。读钟失败或日期越界时仍允许用户手动设置，不擅自改年。
	int status = system("hwclock -s");
	time_t now = time(NULL);
	struct tm local;
	sync_ready = status == 0 && now != (time_t)-1 && localtime_r(&now, &local) && valid_year(local.tm_year);
	if (!sync_ready)
		printf("[rtc_sync] startup time unavailable (status=%d), automatic writes paused\n", status);
}

bool rtc_sync_is_ready(void)
{
	pthread_mutex_lock(&sync_lock);
	bool ready = sync_ready;
	pthread_mutex_unlock(&sync_lock);
	return ready;
}

static int rtc_open(void)
{
	int fd = open("/dev/rtc0", O_RDWR | O_CLOEXEC);
	if (fd < 0 && errno == ENOENT)
		fd = open("/dev/rtc", O_RDWR | O_CLOEXEC);
	return fd;
}

/* 与后台的读、写、回读互斥。进出设置页都不能沿用上一次的偏差。 */
void rtc_sync_set_editing(bool editing)
{
	pthread_mutex_lock(&sync_lock);
	time_editing = editing;
	pending_offset = 0;
	pthread_mutex_unlock(&sync_lock);
}

/* 与本机 hwclock -s/-w 一致，RTC 存放本地公历时间，不经过界面的波斯历转换。 */
static int rtc_read_offset(int fd, struct tm *system_tm, int *offset)
{
	struct rtc_time rtc;
	time_t before = time(NULL);
	if (ioctl(fd, RTC_RD_TIME, &rtc) < 0)
		return errno;
	time_t after = time(NULL);
	if (before == (time_t)-1 || after < before || (int64_t)after - before > 1)
		return EAGAIN;
	if (!localtime_r(&after, system_tm) || !valid_year(system_tm->tm_year) || !valid_year(rtc.tm_year))
		return ERANGE;

	struct tm local = {
		.tm_year = rtc.tm_year, .tm_mon = rtc.tm_mon, .tm_mday = rtc.tm_mday,
		.tm_hour = rtc.tm_hour, .tm_min = rtc.tm_min, .tm_sec = rtc.tm_sec, .tm_isdst = -1
	};
	time_t hardware = mktime(&local);
	/* mktime 会将无效日期归入下个月，不能当作有效采样。 */
	if (hardware == (time_t)-1 || local.tm_year != rtc.tm_year || local.tm_mon != rtc.tm_mon ||
		local.tm_mday != rtc.tm_mday || local.tm_hour != rtc.tm_hour ||
		local.tm_min != rtc.tm_min || local.tm_sec != rtc.tm_sec)
		return EINVAL;

	/* 读取跨秒时取较小的偏差，避免把读耗时当作漂移。 */
	int64_t diff = (int64_t)hardware - (hardware > before ? after : before);
	if (diff < -RTC_MAX_SKEW_SEC || diff > RTC_MAX_SKEW_SEC)
		return ERANGE;
	*offset = (int)diff;
	return 0;
}

static int rtc_write_verified(int fd, const struct tm *now, int *verified)
{
	struct rtc_time value = {
		.tm_year = now->tm_year, .tm_mon = now->tm_mon, .tm_mday = now->tm_mday,
		.tm_hour = now->tm_hour, .tm_min = now->tm_min, .tm_sec = now->tm_sec,
		.tm_wday = now->tm_wday, .tm_yday = now->tm_yday, .tm_isdst = now->tm_isdst
	};
	if (ioctl(fd, RTC_SET_TIME, &value) < 0)
		return errno;
	struct tm after;
	int err = rtc_read_offset(fd, &after, verified);
	if (err || abs(*verified) >= RTC_THRESHOLD_SEC)
		return err ? err : EIO;
	return 0;
}

DateSaveResult date_set(const struct ak_date *date)
{
	if (!date || date->year < RTC_YEAR_MIN || date->year > RTC_YEAR_MAX ||
		date->month < 0 || date->month > 11 || date->day < 0 || date->day > 30 ||
		date->hour < 0 || date->hour > 23 || date->minute < 0 || date->minute > 59 ||
		date->second < 0 || date->second > 59)
		return DATE_SYSTEM_ERROR;
	struct tm local = {
		.tm_year = date->year - 1900, .tm_mon = date->month, .tm_mday = date->day + 1,
		.tm_hour = date->hour, .tm_min = date->minute, .tm_sec = date->second, .tm_isdst = -1
	};
	struct timespec target = {.tv_sec = mktime(&local)};
	if (target.tv_sec == (time_t)-1 || local.tm_year != date->year - 1900 ||
		local.tm_mon != date->month || local.tm_mday != date->day + 1 ||
		local.tm_hour != date->hour || local.tm_min != date->minute || local.tm_sec != date->second)
		return DATE_SYSTEM_ERROR;

	pthread_mutex_lock(&sync_lock);
	pending_offset = 0;
	sync_ready = false;
	DateSaveResult result = DATE_SYSTEM_ERROR;
	// 先确认 Linux 真的走到目标秒，再把核验过的公历时间写给 RTC。
	if (clock_settime(CLOCK_REALTIME, &target) == 0)
	{
		time_t actual = time(NULL);
		if (actual >= target.tv_sec && (int64_t)actual - target.tv_sec <= 1 &&
			localtime_r(&actual, &local) && valid_year(local.tm_year))
		{
			result = DATE_RTC_ERROR;
			int fd = rtc_open();
			if (fd >= 0)
			{
				int verified;
				int err = rtc_write_verified(fd, &local, &verified);
				if (close(fd) == 0 && !err)
				{
					sync_ready = true;
					result = DATE_SAVED;
				}
			}
		}
	}
	pthread_mutex_unlock(&sync_lock);
	if (result != DATE_SAVED)
		printf("[rtc_sync] manual %s verification failed, automatic writes paused\n",
			result == DATE_SYSTEM_ERROR ? "SYS" : "RTC");
	return result;
}

static int rtc_check(int fd)
{
	struct tm now;
	int offset;
	int err = rtc_read_offset(fd, &now, &offset);
	if (err || abs(offset) < RTC_THRESHOLD_SEC)
	{
		pending_offset = 0;
		return err;
	}
	/* 连续两次同向超限，并允许整秒采样相差一秒。 */
	if (!pending_offset || abs(offset - pending_offset) > 1)
	{
		pending_offset = offset;
		return 0;
	}
	pending_offset = 0;

	int verified;
	err = rtc_write_verified(fd, &now, &verified);
	if (err)
		return err;
	printf("[rtc_sync] RTC-SYS %+ds -> %+ds verified\n", offset, verified);
	return 0;
}

static void *rtc_worker(void *arg)
{
	(void)arg;
	int last_error = 0;
	for (;;)
	{
		struct timespec delay = {.tv_sec = RTC_CHECK_SEC};
		int err;
		do {
			err = clock_nanosleep(CLOCK_MONOTONIC, 0, &delay, &delay);
		} while (err == EINTR);
		if (err)
		{
			printf("[rtc_sync] timer failed: %d\n", err);
			return NULL;
		}

		pthread_mutex_lock(&sync_lock);
		if (sync_ready && !time_editing)
		{
			/* rtc0 只允许独占打开，检查完成立即关闭，避免影响手动 hwclock。 */
			int fd = rtc_open();
			if (fd < 0)
			{
				err = errno;
				pending_offset = 0;
			}
			else
			{
				err = rtc_check(fd);
				close(fd);
			}
		}
		pthread_mutex_unlock(&sync_lock);
		if (err && err != last_error)
			printf("[rtc_sync] check failed: %d\n", err);
		last_error = err;
	}
}

void rtc_sync_start(void)
{
#if TABA_CLOCK_AGING
	apply_aging_frequency();
#endif
	ak_pthread_t thread;
	int err = ak_thread_create(&thread, rtc_worker, NULL, ANYKA_THREAD_MIN_STACK_SIZE, -1);
	if (err)
	{
		printf("[rtc_sync] start failed: %d\n", err);
		return;
	}
	ak_thread_detach(thread);
	printf("[rtc_sync] SYS -> RTC, interval=%ds threshold=%ds x2\n", RTC_CHECK_SEC, RTC_THRESHOLD_SEC);
}
