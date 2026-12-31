#include "settings_file.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <string.h>
#include <unistd.h>

pthread_mutex_t settings_lock = PTHREAD_MUTEX_INITIALIZER;

// JFFS2 的 rename 分两步链接新名、删除旧名。中断后临时名可能仍指向
// 正式文件，不能直接用 "wb" 截断。先去掉旧临时名，再独占创建新文件。
FILE *settings_create(const char *path)
{
	if (unlink(path) && errno != ENOENT)
		return NULL;
	int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
	if (fd < 0)
		return NULL;
	FILE *fp = fdopen(fd, "wb");
	if (!fp)
		close(fd);
	return fp;
}

bool settings_finish(FILE *fp)
{
	bool ok = !ferror(fp) && fflush(fp) == 0 && fsync(fileno(fp)) == 0;
	return fclose(fp) == 0 && ok;
}

bool settings_read(const char *path, void *value, size_t size)
{
	FILE *fp = fopen(path, "rb");
	if (!fp)
		return false;
	bool ok = fread(value, 1, size, fp) == size && fgetc(fp) == EOF && !ferror(fp);
	return fclose(fp) == 0 && ok;
}

bool settings_matches(const char *path, const void *value, size_t size)
{
	FILE *fp = fopen(path, "rb");
	if (!fp)
		return false;
	const unsigned char *bytes = value;
	unsigned char block[1024];
	bool ok = true;
	while (size && ok)
	{
		size_t n = size < sizeof(block) ? size : sizeof(block);
		ok = fread(block, 1, n, fp) == n && !memcmp(bytes, block, n);
		bytes += n;
		size -= n;
	}
	ok = ok && fgetc(fp) == EOF && !ferror(fp);
	return fclose(fp) == 0 && ok;
}

bool settings_stage(const char *path, const void *value, size_t size)
{
	FILE *fp = settings_create(path);
	if (!fp)
		return false;
	bool written = fwrite(value, 1, size, fp) == size;
	return settings_finish(fp) && written && settings_matches(path, value, size);
}

bool settings_sync_dir(void)
{
	int fd = open(TABA_DATA_DIR, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (fd < 0)
		return false;
	bool ok = fsync(fd) == 0;
	return close(fd) == 0 && ok;
}

FileResult settings_publish(const char *stage, const char *target)
{
	struct stat staged, actual;
	if (lstat(stage, &staged) || !S_ISREG(staged.st_mode))
		return FILE_UNCHANGED;
	if (rename(stage, target))
	{
		// 即便 rename 报错，新名也可能已生效。不能丢弃还需恢复的暂存文件。
		if (lstat(target, &actual) == 0)
		{
			if (actual.st_dev != staged.st_dev || actual.st_ino != staged.st_ino)
				return FILE_UNCHANGED;
		}
		else if (errno == ENOENT)
			return FILE_UNCHANGED;
		fprintf(stderr, "[settings] uncertain rename for %s\n", target);
		return FILE_UNSYNCED;
	}
	if (!settings_sync_dir())
	{
		// rename 已经生效，不能假设旧值仍在，也不能报告持久化成功。
		fprintf(stderr, "[settings] directory sync failed after replacing %s\n", target);
		return FILE_UNSYNCED;
	}
	return FILE_COMMITTED;
}
