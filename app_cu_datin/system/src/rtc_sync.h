#ifndef RTC_SYNC_H
#define RTC_SYNC_H

#include <stdbool.h>

#define RTC_YEAR_MIN 1980
#define RTC_YEAR_MAX 2037

struct ak_date;
typedef enum { DATE_SAVED, DATE_SYSTEM_ERROR, DATE_RTC_ERROR } DateSaveResult;

DateSaveResult date_set(const struct ak_date *date);
void rtc_sync_load(void);
bool rtc_sync_is_ready(void);
void rtc_sync_start(void);
void rtc_sync_set_editing(bool editing);

#endif
