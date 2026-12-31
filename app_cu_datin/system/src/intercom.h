#ifndef INTERCOM_H
#define INTERCOM_H

#include <stdbool.h>

#define MONITOR_2MIN_TIMEOUT_MS 120000
/************************************************************
						CAN 总线指令集
************************************************************/
#define CMD_START 0xA0
#define CMD_ACK 0xAA
#define CMD_DIAL 0xB0
#define CMD_SET_HOME_ID 0xB1
#define CMD_UNLOCK_START 0xB2
#define CMD_UNLOCK_END 0xB3
#define CMD_MONITOR_START 0xB4
#define CMD_MONITOR_END 0xB5
#define CMD_READ_HOME_ID 0xB6
#define CMD_SEND_HOME_ID 0xB7
#define CMD_READ_MONITOR_STATUS 0xB8
#define CMD_SEND_MONITOR_STATUS 0xB9
#define CMD_HEARTBEAT 0xBA
#define CMD_MONITOR_LEAVE 0xBB // 同板仍有工作通道，仅提示，不应答、不发 B8

#define CMD_END 0xF0

#define CMD_LENGTH_BASE 0x03
#define CMD_NULL 0xFF
#define INTERCOM_HEARTBEAT_INTERVAL_MS 1000
#define INTERCOM_HEARTBEAT_DEFER_MS 500
#define INTERCOM_BUS_BUSY_TIMEOUT_MS 4000
#define INTERCOM_AMPLIFIER_REOPEN_DELAY_MS 2000

/************************************************************/

typedef enum
{
	INT_IDLE,
	INT_WAIT_ACK,
	INT_SET_HOME_ID,
	INT_TALK,
	INT_READ_MONITOR_STATUS
} INTERCOM_STATUS;

typedef enum
{
	HOME_ID1 = 0x01,
	HOME_ID2,
	HOME_ID3,
	HOME_ID4
} HOME_ID;

typedef void (*SendCanCmdCallback)(unsigned char cmd, unsigned char data1, unsigned char data2, unsigned char data3, unsigned char data4);
typedef char (*ReceiveCanCmdCallback)(unsigned char *cmd, unsigned char *data1, unsigned char *data2, unsigned char *data3, unsigned char *data4);
typedef void (*CallHomeCallback)(void);
typedef enum
{
	HOME_WRITE_REJECTED,
	HOME_WRITE_STARTED,
	HOME_WRITE_BUSY
} HOME_WRITE_RESULT;
typedef HOME_WRITE_RESULT (*SetHomeIdCallback)(unsigned char channel, unsigned int room);
typedef void (*ReadHomeIdCallback)(void);

typedef struct
{
	INTERCOM_STATUS status;
	SendCanCmdCallback send_cmd;
	ReceiveCanCmdCallback receive_cmd;
	CallHomeCallback call;
	SetHomeIdCallback set_id;
	ReadHomeIdCallback read_id;
} STR_IntercomClass;

extern STR_IntercomClass Intercom;

typedef enum
{
	HOME_READ_IDLE,
	HOME_READ_PENDING,
	HOME_READ_ONLINE,
	HOME_READ_OFFLINE,
	HOME_READ_ERROR
} HOME_READ_STATUS;

// 呼叫页面的状态与公共监控通道独立，不能据此推断住户摘机。
typedef enum
{
	CALL_IDLE,
	CALL_QUEUED,
	CALL_WAIT_ACK,
	CALL_MATCHED,
	CALL_ACTIVE,
	CALL_END_CHECK,
	CALL_UNAVAILABLE,
	CALL_FINISHED
} CALL_STATUS;

// 串口线程不绘图。session 为 0 表示公共通道已关闭；查询期间不发布新的退出提示。
typedef struct
{
	unsigned int session;
	unsigned int join_serial; // 大厅机本地的加入流水号，区别于公共会话号和线上 M 口序号
	bool checking;
	bool hidden_call; // X 早于本次被叫的首个 B4；只抑制本地浮层
	bool has_called; // 仍有被叫工作口，或被叫来自无标识旧板，不代表已接听
	bool unidentified; // 本次含无法识别的工作口，不能把部分台数当成总数
	unsigned int active_devices; // 0 不显示；相同房号的不同端口分别计数
	unsigned int left_room;
} MONITOR_VIEW;

extern MONITOR_VIEW intercom_monitor_poll(bool show_notice);
extern CALL_STATUS intercom_call_poll(void);
extern unsigned int intercom_call_cancel(bool manual);
extern bool intercom_call_mutes_keys(void);
extern void intercom_release_prompt_amp(void);
extern HOME_READ_STATUS intercom_home_read_poll(unsigned int rooms[HOME_ID4]);
extern void intercom_home_read_cancel(void);
extern void intercom_event_detect(void);

#endif
