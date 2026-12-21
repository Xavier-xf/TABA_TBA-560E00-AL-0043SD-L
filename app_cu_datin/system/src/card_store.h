#ifndef CARD_STORE_H
#define CARD_STORE_H

#include <stdbool.h>
#include "user_data.h"

#define CARDS_PER_UNIT 10
#define CARD_UNIT_LIMIT UNIT_NUMBER_LIMIT
#define CARD_RAW_SIZE 12
#define CARD_ID_SIZE 32
#define CARD_TAG_DIGITS 10

typedef struct
{
	int unit;
	char id[CARD_ID_SIZE];
} CardRecord;

typedef enum
{
	CARD_OK, CARD_NOT_FOUND, CARD_AMBIGUOUS, CARD_DUPLICATE, CARD_FULL, CARD_ERROR
} CardResult;

typedef enum { CARD_ENROLL = 0, CARD_REMOVE_ONE = 1, CARD_REMOVE_UNIT = 2 } CardAction;

void card_id_data_init(void);
int card_count(int unit);
bool card_registered(const char *id);
bool card_tag(const char *id, char *digits);
CardResult card_find(const char *digits, const char *id, CardRecord *match);
CardResult card_update(CardAction action, const CardRecord *record);
bool card_factory_clear(void);

#endif
