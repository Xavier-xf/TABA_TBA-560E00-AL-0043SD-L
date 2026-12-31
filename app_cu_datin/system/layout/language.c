#include "language.h"
#include "ui_api.h"

const char *multi_lingual[STR_TOTAL][language_total] =
	{
		// info
		{"Resetting password", "تغییر رمز عبور"},
		{"Restoring factory settings", "بازیابی تنظیمات کارخانه"},
		{"complete", "کامل"},
		// layout dial font
		{"PRESS", "فشار دهید"},
		{"ENTER UNIT NUMBER AND", "شماره واحد را وارد کنید و"},
		{"TO CALL GUARD", "برای تماس با نگهبان"},
		{"TO CLEAR", "برای تصحیح فشار دهید"},
		{"UNIT:", "واحد:"},
		// layout calling font
		{"Calling ...", "در حال تماس ..."},
		{"Calling Guard ...", "در حال تماس با نگهبان ..."},
		{"Unavailable", "در دسترس نیست"},
		// layout password font
		{"Please Enter a %d-Digit Password:", "لطفا رمز عبور را وارد کنید  %d رقم"},
		{"Enter Old %d-Digit Password:", "رمز قدیم را وارد کنید  %d رقم"},
		{"Enter New %d-Digit Password:", "رمز جدید را وارد کنید  %d رقم"},
		{"Re-enter New %d-Digit Password:", "رمز جدید را دوباره وارد کنید  %d رقم"},
		{"Old password Error", "رمز قدیم اشتباه است"},
		{"Success", "موفق"},
		{"Welcome", "خوش آمدید"},
		{"Password Error", "رمز اشتباه است"},
		{"Please wait %d seconds", "لطفا %d ثانیه صبر کنید"},
		// layout settings font
		{"System Setting", "تنظیمات سیستم"},
		{"Unlock Password", "تنظیمات رمز درب بازکن"},
		{"Setting Password", "تنظیمات رمز ورودی"},
		{"OutPut", "خروجی"},
		{"RFID", "تعریف کارت"},
		// layout system set font
		{"Time and Date", "ساعت و تاریخ"},
		{"Language", "زبان"},
		{"Volume setting", "تنظیمات صدا"},
		{"English", "فارسی"},
		{"Reset Factory", "بازگشت به تنظیمات کارخانه"},
		// layout time set font
		{"Year", "سال"},
		{"Month", "ماه"},
		{"Day", "روز"},
		{"Hour", "ساعت"},
		{"Minute", "دقیقه"},
		// layout home id set font
		{"OUT:", "شماره دیکودر"},
		{"UNIT:", "واحد"},
		{"Guard:", "نگهبان"},
		{"SAVE", "ذخیره"},
		{"ERROR", "خطا"},
		{"M1", "مانیتور 1"},
		{"M2", "مانیتور 2"},
		{"M3", "مانیتور 3"},
		{"M4", "مانیتور 4"},
		{"Success", "موفق"},
		{"Fail", "ناموفق"},
		{"Exists", "تکراری"},
		{"The number has been set", "تعداد تعیین شده است"},
		{"are you sure you want to set it?", "آیا مطمئن هستید که می خواهید آن را تنظیم کنید؟"},
		// Shared confirmation and RFID
		{"Yes", "بله"},
		{"No", "خیر"},
		{"TAG:", "تگ / کارت"},
		{"Deleting...", "در حال حذف"},
		// bottom logo font
		{"TABA", "تابا"},
		{"Electronics", "الکترونیک"},
		// Output / M1-M4
		{"Reading...", "در حال خواندن"},
		{"Online", "فعال"},
		{"Offline", "غیر فعال"},
		{"Read Error", "خطای خواندن"},
		{"OK: Retry", "تلاش مجدد با OK"},
		{"Busy", "مشغول"},
		{"Back", "بازگشت"},
		// RFID
		{"Unit:", "واحد"},
		{"Stored cards:", "تعداد کارت ها"},
		{"Enter the unit number", "شماره واحد را وارد کنید"},
		{"Tap a card on the reader", "کارت را جلوی کارت خوان قرار دهید"},
		{"New cards are saved automatically", "کارت خودکار ذخیره می شود"},
		{"Clear input", "پاک کردن ورودی"},
		{"Delete all cards for this unit", "حذف همه کارت های این واحد"},
		{"Delete one card", "حذف کارت"},
		{"Scan a card or enter its 10 digits", "کارت را جلوی کارت خوان قرار دهید"},
		{"Find card", "جستجوی کارت"},
		{"Cancel", "انصراف"},
		{"Confirm", "تایید"},
		{"Enter a unit from 1 to 3099", "شماره واحد معتبر نیست"},
		{"No cards for this unit", "این واحد کارت ندارد"},
		{"Unit full (10 cards)", "ظرفیت واحد تکمیل است"},
		{"Card already registered", "کارت قبلا ثبت شده است"},
		{"Card not found", "کارت یافت نشد"},
		{"Not saved. Try again", "ذخیره نشد. دوباره تلاش کنید"},
		{"Saving...", "در حال ذخیره"},
		{"Multiple matches. Scan the card", "چند مورد یافت شد. کارت را بزنید"},
		{"Enter all 10 digits", "شماره ده رقمی را وارد کنید"},
		{"Card saved", "کارت ذخیره شد"},
		{"Card deleted", "کارت حذف شد"},
		{"Unit cards deleted", "کارت های واحد حذف شدند"},
		{"Unit No.", "شماره واحد"},
		{"Delete all", "حذف همه"},
		{"Select", "انتخاب"},
		{"Unit number must be between 1 and 3099", "شماره واحد نباید بیشتر از ۳۰۹۹ باشد"},
		{"Monitoring ...", "در حال مشاهده ..."},
		{"Unit %u left", "واحد %u خارج شد"},
		{"Active devices:", "مانیتورهای فعال:"},
		{"Index not saved", "فهرست ذخیره نشد"},
		{"Enter the year first", "ابتدا سال را وارد کنید"},
		{"Time set. RTC not verified", "ساعت تنظیم شد. ساعت سخت افزاری تایید نشد"},
};

void *font_str(STRING_ID str_id)
{

	return (void *)multi_lingual[str_id][language_get()];
}
