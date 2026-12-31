#ifndef SETTINGS_FILE_H
#define SETTINGS_FILE_H

#include <stdbool.h>
#include <stdio.h>
#include <pthread.h>

#ifndef TABA_DATA_DIR
#define TABA_DATA_DIR "/app/data"
#endif

#define USER_CONF_FILE_PATH TABA_DATA_DIR "/data.ini"
#define FACTORY_CONF_FILE_PATH TABA_DATA_DIR "/factory.ini"
#define USER_DATA_PATH TABA_DATA_DIR "/user_data"
#define RESET_CONFIG USER_CONF_FILE_PATH ".reset"
#define RESET_INDEX USER_DATA_PATH ".reset"
#define RESET_MARKER TABA_DATA_DIR "/.factory.pending"

// 配置和索引只有一个写者。普通保存与出厂恢复共用互斥和落盘检查。
extern pthread_mutex_t settings_lock;
typedef enum { FILE_UNCHANGED, FILE_UNSYNCED, FILE_COMMITTED } FileResult;
FILE *settings_create(const char *path);
bool settings_finish(FILE *fp);
bool settings_read(const char *path, void *value, size_t size);
bool settings_matches(const char *path, const void *value, size_t size);
bool settings_stage(const char *path, const void *value, size_t size);
bool settings_sync_dir(void);
FileResult settings_publish(const char *stage, const char *target);
bool settings_prepare_defaults(void);
bool settings_check_defaults(const char *path);

#endif
