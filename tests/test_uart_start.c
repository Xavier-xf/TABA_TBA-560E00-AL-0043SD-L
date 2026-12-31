#include <assert.h>
#include <errno.h>
#include <setjmp.h>
#include <stdarg.h>
#include "../app_cu_datin/system/src/uart.c"

static jmp_buf stop;
static int card, attempts, closes, sleeps, flags_seen;
int __wrap_open(const char *path, int flags, ...)
{
    assert(!strcmp(path, card ? DEV_CARD : DEV_INTERCOM));
    assert(fd_serial == (card ? 77 : -1));
    assert(attempts++ < 9);
    if (attempts == 1) { errno = ENODEV; return -1; }
    return 81;
}
int __wrap_isatty(int fd) { assert(fd == 81); return attempts != 2; }
int __wrap_close(int fd) { assert(fd == 81); ++closes; return 0; }
int __wrap_fcntl(int fd, int cmd, ...)
{
    assert(fd == 81 && cmd == F_SETFL);
    va_list args;
    va_start(args,cmd); flags_seen = va_arg(args,int); va_end(args);
    return attempts == 3 ? -1 : 0;
}
int __wrap_tcgetattr(int fd, struct termios *out)
{
    assert(fd == 81);
    *out = (struct termios){0};
    return attempts == 4 ? -1 : 0;
}
int __wrap_tcflush(int fd, int which) { assert(fd == 81); return attempts == 6 ? -1 : 0; }
int __wrap_tcsetattr(int fd, int when, const struct termios *t)
{
    assert(fd == 81 && cfgetospeed(t) == B9600 && cfgetispeed(t) == B9600);
    assert((t->c_cflag & (CSIZE | PARENB | CSTOPB)) == CS8);
    return attempts == 5 ? -1 : 0;
}
void intercom_event_detect(void) { assert(!card && fd_serial == 81); longjmp(stop,1); }
void swiping_card_event_detect(int fd) { assert(card && fd == 81 && fd_serial == 77); longjmp(stop,1); }
void ak_sleep_ms(const int t)
{
    assert(t >= 100 && t <= 5000 && attempts == ++sleeps);
    assert(fd_serial == (card ? 77 : -1));
    if (!card) assert(uart_put(NULL, 0) < 0);
}
void ak_thread_exit(void) { assert(0); }
int main(void)
{
    for (card = 0; card <= 1; ++card) {
        fd_serial = card ? 77 : -1;
        attempts = sleeps = closes = 0;
        if (!setjmp(stop)) {
            if (card) swiping_card_uart_detect_task(NULL);
            else intercom_uart_detect_task(NULL);
            assert(0 && "returned without recovering");
        }
        assert(attempts == 7 && sleeps == 6 && closes == 5);
        assert(flags_seen == (card ? O_NONBLOCK : 0));
    }
    puts("PASS: both serial init paths recover independently and publish only after 9600 8N1 setup");
}
