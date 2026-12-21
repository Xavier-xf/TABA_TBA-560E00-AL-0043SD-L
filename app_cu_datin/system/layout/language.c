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
		{"Delete", "حذف"},
		{"TO CLEAR", "تصحیح"},
		{"UNIT:", "واحد:"},
		// layout calling font
		{"Calling", "در حال تماس"},
		{"Calling Guard ...", "در حال تماس با نگهبان ..."},
		{"Unavailable", "در دسترس نیست"},
		// layout password font
		{"Please Enter a %d-Digit Password:", "لطفا رمز عبور وارد شود  ×%d"},
		{"Enter Old %d-Digit Password:", "رمز قدیم وارد شود  ×%d"},
		{"Enter New %d-Digit Password:", "رمز جدید وارد شود  ×%d"},
		{"Re-enter New %d-Digit Password:", "رمز جدید دوباره وارد شود  ×%d"},
		{"Old password Error", "رمز قدیم اشتباه است"},
		{"Success", "موفق"},
		{"Welcome", "خوش آمدی"},
		{"Password Error", "رمز اشتباه است"},
		{"Please wait %d seconds", "لطفا %d ثانیه صبر کنید"},
		// layout settings font
		{"System Setting", "تنظیمات سیستم"},
		{"Unlock Password", "تنظیمات رمز درب بازکن"},
		{"Setting Password", "تنظیمات رمز ورودی"},
		{"OutPut", "خروجی / دیکودر"},
		{"RFID", "کارت دسترسی"},
		// layout system set font
		{"Time and Date", "ساعت و تاریخ"},
		{"Language", "زبان"},
		{"Volume setting", "تنظیمات صدا"}, // 25
		{"English", "انگلیسی"},
		{"Reset Factory", "بازگشت به تنظیمات کارخانه"},
		// layout time set font
		{"Year", "سال"},
		{"Month", "ماه"},
		{"Day", "روز"}, // 30
		{"Hour", "ساعت"},
		{"Minute", "دقیقه"},
		// layout home id set font
		{"OUT:", "خروج"},
		{"UNIT:", "واحد"},
		{"Guard:", "نگهبان"},
		{"SAVE", "ذخیره"},
		{"ERROR", "خطا"},
		{"M1", "مانیتور 1"},
		{"M2", "مانیتور 2"},
		{"M3", "مانیتور 3"}, // 35
		{"M4", "مانیتور 4"},
		{"Success", "موفق"},
		{"Fail", "ناموفق"},
		{"Exists", "تکراری"},
		{"The number has been set", "تعداد تعیین شده است"}, // 40
		{"are you sure you want to set it?", "آیا مطمئن هستید که می خواهید آن را تنظیم کنید؟"},
		// layout card manage font
		{"Add new card", "اضافه کردن کارت جدید"},
		{"delete card", "حذف کارت با شماره اتاق"},
		{"delete all the cards", "حذف همه کارتها"},
		{"Delete all", "آیا مطمئن هستید؟"}, // 45
		{"Yes", "بله"},
		{"No", "خیر"},
		{"Success", "موفق"},
		{"UNIT:", "واحد"},
		{"TAG:", "تگ"},
		{"ERASE", "پاک کردن"},
		{"ERASE ALL", "حذف همه"},
		{"ERASE TAG", "حذف کارت"},
		{"SAVE:", "ذخیره"},
		// layout card number font
		{"Please enter room number", "لطفا شماره اتاق را وارد کنید"},
		{"Success", "موفق"}, // 50
		{"Add card success", "کارت اضافه شد"},
		{"Delete card success", "کارت حذف شد"},
		{"Room number error", "شماره اتاق وجود ندارد"},
		{"Card number error", "شماره کارت وجود ندارد"},
		// layout swiping number font
		{"Please put your card in the card section", "لطفا کارت را در مقابل کارتخوان قرار دهید"},
		{"Add Success !", "کارت اضافه شد"},
		{"Deleting...", "در حال حذف"},
		// bottom logo font
		{"TABA", "تابا"},
		{"Electronics", "الکترونیک"},
		// Output / M1-M4
		{"Reading...", "در حال خواندن"},
		{"Online", "آنلاین"},
		{"Offline", "آفلاین"},
		{"Read Error", "خطای خواندن"},
		{"OK: Retry", "تلاش مجدد با OK"},
		{"Busy", "مشغول"},
		{"Back", "بازگشت"},
		// RFID
		{"Unit:", "واحد"},
		{"Stored cards:", "تعداد کارت ها"},
		{"Enter the unit number", "شماره واحد را وارد کنید"},
		{"Tap a card on the reader", "لطفا کارت را در مقابل کارتخوان قرار دهید"},
		{"New cards are saved automatically", "کارت خودکار ذخیره می شود"},
		{"Clear input", "پاک کردن ورودی"},
		{"Delete all cards for this unit", "حذف همه کارت های این واحد"},
		{"Delete one card", "حذف یک کارت"},
		{"Scan a card or enter its 10 digits", "کارت را بزنید یا شماره ده رقمی را وارد کنید"},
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
		{"Are you sure?", "آیا مطمئن هستید؟"},
		{"Enter all 10 digits", "شماره ده رقمی را وارد کنید"},
		{"Card saved", "کارت ذخیره شد"},
		{"Card deleted", "کارت حذف شد"},
		{"Unit cards deleted", "کارت های واحد حذف شدند"},
};

void *font_str(STRING_ID str_id)
{

	return (void *)multi_lingual[str_id][language_get()];
}
