/* Offline only. Build with card_store.c and card_file.c; never link into the device UI. */
#include "card_file.h"
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bool export_legacy(const CardTable *table, const char *path)
{
	// Never modify the input, overwrite a backup or silently drop a unit.
	int fd = open(path, O_CREAT | O_EXCL | O_RDWR, 0600);
	if (fd < 0)
		return false;
	FILE *fp = fdopen(fd, "w+b");
	if (!fp)
	{
		close(fd);
		unlink(path);
		return false;
	}
	unsigned char used[CARD_UNIT_LIMIT] = {0};
	bool ok = ftruncate(fd, CARD_LEGACY_BYTES) == 0;
	for (unsigned i = 0; ok && i < table->count; ++i)
	{
		const CardEntry *entry = &table->entries[i];
		int unit = card_unit(entry);
		char slot[CARD_ID_SIZE];
		card_encode(entry->raw, slot);
		long index = unit * CARDS_PER_UNIT + used[unit]++;
		ok = fseek(fp, index * CARD_ID_SIZE, SEEK_SET) == 0 && fwrite(slot, sizeof(slot), 1, fp) == 1;
	}
	CardTable check = {0};
	bool legacy = false;
	ok = ok && fflush(fp) == 0 && fsync(fd) == 0 && fseek(fp, 0, SEEK_SET) == 0 &&
		card_file_read(fp, &check, &legacy) && legacy && table->count == check.count &&
		!memcmp(table->units, check.units, sizeof(used)) && (!table->count ||
		!memcmp(table->entries, check.entries, table->count * sizeof(CardEntry)));
	free(check.entries);
	if (fclose(fp) || !ok)
	{
		unlink(path);
		return false;
	}
	return true;
}

int main(int argc, char **argv)
{
	if (argc != 2 && argc != 3)
	{
		fprintf(stderr, "Usage: %s INPUT_COPY [NEW_LEGACY_FILE]\n", argv[0]);
		return 2;
	}
	FILE *fp = fopen(argv[1], "rb");
	CardTable table = {0};
	bool legacy = false;
	bool ok = fp && card_file_read(fp, &table, &legacy);
	if (fp && fclose(fp))
		ok = false;
	if (!ok)
		fprintf(stderr, "Cannot read or validate the database. No export.\n");
	else
	{
		printf("%s: %u cards\n", legacy ? "legacy" : "compact-v2", table.count);
		if (argc == 3)
		{
			ok = !legacy && export_legacy(&table, argv[2]);
			if (ok)
				puts("Verified legacy export for the 20261221111445 baseline.");
			else
				fprintf(stderr, "Export failed. Need compact input, free space and an unused output path.\n");
		}
	}
	free(table.entries);
	return ok ? 0 : 1;
}
