#include "user_data.h"
#include "iniparser.h"
#include "room_index.h"
#include "settings_file.h"
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define UNLOCK_STATE "configure:unlock_password_set"
#define USER_CONF_TEMP USER_CONF_FILE_PATH ".tmp"
#define USER_DATA_TEMP USER_DATA_PATH ".tmp"

static const int default_int_data[UNLOCK_PASSWORD] = {0, 2, 0, 0, 249};
static const char *const keys[CONFIGURE_MAX] = {
    "configure:index0", "configure:index1", "configure:index2", "configure:index3",
    "configure:index4", "configure:index_s0", "configure:index_s1"
};
static const char default_string_data[2][32] = {
    // 新设备的开锁密码尚未设置，设置密码保留原出厂口令。
    {""},
    {"1 2 3 4 5 6"},
};

static int int_data[UNLOCK_PASSWORD] = {0, 2, 0, 0, 249};
static char password_string_data[2][32];
static int unlock_password_configured;
// INI 的旧计数只在加载对应旧索引时使用。改语言或 Guard 重读 INI 不能覆盖实际计数。
static int index_count = -1;
static bool index_needs_sync;

STR_UserData UserData = {{-1}, {-1}};

static bool normal_write_allowed(void)
{
    struct stat st;
    return lstat(RESET_MARKER, &st) != 0 && errno == ENOENT;
}

bool user_data_init(void)
{
    pthread_mutex_lock(&settings_lock);
    index_count = -1;
    index_needs_sync = false;
    struct stat st;
    if (stat(USER_DATA_PATH, &st) != 0 && errno == ENOENT)
    {
        memset(&UserData, 0, sizeof(UserData));
        UserData.home_id[0] = UserData.unit_number[0] = -1;
        index_count = 0;
    }
    else
    {
        // 文件约 80 KiB，不使用线程栈；短读不能污染现有缓存或触发覆盖。
        STR_UserData *next = malloc(sizeof(*next));
        if (next && settings_read(USER_DATA_PATH, next, sizeof(*next)))
        {
            index_count = room_index_count(next, int_data[SET_HOME_ID_INDEX]);
            if (index_count >= 0)
                UserData = *next;
        }
        free(next);
    }
    bool ok = index_count >= 0;
    if (!ok)
        fprintf(stderr, "[settings] cannot read full user_data; index writes disabled\n");
    pthread_mutex_unlock(&settings_lock);
    return ok;
}

// 同样的四路已持久化时不重复写 Flash；上次目录同步未确认则重试。
bool user_data_check_sync(void)
{
    pthread_mutex_lock(&settings_lock);
    bool ok = index_count >= 0 && normal_write_allowed();
    if (ok && index_needs_sync)
    {
        ok = settings_matches(USER_DATA_PATH, &UserData, sizeof(UserData)) && settings_sync_dir();
        index_needs_sync = !ok;
    }
    pthread_mutex_unlock(&settings_lock);
    return ok;
}

bool user_data_save(const STR_UserData *next)
{
    pthread_mutex_lock(&settings_lock);
    FileResult result = FILE_UNCHANGED;
    int count = next ? room_index_count(next, -1) : -1;
    if (index_count >= 0 && count >= 0 && normal_write_allowed() &&
        settings_stage(USER_DATA_TEMP, next, sizeof(*next)))
        result = settings_publish(USER_DATA_TEMP, USER_DATA_PATH);
    if (result == FILE_UNCHANGED)
        unlink(USER_DATA_TEMP);
    else if (result == FILE_COMMITTED || settings_matches(USER_DATA_PATH, next, sizeof(*next)))
    {
        UserData = *next;
        index_count = count;
        index_needs_sync = result == FILE_UNSYNCED;
    }
    else
        index_count = -1;
    pthread_mutex_unlock(&settings_lock);
    return result == FILE_COMMITTED;
}

int get_int_conf(enum sys_conf index)
{
    if ((unsigned)index >= UNLOCK_PASSWORD)
        return -1;
    if (index == SET_HOME_ID_INDEX)
        return index_count;
    return int_data[index];
}

char *get_string_conf(enum sys_conf index)
{
    if (index < UNLOCK_PASSWORD || index >= CONFIGURE_MAX)
        return NULL;
    return password_string_data[index - UNLOCK_PASSWORD];
}

int unlock_password_is_set(void)
{
    return unlock_password_configured;
}

// 已有配置可省略字段，-1 仍按旧版解释为默认值。模板不能是空段或无效参数。
static bool config_valid(dictionary *dict, bool is_template)
{
    if (!iniparser_find_entry(dict, "configure"))
        return false;
    bool present = false;
    for (int i = 0; i <= CONFIGURE_MAX; ++i)
    {
        const char *key = i == CONFIGURE_MAX ? UNLOCK_STATE : keys[i];
        const char *s = iniparser_getstring(dict, key, NULL);
        if (!s)
            continue;
        present = true;
        if (i == UNLOCK_PASSWORD || i == SET_PASSWORD)
        {
            if (strlen(s) >= sizeof(password_string_data[0]))
                return false;
            continue;
        }
        char *end;
        errno = 0;
        long n = strtol(s, &end, 0);
        if (errno || end == s || *end || n < (is_template ? 0 : -1) || n > INT_MAX)
            return false;
        if ((i == LANGUAGE || i == CONFIGURE_MAX) && n > 1)
            return false;
        if ((i == SET_HOME_ID_INDEX || i == UNIT_NUMBER_INDEX) && n > 10000)
            return false;
        if (i == ADMIN_CALL_NUMBER && (is_template ? n < 1 || n >= UNIT_NUMBER_LIMIT : n > 9999))
            return false;
    }
    return present || !is_template;
}

static dictionary *config_load(const char *path)
{
    dictionary *dict = iniparser_load(path);
    if (dict && !config_valid(dict, !strcmp(path, FACTORY_CONF_FILE_PATH)))
    {
        iniparser_freedict(dict);
        return NULL;
    }
    return dict;
}

// 只有不存在模板时才用内置默认值。损坏、权限不足或读错不能当作“无模板”。
static dictionary *config_defaults(void)
{
    struct stat st;
    if (!stat(FACTORY_CONF_FILE_PATH, &st))
        return S_ISREG(st.st_mode) ? config_load(FACTORY_CONF_FILE_PATH) : NULL;
    if (errno != ENOENT)
        return NULL;
    dictionary *dict = dictionary_new(0);
    if (dict && iniparser_set(dict, "configure", NULL) != 0)
    {
        iniparser_freedict(dict);
        return NULL;
    }
    return dict;
}

static bool config_set_string(dictionary *dict, enum sys_conf index, const char *value)
{
    if (index != UNLOCK_PASSWORD)
        return iniparser_set(dict, keys[index], value) == 0;
    if (!*value)
        iniparser_unset(dict, keys[index]);
    else if (iniparser_set(dict, keys[index], value))
        return false;
    return iniparser_set(dict, UNLOCK_STATE, *value ? "1" : "0") == 0;
}

// 兼容旧版没有 unlock_password_set 的配置。新密码和标志同一次提交。
static void config_apply(dictionary *dict)
{
    for (int i = 0; i < UNLOCK_PASSWORD; ++i)
    {
        int value = iniparser_getint(dict, keys[i], -1);
        int_data[i] = value >= 0 ? value : default_int_data[i];
    }
    for (int i = 0; i < CONFIGURE_MAX - UNLOCK_PASSWORD; ++i)
    {
        const char *s = iniparser_getstring(dict, keys[UNLOCK_PASSWORD + i], NULL);
        snprintf(password_string_data[i], sizeof(password_string_data[i]), "%s", s ? s : default_string_data[i]);
    }
    int state = iniparser_getint(dict, UNLOCK_STATE, -1);
    char *value = password_string_data[0];
    unlock_password_configured = *value && (state < 0 ? strcmp(value, default_string_data[1]) != 0 : state != 0);
    if (!unlock_password_configured)
        *value = '\0';
}

static bool config_stage(const char *path, dictionary *dict)
{
    FILE *fp = settings_create(path);
    if (!fp)
        return false;
    iniparser_dump_ini(dict, fp);
    if (!settings_finish(fp))
        return false;
    // dump_ini 不返回结果。重新解析，逐项核对包含未改动的字段及未设置标志。
    dictionary *check = config_load(path);
    if (!check)
        return false;
    bool ok = true;
    for (int i = 0; i <= CONFIGURE_MAX && ok; ++i)
    {
        const char *key = i == CONFIGURE_MAX ? UNLOCK_STATE : keys[i];
        const char *a = iniparser_getstring(dict, key, NULL);
        const char *b = iniparser_getstring(check, key, NULL);
        ok = a && b ? !strcmp(a, b) : a == b;
    }
    iniparser_freedict(check);
    return ok;
}

static bool config_commit(dictionary *dict)
{
    FileResult result = FILE_UNCHANGED;
    if (config_stage(USER_CONF_TEMP, dict))
        result = settings_publish(USER_CONF_TEMP, USER_CONF_FILE_PATH);
    if (result == FILE_COMMITTED)
        config_apply(dict);
    else if (result == FILE_UNSYNCED)
    {
        dictionary *actual = config_load(USER_CONF_FILE_PATH);
        if (actual)
        {
            config_apply(actual);
            iniparser_freedict(actual);
        }
    }
    else
        unlink(USER_CONF_TEMP);
    return result == FILE_COMMITTED;
}

static bool config_update(enum sys_conf index, const char *value)
{
    bool ok = false;
    pthread_mutex_lock(&settings_lock);
    dictionary *dict = normal_write_allowed() ? config_load(USER_CONF_FILE_PATH) : NULL;
    if (dict)
    {
        if (index == CONFIGURE_MAX)
            ok = config_set_string(dict, UNLOCK_PASSWORD, "") &&
                 config_set_string(dict, SET_PASSWORD, default_string_data[1]);
        else if (index >= UNLOCK_PASSWORD)
            ok = config_set_string(dict, index, value);
        else
            ok = iniparser_set(dict, keys[index], value) == 0;
        ok = ok && config_commit(dict);
        iniparser_freedict(dict);
    }
    pthread_mutex_unlock(&settings_lock);
    if (!ok)
        fprintf(stderr, "[settings] save failed (field %d)\n", index);
    return ok;
}

int set_int_conf(enum sys_conf index, int value)
{
    if ((unsigned)index >= UNLOCK_PASSWORD || value < 0 ||
        (index == ADMIN_CALL_NUMBER && (value == 0 || value >= UNIT_NUMBER_LIMIT)))
        return -1;
    char number[16];
    snprintf(number, sizeof(number), "%d", value);
    return config_update(index, number) ? 0 : -1;
}

int set_string_conf(enum sys_conf index, char *value)
{
    if (index < UNLOCK_PASSWORD || index >= CONFIGURE_MAX || !value ||
        strlen(value) >= sizeof(password_string_data[0]))
        return -1;
    return config_update(index, value) ? 0 : -1;
}

bool user_reset_passwords(void)
{
    return config_update(CONFIGURE_MAX, NULL);
}

ConfigStatus user_configure_init(void)
{
    pthread_mutex_lock(&settings_lock);
    bool missing = access(USER_CONF_FILE_PATH, F_OK) != 0 && errno == ENOENT;
    dictionary *dict = missing ? config_defaults() : config_load(USER_CONF_FILE_PATH);
    ConfigStatus status = CONFIG_UNAVAILABLE;
    if (dict)
    {
        config_apply(dict);
        int state = iniparser_getint(dict, UNLOCK_STATE, -1);
        status = CONFIG_READY;
        if (missing || state < 0 || (state != 0 && !unlock_password_configured))
        {
            if (!normal_write_allowed() || !config_set_string(dict, UNLOCK_PASSWORD, password_string_data[0]) ||
                !config_commit(dict))
                status = missing ? CONFIG_UNAVAILABLE : CONFIG_MIGRATION_PENDING;
        }
        iniparser_freedict(dict);
    }
    if (status != CONFIG_READY)
        fprintf(stderr, "[settings] configuration not loaded or initialized\n");
    pthread_mutex_unlock(&settings_lock);
    return status;
}

bool settings_prepare_defaults(void)
{
    dictionary *dict = config_defaults();
    if (!dict)
        return false;
    bool ok = !iniparser_set(dict, keys[SET_HOME_ID_INDEX], "0") &&
              !iniparser_set(dict, keys[UNIT_NUMBER_INDEX], "0") &&
              config_set_string(dict, UNLOCK_PASSWORD, "") &&
              config_set_string(dict, SET_PASSWORD, default_string_data[1]) &&
              config_stage(RESET_CONFIG, dict);
    iniparser_freedict(dict);
    return ok;
}

bool settings_check_defaults(const char *path)
{
    dictionary *dict = config_load(path);
    if (!dict)
        return false;
    const char *value = iniparser_getstring(dict, keys[SET_PASSWORD], NULL);
    bool ok = iniparser_getint(dict, keys[SET_HOME_ID_INDEX], -1) == 0 &&
              iniparser_getint(dict, keys[UNIT_NUMBER_INDEX], -1) == 0 &&
              iniparser_getint(dict, UNLOCK_STATE, -1) == 0 &&
              !iniparser_find_entry(dict, keys[UNLOCK_PASSWORD]) &&
              value && !strcmp(value, default_string_data[1]);
    iniparser_freedict(dict);
    return ok;
}
