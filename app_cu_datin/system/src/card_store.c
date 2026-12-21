#include "card_store.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef CARD_ID_DATA_PATH
#define CARD_ID_DATA_PATH "/app/data/card_data"
#endif
#define CARD_TEMP_PATH CARD_ID_DATA_PATH ".tmp"

// 沿用旧卡库：每户 10 个 32 字节槽，房号直接寻址。数量只从有效槽计算。
typedef char CardSlots[CARDS_PER_UNIT][CARD_ID_SIZE];
static CardSlots cards[CARD_UNIT_LIMIT];
static pthread_mutex_t store_lock = PTHREAD_MUTEX_INITIALIZER;
static bool ready;

void card_id_data_init(void)
{
	pthread_mutex_lock(&store_lock);
	FILE *fp = fopen(CARD_ID_DATA_PATH, "rb");
	if (fp)
	{
		// 不把损坏的短文件当作空卡库覆盖，也不授权其中的卡片。
		ready = fread(cards, 1, sizeof(cards), fp) == sizeof(cards) &&
			fgetc(fp) == EOF && !ferror(fp);
		fclose(fp);
	}
	else
	{
		ready = errno == ENOENT;
		memset(cards, 0, sizeof(cards));
	}
	if (!ready)
		fprintf(stderr, "Cannot load card database\n");
	pthread_mutex_unlock(&store_lock);
}

// 同目录临时镜像。跳过空白页，避免每刷一张卡写近 1 MB 的零。
// 在 rename 成功前不发布新内容；失败时由调用方在锁内还原本户。
static bool save_locked(void)
{
	static const unsigned char zeros[4096];
	const unsigned char *data = (const unsigned char *)cards;
	int fd = open(CARD_TEMP_PATH, O_CREAT | O_TRUNC | O_WRONLY, 0600);
	if (fd < 0)
		return false;
	bool ok = ftruncate(fd, sizeof(cards)) == 0;
	for (size_t pos = 0; ok && pos < sizeof(cards); pos += sizeof(zeros))
	{
		size_t size = sizeof(cards) - pos;
		if (size > sizeof(zeros))
			size = sizeof(zeros);
		if (memcmp(data + pos, zeros, size))
			ok = pwrite(fd, data + pos, size, pos) == (ssize_t)size;
	}
	ok = ok && fsync(fd) == 0;
	if (close(fd) != 0 || !ok || rename(CARD_TEMP_PATH, CARD_ID_DATA_PATH) != 0)
	{
		unlink(CARD_TEMP_PATH);
		return false;
	}
	return true;
}

bool card_factory_clear(void)
{
	pthread_mutex_lock(&store_lock);
	bool ok = unlink(CARD_ID_DATA_PATH) == 0 || errno == ENOENT;
	if (ok)
	{
		unlink(CARD_TEMP_PATH);
		memset(cards, 0, sizeof(cards));
		ready = true;
	}
	pthread_mutex_unlock(&store_lock);
	return ok;
}

int card_count(int unit)
{
	if (unit <= 0 || unit >= CARD_UNIT_LIMIT)
		return -1;
	pthread_mutex_lock(&store_lock);
	int count = 0;
	for (int i = 0; i < CARDS_PER_UNIT; ++i)
		count += cards[unit][i][0] != 0;
	if (!ready)
		count = -1;
	pthread_mutex_unlock(&store_lock);
	return count;
}

// ID: 后是 12 个原始字节的十六进制串。TAG 取前十个 ASCII 数字，保留前导零。
bool card_tag(const char *id, char *digits)
{
	if (strncmp(id, "ID:", 3) || strnlen(id, CARD_ID_SIZE) != 27)
		return false;
	for (int i = 0; i < CARD_TAG_DIGITS; ++i)
	{
		char digit = id[4 + i * 2];
		if (id[3 + i * 2] != '3' || digit < '0' || digit > '9')
			return false;
		digits[i] = digit;
	}
	digits[CARD_TAG_DIGITS] = 0;
	return true;
}

static CardResult find_locked(const char *digits, const char *id, CardRecord *match)
{
	if (!ready)
		return CARD_ERROR;
	bool found = false;
	for (int unit = 1; unit < CARD_UNIT_LIMIT; ++unit)
	{
		for (int i = 0; i < CARDS_PER_UNIT; ++i)
		{
			const char *stored = cards[unit][i];
			char tag[CARD_TAG_DIGITS + 1];
			if (!stored[0])
				continue;
			if (id ? strncmp(id, stored, CARD_ID_SIZE) != 0 :
				(!card_tag(stored, tag) || strcmp(tag, digits)))
				continue;
			if (!match)
				return CARD_OK;
			if (found)
				return CARD_AMBIGUOUS;
			found = true;
			match->unit = unit;
			memcpy(match->id, stored, CARD_ID_SIZE);
		}
	}
	return found ? CARD_OK : CARD_NOT_FOUND;
}

bool card_registered(const char *id)
{
	pthread_mutex_lock(&store_lock);
	bool registered = find_locked(NULL, id, NULL) == CARD_OK;
	pthread_mutex_unlock(&store_lock);
	return registered;
}

CardResult card_find(const char *digits, const char *id, CardRecord *match)
{
	pthread_mutex_lock(&store_lock);
	CardResult result = find_locked(digits, id, match);
	pthread_mutex_unlock(&store_lock);
	return result;
}

static CardResult update_locked(CardAction action, const CardRecord *record)
{
	int unit = record->unit;
	if (!ready || unit <= 0 || unit >= CARD_UNIT_LIMIT)
		return CARD_ERROR;
	CardSlots before;
	memcpy(before, cards[unit], sizeof(before));
	if (action == CARD_REMOVE_UNIT)
		memset(cards[unit], 0, sizeof(before));
	else
	{
		char tag[CARD_TAG_DIGITS + 1];
		if (!card_tag(record->id, tag) || (action != CARD_ENROLL && action != CARD_REMOVE_ONE))
			return CARD_ERROR;
		if (action == CARD_ENROLL && find_locked(tag, NULL, NULL) == CARD_OK)
			return CARD_DUPLICATE;
		int slot = 0;
		while (slot < CARDS_PER_UNIT && (action == CARD_ENROLL ? before[slot][0] != 0 :
				strncmp(before[slot], record->id, CARD_ID_SIZE) != 0))
			++slot;
		if (slot == CARDS_PER_UNIT)
			return action == CARD_ENROLL ? CARD_FULL : CARD_NOT_FOUND;
		memset(cards[unit][slot], 0, CARD_ID_SIZE);
		if (action == CARD_ENROLL)
			strcpy(cards[unit][slot], record->id);
	}
	if (save_locked())
		return CARD_OK;
	memcpy(cards[unit], before, sizeof(before));
	return CARD_ERROR;
}

CardResult card_update(CardAction action, const CardRecord *record)
{
	pthread_mutex_lock(&store_lock);
	CardResult result = update_locked(action, record);
	pthread_mutex_unlock(&store_lock);
	return result;
}
