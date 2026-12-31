#include "factory_reset.h"
#include "settings_file.h"
#include "card_file.h"
#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define RESET_TEMP RESET_MARKER ".tmp"
#define RESET_V1 0x5441424152535401ULL

// 同一 JFFS2 目录内 rename 保留临时文件 inode。标记和两份新文件先落盘；
// 卡库是否被空快照替换就是提交分界，开机绝不重放清卡，也不恢复历史卡库。
typedef struct
{
	uint64_t version;
	uint64_t old_cards;
	uint64_t config;
	uint64_t config_size;
	uint64_t index;
	uint32_t check;
} ResetPlan;

// 同一 inode、相同长度也可能发生误写，同时核对标记字段和准备好的 INI 原文。
static bool plan_check(const ResetPlan *plan, const char *path, uint32_t *out)
{
	FILE *fp = fopen(path, "rb");
	if (!fp)
		return false;
	uint32_t sum = 2166136261u;
	const uint8_t *bytes = (const uint8_t *)plan;
	for (size_t i = 0; i < offsetof(ResetPlan, check); ++i)
		sum = (sum ^ bytes[i]) * 16777619u;
	uint64_t size = 0;
	int c;
	while ((c = fgetc(fp)) != EOF)
	{
		sum = (sum ^ c) * 16777619u;
		++size;
	}
	*out = sum;
	bool ok = size == plan->config_size && !ferror(fp);
	return fclose(fp) == 0 && ok;
}

static bool file_id(const char *path, uint64_t *id, uint64_t *size)
{
	struct stat st;
	*id = 0;
	if (size) *size = 0;
	if (lstat(path, &st))
		return errno == ENOENT;
	if (!S_ISREG(st.st_mode) || !st.st_ino)
		return false;
	*id = st.st_ino;
	if (size) *size = st.st_size;
	return true;
}

static bool empty_index(const char *path, bool write)
{
	STR_UserData *empty = malloc(sizeof(*empty));
	if (!empty)
		return false;
	memset(empty, 0xff, sizeof(*empty));
	bool ok = write ? settings_stage(path, empty, sizeof(*empty)) :
		settings_matches(path, empty, sizeof(*empty));
	free(empty);
	return ok;
}

static bool empty_cards(void)
{
	FILE *fp = fopen(CARD_ID_DATA_PATH, "rb");
	if (!fp)
		return false;
	CardTable check = {0};
	bool legacy;
	bool ok = card_file_read(fp, &check, &legacy) && !legacy && !check.count;
	free(check.entries);
	return fclose(fp) == 0 && ok;
}

static bool read_plan(ResetPlan *plan)
{
	return settings_read(RESET_MARKER, plan, sizeof(*plan)) &&
		plan->version == RESET_V1 && plan->config && plan->index && plan->config_size;
}

static bool remove_plan(void)
{
	return unlink(RESET_MARKER) == 0 && settings_sync_dir();
}

static void discard_stages(void)
{
	unlink(RESET_TEMP);
	unlink(RESET_CONFIG);
	unlink(RESET_INDEX);
}

static FactoryStage prepare(void)
{
	struct statvfs space;
	uint64_t id, template_size;
	ResetPlan plan = {.version = RESET_V1};
	if (!file_id(RESET_MARKER, &id, NULL) || id)
		return FACTORY_BLOCKED;
	if (!file_id(USER_CONF_FILE_PATH, &id, NULL) || !file_id(USER_DATA_PATH, &id, NULL) ||
		!file_id(CARD_ID_DATA_PATH, &plan.old_cards, NULL) ||
		!file_id(FACTORY_CONF_FILE_PATH, &id, &template_size) || statvfs(TABA_DATA_DIR, &space))
		return FACTORY_FAILED;
	uint64_t block = space.f_frsize ? space.f_frsize : space.f_bsize;
	// 在原卡库仍完整时预留空快照自身要求的 64 KiB 和元数据余量。
	if (space.f_bavail * block < sizeof(STR_UserData) + template_size + 80 * 1024)
		return FACTORY_FAILED;

	discard_stages();
	if (!settings_prepare_defaults() || !settings_check_defaults(RESET_CONFIG) ||
		!empty_index(RESET_INDEX, true) ||
		!file_id(RESET_CONFIG, &plan.config, &plan.config_size) || !plan.config ||
		!file_id(RESET_INDEX, &plan.index, NULL) || !plan.index ||
		!plan_check(&plan, RESET_CONFIG, &plan.check) ||
		!settings_stage(RESET_TEMP, &plan, sizeof(plan)) || !settings_sync_dir())
	{
		discard_stages();
		return FACTORY_FAILED;
	}
	FileResult result = settings_publish(RESET_TEMP, RESET_MARKER);
	if (result == FILE_UNCHANGED)
	{
		discard_stages();
		return FACTORY_FAILED;
	}
	return result == FILE_COMMITTED ? FACTORY_CLEAR : FACTORY_BLOCKED;
}

// 任一文件可能已 rename。只有标记指向的文件才能续交，不把旧文件当成新文件。
static const char *locate(const char *stage, const char *target, uint64_t id, uint64_t size)
{
	uint64_t actual, bytes;
	if (!file_id(stage, &actual, &bytes))
		return NULL;
	const char *path = stage;
	if (!actual)
	{
		if (!file_id(target, &actual, &bytes))
			return NULL;
		path = target;
	}
	return actual == id && bytes == size ? path : NULL;
}

enum finish_action { CLEAR_CARDS, COMMIT_FILES, RESUME_BOOT };

static FactoryStage finish(enum finish_action action)
{
	ResetPlan plan;
	uint64_t cards, size;
	if (!read_plan(&plan) || !file_id(CARD_ID_DATA_PATH, &cards, &size))
		return FACTORY_BLOCKED;
	const char *index = locate(RESET_INDEX, USER_DATA_PATH, plan.index, sizeof(STR_UserData));
	const char *config = locate(RESET_CONFIG, USER_CONF_FILE_PATH, plan.config, plan.config_size);
	uint32_t check;
	if (!index || !config || !plan_check(&plan, config, &check) || check != plan.check ||
		!empty_index(index, false) || !settings_check_defaults(config))
		return FACTORY_BLOCKED;

	if (cards == plan.old_cards)
	{
		if (action == COMMIT_FILES || strcmp(index, RESET_INDEX) || strcmp(config, RESET_CONFIG))
			return FACTORY_BLOCKED;
		if (action == CLEAR_CARDS && card_factory_clear())
			return FACTORY_COMMIT;
		// 准备后掉电、或清卡失败且旧库确实未变，放弃尚未提交的恢复。
		if (!file_id(CARD_ID_DATA_PATH, &cards, NULL) || cards != plan.old_cards || !remove_plan())
			return FACTORY_BLOCKED;
		discard_stages();
		return FACTORY_FAILED;
	}

	if (action == CLEAR_CARDS || !cards || size != CARD_HEADER_SIZE || !empty_cards())
		return FACTORY_BLOCKED;
	if (!strcmp(index, RESET_INDEX) && settings_publish(index, USER_DATA_PATH) != FILE_COMMITTED)
		return FACTORY_BLOCKED;
	if (!strcmp(config, RESET_CONFIG) && settings_publish(config, USER_CONF_FILE_PATH) != FILE_COMMITTED)
		return FACTORY_BLOCKED;
	if (!empty_index(USER_DATA_PATH, false) || !settings_check_defaults(USER_CONF_FILE_PATH) ||
		!plan_check(&plan, USER_CONF_FILE_PATH, &check) || check != plan.check ||
		!settings_sync_dir() || !remove_plan())
		return FACTORY_BLOCKED;
	return FACTORY_DONE;
}

FactoryStage factory_reset_step(FactoryStage stage)
{
	pthread_mutex_lock(&settings_lock);
	if (stage == FACTORY_PREPARE)
		stage = prepare();
	else if (stage == FACTORY_CLEAR || stage == FACTORY_COMMIT)
		stage = finish(stage == FACTORY_CLEAR ? CLEAR_CARDS : COMMIT_FILES);
	pthread_mutex_unlock(&settings_lock);
	return stage;
}

bool factory_reset_resume(void)
{
	struct stat st;
	if (lstat(RESET_MARKER, &st))
		return errno == ENOENT;
	if (!S_ISREG(st.st_mode))
		return false;
	pthread_mutex_lock(&settings_lock);
	FactoryStage result = finish(RESUME_BOOT);
	pthread_mutex_unlock(&settings_lock);
	fprintf(stderr, "[settings] pending factory reset: %s\n", result == FACTORY_DONE ?
		"completed" : result == FACTORY_FAILED ? "cancelled before card replacement" : "incomplete");
	return result == FACTORY_DONE || result == FACTORY_FAILED;
}
