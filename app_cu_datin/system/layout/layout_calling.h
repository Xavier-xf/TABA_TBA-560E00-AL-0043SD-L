#ifndef LAYOUT_CALLING_H
#define LAYOUT_CALLING_H




typedef enum{
	CALL_USER = 0x01,
	CALL_GUARD,
}CALL_OBJECT;

typedef struct{
	STR_WidgetShow widget_show;
	CALL_OBJECT call_object;
}STR_CallingClass;


extern STR_CallingClass CallingClass;
extern layout layout_calling;

// 仅拨号空闲和待机页使用。原页退出时传 NULL，省去即将被清屏的重绘。
extern bool monitor_overlay_poll(WidgetShowCallback redraw);
extern bool monitor_overlay_hide(WidgetShowCallback redraw);

#endif


