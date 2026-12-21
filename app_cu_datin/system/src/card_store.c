#include "card_file.h"
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

static CardTable cards;
static pthread_mutex_t store_lock = PTHREAD_MUTEX_INITIALIZER;
static const char hex[] = "0123456789abcdef";

// 串口和旧版均生成小写十六进制。不能将非规范旧字符串转换成原本没有的开门权限。
bool card_decode(const char *id, uint8_t *raw)
{
	if (!id || strnlen(id, CARD_ID_SIZE) != 3 + 2 * CARD_RAW_SIZE || memcmp(id, "ID:", 3))
		return false;
	for (int i = 0; i < CARD_RAW_SIZE; ++i)
	{
		const char *hi = strchr(hex, id[3 + 2 * i]);
		const char *lo = strchr(hex, id[4 + 2 * i]);
		if (!hi || !lo)
			return false;
		raw[i] = (uint8_t)((hi - hex) * 16 + (lo - hex));
	}
	return true;
}

void card_encode(const uint8_t *raw, char *id)
{
	memset(id, 0, CARD_ID_SIZE);
	memcpy(id, "ID:", 3);
	for (int i = 0; i < CARD_RAW_SIZE; ++i)
	{
		id[3 + 2 * i] = hex[raw[i] >> 4];
		id[4 + 2 * i] = hex[raw[i] & 15];
	}
}

static bool valid_tag(const uint8_t *raw)
{
	for (int i = 0; i < CARD_TAG_DIGITS; ++i)
		if (raw[i] < '0' || raw[i] > '9')
			return false;
	return true;
}

bool card_tag(const char *id, char *digits)
{
	uint8_t raw[CARD_RAW_SIZE];
	if (!card_decode(id, raw) || !valid_tag(raw))
		return false;
	memcpy(digits, raw, CARD_TAG_DIGITS);
	digits[CARD_TAG_DIGITS] = 0;
	return true;
}

bool card_reserve(CardTable *table, unsigned count)
{
	if (count <= table->capacity)
		return true;
	if (count > CARD_MAX)
		return false;
	unsigned capacity = (count + 63u) & ~63u;
	if (capacity > CARD_MAX)
		capacity = CARD_MAX;
	CardEntry *p = realloc(table->entries, capacity * sizeof(*p));
	if (!p)
		return false;
	table->entries = p;
	table->capacity = capacity;
	return true;
}

static void shrink(CardTable *table)
{
	if (!table->count)
	{
		free(table->entries);
		table->entries = NULL;
		table->capacity = 0;
	}
	else if (table->count + 128 < table->capacity / 2)
	{
		unsigned capacity = (table->count + 63u) & ~63u;
		CardEntry *p = realloc(table->entries, capacity * sizeof(*p));
		if (p)
		{
			table->entries = p;
			table->capacity = capacity;
		}
	}
}

int card_compare(const void *a, const void *b)
{
	const CardEntry *x = a, *y = b;
	int cmp = memcmp(x->raw, y->raw, CARD_RAW_SIZE);
	return cmp ? cmp : card_unit(x) - card_unit(y);
}

// 同一排序同时支持按完整串口帧和按前 10 位 TAG 查找。
static unsigned lower_bound(const CardTable *table, const uint8_t *raw, unsigned length)
{
	unsigned lo = 0, hi = table->count;
	while (lo < hi)
	{
		unsigned mid = (lo + hi) / 2;
		if (memcmp(table->entries[mid].raw, raw, length) < 0)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo;
}

static bool matches(const CardTable *table, unsigned pos, const uint8_t *raw, unsigned length)
{
	return pos < table->count && !memcmp(table->entries[pos].raw, raw, length);
}

// 所有可能失败的检查及扩容必须在提交记录之前完成。重放也走同一套约束。
CardResult card_prepare(CardTable *table, CardAction action, const CardEntry *entry, unsigned *pos)
{
	int unit = card_unit(entry);
	if (!unit || unit >= CARD_UNIT_LIMIT || entry->type != 1 || entry->length != CARD_RAW_SIZE)
		return CARD_ERROR;
	if (action == CARD_REMOVE_UNIT)
	{
		static const uint8_t zeros[CARD_RAW_SIZE];
		return memcmp(entry->raw, zeros, sizeof(zeros)) ? CARD_ERROR :
			(table->units[unit] ? CARD_OK : CARD_NOT_FOUND);
	}
	if (!valid_tag(entry->raw))
		return CARD_ERROR;
	if (action == CARD_ENROLL)
	{
		*pos = lower_bound(table, entry->raw, CARD_TAG_DIGITS);
		if (matches(table, *pos, entry->raw, CARD_TAG_DIGITS))
			return CARD_DUPLICATE;
		if (table->units[unit] >= CARDS_PER_UNIT)
			return CARD_FULL;
		return card_reserve(table, table->count + 1) ? CARD_OK : CARD_ERROR;
	}
	if (action != CARD_REMOVE_ONE)
		return CARD_ERROR;
	*pos = lower_bound(table, entry->raw, CARD_RAW_SIZE);
	if (!matches(table, *pos, entry->raw, CARD_RAW_SIZE) || card_unit(&table->entries[*pos]) != unit)
		return CARD_NOT_FOUND;
	return matches(table, *pos + 1, entry->raw, CARD_RAW_SIZE) ? CARD_AMBIGUOUS : CARD_OK;
}

void card_apply(CardTable *table, CardAction action, const CardEntry *entry, unsigned pos)
{
	int unit = card_unit(entry);
	CardEntry *list = table->entries;
	if (action == CARD_ENROLL)
	{
		memmove(list + pos + 1, list + pos, (table->count - pos) * sizeof(*list));
		list[pos] = *entry;
		++table->count;
		++table->units[unit];
		return;
	}
	if (action == CARD_REMOVE_ONE)
	{
		--table->count;
		memmove(list + pos, list + pos + 1, (table->count - pos) * sizeof(*list));
		--table->units[unit];
	}
	else
	{
		unsigned kept = 0;
		for (unsigned i = 0; i < table->count; ++i)
			if (card_unit(&list[i]) != unit)
				list[kept++] = list[i];
		table->count = kept;
		table->units[unit] = 0;
	}
	shrink(table);
}

void card_id_data_init(void)
{
	pthread_mutex_lock(&store_lock);
	free(cards.entries);
	memset(&cards, 0, sizeof(cards));
	FILE *fp = fopen(CARD_ID_DATA_PATH, "rb");
	if (fp)
	{
		bool legacy = false;
		bool ok = card_file_read(fp, &cards, &legacy);
		if (fclose(fp) == 0 && ok)
			cards.ready = !legacy || card_file_replace(&cards);
	}
	else if (errno == ENOENT)
		cards.ready = true; // 空机第一次登记时再创建文件。
	if (!cards.ready)
	{
		free(cards.entries);
		memset(&cards, 0, sizeof(cards));
		fprintf(stderr, "RFID: card database unavailable; check data and free space\n");
	}
	pthread_mutex_unlock(&store_lock);
}

bool card_factory_clear(void)
{
	pthread_mutex_lock(&store_lock);
	// 用已验证的空库原子替换（包括旧库、损坏库），不允许从历史临时文件恢复。
	CardTable empty = {.ready = cards.ready};
	bool ok = card_file_replace(&empty);
	if (ok)
	{
		free(cards.entries);
		cards = empty;
		cards.ready = true;
	}
	else if (!empty.ready)
		cards.ready = false;
	pthread_mutex_unlock(&store_lock);
	return ok;
}

int card_count(int unit)
{
	if (unit <= 0 || unit >= CARD_UNIT_LIMIT)
		return -1;
	pthread_mutex_lock(&store_lock);
	int count = cards.ready ? cards.units[unit] : -1;
	pthread_mutex_unlock(&store_lock);
	return count;
}

CardResult card_find(const char *digits, const char *id, CardRecord *match)
{
	uint8_t raw[CARD_RAW_SIZE];
	unsigned length = id ? CARD_RAW_SIZE : CARD_TAG_DIGITS;
	if (id)
	{
		if (!card_decode(id, raw))
			return CARD_ERROR;
	}
	else
	{
		if (!digits || strnlen(digits, CARD_TAG_DIGITS + 1) != CARD_TAG_DIGITS ||
			!valid_tag((const uint8_t *)digits))
			return CARD_ERROR;
		memcpy(raw, digits, length);
	}
	pthread_mutex_lock(&store_lock);
	unsigned pos = lower_bound(&cards, raw, length);
	CardResult result = CARD_OK;
	if (!cards.ready)
		result = CARD_ERROR;
	else if (!matches(&cards, pos, raw, length))
		result = CARD_NOT_FOUND;
	else if (match)
	{
		if (matches(&cards, pos + 1, raw, length))
			result = CARD_AMBIGUOUS;
		else
		{
			match->unit = card_unit(&cards.entries[pos]);
			card_encode(cards.entries[pos].raw, match->id);
		}
	}
	pthread_mutex_unlock(&store_lock);
	return result;
}

bool card_registered(const char *id)
{
	return id && card_find(NULL, id, NULL) == CARD_OK;
}

CardResult card_update(CardAction action, const CardRecord *record)
{
	if (!record || record->unit <= 0 || record->unit >= CARD_UNIT_LIMIT)
		return CARD_ERROR;
	CardEntry entry = {{record->unit, record->unit >> 8}, 1, CARD_RAW_SIZE, {0}};
	if (action != CARD_REMOVE_UNIT && !card_decode(record->id, entry.raw))
		return CARD_ERROR;
	pthread_mutex_lock(&store_lock);
	unsigned pos = 0;
	CardResult result = cards.ready ? card_prepare(&cards, action, &entry, &pos) : CARD_ERROR;
	if (result == CARD_OK)
	{
		if (card_file_append(&cards, action, &entry))
			card_apply(&cards, action, &entry, pos);
		else
			result = CARD_ERROR;
	}
	pthread_mutex_unlock(&store_lock);
	return result;
}
