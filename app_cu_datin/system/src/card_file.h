#ifndef CARD_FILE_H
#define CARD_FILE_H

#include "card_store.h"
#include <stdint.h>
#include <stdio.h>

#ifndef CARD_ID_DATA_PATH
#define CARD_ID_DATA_PATH "/app/data/card_data"
#endif

// 私有磁盘格式。所有字段为独立字节，房号使用小端，不依赖 CPU 字节序或结构体对齐。
#define CARD_MAX ((CARD_UNIT_LIMIT - 1) * CARDS_PER_UNIT)
#define CARD_LEGACY_BYTES (31000 * 32)
#define CARD_LOG_LIMIT 256
#define CARD_HEADER_SIZE 32
#define CARD_LOG_SIZE 32

typedef struct
{
	uint8_t unit_le[2], type, length, raw[CARD_RAW_SIZE];
} CardEntry;
_Static_assert(sizeof(CardEntry) == 16, "Unexpected card file format");

static inline int card_unit(const CardEntry *entry)
{
	return entry->unit_le[0] | (entry->unit_le[1] << 8);
}

typedef struct
{
	CardEntry *entries;
	unsigned count, capacity;
	uint8_t units[CARD_UNIT_LIMIT];
	uint8_t header[CARD_HEADER_SIZE];
	bool ready;
} CardTable;

// 加载、迁移和离线转换使用相同的校验；读文件本身不修改磁盘。
bool card_file_read(FILE *fp, CardTable *table, bool *legacy);
bool card_file_replace(CardTable *table);
bool card_file_append(CardTable *table, CardAction action, const CardEntry *entry);

bool card_decode(const char *id, uint8_t *raw);
void card_encode(const uint8_t *raw, char *id);
bool card_reserve(CardTable *table, unsigned count);
int card_compare(const void *a, const void *b);
CardResult card_prepare(CardTable *table, CardAction action, const CardEntry *entry, unsigned *pos);
void card_apply(CardTable *table, CardAction action, const CardEntry *entry, unsigned pos);

#endif
