#include "layout_base.h"
#include "room_index.h"
#include <stdlib.h>
#include <string.h>

// 不改变 user_data 的两个数组和文件长度。旧版只用 home_id 的前 count 项。
// 新版把来源、集合长度、版本一起存入空闲尾部，避免与 INI 分两次提交。
// 已有超大索引若占用这段空间则只读，绝不截断旧记录。
enum {
	ROOM_CAPACITY = sizeof(UserData.home_id) / sizeof(UserData.home_id[0]),
	PORTS = BRANCH_NUMBER_MAX * HOME_ID4,
	SOURCES = ROOM_CAPACITY - PORTS - 2,
	COUNT = ROOM_CAPACITY - 2,
	VERSION = ROOM_CAPACITY - 1,
	ROOM_INDEX_V1 = -0x524d0101
};

int room_index_count(const STR_UserData *data, int legacy_count)
{
	if (data->home_id[VERSION] != ROOM_INDEX_V1)
		return legacy_count;
	int count = data->home_id[COUNT];
	return count >= 0 && count <= SOURCES ? count : -1;
}

static int find_room(const int *list, int count, int room)
{
	if (room > 0)
		for (int i = 0; i < count; ++i)
			if (list[i] == room)
				return i;
	return -1;
}

bool room_index_contains(int room)
{
	int count = get_int_conf(SET_HOME_ID_INDEX);
	return count <= ROOM_CAPACITY && find_room(UserData.home_id, count, room) >= 0;
}

bool room_index_update(unsigned int branch, const unsigned int rooms[HOME_ID4])
{
	int count = get_int_conf(SET_HOME_ID_INDEX);
	if (count < 0 || count > SOURCES || branch < 1 || branch > BRANCH_NUMBER_MAX)
		return false;
	int offset = (branch - 1) * HOME_ID4;
	bool tagged = UserData.home_id[VERSION] == ROOM_INDEX_V1;
	if (tagged && !memcmp(UserData.home_id + SOURCES + offset, rooms, HOME_ID4 * sizeof(int)))
		return user_data_check_sync();

	STR_UserData *next = malloc(sizeof(*next));
	if (!next)
		return false;
	*next = UserData;
	int *list = next->home_id;
	int *map = list + SOURCES;
	if (!tagged)
		memset(map, 0, PORTS * sizeof(int));
	int old[HOME_ID4];
	memcpy(old, map + offset, sizeof(old));
	memcpy(map + offset, rooms, sizeof(old));

	// 以完整四路为准，先替换该板再判断旧号是否还有来源（含同板换位）。
	// 没有在已读板上见过的旧版房号继续保留，不推断未读板的地址。
	for (int i = 0; i < HOME_ID4; ++i)
	{
		int at = find_room(list, count, old[i]);
		if (at < 0 || find_room(map, PORTS, old[i]) >= 0)
			continue;
		if (rooms[i] && find_room(list, count, rooms[i]) < 0)
			list[at] = rooms[i];
		else
		{
			memmove(list + at, list + at + 1, (count - at - 1) * sizeof(int));
			list[--count] = 0;
		}
	}
	for (int i = 0; i < HOME_ID4; ++i)
	{
		if (!rooms[i] || find_room(list, count, rooms[i]) >= 0)
			continue;
		if (count == SOURCES)
		{
			free(next);
			return false;
		}
		list[count++] = rooms[i];
	}
	list[COUNT] = count;
	list[VERSION] = ROOM_INDEX_V1;
	bool saved = user_data_save(next);
	free(next);
	return saved;
}
