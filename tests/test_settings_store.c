// All files live in a new per-test directory. Never call system(), reboot or touch a device.
#include "layout_base.h"
#include "factory_reset.h"
#include "card_file.h"
#include "room_index.h"
#include "iniparser.h"
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

enum fault {
    NONE_INJECTED, LOAD, UPDATE, OPEN_TEMP, DUMP, FLUSH, FILE_SYNC, CLOSE_TEMP,
    LOAD_BACK, RENAME, DIR_SYNC, SHORT_WRITE, SHORT_READ, NO_SPACE, CLEAR, SYNC_AFTER_CARD, PARTIAL_RENAME
};
static enum fault fault;
static const char *rename_target;
static int clears;
static bool inject(enum fault expected)
{
    if (fault != expected) return false;
    fault = NONE_INJECTED;
    errno = EIO;
    return true;
}
static bool suffix(const char *path, const char *tail)
{
    size_t n = strlen(path), m = strlen(tail);
    return n >= m && !strcmp(path + n - m,tail);
}
static bool temp(FILE *fp)
{
    char link[64], name[512];
    snprintf(link, sizeof(link), "/proc/self/fd/%d", fileno(fp));
    ssize_t n = readlink(link, name, sizeof(name) - 1);
    assert(n >= 0);
    name[n] = 0;
    return suffix(name, ".tmp") || suffix(name, ".reset");
}

dictionary *__real_iniparser_load(const char *);
dictionary *__wrap_iniparser_load(const char *path)
{
    if (inject(LOAD) || (suffix(path, ".tmp") && inject(LOAD_BACK))) return NULL;
    return __real_iniparser_load(path);
}
int __real_iniparser_set(dictionary *, const char *, const char *);
int __wrap_iniparser_set(dictionary *d, const char *key, const char *s)
{
    return inject(UPDATE) ? -1 : __real_iniparser_set(d, key, s);
}
void __real_iniparser_dump_ini(dictionary *, FILE *);
void __wrap_iniparser_dump_ini(dictionary *d, FILE *fp)
{
    if (inject(DUMP)) fputs("[configure]\n", fp);
    else __real_iniparser_dump_ini(d, fp);
}
FILE *__real_fopen(const char *, const char *);
FILE *__wrap_fopen(const char *path, const char *mode)
{
    assert(path[0] != '/');
    return __real_fopen(path, mode);
}
FILE *__real_settings_create(const char *);
FILE *__wrap_settings_create(const char *path)
{
    assert(path[0] != '/');
    if (suffix(path, ".tmp") && inject(OPEN_TEMP)) return NULL;
    return __real_settings_create(path);
}
int __real_fflush(FILE *);
int __wrap_fflush(FILE *fp)
{
    return fp && temp(fp) && inject(FLUSH) ? EOF : __real_fflush(fp);
}
int __real_fclose(FILE *);
int __wrap_fclose(FILE *fp)
{
    bool fail = temp(fp) && inject(CLOSE_TEMP);
    int rc = __real_fclose(fp);
    return fail ? EOF : rc;
}
int __real_fsync(int);
int __wrap_fsync(int fd)
{
    struct stat st;
    assert(!fstat(fd, &st));
    if (S_ISDIR(st.st_mode)) {
        if (inject(DIR_SYNC) || (clears && inject(SYNC_AFTER_CARD))) return -1;
    } else if (inject(FILE_SYNC)) return -1;
    return __real_fsync(fd);
}
int __real_rename(const char *, const char *);
int __wrap_rename(const char *from, const char *to)
{
    assert(from[0] != '/' && to[0] != '/');
    if ((!rename_target || suffix(to,rename_target)) && inject(RENAME)) return -1;
    if ((!rename_target || suffix(to,rename_target)) && inject(PARTIAL_RENAME)) {
        assert(!__real_rename(from,to) && !link(to,from));
        errno = ENOSPC; // JFFS2: target linked, removing the temporary name failed.
        return -1;
    }
    return __real_rename(from, to);
}
size_t __real_fwrite(const void *, size_t, size_t, FILE *);
size_t __wrap_fwrite(const void *buf, size_t size, size_t n, FILE *fp)
{
    if (inject(SHORT_WRITE)) return __real_fwrite(buf,size,n/2,fp);
    return __real_fwrite(buf,size,n,fp);
}
size_t __real_fread(void *, size_t, size_t, FILE *);
size_t __wrap_fread(void *buf, size_t size, size_t n, FILE *fp)
{
    if (inject(SHORT_READ)) return __real_fread(buf,size,n/2,fp);
    return __real_fread(buf,size,n,fp);
}
int __real_statvfs(const char *, struct statvfs *);
int __wrap_statvfs(const char *path, struct statvfs *st)
{
    int rc = __real_statvfs(path, st);
    if (inject(NO_SPACE)) st->f_bavail = 0;
    return rc;
}

bool __real_card_factory_clear(void);
bool __wrap_card_factory_clear(void)
{
    ++clears;
    return !inject(CLEAR) && __real_card_factory_clear();
}

static void put(const char *path, const char *s)
{
    FILE *fp = fopen(path,"wb");
    assert(fp && fputs(s,fp) >= 0 && !fclose(fp));
}
static void init(void)
{
    assert(user_configure_init() == CONFIG_READY);
    assert(user_data_init());
    card_id_data_init();
}
static void seed(void)
{
    init();
    assert(!set_int_conf(ADMIN_CALL_NUMBER,102));
    assert(!set_int_conf(LANGUAGE,language_persian));
    assert(room_index_update(1,(unsigned[]){99,2,3,4}));
    CardRecord record = {.unit = 12};
    uint8_t synthetic[CARD_RAW_SIZE] = {0};
    memset(synthetic, '7', CARD_TAG_DIGITS);
    card_encode(synthetic, record.id);
    assert(card_update(CARD_ENROLL,&record) == CARD_OK);
}
static void previous(void)
{
    assert(get_int_conf(ADMIN_CALL_NUMBER) == 102 && get_int_conf(LANGUAGE) == language_persian);
    assert(get_int_conf(SET_HOME_ID_INDEX) == 4 && room_index_contains(99));
}
static void defaults(int guard)
{
    init();
    assert(get_int_conf(ADMIN_CALL_NUMBER) == guard);
    assert(get_int_conf(LANGUAGE) == language_english && !get_int_conf(SET_HOME_ID_INDEX));
    assert(!room_index_contains(99) && card_count(12) == 0 && !unlock_password_is_set());
    assert(access(".factory.pending",F_OK) != 0);
}

static void test_store(void)
{
    seed();
    for (int i = LOAD; i <= RENAME; ++i) {
        fault = i;
        assert(set_int_conf(ADMIN_CALL_NUMBER,222) != 0 && !fault);
        previous(); init(); previous();
    }
    // Failure after rename is reported; the visible file is reloaded instead of trusting stale RAM.
    fault = DIR_SYNC;
    assert(set_int_conf(ADMIN_CALL_NUMBER,222) != 0 && !fault);
    assert(get_int_conf(ADMIN_CALL_NUMBER) == 222);
    init();
    assert(get_int_conf(ADMIN_CALL_NUMBER) == 222);
    assert(!set_int_conf(ADMIN_CALL_NUMBER,102));
    fault = PARTIAL_RENAME;
    assert(set_int_conf(ADMIN_CALL_NUMBER,109) != 0 && !fault);
    assert(get_int_conf(ADMIN_CALL_NUMBER) == 109 && !access("data.ini.tmp",F_OK));
    fault = DUMP;
    assert(set_int_conf(ADMIN_CALL_NUMBER,212) != 0 && !fault);
    init();
    assert(get_int_conf(ADMIN_CALL_NUMBER) == 109);
    assert(!set_int_conf(ADMIN_CALL_NUMBER,102));
    char sample[] = "4 4 4 4 4 4";
    fault = CLOSE_TEMP;
    assert(set_string_conf(UNLOCK_PASSWORD,sample) != 0 && !unlock_password_is_set());
    assert(!set_string_conf(UNLOCK_PASSWORD,sample) && unlock_password_is_set());
    init();
    assert(!strcmp(get_string_conf(UNLOCK_PASSWORD),sample));
    fault = UPDATE;
    assert(set_string_conf(UNLOCK_PASSWORD,"") != 0 && unlock_password_is_set());
    assert(!set_string_conf(UNLOCK_PASSWORD,""));
    init(); assert(!unlock_password_is_set());
    for (int i = SHORT_WRITE; i <= SHORT_READ; ++i) {
        fault = i;
        assert(!room_index_update(1,(unsigned[]){93,2,3,4}) && !fault);
        previous(); init(); previous();
    }
    fault = DIR_SYNC;
    assert(!room_index_update(2,(unsigned[]){99,6,7,8}) && !fault);
    fault = DIR_SYNC;
    assert(!room_index_update(2,(unsigned[]){99,6,7,8}) && !fault);
    assert(room_index_update(2,(unsigned[]){99,6,7,8}));
    init();
    assert(room_index_update(1,(unsigned[]){98,2,3,4}));
    init();
    assert(room_index_contains(99) && room_index_contains(98) && get_int_conf(SET_HOME_ID_INDEX) == 8);
    assert(room_index_update(2,(unsigned[]){5,6,7,8}));
    init();
    assert(!room_index_contains(99) && room_index_contains(98));
    STR_UserData saved = UserData;
    assert(truncate("user_data",17) == 0);
    assert(!user_data_init() && !memcmp(&UserData,&saved,sizeof(saved)));
    assert(!room_index_update(3,(unsigned[]){9,10,11,12}));
    puts("PASS: verified INI, string and room snapshots survive reload; short reads/writes and IO errors rejected");
}

static void test_migration(void)
{
    fault = RENAME;
    assert(user_configure_init() == CONFIG_UNAVAILABLE && !fault);
    put("data.ini", "[configure]\nindex0=1\nindex4=102\nindex_s0=4 4 4 4 4 4\n");
    fault = RENAME;
    assert(user_configure_init() == CONFIG_MIGRATION_PENDING && !fault);
    assert(get_int_conf(LANGUAGE) == language_persian && get_int_conf(ADMIN_CALL_NUMBER) == 102);
    assert(unlock_password_is_set() && user_configure_init() == CONFIG_READY);
    assert(set_int_conf(LANGUAGE,2) && set_int_conf(ADMIN_CALL_NUMBER,3100));
    assert(user_configure_init() == CONFIG_READY && get_int_conf(LANGUAGE) == language_persian);
    fault = RENAME;
    assert(!user_reset_passwords() && unlock_password_is_set());
    assert(user_reset_passwords() && !unlock_password_is_set());
    // Old INI count without a user_data file must not reappear after unrelated saves.
    put("data.ini","[configure]\nindex2=9999\nunlock_password_set=0\n");
    init();
    assert(get_int_conf(SET_HOME_ID_INDEX) == 0);
    assert(!set_int_conf(LANGUAGE,language_persian));
    assert(get_int_conf(SET_HOME_ID_INDEX) == 0);
    assert(room_index_update(1,(unsigned[]){1,2,3,4}));
    init();
    assert(get_int_conf(SET_HOME_ID_INDEX) == 4 && room_index_contains(4));
    put("data.ini","[configure]\nindex0=2\n");
    assert(user_configure_init() == CONFIG_UNAVAILABLE);
    puts("PASS: first boot, old configuration, failed migration, reset and invalid language");
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const char *op = argv[1];
    if (!strcmp(op,"store")) { test_store(); return 0; }
    if (!strcmp(op,"migrate")) { test_migration(); return 0; }
    if (!strcmp(op,"changed")) {
        FILE *f = fopen("data.ini.reset","r+b");
        assert(f);
        char buf[1024] = {0};
        assert(fread(buf,1,sizeof(buf)-1,f) > 0);
        char *str = strstr(buf, "index2");
        assert(str && (str = strchr(str,'0')));
        assert(!fseek(f, str-buf, SEEK_SET) && fputc('1',f) != EOF && !fclose(f));
        assert(!factory_reset_resume() && !clears);
        return 0;
    }
    if (!strcmp(op,"resume") || !strcmp(op,"resume-old") || !strcmp(op,"damaged")) {
        if (!strcmp(op,"damaged")) {
            put("data.ini.reset","bad");
            assert(!factory_reset_resume() && !clears);
            puts("PASS: damaged staged file blocks recovery without clearing cards again");
            return 0;
        }
        assert(factory_reset_resume() && !clears);
        if (!strcmp(op,"resume-old")) { init(); previous(); assert(card_count(12) == 1); }
        else defaults(249);
        assert(factory_reset_resume() && !clears); // no repeated reset on a second boot
        return 0;
    }
    seed();
    if (!strcmp(op,"template")) put("factory.ini","[configure]\nindex4=222\nindex2=8\n");
    if (!strcmp(op,"bad")) put("factory.ini","[invalid]\nindex4=222\n");
    if (!strcmp(op,"empty-template")) put("factory.ini","[configure]\n");
    if (!strcmp(op,"bad-template")) put("factory.ini","[configure]\nindex4=01xx\n");
    if (!strcmp(op,"no-space")) fault = NO_SPACE;
    if (!strcmp(op,"prepare-fail")) fault = SHORT_WRITE;
    if (!strcmp(op,"marker-link")) {
        fault = PARTIAL_RENAME;
        rename_target = ".factory.pending";
        assert(factory_reset_step(FACTORY_PREPARE) == FACTORY_BLOCKED && !fault && !clears);
        return 0;
    }
    FactoryStage stage = factory_reset_step(FACTORY_PREPARE);
    if (!strcmp(op,"no-space") || !strcmp(op,"bad") || !strcmp(op,"bad-template") ||
        !strcmp(op,"empty-template") || !strcmp(op,"prepare-fail")) {
        assert(stage == FACTORY_FAILED && !clears && !fault);
        init(); previous(); assert(card_count(12) == 1);
        return 0;
    }
    assert(stage == FACTORY_CLEAR);
    if (!strcmp(op,"prepared")) return 0;
    if (!strcmp(op,"invalid-commit")) {
        assert(factory_reset_step(FACTORY_COMMIT) == FACTORY_BLOCKED && !clears);
        assert(factory_reset_resume() && !clears); // Only boot can cancel an unstarted reset.
        return 0;
    }
    if (!strcmp(op,"clear-fail")) fault = CLEAR;
    if (!strcmp(op,"ambiguous")) fault = SYNC_AFTER_CARD;
    stage = factory_reset_step(stage);
    assert(clears == 1 && !fault);
    if (!strcmp(op,"clear-fail")) {
        assert(stage == FACTORY_FAILED);
        init(); previous(); assert(card_count(12) == 1 && factory_reset_resume() && clears == 1);
        return 0;
    }
    if (!strcmp(op,"ambiguous")) {
        assert(stage == FACTORY_BLOCKED);
        previous();
        return 0;
    }
    assert(stage == FACTORY_COMMIT && card_count(12) == 0);
    if (!strcmp(op,"cleared")) return 0;
    if (!strcmp(op,"index") || !strcmp(op,"ini")) {
        fault = RENAME;
        rename_target = !strcmp(op,"index") ? "user_data" : "data.ini";
    }
    if (!strcmp(op,"index-link")) {
        fault = PARTIAL_RENAME;
        rename_target = "user_data";
    }
    if (!strcmp(op,"sync")) fault = DIR_SYNC;
    stage = factory_reset_step(stage);
    if (!strcmp(op,"template") || !strcmp(op,"normal")) {
        assert(stage == FACTORY_DONE);
        defaults(!strcmp(op,"template") ? 222 : 249);
    } else {
        assert(!fault && stage == FACTORY_BLOCKED && clears == 1);
    }
    return 0;
}
