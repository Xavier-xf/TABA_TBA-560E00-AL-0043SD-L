#ifndef FACTORY_RESET_H
#define FACTORY_RESET_H

#include <stdbool.h>

typedef enum
{
	FACTORY_PREPARE,
	FACTORY_CLEAR,
	FACTORY_COMMIT,
	FACTORY_DONE,
	FACTORY_FAILED,  // 未替换卡库，原数据仍可用
	FACTORY_BLOCKED  // 状态待核对，停止写入，不自动重启
} FactoryStage;

FactoryStage factory_reset_step(FactoryStage stage);
bool factory_reset_resume(void);

#endif
