#include ".\include\kevin_function.h"
#include ".\include\API_Macro_MG82F6D64.H"
#include ".\include\interrupt.h"
#include ".\include\drv_iap.h"
#include <string.h>
#include <Intrins.h>

uint8_t dip_switch_value = 0;
uint8_t base_address = 0;
uint8_t sequential_mode = 1;
static uint8_t sampled_mode;
static u8 ringing_channel;

// SW1～SW7 低电平有效，SW1 为地址最低位；SW8 只选择默认房号编码模式。
void read_dip_switch(void)
{
    uint8_t address = 0;

    if(!DIP_SW1) address |= 0x01;
    if(!DIP_SW2) address |= 0x02;
    if(!DIP_SW3) address |= 0x04;
    if(!DIP_SW4) address |= 0x08;
    if(!DIP_SW5) address |= 0x10;
    if(!DIP_SW6) address |= 0x20;
    if(!DIP_SW7) address |= 0x40;
    dip_switch_value = address;
    sampled_mode = DIP_SW8 ? 1 : 0;
}

static void close_all_call_home(void){
    ringing_channel = 0;

	HOME1_RING_GPIO = LOW_LEVEL;
	HOME1_CALL_GPIO = LOW_LEVEL;
	HOME2_RING_GPIO = LOW_LEVEL;
	HOME2_CALL_GPIO = LOW_LEVEL;
	HOME3_RING_GPIO = LOW_LEVEL;
	HOME3_CALL_GPIO = LOW_LEVEL;
	HOME4_RING_GPIO = LOW_LEVEL;
	HOME4_CALL_GPIO = LOW_LEVEL;
}



/***********************************************************************
@Function:    呼叫住宅
@Input:       (HOME_ID)要呼叫的用户 
@Output:      (void)
@Description: 
@Author:      kevin
@Date:        2021-08-27
***********************************************************************/
void call_home(HOME_ID ch){
    if(ch < HOME_ID1 || ch > HOME_ID4) return;
    // Only switch the one-second RING/CALL triggers, not the working ports.
    if(ringing_channel && ringing_channel != ch) close_all_call_home();
    ringing_channel = ch;
	switch(ch){
		case HOME_ID1:
			HOME1_RING_GPIO = HIGH_LEVEL;
			HOME1_CALL_GPIO = HIGH_LEVEL;
			break;
		case HOME_ID2:
			HOME2_RING_GPIO = HIGH_LEVEL;
			HOME2_CALL_GPIO = HIGH_LEVEL;
			break;
		case HOME_ID3:
			HOME3_RING_GPIO = HIGH_LEVEL;
			HOME3_CALL_GPIO = HIGH_LEVEL;
			break;
		case HOME_ID4:
			HOME4_RING_GPIO = HIGH_LEVEL;
			HOME4_CALL_GPIO = HIGH_LEVEL;
			break;
	}
	set_timer(TIMER1, TID_1SEC, close_all_call_home);
}


/***********************************************************************
@Function:    打开音视频通道
@Input:       (HOME_ID)要打开的音视频通道  
@Output:      (void)
@Description: 
@Author:      kevin
@Date:        2022-02-17
***********************************************************************/
void open_audio_video_ch(HOME_ID ch){
	switch(ch){
		case HOME_ID1:
			AUDIO_VIDEO_CH1_GPIO = HIGH_LEVEL;
			break;
		case HOME_ID2:
			AUDIO_VIDEO_CH2_GPIO = HIGH_LEVEL;
			break;
		case HOME_ID3:
			AUDIO_VIDEO_CH3_GPIO = HIGH_LEVEL;
			break;
		case HOME_ID4:
			AUDIO_VIDEO_CH4_GPIO = HIGH_LEVEL;
			break;
	}
}


/***********************************************************************
@Function:    关闭音视频通道
@Input:       (HOME_ID)要关闭的音视频通道
@Output:      (void)
@Description: 
@Author:      kevin
@Date:        2022-02-17
***********************************************************************/
void close_audio_video_ch(HOME_ID ch){
	switch(ch){
		case HOME_ID1:
			AUDIO_VIDEO_CH1_GPIO = LOW_LEVEL;
			break;
		case HOME_ID2:
			AUDIO_VIDEO_CH2_GPIO = LOW_LEVEL;
			break;
		case HOME_ID3:
			AUDIO_VIDEO_CH3_GPIO = LOW_LEVEL;
			break;
		case HOME_ID4:
			AUDIO_VIDEO_CH4_GPIO = LOW_LEVEL;
			break;
		case TOTAL_HOME_ID:
			AUDIO_VIDEO_CH1_GPIO = LOW_LEVEL;
			AUDIO_VIDEO_CH2_GPIO = LOW_LEVEL;
			AUDIO_VIDEO_CH3_GPIO = LOW_LEVEL;
			AUDIO_VIDEO_CH4_GPIO = LOW_LEVEL;
			break;
	}
}





/***********************************************************************************
函数名称:   void InitPort(void)
功能描述:   IO配置
输入参数:   
返回参数:     
*************************************************************************************/
void InitPort(void)
{
//设置为数字输入模式
	PORT_SetP0OpenDrain(BIT1);
	UNLOCK_GPIO = HIGH_LEVEL;
	PORT_SetP1OpenDrain(BIT2|BIT4|BIT5|BIT6|BIT7);
	RXD_GPIO = HIGH_LEVEL; 
	DIP_SW1 = HIGH_LEVEL;
	DIP_SW2 = HIGH_LEVEL;
	DIP_SW3 = HIGH_LEVEL;
	DIP_SW4 = HIGH_LEVEL;	
	PORT_SetP2OpenDrain(BIT0|BIT1|BIT2|BIT3|BIT5|BIT6|BIT7);
	POWER_HOME1_GPIO = HIGH_LEVEL;
	POWER_HOME2_GPIO = HIGH_LEVEL;
	POWER_HOME3_GPIO = HIGH_LEVEL;
	DIP_SW5 = HIGH_LEVEL;
	DIP_SW6 = HIGH_LEVEL;
	DIP_SW7 = HIGH_LEVEL;
	DIP_SW8 = HIGH_LEVEL;
	PORT_SetP3OpenDrain(BIT2);
	POWER_HOME4_GPIO = HIGH_LEVEL;
	//设置为强推挽模式
	//PORT_SetP1PushPull(BIT1|BIT3|BIT4|BIT5|BIT6|BIT7);
	PORT_SetP1PushPull(BIT1|BIT3);
	PORT_SetP3PushPull(BIT3|BIT4|BIT5|BIT6|BIT7);  
	PORT_SetP4PushPull(BIT0|BIT1|BIT2);
	
	close_all_call_home();
//	close_audio_video_ch(TOTAL_HOME_ID);
}



static void get_user_data(USER_DATA_ADDR addr, uint8_t *record)
{
    uint8_t i;
    for(i = 0; i < sizeof(UserData.home1_id); i++) {
        record[i] = IAP_Read((addr + i) >> 8, (addr + i) & 0xFF);
    }
}

// Keep the v1 address record intact for installed boards. The next four
// unused bytes on the same page bind SW8 without consuming an address bit.
#define BRANCH_RECORD_VERSION   1
#define BRANCH_ADDRESS_TAG      0x42
#define BRANCH_MODE_TAG         0x4D
#define BRANCH_UNSET            0xFF
#define BRANCH_BOOT_STABLE_MS   40
#define BRANCH_CHANGE_STABLE_MS 100

static uint32_t dip_since;
static u8 address_record[4] = {0, 0xFF, BRANCH_RECORD_VERSION, BRANCH_ADDRESS_TAG};
static u8 mode_record[4] = {0, 0xFF, BRANCH_RECORD_VERSION, BRANCH_MODE_TAG};

static BOOL record_matches(USER_DATA_ADDR addr, u8 *expected)
{
    u8 i;
    for(i = 0; i < 4; ++i) {
        if(IAP_Read((addr + i) >> 8, (addr + i) & 0xFF) !=
           (expected ? expected[i] : 0xFF)) return false;
    }
    return true;
}

static BOOL program_record(USER_DATA_ADDR addr, u8 *record)
{
    u8 i;
    for(i = 0; i < 4; ++i) {
        IAP_Program((addr + i) >> 8, (addr + i) & 0xFF, record[i]);
    }
    return record_matches(addr, record);
}

static BOOL page_matches(BOOL erased)
{
    return record_matches(HOME_ID_DEFAULT_ADDR, erased ? NULL : UserData.home_id_default) &&
           record_matches(HOME1_ID_ADDR, erased ? NULL : UserData.home1_id) &&
           record_matches(HOME2_ID_ADDR, erased ? NULL : UserData.home2_id) &&
           record_matches(HOME3_ID_ADDR, erased ? NULL : UserData.home3_id) &&
           record_matches(HOME4_ID_ADDR, erased ? NULL : UserData.home4_id) &&
           record_matches(BRANCH_ADDRESS_ADDR, erased ? NULL : address_record) &&
           record_matches(BRANCH_MODE_ADDR, erased ? NULL : mode_record);
}

// The legacy marker is the last write. Never program over a failed erase or
// acknowledge a RAM-only update. This is still one page, not a power-loss journal.
BOOL save_user_data(void)
{
    u8 protection;
    BOOL ok;

    if(page_matches(false)) return true;
    protection = PageP_Read(IAPLB_P);
    PageP_Write(IAPLB_P, HOME1_ID_ADDR >> 8);
    IAP_Erase(HOME1_ID_ADDR >> 8, HOME1_ID_ADDR & 0xFF);
    ok = page_matches(true) &&
         program_record(HOME1_ID_ADDR, UserData.home1_id) &&
         program_record(HOME2_ID_ADDR, UserData.home2_id) &&
         program_record(HOME3_ID_ADDR, UserData.home3_id) &&
         program_record(HOME4_ID_ADDR, UserData.home4_id) &&
         program_record(BRANCH_ADDRESS_ADDR, address_record) &&
         program_record(BRANCH_MODE_ADDR, mode_record) &&
         program_record(HOME_ID_DEFAULT_ADDR, UserData.home_id_default);
    PageP_Write(IAPLB_P, protection);
    return ok && page_matches(false);
}

// Automatic changes have no B1 sender to retry. Bound recovery to one
// more attempt, never an erase on every trip through the foreground loop.
static void persist_branch_change(void)
{
    if(!save_user_data()) save_user_data();
}

static void reset_branch_rooms(void)
{
    UserData.home_id_default[0] = 0;
    UserData.home_id_default[1] = 0xFF;
    UserData.home_id_default[2] = 0;
    UserData.home_id_default[3] = 0xFF;
    memcpy(UserData.home1_id, UserData.home_id_default, sizeof(UserData.home1_id));
    memcpy(UserData.home2_id, UserData.home_id_default, sizeof(UserData.home2_id));
    memcpy(UserData.home3_id, UserData.home_id_default, sizeof(UserData.home3_id));
    memcpy(UserData.home4_id, UserData.home_id_default, sizeof(UserData.home4_id));
    persist_branch_change();
}

static BOOL record_valid(u8 *record, u8 tag, u8 maximum)
{
    return record[3] == tag && record[2] == BRANCH_RECORD_VERSION &&
           record[0] <= maximum && (record[0] ^ record[1]) == 0xFF;
}

// For the first upgrade, only touch the unused bytes. A missed write here
// must not cause an erase of the legacy rooms in the same page.
static BOOL append_record(USER_DATA_ADDR addr, u8 *record)
{
    u8 i;
    if(program_record(addr, record)) return true;
    for(i = 0; i < 4; ++i) {
        if(record[i] != 0xFF && IAP_Read((addr + i) >> 8, (addr + i) & 0xFF) == 0xFF) {
            IAP_Program((addr + i) >> 8, (addr + i) & 0xFF, record[i]);
        }
    }
    return record_matches(addr, record);
}

static void load_branch_rooms(void)
{
    u8 address[4], mode[4], protection;
    BOOL has_address, has_mode;

    get_user_data(HOME_ID_DEFAULT_ADDR, UserData.home_id_default);
    get_user_data(BRANCH_ADDRESS_ADDR, address);
    get_user_data(BRANCH_MODE_ADDR, mode);
    has_address = record_valid(address, BRANCH_ADDRESS_TAG, 127);
    has_mode = record_valid(mode, BRANCH_MODE_TAG, 1);
    if(UserData.home_id_default[0] != 0 || UserData.home_id_default[1] != 0xFF ||
       UserData.home_id_default[2] != 0 || UserData.home_id_default[3] != 0xFF ||
       (has_address && address[0] != base_address) ||
       (has_mode && mode[0] != sequential_mode)) {
        reset_branch_rooms();
        return;
    }

    get_user_data(HOME1_ID_ADDR, UserData.home1_id);
    get_user_data(HOME2_ID_ADDR, UserData.home2_id);
    get_user_data(HOME3_ID_ADDR, UserData.home3_id);
    get_user_data(HOME4_ID_ADDR, UserData.home4_id);
    if(has_address && has_mode) return;

    // First upgrade: bind missing records in erased space, without rewriting
    // custom rooms. A corrupt record is not evidence that the DIP changed.
    if((!has_address && !record_matches(BRANCH_ADDRESS_ADDR, NULL)) ||
       (!has_mode && !record_matches(BRANCH_MODE_ADDR, NULL))) {
        persist_branch_change();
        return;
    }
    protection = PageP_Read(IAPLB_P);
    PageP_Write(IAPLB_P, BRANCH_ADDRESS_ADDR >> 8);
    if(has_address || append_record(BRANCH_ADDRESS_ADDR, address_record)) {
        if(!has_mode) append_record(BRANCH_MODE_ADDR, mode_record);
    }
    PageP_Write(IAPLB_P, protection);
}

void user_data_init(void)
{
    base_address = BRANCH_UNSET;
    read_dip_switch();
    dip_since = cpu_count;
}

// Publish a single stable (address, mode) pair. Until then, never mix raw
// switch levels with a previously stored set of overrides.
BOOL update_branch_target(void)
{
    u8 previous = dip_switch_value;
    u8 previous_mode = sampled_mode;
    BOOL booting = base_address == BRANCH_UNSET;

    read_dip_switch();
    if(previous != dip_switch_value || previous_mode != sampled_mode) {
        dip_since = cpu_count;
    }
    if(base_address != dip_switch_value || sequential_mode != sampled_mode) {
        if(cpu_count - dip_since < (booting ? BRANCH_BOOT_STABLE_MS : BRANCH_CHANGE_STABLE_MS)) {
            return !booting;
        }
        base_address = address_record[0] = dip_switch_value;
        address_record[1] = (u8)~base_address;
        sequential_mode = mode_record[0] = sampled_mode;
        mode_record[1] = (u8)~sequential_mode;
        if(booting) load_branch_rooms();
        else reset_branch_rooms();
    }
    return true;
}

#define UART1_RX_BUFF_SIZE 64u
#define UART1_TX_BUFF_SIZE 64u
static volatile u8 RcvBuf[UART1_RX_BUFF_SIZE];
static volatile u8 TxBuf[UART1_TX_BUFF_SIZE];

static u8 get_uart_tx_buf(void)
{
    u8 value = TxBuf[UartClass.tx_out_index];
    UartClass.tx_out_index = (UartClass.tx_out_index + 1u) % UART1_TX_BUFF_SIZE;
    return value;
}

static void post_uart_rx_buf(u8 value)
{
    u8 head = UartClass.rx_in_index;
    u8 next = (head + 1u) % UART1_RX_BUFF_SIZE;
    // Leave one slot free. After an overrun, drain the intact prefix before
    // accepting new bytes: never join two fragments across a known gap.
    if(head == UartClass.rx_out_index) UartClass.rx_gap = 0;
    if(UartClass.rx_gap || next == UartClass.rx_out_index) {
        UartClass.rx_gap = 1;
        if(UartClass.rx_overflows != 0xFF) ++UartClass.rx_overflows;
        return;
    }
    RcvBuf[head] = value;
    UartClass.rx_in_index = next;
}

/***********************************************************************************
函数名称:   void INT_UART1(void)
功能描述:UART1 中断服务程序
		 
输入参数:   
返回参数:     
*************************************************************************************/
void INT_UART1(void) interrupt INT_VECTOR_UART1
{
	_push_(SFRPI);		   //保护SFRPI寄存器值
	SFR_SetPage(1);		   /*设置1页寄存器*/  //S1CON仅1页操作
	
	if(TI1)					//发送中断内容
	{
		TI1 = 0;	   
		if(UartClass.tx_in_index == UartClass.tx_out_index){
			UartClass.tx_falg = FALSE;
		}else{
			S1BUF = get_uart_tx_buf();
			UartClass.tx_falg = TRUE;
		}
	}
	if(RI1)					//接收中断内容
	{
		RI1 = 0;				//清除中断标志
		post_uart_rx_buf(S1BUF);
	}
	_pop_(SFRPI);		   //恢复SFRPI寄存器值
}



// Only the foreground advances tx_in; the ISR only advances tx_out. Publish
// the new index once, so an overrun can drop a frame but never half a frame.
static void post_uart_tx_frame(u8 *bytes, u8 size)
{
    u8 head = UartClass.tx_in_index;
    u8 space = (UartClass.tx_out_index + UART1_TX_BUFF_SIZE - 1u - head) % UART1_TX_BUFF_SIZE;
    u8 saved_page;

    if(size > space) {
        if(UartClass.tx_overflows != 0xFF) ++UartClass.tx_overflows;
        return;
    }
    while(size--) {
        TxBuf[head] = *bytes++;
        head = (head + 1u) % UART1_TX_BUFF_SIZE;
    }
    UartClass.tx_in_index = head;
    if(!UartClass.tx_falg) {
        UartClass.tx_falg = TRUE;
        saved_page = SFRPI;
        SFR_SetPage(1);
        TI1 = 1;
        SFRPI = saved_page;
    }
}

void send_can_cmd_encode(u8 cmd, u8 data1, u8 data2, u8 data3, u8 data4)
{
    u8 bytes[10];
    u8 length = CMD_LENGTH_BASE;
    u8 i, check = 0;

    bytes[0] = CMD_START;
    bytes[2] = cmd;
    if(data1 != CMD_NULL) bytes[length++] = data1;
    if(data2 != CMD_NULL || cmd == CMD_SEND_HOME_ID) bytes[length++] = data2;
    if(data3 != CMD_NULL || cmd == CMD_SEND_HOME_ID) bytes[length++] = data3;
    if(data4 != CMD_NULL) bytes[length++] = data4;
    bytes[1] = length;
    for(i = 1; i < length; ++i) check += bytes[i];
    bytes[length] = check;
    bytes[length + 1] = CMD_END;
    bytes[length + 2] = length + 2; // legacy branch-to-hall trailer
    post_uart_tx_frame(bytes, length + 3);
}

static u8 rx_available(void)
{
    return (UartClass.rx_in_index + UART1_RX_BUFF_SIZE - UartClass.rx_out_index) % UART1_RX_BUFF_SIZE;
}

static u8 peek_rx(u8 offset)
{
    return RcvBuf[(UartClass.rx_out_index + offset) % UART1_RX_BUFF_SIZE];
}

char receive_can_cmd_decode(u8 *cmd, u8 *data1, u8 *data2, u8 *data3, u8 *data4)
{
    u8 length, op, i, check, head;

    if(!rx_available()) return -1;
    if(peek_rx(0) != CMD_START) goto malformed;
    // Keep the two existing turnaround delays. Peek until a complete frame
    // has passed validation; a truncated frame may contain the next header.
    DelayXms(10);
    if(rx_available() < 2) goto malformed;
    length = peek_rx(1);
    if(length < CMD_LENGTH_BASE || length > CMD_LENGTH_BASE + 4) goto malformed;
    DelayXms(10);
    if(rx_available() < length + 2 || peek_rx(length + 1) != CMD_END) goto malformed;
    op = peek_rx(2);
    if((op == CMD_ACK && length != 4) ||
       ((op == CMD_HEARTBEAT || op == CMD_READ_MONITOR_STATUS ||
         op == CMD_UNLOCK_START || op == CMD_UNLOCK_END) && length != 3) ||
       (op == CMD_READ_HOME_ID && length != 5) ||
       ((op == CMD_DIAL || op == CMD_SET_HOME_ID) && length != 7)) goto malformed;

    check = length;
    for(i = 2; i < length; ++i) check += peek_rx(i);
    if(check != peek_rx(length)) goto malformed;
    *cmd = op;
    *data1 = length >= 4 ? peek_rx(3) : CMD_NULL;
    *data2 = length >= 5 ? peek_rx(4) : CMD_NULL;
    *data3 = length >= 6 ? peek_rx(5) : CMD_NULL;
    *data4 = length >= 7 ? peek_rx(6) : CMD_NULL;
    UartClass.rx_out_index = (UartClass.rx_out_index + length + 2u) % UART1_RX_BUFF_SIZE;
    return 1;

malformed:
    head = UartClass.rx_in_index;
    i = (UartClass.rx_out_index + 1u) % UART1_RX_BUFF_SIZE;
    while(i != head && RcvBuf[i] != CMD_START) i = (i + 1u) % UART1_RX_BUFF_SIZE;
    UartClass.rx_out_index = i;
    return -1;
}

volatile UART_CLASS UartClass = {0};

USER_DATA UserData = 
{
	{0, 0xFF, 0, 0xFF},
	{0, 0xFF, 0, 0xFF},
	{0, 0xFF, 0, 0xFF},
	{0, 0xFF, 0, 0xFF},
	{0, 0xFF, 0, 0xFF}
};


INTERCOM_CLASS Intercom = {0, MONITOR_IDLE, UNLOCK_IDLE};
