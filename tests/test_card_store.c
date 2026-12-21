// Private host directory, generated IDs only. No real reader, GPIO or production files.
#include "card_file.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int sync_fail, sync_exit, short_write, stop_rename;
static bool no_space, no_memory, bad_read, block_rename;
int __real_fsync(int fd);
int __wrap_fsync(int fd)
{
    if (sync_fail && --sync_fail == 0) return -1;
    int result = __real_fsync(fd);
    if (!result && sync_exit && --sync_exit == 0) _exit(33);
    return result;
}
ssize_t __real_pwrite(int fd, const void *data, size_t n, off_t off);
ssize_t __wrap_pwrite(int fd, const void *data, size_t n, off_t off)
{
    if (short_write && --short_write == 0) n -= 6;
    return __real_pwrite(fd, data, n, off);
}
ssize_t __real_pread(int fd, void *data, size_t n, off_t off);
ssize_t __wrap_pread(int fd, void *data, size_t n, off_t off)
{
    ssize_t got = __real_pread(fd, data, n, off);
    if (bad_read && got > 0 && off >= CARD_HEADER_SIZE) ((char *)data)[0] ^= 1;
    return got;
}
int __real_rename(const char *a, const char *b);
int __wrap_rename(const char *a, const char *b)
{
    if (block_rename) return -1;
    if (stop_rename == 1) _exit(33);
    int result = __real_rename(a, b);
    if (!result && stop_rename == 2) _exit(33);
    return result;
}
int __real_fstatvfs(int fd, struct statvfs *space);
int __wrap_fstatvfs(int fd, struct statvfs *space)
{
    int result = __real_fstatvfs(fd, space);
    if (no_space) space->f_bavail = 0;
    return result;
}
void *__real_realloc(void *p, size_t size);
void *__wrap_realloc(void *p, size_t size)
{
    return no_memory ? NULL : __real_realloc(p, size);
}

static CardRecord record(int unit, unsigned tag)
{
    CardRecord r = {.unit = unit};
    uint8_t raw[12];
    assert(snprintf((char *)raw, sizeof(raw), "%010u", tag) == 10);
    raw[10] = 0; raw[11] = 0xff; // neither CRLF nor a NUL-terminated ID
    card_encode(raw, r.id);
    return r;
}
static long file_size(void)
{
    struct stat st;
    assert(!stat("card_data", &st));
    return st.st_size;
}
static void legacy_file(unsigned count)
{
    FILE *f = fopen("card_data", "w+b");
    assert(f && !ftruncate(fileno(f), CARD_LEGACY_BYTES));
    assert(!fseek(f, 10 * 32, SEEK_SET));
    for (unsigned i = 0; i < count; ++i) {
        CardRecord r = record(1 + i / 10, count - i);
        assert(fwrite(r.id, CARD_ID_SIZE, 1, f) == 1);
    }
    assert(!fclose(f));
}
static void change_byte(off_t offset)
{
    int fd = open("card_data", O_RDWR);
    unsigned char ch;
    assert(fd >= 0 && pread(fd, &ch, 1, offset) == 1);
    ch ^= 0x40;
    assert(pwrite(fd, &ch, 1, offset) == 1 && !close(fd));
}
static void unavailable(void)
{
    CardRecord a = record(1, 1);
    long size = file_size();
    card_id_data_init();
    assert(card_count(1) == -1 && !card_registered(a.id));
    assert(card_update(CARD_ENROLL, &a) == CARD_ERROR && size == file_size());
}
static void migrate(void)
{
    CardRecord a = record(1, 1), b = record(1, 2), c = record(256, 3), found;
    legacy_file(2);
    no_space = true; unavailable(); no_space = false;
    no_memory = true; unavailable(); no_memory = false;
    bad_read = true; unavailable(); bad_read = false;
    block_rename = true; unavailable(); block_rename = false;
    sync_fail = 1; unavailable();
    assert(file_size() == CARD_LEGACY_BYTES);
    change_byte(320); unavailable(); change_byte(320);
    assert(!truncate("card_data", CARD_LEGACY_BYTES - 1)); unavailable();
    legacy_file(2); card_id_data_init();
    assert(file_size() == 64 && card_count(1) == 2);
    assert(card_registered(a.id) && card_registered(b.id));
    assert(card_find("0000000001", NULL, &found) == CARD_OK && !strcmp(found.id, a.id));
    assert(card_update(CARD_REMOVE_ONE, &a) == CARD_OK);
    assert(card_update(CARD_ENROLL, &c) == CARD_OK);
    assert(!system("./export card_data out"));
    assert(system("./export card_data out 2>/dev/null") != 0);
    assert(system("./export card_data card_data 2>/dev/null") != 0);
    assert(!rename("out", "card_data") && file_size() == CARD_LEGACY_BYTES);
    card_id_data_init();
    assert(!card_registered(a.id) && card_registered(b.id) && card_registered(c.id));
    assert(card_count(1) == 1 && card_count(256) == 1);
    puts("T25: legacy migration, validation failure, current permissions -> baseline export -> remigration OK");
}
static void boundaries(void)
{
    CardRecord a = record(0, 8);
    assert(card_factory_clear() && file_size() == CARD_HEADER_SIZE);
    assert(card_update(CARD_ENROLL, &a) == CARD_ERROR);
    a.unit = 3100; assert(card_update(CARD_ENROLL, &a) == CARD_ERROR);
    a.unit = 1; no_memory = true; assert(card_update(CARD_ENROLL, &a) == CARD_ERROR); no_memory = false;
    assert(!card_count(1) && file_size() == CARD_HEADER_SIZE);
    int units[] = {1, 255, 256, 1009, 1101, 3099};
    for (unsigned i = 0; i < 6; ++i) {
        a = record(units[i], i + 1);
        assert(card_update(CARD_ENROLL, &a) == CARD_OK);
        assert(card_count(units[i]) == 1);
        a.unit = 99;
        assert(card_update(CARD_REMOVE_ONE, &a) == CARD_NOT_FOUND);
        a.id[26] = 'e';
        assert(!card_registered(a.id) && card_update(CARD_ENROLL, &a) == CARD_DUPLICATE);
    }
    card_id_data_init();
    for (unsigned i = 0; i < 6; ++i) {
        CardRecord match;
        a = record(units[i], i + 1);
        assert(card_find(NULL, a.id, &match) == CARD_OK && match.unit == units[i]);
    }
    assert(card_update(CARD_REMOVE_UNIT, &a) == CARD_OK && !card_count(3099));
    card_id_data_init();
    assert(card_count(1101) == 1 && card_count(1009) == 1 && !card_count(3099));
    puts("T26: unit and ID boundaries, exact identity, cross-unit isolation, deletion and restart OK");
}
static void interrupt_update(int sync, int replace, CardAction action, const CardRecord *r)
{
    pid_t pid = fork(); assert(pid >= 0);
    if (!pid) {
        sync_exit = sync; stop_rename = replace;
        card_update(action, r);
        _exit(1);
    }
    int status;
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 33);
    card_id_data_init();
}
static void faults(void)
{
    CardRecord a = record(1, 1), b = record(1, 2), c = record(2, 3);
    legacy_file(2); card_id_data_init();
    for (int i = 1; i <= 2; ++i) {
        short_write = i; assert(card_update(CARD_ENROLL, &c) == CARD_ERROR);
        card_id_data_init(); assert(card_count(1) == 2 && !card_registered(c.id));
        sync_fail = i; assert(card_update(CARD_REMOVE_ONE, &a) == CARD_ERROR);
        card_id_data_init(); assert(card_registered(a.id) && card_registered(b.id));
    }
    bad_read = true; assert(card_update(CARD_ENROLL, &c) == CARD_ERROR); bad_read = false;
    card_id_data_init(); assert(!card_registered(c.id));
    interrupt_update(1, 0, CARD_ENROLL, &c);
    assert(!card_registered(c.id) && card_count(1) == 2);
    interrupt_update(2, 0, CARD_ENROLL, &c);
    assert(card_registered(c.id) && card_count(1) == 2);
    interrupt_update(1, 0, CARD_REMOVE_UNIT, &a);
    assert(card_count(1) == 2 && card_registered(c.id));
    interrupt_update(2, 0, CARD_REMOVE_UNIT, &a);
    assert(!card_registered(a.id) && !card_registered(b.id) && card_registered(c.id));
    long offsets[] = {0, 36, file_size() - 1};
    for (int i = 0; i < 3; ++i) {
        change_byte(offsets[i]); unavailable();
        assert(system("./export card_data out 2>/dev/null") != 0 && access("out", F_OK));
        change_byte(offsets[i]);
    }
    assert(!truncate("card_data", file_size() - CARD_LOG_SIZE)); unavailable();
    assert(!rename("card_data", "card_data.tmp"));
    assert(card_factory_clear() && access("card_data.tmp", F_OK));
    card_id_data_init(); assert(!card_count(1) && !card_count(2));
    for (int i = 0; i < CARD_LOG_LIMIT; ++i)
        assert(card_update(i % 2 ? CARD_REMOVE_ONE : CARD_ENROLL, &a) == CARD_OK);
    assert(file_size() == CARD_HEADER_SIZE + CARD_LOG_LIMIT * CARD_LOG_SIZE);
    no_space = true; assert(card_update(CARD_ENROLL, &c) == CARD_ERROR); no_space = false;
    interrupt_update(0, 1, CARD_ENROLL, &c);
    assert(!card_registered(a.id) && !card_registered(c.id));
    interrupt_update(0, 2, CARD_ENROLL, &c);
    assert(file_size() == CARD_HEADER_SIZE && card_count(1) == 0 && !card_registered(c.id));
    assert(card_update(CARD_ENROLL, &c) == CARD_OK);
    sync_fail = 2; assert(!card_factory_clear() && card_count(2) < 0 && !card_registered(c.id));
    card_id_data_init(); assert(!card_registered(c.id) && !card_count(2));
    puts("T27: short writes, space, memory, fsync, interrupted commits/compaction, corruption, reset OK");
}
static void live_compaction(void)
{
    legacy_file(1000); card_id_data_init();
    CardRecord removed = record(1, 1000), keep = record(1, 999), extra = record(1101, 1001);
    assert(card_update(CARD_REMOVE_ONE, &removed) == CARD_OK);
    assert(card_update(CARD_REMOVE_UNIT, &(CardRecord){.unit = 2}) == CARD_OK);
    for (int i = 0; i < 2 * CARD_LOG_LIMIT; ++i) {
        assert(card_update(i % 2 ? CARD_REMOVE_ONE : CARD_ENROLL, &extra) == CARD_OK);
        if (i == CARD_LOG_LIMIT - 2 || i == 2 * CARD_LOG_LIMIT - 2) {
            assert(file_size() == CARD_HEADER_SIZE + 989 * 16 + CARD_LOG_SIZE);
            card_id_data_init();
            assert(card_registered(extra.id) && !card_registered(removed.id));
        }
    }
    card_id_data_init();
    assert(card_count(1) == 9 && !card_count(2) && card_count(3) == 10);
    assert(card_registered(keep.id) && !card_registered(removed.id) && !card_registered(extra.id));
    puts("T27: two non-empty compactions with single and unit revocations OK");
}
static void capacity(unsigned count)
{
    legacy_file(count);
    clock_t start = clock();
    card_id_data_init();
    assert(file_size() == CARD_HEADER_SIZE + (long)sizeof(CardEntry) * count);
    clock_t loaded = clock();
    for (unsigned i = 0; i < count; ++i) {
        CardRecord r = record(1 + i / 10, count - i), found;
        assert(card_find(NULL, r.id, &found) == CARD_OK && found.unit == r.unit && !strcmp(r.id, found.id));
    }
    clock_t done = clock();
    printf("T28: %u cards, %ld B snapshot, host CPU: migration %.2f ms, verify all IDs %.2f ms\n",
        count, file_size(), 1e3*(loaded-start)/CLOCKS_PER_SEC, 1e3*(done-loaded)/CLOCKS_PER_SEC);
    CardRecord a = record(1, count + 1), b = record(1, count);
    assert(card_update(CARD_ENROLL, &a) == CARD_FULL);
    assert(card_update(CARD_REMOVE_ONE, &b) == CARD_OK && card_update(CARD_ENROLL, &a) == CARD_OK);
    card_id_data_init();
    assert(card_count(1) == 10 && card_registered(a.id) && !card_registered(b.id));
    if (count == CARD_MAX) {
        assert(card_count(3099) == 10 && !system("./export card_data out"));
        assert(!rename("out", "card_data"));
        card_id_data_init(); assert(card_count(3099) == 10 && card_registered(a.id) && !card_registered(b.id));
    }
}
int main(void)
{
    migrate(); boundaries(); faults(); live_compaction(); capacity(1000); capacity(10000); capacity(30990);
    assert(card_factory_clear());
    puts("PASS: T25-T28 synthetic card storage and offline conversion");
    return 0;
}
