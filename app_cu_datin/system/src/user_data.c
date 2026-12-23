#include "user_data.h"
#include "iniparser.h"
#include "layout_base.h"
#include "user_data.h"
#include "string.h"

#define USER_CONF_FILE_PATH "/app/data/data.ini"       // 用户配置文件路径（INI格式）
#define FACTORY_CONF_FILE_PATH "/app/data/factory.ini" // 出厂默认配置文件路径
#define DATA_PATH "/app/data"                          // 数据存储根目录
#define USER_DATA_PATH DATA_PATH "/user_data"          // 用户核心数据文件路径（存储单元号等）

static dictionary *data_ptr = NULL; // iniparser字典指针，用于解析INI配置文件

static int default_int_data[CONFIGURE_MAX] = {0, 2, 0, 0, 249}; // 默认整型配置数据（索引对应sys_conf枚举）
static int int_data[CONFIGURE_MAX] = {0, 2, 0, 0, 249};         // 当前生效的整型配置数据（如单元号、参数等）

static char password_string_data[2][32] = {{0}, {0}};              // 字符串配置数据（主要存储解锁密码等）
static char default_string_data[2][32] = {
    // 新设备的开锁密码尚未设置，设置密码保留原出厂口令。
    {""},
    {"1 2 3 4 5 6"},
};
static int unlock_password_configured = 0;

STR_UserData UserData = {
    // 用户数据结构体实例（存储单元号等核心用户数据）
    {-1},
    {-1},
};

/*********************************************************************************************************
 * 函 数 名 : user_data_init
 * 功能说明 : 初始化用户核心数据（从文件加载UserData结构体）
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 从USER_DATA_PATH读取数据，读取失败打印错误日志，不影响后续流程
 *********************************************************************************************************/
void user_data_init(void)
{
    FILE *fp = fopen(USER_DATA_PATH, "rb");
    if (fp == NULL)
    {
        LOG_RED("init open %s fail\n\r", USER_DATA_PATH);
        return;
    }
    if (!fread(&UserData, 1, sizeof(STR_UserData), fp))
    {
        LOG_RED("fread %s fail\n\r", USER_DATA_PATH);
        return;
    }
    fclose(fp);
}

/*********************************************************************************************************
 * 函 数 名 : user_data_save
 * 功能说明 : 保存用户核心数据到文件（UserData结构体持久化）
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 写入USER_DATA_PATH文件，失败打印错误日志，确保数据持久化
 *********************************************************************************************************/
void user_data_save(void)
{
    LOG_WHITE(" user_data_save start\n");
    FILE *fp = fopen(USER_DATA_PATH, "wb");
    if (fp == NULL)
    {
        LOG_RED("save open %s fail\n\r", USER_DATA_PATH);
        return;
    }
    if (!fwrite(&UserData, sizeof(STR_UserData), 1, fp))
    {
        LOG_RED("write %s fail\n\r", USER_DATA_PATH);
        return;
    }
    fclose(fp);
}

/*********************************************************************************************************
 * 函 数 名 : get_int_conf
 * 功能说明 : 获取指定索引的整型配置项
 * 形    参 : index - 配置项索引（sys_conf枚举）
 * 返 回 值 : int - 成功返回配置值，索引不合法返回-1
 * 备    注 : 校验索引是否为整型配置范围（< UNLOCK_PASSWORD），非法则打印错误日志
 *********************************************************************************************************/
int get_int_conf(enum sys_conf index)
{
    if (index >= UNLOCK_PASSWORD)
    {
        LOG_WHITE("error configure index:%d not int.\n\r", index);
        return -1;
    }
    return int_data[index];
}

/*********************************************************************************************************
 * 函 数 名 : set_int_conf
 * 功能说明 : 设置指定索引的整型配置项（内存+INI文件双更新）
 * 形    参 : index - 配置项索引（sys_conf枚举）；value - 配置值
 * 返 回 值 : int - 成功返回0，索引/值非法返回-1
 * 备    注 : 1. 校验索引（< UNLOCK_PASSWORD）和值（>= -1）；
 *           2. 更新内存int_data数组；
 *           3. 加载INI文件，更新对应配置项并写入文件；
 *           4. 释放iniparser字典资源
 *********************************************************************************************************/
int set_int_conf(enum sys_conf index, int value)
{
    if ((index >= UNLOCK_PASSWORD) || (value < -1))
    {
        LOG_RED("error configure index:%d is invalid.\n\r", index);
        return -1;
    }

    int_data[index] = value;
    char tmp_buff[10];
    sprintf(tmp_buff, "%d", int_data[index]);

    char index_key[24];
    sprintf(index_key, "configure:index%d", index);
    data_ptr = iniparser_load(USER_CONF_FILE_PATH);
    if (data_ptr != NULL && iniparser_set(data_ptr, index_key, tmp_buff) == 0)
    {
        FILE *fp = fopen(USER_CONF_FILE_PATH, "w");
        iniparser_dump_ini(data_ptr, fp);
        fclose(fp);
    }
    if (data_ptr != NULL)
        iniparser_freedict(data_ptr);
    data_ptr = NULL;
    return 0;
}

/*********************************************************************************************************
 * 函 数 名 : get_string_conf
 * 功能说明 : 获取指定索引的字符串配置项（密码类）
 * 形    参 : index - 配置项索引（sys_conf枚举）
 * 返 回 值 : char* - 成功返回配置字符串，索引不合法返回NULL
 * 备    注 : 校验索引是否为字符串配置范围（>= UNLOCK_PASSWORD），非法则打印错误日志
 *********************************************************************************************************/
char *get_string_conf(enum sys_conf index)
{
    if (index < UNLOCK_PASSWORD)
    {
        LOG_RED("error configure index:%d not string.\n\r", index);
        return NULL;
    }
    return password_string_data[index - UNLOCK_PASSWORD];
}

int unlock_password_is_set(void)
{
    return unlock_password_configured;
}

/*********************************************************************************************************
 * 函 数 名 : set_string_conf
 * 功能说明 : 设置指定索引的字符串配置项（内存+INI文件双更新）
 * 形    参 : index - 配置项索引（sys_conf枚举）；value - 配置字符串
 * 返 回 值 : int - 成功返回0，索引/值非法返回-1
 * 备    注 : 1. 校验索引（>= UNLOCK_PASSWORD）和值（非NULL）；
 *           2. 更新内存password_string_data数组；
 *           3. 加载INI文件，更新对应配置项并写入文件；
 *           4. 释放iniparser字典资源
 *********************************************************************************************************/
int set_string_conf(enum sys_conf index, char *value)
{
    if ((index < UNLOCK_PASSWORD) || (value == NULL))
    {
        LOG_RED("error configure index:%d not string.\n\r", index);
        return -1;
    }
    int str_array_index = (int)(index - UNLOCK_PASSWORD);

    snprintf(password_string_data[str_array_index], sizeof(password_string_data[str_array_index]), "%s", value);
    if (index == UNLOCK_PASSWORD)
        unlock_password_configured = value[0] != '\0';

    char index_key[32];
    sprintf(index_key, "configure:index_s%d", str_array_index);
    data_ptr = iniparser_load(USER_CONF_FILE_PATH);
    if (data_ptr != NULL)
    {
        bool ok = true;
        if (index == UNLOCK_PASSWORD && !unlock_password_configured)
        {
            iniparser_unset(data_ptr, index_key);
        }
        else
        {
            ok = (iniparser_set(data_ptr, index_key, value) == 0);
        }
        if (ok)
        {
            if (index == UNLOCK_PASSWORD)
            {
                iniparser_set(data_ptr, "configure:unlock_password_set",
                              unlock_password_configured ? "1" : "0");
            }
            FILE *fp = fopen(USER_CONF_FILE_PATH, "w");
            if (fp != NULL)
            {
                iniparser_dump_ini(data_ptr, fp);
                fclose(fp);
            }
        }
    }
    if (data_ptr != NULL)
        iniparser_freedict(data_ptr);
    data_ptr = NULL;
    return 0;
}

/*********************************************************************************************************
 * 函 数 名 : create_data_file
 * 功能说明 : 创建数据存储根目录
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 通过system调用执行mkdir -p命令，确保目录存在（多级目录自动创建）
 *********************************************************************************************************/
static void create_data_file(void)
{
    system("mkdir -p " DATA_PATH);
}

/*********************************************************************************************************
 * 函 数 名 : create_user_configure_file
 * 功能说明 : 创建空的用户配置文件（INI格式）
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 创建USER_CONF_FILE_PATH文件并写入[configure]段头，失败打印错误日志
 *********************************************************************************************************/
static void create_user_configure_file(void)
{
    FILE *fp = fopen(USER_CONF_FILE_PATH, "w");
    if (fp == NULL)
    {
        LOG_RED("open %s fail.\n\r", USER_CONF_FILE_PATH);
    }
    else
    {
        fprintf(fp, "[configure]\n");
        fclose(fp);
    }
}

/*********************************************************************************************************
 * 函 数 名 : user_configure_init
 * 功能说明 : 初始化用户配置（目录检查+配置文件加载+数据初始化）
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 1. 检查数据目录，不存在则创建；
 *           2. 检查出厂/用户配置文件，不存在则创建空配置或复制出厂配置；
 *           3. 加载INI配置文件，初始化整型/字符串配置数据（无配置则用默认值）；
 *           4. 释放iniparser字典资源
 *********************************************************************************************************/
void user_configure_init(void)
{
    if (access(DATA_PATH, F_OK) != 0)
    {
        LOG_WHITE(" -------- NO_DATA_PATH \n\r");
        create_data_file();
    }

    if ((access(FACTORY_CONF_FILE_PATH, F_OK) != 0) && (access(USER_CONF_FILE_PATH, F_OK)) != 0)
    {
        LOG_WHITE(" -------- FACTORY_CONF_FILE_PATH \n\r");
        create_user_configure_file();
    }

    if (access(USER_CONF_FILE_PATH, F_OK) != 0)
    {
        LOG_WHITE(" -------- USER_CONF_FILE_PATH \n\r");
        system("cp " FACTORY_CONF_FILE_PATH " " USER_CONF_FILE_PATH);
    }

    data_ptr = iniparser_load(USER_CONF_FILE_PATH);
    if (data_ptr == NULL)
    {
        LOG_RED("load %s fail.\n\r", USER_CONF_FILE_PATH);
    }
    else
    {
        iniparser_dump(data_ptr, stderr);
    }

    int tmp_int_conf;
    char index_key[32];
    for (int i = 0; i < UNLOCK_PASSWORD; ++i)
    {
        sprintf(index_key, "configure:index%d", i);
        tmp_int_conf = data_ptr != NULL ? iniparser_getint(data_ptr, index_key, -1) : -1;
        if (tmp_int_conf >= 0)
        {
            int_data[i] = tmp_int_conf;
        }
        else
        {
            int_data[i] = default_int_data[i];
        }
    }

    char *tmp_str_conf;
    for (int i = 0; i < (CONFIGURE_MAX - UNLOCK_PASSWORD); ++i)
    {
        sprintf(index_key, "configure:index_s%d", i);
        tmp_str_conf = data_ptr != NULL ? iniparser_getstring(data_ptr, index_key, NULL) : NULL;
        if (tmp_str_conf != NULL)
        {
            snprintf(password_string_data[i], sizeof(password_string_data[i]), "%s", tmp_str_conf);
        }
        else
        {
            snprintf(password_string_data[i], sizeof(password_string_data[i]), "%s", default_string_data[i]);
        }
    }

    int stored_unlock_state = data_ptr != NULL ? iniparser_getint(data_ptr, "configure:unlock_password_set", -1) : -1;
    if (stored_unlock_state >= 0)
    {
        unlock_password_configured = (stored_unlock_state != 0) && (password_string_data[0][0] != '\0');
        if (!unlock_password_configured)
        {
            password_string_data[0][0] = '\0';
            if (stored_unlock_state != 0 && data_ptr != NULL)
            {
                iniparser_unset(data_ptr, "configure:index_s0");
                iniparser_set(data_ptr, "configure:unlock_password_set", "0");
                FILE *fp = fopen(USER_CONF_FILE_PATH, "w");
                if (fp != NULL)
                {
                    iniparser_dump_ini(data_ptr, fp);
                    fclose(fp);
                }
            }
        }
    }
    else
    {
        char *unlock_password = password_string_data[0];
        unlock_password_configured = unlock_password[0] != '\0' &&
                                     strcmp(unlock_password, "1 2 3 4 5 6") != 0;
        if (!unlock_password_configured)
            password_string_data[0][0] = '\0';
        if (data_ptr != NULL)
        {
            if (!unlock_password_configured)
                iniparser_unset(data_ptr, "configure:index_s0");
            iniparser_set(data_ptr, "configure:unlock_password_set",
                          unlock_password_configured ? "1" : "0");
            FILE *fp = fopen(USER_CONF_FILE_PATH, "w");
            if (fp != NULL)
            {
                iniparser_dump_ini(data_ptr, fp);
                fclose(fp);
            }
        }
    }
    if (data_ptr != NULL)
        iniparser_freedict(data_ptr);
    data_ptr = NULL;
}

/*************************************************************************
 * @brief  恢复出厂设置/清空所有用户数据
 * @date   2022-11-03 10:34
 * @author xiaoele
 **************************************************************************/
/*********************************************************************************************************
 * 函 数 名 : restore_factory_settings
 * 功能说明 : 恢复出厂设置（重置用户配置文件并重新初始化）
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 1. 删除现有用户配置文件；
 *           2. 从出厂配置文件复制新的用户配置；
 *           3. 重新初始化用户配置（加载新配置到内存）
 *********************************************************************************************************/
void restore_factory_settings(void)
{
    system("rm -rf " USER_CONF_FILE_PATH);
    system("cp " FACTORY_CONF_FILE_PATH " " USER_CONF_FILE_PATH);
    user_configure_init();
    set_string_conf(UNLOCK_PASSWORD, "");
    set_string_conf(SET_PASSWORD, default_string_data[1]);
}
