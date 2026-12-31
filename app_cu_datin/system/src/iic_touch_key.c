#include "iic_touch_key.h"
#include "key_diag.h"
#include "ui_api.h"
#include "i2c_devices_api.h"
#include "ak_thread.h"
#include <poll.h>
#include "gpio_api.h"
#include "fcntl.h"
#include "layout_base.h"
#include <sys/types.h>
#include <unistd.h>
#include "string.h"





const unsigned char TouchKeyValue[TOUCH_KEY_NUMBER] = {

	TOUCH_KEY_0_VALUE,		
 	TOUCH_KEY_1_VALUE, 		
 	TOUCH_KEY_2_VALUE, 		
	TOUCH_KEY_3_VALUE, 		
	TOUCH_KEY_4_VALUE, 		
	TOUCH_KEY_5_VALUE,		
	TOUCH_KEY_6_VALUE, 		
	TOUCH_KEY_7_VALUE, 		
	TOUCH_KEY_8_VALUE, 		
	TOUCH_KEY_9_VALUE, 		
	TOUCH_KEY_STAR_VALUE, 	
 	TOUCH_KEY_POUND_VALUE,	
	[KEY_INDEX_UP]    = TOUCH_KEY_UP_VALUE,
	[KEY_INDEX_DOWN]  = TOUCH_KEY_DOWN_VALUE,
	[KEY_INDEX_GUARD] = TOUCH_KEY_GUARD_VALUE,
	[KEY_INDEX_RING]  = TOUCH_KEY_RING_VALUE
};




static int get_touch_key_index(unsigned char data){
	unsigned char cur_key;

	for (cur_key = 0; cur_key < TOUCH_KEY_NUMBER; cur_key++){
		if(data == TouchKeyValue[cur_key])
			return cur_key;
	}
	return KEY_INDEX_NONE;
}

static struct pollfd fds;
#define KEY_READ_FAILURE_LIMIT 5 // 约 50 ms；短暂读错既不是新键，也不是松手

static bool touch_key_sample(int *index)
{
	char buf[3];
	*index = KEY_INDEX_NONE;
	KD_BEGIN(gpio_us);
	bool valid = lseek(fds.fd, 0, SEEK_SET) >= 0 && read(fds.fd, buf, sizeof(buf)) > 0 &&
		(buf[0] == '0' || buf[0] == '1');
	KD_ELAPSED(KD_GPIO_US, gpio_us);
	if (!valid) {
		KD_INC(KD_GPIO_FAIL);
		return false;
	}
	if (buf[0] == '1')
		return true;

	// i2c_read 会先写寄存器地址。0 是有效的管理员键码，必须先判断读取结果。
	i2c_data data = {.addres = 0};
	KD_BEGIN(read_us);
	bool ok = i2c_read(I2C_DEVICES_4, TOUCH_KEY_ADDRES, &data);
	KD_INC(KD_READ);
	if (ok)
		*index = get_touch_key_index(data.data);
	else
		KD_INC(KD_READ_FAIL);
#if KEY_DIAG
	key_diag_read(key_diag_us() - read_us, ok && *index == KEY_INDEX_NONE);
#endif
	return ok && *index != KEY_INDEX_NONE;
}

#if KEY_DIAG
static enum dial_shortcut shortcut(int index)
{
	return index == KEY_INDEX_STAR ? KD_X : index == KEY_INDEX_POUND ? KD_OK : KD_OTHER;
}
#endif

static void *iic_touch_key_task(void *arg)
{
	int held = KEY_INDEX_NONE, candidate = KEY_INDEX_NONE, released = KEY_INDEX_NONE;
	int failures = 0;
	struct ak_timeval started, now;
#if KEY_DIAG
	KD_BEGIN(last_poll);
	uint32_t sleep_start = last_poll;
#endif
	while (1) {
#if KEY_DIAG
		uint32_t poll_us = key_diag_us();
		key_diag_poll(poll_us - last_poll, poll_us - sleep_start);
		last_poll = poll_us;
#endif
		int key;
		bool valid = touch_key_sample(&key);
		if (!valid) {
			candidate = KEY_INDEX_NONE;
			if (held == KEY_INDEX_NONE || ++failures < KEY_READ_FAILURE_LIMIT)
				goto next;
			// 兜底 UP 后，原键仍按着时不再生成第二次 DOWN。
			released = held;
		} else {
			failures = 0;
			if (key == released && key != KEY_INDEX_NONE)
				goto next;
			if (key == KEY_INDEX_NONE)
				released = KEY_INDEX_NONE;
		}

		if (held != KEY_INDEX_NONE && held != key) {
			if (key != KEY_INDEX_NONE && candidate != key) {
				// 未采到松手的直接换键：连续两次相同的新键才切换。
				candidate = key;
#if KEY_DIAG
				KD_INC(KD_NO_RELEASE);
				key_diag_scan_change(shortcut(key));
#endif
				goto next;
			}
#if KEY_DIAG
			key_diag_scan_up(!valid ? "READ_ERROR" : key == KEY_INDEX_NONE ? "GPIO_INACTIVE" : "CHANGE");
#endif
			if (!touch_key_event(held, KEY_STATE_UP))
				goto next;
			held = KEY_INDEX_NONE;
		}
		candidate = KEY_INDEX_NONE;
		if (key != KEY_INDEX_NONE && held == KEY_INDEX_NONE) {
#if KEY_DIAG
			key_diag_scan_down(shortcut(key));
#endif
			if (touch_key_event(key, KEY_STATE_DOWN)) {
				held = key;
				released = KEY_INDEX_NONE;
				ak_get_ostime(&started);
			}
		} else if (held != KEY_INDEX_NONE) {
			ak_get_ostime(&now);
			if (ak_diff_ms_time(&now, &started) >= TOUCH_KEY_LONG_TIME) {
#if KEY_DIAG
				key_diag_scan_long();
#endif
				touch_key_event(held, KEY_STATE_LONG_DOWN);
			}
		}
next:
#if KEY_DIAG
		sleep_start = key_diag_us();
#endif
		ak_sleep_ms(10);
	}
	return NULL;
}

static bool gpio_level_read(const int pin,GPIO_LEVEL* level)
{
    char buffer[64] = {0};
    sprintf(buffer,GPIO_VAL_PATH(pin));

    int fd = open(buffer,O_RDONLY);
    if(fd < 0)
    {
        return false;
    }

    char value_str[3] = {0};
    if(read(fd,value_str,3) < 0 )
    {
        close(fd);
        return false;
    }
    close(fd);
    *level = (value_str[0] == '0') ? GPIO_LEVEL_LOW : GPIO_LEVEL_HIGH;
    return true;
}


static void touch_key_interrupt_init(void){
	char buffer[64] = {0};
	GPIO_LEVEL level;
	gpio_edge(TOUCH_KEY_INT_GPIO, ISR_BOTH);
	gpio_level_read(TOUCH_KEY_INT_GPIO, &level);

	memset(buffer, 0, sizeof(buffer));
    sprintf(buffer, GPIO_VAL_PATH(TOUCH_KEY_INT_GPIO));
    fds.fd = open(buffer,O_RDONLY);
}


void iic_touch_key_init(void){
    ak_pthread_t pthread_id;

	touch_key_interrupt_init();
    ak_thread_create(&pthread_id, iic_touch_key_task, NULL, ANYKA_THREAD_NORMAL_STACK_SIZE, -1);
}

