#ifndef USER_DATA_H
#define USER_DATA_H

#include <stdbool.h>

#define UNIT_NUMBER_LIMIT 3100  // 有效房号 1～3099，独立于卡片容量

enum sys_conf
{
	LANGUAGE,
	VOLUME,
	SET_HOME_ID_INDEX,
	UNIT_NUMBER_INDEX,
	ADMIN_CALL_NUMBER,
	UNLOCK_PASSWORD,
	SET_PASSWORD,
	CONFIGURE_MAX
};

typedef struct
{
	int home_id[10000];
	int unit_number[10000];
} STR_UserData;

extern STR_UserData UserData;

extern bool user_data_init(void);
extern bool user_data_save(const STR_UserData *next);
extern bool user_data_check_sync(void);
extern int get_int_conf(enum sys_conf index);
extern int set_int_conf(enum sys_conf index, int value);
extern char *get_string_conf(enum sys_conf index);
extern int set_string_conf(enum sys_conf index, char *value);
extern int unlock_password_is_set(void);
typedef enum {
    CONFIG_UNAVAILABLE, CONFIG_READY, CONFIG_MIGRATION_PENDING
} ConfigStatus;
extern ConfigStatus user_configure_init(void);
extern bool user_reset_passwords(void);

#endif
