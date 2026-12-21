#ifndef SWIPING_CARD_H
#define SWIPING_CARD_H

#include "card_store.h"

typedef enum { READER_DOOR, READER_BLOCKED, READER_ENROLL, READER_TAG } ReaderMode;

void swiping_card_event_detect(int card_fd_serial);
void card_reader_route(ReaderMode mode, int unit);
bool card_reader_take(CardRecord *event);

#endif
