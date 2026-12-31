#include "layout_base.h"
#include "factory_reset.h"
#include <stdlib.h>

static int info_delay_count;
static FactoryStage stage;

static void info_text(int y, const char *value)
{
    position pos = {{0, y}, {480, 50}};
    text label;
    gui_erase(&pos, 0);
    text_init(&label, &pos, language_get() == language_persian ? 22 : 20);
    label.align = CENTER_MIDDLE;
    text_display(&label, value);
}

static void restoring_progress(int percent)
{
    char label[128];
    snprintf(label, sizeof(label), "%s %d%%", (const char *)font_str(STR_FACTORY_SETTING), percent);
    info_text(54, label);
}

static void reset_error(void)
{
    position pos = {{0, 0}, {480, TABA_LOGO_Y}};
    gui_erase(&pos, 0);
    info_text(54, font_str(STR_HOME_ID_SET_FAIL));
    if (stage == FACTORY_FAILED)
    {
        // 确认旧库未变才能恢复正常业务。提交结果不明时停在错误页。
        card_reader_route(READER_DOOR, 0);
        message = NONE;
    }
}

static void factory_tick(void)
{
    if (stage == FACTORY_BLOCKED)
        return;
    if (stage == FACTORY_DONE)
    {
        if (++info_delay_count == 10)
            info_text(108, font_str(STR_COMPLETE));
        if (info_delay_count == 16)
        {
            // 只尝试一次。恢复已落盘，不再使用旧内存配置提供服务。
            stage = FACTORY_BLOCKED;
            if (system("reboot") != 0)
                reset_error();
        }
        return;
    }

    stage = factory_reset_step(stage);
    switch (stage)
    {
    case FACTORY_CLEAR:
        restoring_progress(30);
        break;
    case FACTORY_COMMIT:
        restoring_progress(60);
        break;
    case FACTORY_DONE:
        restoring_progress(100);
        break;
    default:
        reset_error();
        break;
    }
}

static void layout_info_init(void)
{
    message = NONE;
}

static void layout_info_enter(void)
{
    LOG_WHITE("enter %d\n", message);
    standby_timer_close();
    info_delay_count = 0;
    position screen = {{0, 0}, {480, 272}};
    gui_erase(&screen, 0);
    taba_btn_display();
    if (message == RESET_SYSTEM)
    {
        card_reader_route(READER_BLOCKED, 0);
        stage = FACTORY_PREPARE;
        restoring_progress(0);
    }
    else if (message == RESET_PASSWORD)
    {
        info_text(54, font_str(STR_RESETTING_PASSWORD));
        if (user_reset_passwords())
            message = RESET_FINISH;
        else
        {
            info_text(54, font_str(STR_RFID_ERROR));
            message = NONE;
        }
    }
}

static void layout_info_quit(void)
{
    message = NONE;
}

static void layout_info_timer(void)
{
    if (message == RESET_SYSTEM)
        factory_tick();
    else if (++info_delay_count > 120)
        os_layout_goto(&layout_dial);
    else if (message == RESET_FINISH && info_delay_count == 60)
        info_text(108, font_str(STR_COMPLETE));
    usleep(10 * 1000);
}

layout layout_info = {
    .init = layout_info_init,
    .enter = layout_info_enter,
    .quit = layout_info_quit,
    .timer = layout_info_timer};
