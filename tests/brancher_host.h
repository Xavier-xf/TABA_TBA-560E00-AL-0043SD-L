/* The two tests use the same MCU storage, GPIO mapping, UART and IAP fakes. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
#define TRUE 1
#define FALSE 0
#include "brancher.h"

static u8 P14, P15, P16, P17, P20, P21, P22, P23 = 1, P11, WDTCR;
static u8 P01 = 1, P12 = 1, P25 = 1, P26 = 1, P27 = 1, P32 = 1;
static u8 P33, P34, P35, P36, P37, P40, P41, P42;
static u8 SFRPI, TH0, TL0, TMOD, ET0, TR0, TI1, RI1, S1BUF, EA = 1;
#define PORT_SetP0OpenDrain(mask) ((void)0)
#define PORT_SetP1OpenDrain(mask) ((void)0)
#define PORT_SetP2OpenDrain(mask) ((void)0)
#define PORT_SetP3OpenDrain(mask) ((void)0)
#define PORT_SetP1PushPull(mask) ((void)0)
#define PORT_SetP3PushPull(mask) ((void)0)
#define PORT_SetP4PushPull(mask) ((void)0)
#define _push_(reg) u8 saved = (reg)
#define _pop_(reg) ((reg) = saved)
#define SFR_SetPage(n) (SFRPI = (n))

#define IAPLB_P 3
static u8 page[512], protection = 0x78;
static unsigned erases, writes;
static int fail_erase, fail_offset = -1, write_budget = -1;
u8 PageP_Read(u8 reg) { assert(reg == IAPLB_P); return protection; }
void PageP_Write(u8 reg, u8 val) { assert(reg == IAPLB_P); protection = val; }
u8 IAP_Read(u8 hi, u8 lo) { assert(hi == 0x72); return page[lo]; }
void IAP_Erase(u8 hi, u8 lo)
{
    assert(hi == 0x72 && lo == 0 && protection == hi);
    if (!fail_erase) memset(page, 0xff, sizeof page);
    erases++;
}
void IAP_Program(u8 hi, u8 lo, u8 val)
{
    assert(hi == 0x72 && protection == hi);
    assert(lo < 0x0c || (lo >= 0x12 && lo < 0x1a) || (lo >= 0x20 && lo < 0x28));
    assert(page[lo] == 0xff);
    writes++;
    if (lo == fail_offset) { fail_offset = -1; return; }
    if (!write_budget) return;
    if (write_budget > 0) --write_budget;
    page[lo] &= val;
}
static void dip(u8 addr)
{
    P14 = !(addr & 1); P15 = !(addr & 2); P16 = !(addr & 4); P17 = !(addr & 8);
    P20 = !(addr & 16); P21 = !(addr & 32); P22 = !(addr & 64);
}

#include "kevin.inc"
