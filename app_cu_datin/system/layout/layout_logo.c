#include "os_sys_api.h"
#include "ui_api.h"
#include "rom.h"
#include "layout_base.h"
#include "gpio_control.h"
#include "iic_touch_key.h"
#include "uart.h"
#include "factory_reset.h"

static int logo_delay_count = 0;
static bool boot_ready;

/*************************************************************************
 * @brief  显示版本号
 * @date   2022-08-17 11:58
 * @author xiaole
 **************************************************************************/
void version_txt_display(void)
{
	text version;
	position pos = {{240 - 16, 227}, {240, 45}};

	text_init(&version, &pos, 18);
	version.align = RIGHT_MIDDLE;
	text_display(&version, SYSTEM_VERSION);
}

/*************************************************************************
 * @brief  显示开机图片
 * @date   2022-08-17 11:58
 **************************************************************************/
static void logo_display(void)
{
	icon logo;
	position pos = {{148, 78}, {182, 85}};
	resource res = resource_get(ROM_R_IMG_TB_LG_PNG);
	icon_init(&logo, &pos, &res);
	icon_display(&logo);
	version_txt_display();
}

static void gpio_init(void)
{
	back_light_gpio_control(true);
	intercom_open_door(false);
	camera_led_gpio_control(false);
	camera_power_gpio_control(false);
	amplifier_gpio_control(false);
	mic_mute_gpio_control(false);
}

static void logo_status(STRING_ID id)
{
	position pos = {{0, 173}, {480, 40}};
	text label;
	text_init(&label, &pos, 22);
	label.align = CENTER_MIDDLE;
	label.font_color = 0xFFFFD740;
	text_display(&label, font_str(id));
}

static void layout_logo_enter(void)
{
	LOG_WHITE(">>> enter layout logo \n\r");

	boot_ready = false;
	logo_delay_count = 0;
	standby_timer_close();
	gpio_init();
	// 恢复中断的出厂事务，先核对配置。未决状态下不接受业务，也不跳过错误页。
	ConfigStatus config = factory_reset_resume() ? user_configure_init() : CONFIG_UNAVAILABLE;
	if (config != CONFIG_UNAVAILABLE)
		intercom_uart_init();
	bg_img_init();
	logo_display();
	if (config == CONFIG_UNAVAILABLE)
	{
		logo_status(STR_HOME_ID_SET_FAIL);
		return;
	}

	// 读索引、迁移卡库期间即可接收首户监控，随后不再初始化通道 GPIO。
	bool index_ok = user_data_init();
	card_id_data_init();
	layout_init();

	// 擦除屏幕底部区域（例如从y=270到272，覆盖可能的残留线条）
	position bottom_area = {{0, 270}, {480, 2}};
	gui_erase(&bottom_area, 0x00000000); // 用背景色擦除

	LOG_BLUE("language is %d \n", language_get());

	// 开机仅从 RTC 读公历；语言只影响显示，不改写系统时间。
	font_file_reload();
	if (config == CONFIG_MIGRATION_PENDING)
		logo_status(STR_RFID_ERROR);
	else if (!index_ok)
		logo_status(STR_LOCAL_INDEX_ERROR);
	swiping_card_uart_init();
	iic_touch_key_init();
	reset_button_init();
	boot_ready = true;
}

static void layout_logo_quit(void)
{
	LOG_WHITE(">>> quit layout logo \n\r");
}

static void layout_logo_timer(void)
{
	if (boot_ready && ++logo_delay_count > 80)
	{
		logo_delay_count = 0;
		amplifier_gpio_control(true);
		os_layout_goto(&layout_dial);
	}
	usleep(10 * 1000);
}

layout layout_logo = {

	.enter = layout_logo_enter,
	.quit = layout_logo_quit,
	.timer = layout_logo_timer};
