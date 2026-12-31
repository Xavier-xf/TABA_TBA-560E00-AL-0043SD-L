#ifndef ROOM_INDEX_H
#define ROOM_INDEX_H

#include <stdbool.h>
#include "user_data.h"

// 仅用于跨板同号提醒，不参与路由、拨号或刷卡。
int room_index_count(const STR_UserData *data, int legacy_count);
bool room_index_contains(int room);
bool room_index_update(unsigned int branch, const unsigned int rooms[4]);

#endif
