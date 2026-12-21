#include "card_file.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define TEMP_PATH CARD_ID_DATA_PATH ".tmp"
#define SPACE_RESERVE (64u * 1024u)

// 文件头：8 字节格式/版本、快照卡数、起始序号、快照 CRC、已提交笔数、链尾 CRC、头 CRC。
// 先同步增量，再发布提交边界。截短了已提交的删除记录时必须拒绝加载，不能当空白尾部略过。
static const uint8_t magic[8] = {'T','A','B','A','R','F',2,0};
enum { SNAP_COUNT = 8, BASE_SEQ = 12, SNAP_CRC = 16, LOG_COUNT = 20, LAST_CRC = 24, HEAD_CRC = 28 };

static uint32_t get32(const uint8_t *p)
{
	return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32(uint8_t *p, uint32_t value)
{
	for (int i = 0; i < 4; ++i)
		p[i] = (uint8_t)(value >> (8 * i));
}

static uint32_t checksum(const void *data, size_t length)
{
	const uint8_t *p = data;
	uint32_t crc = UINT32_MAX;
	while (length--)
	{
		crc ^= *p++;
		for (int i = 0; i < 8; ++i)
			crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
	}
	return ~crc;
}

static off_t end_offset(const uint8_t *h)
{
	return CARD_HEADER_SIZE + get32(h + SNAP_COUNT) * sizeof(CardEntry) + get32(h + LOG_COUNT) * CARD_LOG_SIZE;
}

static bool valid_length(const uint8_t *h, off_t size)
{
	off_t end = end_offset(h);
	return size >= end && size <= end + CARD_LOG_SIZE; // 最多一笔未发布的尾记录。
}

static bool read_legacy(FILE *fp, CardTable *table)
{
	// 每次读取一户，不同时持有旧版的大数组。房号 0 必须为空。
	_Static_assert(CARD_UNIT_LIMIT * CARDS_PER_UNIT * CARD_ID_SIZE == CARD_LEGACY_BYTES, "legacy layout");
	for (unsigned unit = 0; unit < CARD_UNIT_LIMIT; ++unit)
	{
		char slots[CARDS_PER_UNIT][CARD_ID_SIZE];
		if (fread(slots, sizeof(slots), 1, fp) != 1)
			return false;
		for (int i = 0; i < CARDS_PER_UNIT; ++i)
		{
			static const char blank[CARD_ID_SIZE];
			if (!memcmp(slots[i], blank, sizeof(blank)))
				continue;
			CardEntry entry = {{unit, unit >> 8}, 1, CARD_RAW_SIZE, {0}};
			if (!unit || !card_decode(slots[i], entry.raw) || !card_reserve(table, table->count + 1))
				return false;
			table->entries[table->count++] = entry;
			++table->units[unit];
		}
	}
	if (table->count > 1)
		qsort(table->entries, table->count, sizeof(CardEntry), card_compare);
	return !ferror(fp);
}

static bool replay(FILE *fp, CardTable *table)
{
	const uint8_t *h = table->header;
	uint32_t previous = get32(h + SNAP_CRC);
	for (unsigned i = 1; i <= get32(h + LOG_COUNT); ++i)
	{
		uint8_t log[CARD_LOG_SIZE];
		if (fread(log, sizeof(log), 1, fp) != 1 || get32(log) != get32(h + BASE_SEQ) + i ||
			get32(log + 24) != previous || get32(log + 28) != checksum(log, 28))
			return false;
		previous = get32(log + 28);
		uint32_t op = get32(log + 4);
		if (op < 1 || op > 3)
			return false;
		CardAction action = (CardAction)(op - 1);
		CardEntry entry;
		memcpy(&entry, log + 8, sizeof(entry));
		unsigned pos = 0;
		if (card_prepare(table, action, &entry, &pos) != CARD_OK)
			return false;
		card_apply(table, action, &entry, pos);
	}
	return previous == get32(h + LAST_CRC);
}

bool card_file_read(FILE *fp, CardTable *table, bool *legacy)
{
	struct stat st;
	if (fstat(fileno(fp), &st) || !S_ISREG(st.st_mode))
		return false;
	*legacy = st.st_size == CARD_LEGACY_BYTES;
	if (*legacy)
		return read_legacy(fp, table);
	uint8_t *h = table->header;
	if (fread(h, CARD_HEADER_SIZE, 1, fp) != 1 || memcmp(h, magic, sizeof(magic)) ||
		get32(h + HEAD_CRC) != checksum(h, HEAD_CRC) || get32(h + SNAP_COUNT) > CARD_MAX ||
		get32(h + LOG_COUNT) > CARD_LOG_LIMIT || !valid_length(h, st.st_size))
		return false;
	unsigned count = get32(h + SNAP_COUNT);
	if (count && (!card_reserve(table, count) || fread(table->entries, sizeof(CardEntry), count, fp) != count))
		return false;
	if (get32(h + SNAP_CRC) != checksum(table->entries, count * sizeof(CardEntry)))
		return false;
	for (unsigned i = 0; i < count; ++i)
	{
		CardEntry *entry = &table->entries[i];
		int unit = card_unit(entry);
		if (!unit || unit >= CARD_UNIT_LIMIT || entry->type != 1 || entry->length != CARD_RAW_SIZE ||
			++table->units[unit] > CARDS_PER_UNIT || (i && card_compare(entry - 1, entry) > 0))
			return false;
	}
	table->count = count;
	return replay(fp, table) && !ferror(fp);
}

static bool matches_file(int fd, const uint8_t *h)
{
	struct stat st;
	uint8_t saved[CARD_HEADER_SIZE];
	return fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && valid_length(h, st.st_size) &&
		pread(fd, saved, sizeof(saved), 0) == sizeof(saved) && !memcmp(saved, h, sizeof(saved));
}

static int open_directory(void)
{
	char path[] = CARD_ID_DATA_PATH;
	char *slash = strrchr(path, '/');
	if (slash)
		slash[slash == path ? 1 : 0] = 0;
	return open(slash ? path : ".", O_RDONLY | O_DIRECTORY);
}

// 同步后逐块与内存中的每张卡（含房号及两个尾字节）比对，不再分配第二份完整卡库。
static bool verify_snapshot(int fd, const uint8_t *h, const CardTable *table)
{
	uint8_t buffer[1024];
	if (pread(fd, buffer, CARD_HEADER_SIZE, 0) != CARD_HEADER_SIZE || memcmp(buffer, h, CARD_HEADER_SIZE))
		return false;
	const uint8_t *data = (const uint8_t *)table->entries;
	size_t total = table->count * sizeof(CardEntry);
	for (size_t offset = 0; offset < total; offset += sizeof(buffer))
	{
		size_t n = total - offset;
		if (n > sizeof(buffer))
			n = sizeof(buffer);
		if (pread(fd, buffer, n, CARD_HEADER_SIZE + offset) != (ssize_t)n || memcmp(buffer, data + offset, n))
			return false;
	}
	return lseek(fd, 0, SEEK_END) == end_offset(h);
}

bool card_file_replace(CardTable *table)
{
	int dir = open_directory();
	if (dir < 0)
		return false;
	const uint8_t *old = table->header;
	uint8_t h[CARD_HEADER_SIZE] = {0};
	size_t bytes = table->count * sizeof(CardEntry);
	memcpy(h, magic, sizeof(magic));
	put32(h + SNAP_COUNT, table->count);
	put32(h + BASE_SEQ, get32(old + BASE_SEQ) + get32(old + LOG_COUNT));
	put32(h + SNAP_CRC, checksum(table->entries, bytes));
	put32(h + LAST_CRC, get32(h + SNAP_CRC));
	put32(h + HEAD_CRC, checksum(h, HEAD_CRC));

	// 只信任正式文件。上次掉电留下的临时文件从不作为恢复来源。
	bool ok = false;
	if (unlink(TEMP_PATH) && errno != ENOENT)
		goto done;
	struct statvfs space;
	if (fstatvfs(dir, &space))
		goto done;
	uint64_t block_size = space.f_frsize ? space.f_frsize : space.f_bsize;
	if (space.f_bavail * block_size < bytes + CARD_HEADER_SIZE + SPACE_RESERVE)
		goto done;
	int fd = open(TEMP_PATH, O_CREAT | O_EXCL | O_RDWR, 0600);
	if (fd < 0)
		goto done;
	ok = write(fd, h, sizeof(h)) == sizeof(h) && (!bytes || write(fd, table->entries, bytes) == (ssize_t)bytes)
		&& fsync(fd) == 0 && verify_snapshot(fd, h, table);
	if (close(fd) || !ok || rename(TEMP_PATH, CARD_ID_DATA_PATH))
	{
		unlink(TEMP_PATH);
		ok = false;
	}
	else if (fsync(dir))
	{
		// rename 已发生，不能继续按原内存状态写，也不能拿旧库覆盖。
		table->ready = false;
		ok = false;
	}
	else
		memcpy(table->header, h, sizeof(h));
done:
	close(dir);
	return ok;
}

bool card_file_append(CardTable *table, CardAction action, const CardEntry *entry)
{
	uint8_t *h = table->header;
	// 第一次写入、自动整理都不能覆盖另一个版本的正式库。
	if (!h[0])
	{
		struct stat st;
		if (!lstat(CARD_ID_DATA_PATH, &st) || errno != ENOENT || !card_file_replace(table))
			return false;
	}
	int fd = open(CARD_ID_DATA_PATH, O_RDWR);
	if (fd < 0 || !matches_file(fd, h))
	{
		table->ready = false;
		if (fd >= 0)
			close(fd);
		return false;
	}
	if (get32(h + LOG_COUNT) == CARD_LOG_LIMIT)
	{
		if (close(fd) || !card_file_replace(table))
			return false;
		fd = open(CARD_ID_DATA_PATH, O_RDWR);
		if (fd < 0)
			return false;
	}
	uint8_t next[CARD_HEADER_SIZE];
	memcpy(next, h, sizeof(next));

	// 每笔 32 字节：序号、操作（1 录入/2 单删/3 清户）、16 字节记录、前一笔 CRC、本笔 CRC。
	uint8_t log[CARD_LOG_SIZE];
	uint32_t count = get32(h + LOG_COUNT) + 1;
	put32(log, get32(h + BASE_SEQ) + count);
	put32(log + 4, action + 1);
	memcpy(log + 8, entry, sizeof(*entry));
	put32(log + 24, get32(h + LAST_CRC));
	put32(log + 28, checksum(log, 28));
	put32(next + LOG_COUNT, count);
	put32(next + LAST_CRC, get32(log + 28));
	put32(next + HEAD_CRC, checksum(next, HEAD_CRC));

	uint8_t check[CARD_LOG_SIZE];
	bool ok = pwrite(fd, log, sizeof(log), end_offset(h)) == sizeof(log) && fsync(fd) == 0 &&
		pread(fd, check, sizeof(check), end_offset(h)) == sizeof(check) && !memcmp(check, log, sizeof(check));
	if (ok)
	{
		ok = pwrite(fd, next, sizeof(next), 0) == sizeof(next) && fsync(fd) == 0 && matches_file(fd, next);
		// 提交点异常时先恢复旧边界；恢复不确定则停用卡库，重启后重新校验。
		if (!ok && (pwrite(fd, h, CARD_HEADER_SIZE, 0) != CARD_HEADER_SIZE || fsync(fd) || !matches_file(fd, h)))
			table->ready = false;
	}
	if (close(fd))
	{
		table->ready = false;
		return false;
	}
	if (ok)
		memcpy(h, next, sizeof(next));
	return ok;
}
