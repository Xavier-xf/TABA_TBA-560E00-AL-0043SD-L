#ifndef AUDIO_PLAY_API_H
#define AUDIO_PLAY_API_H
#include "ak_ao.h"
#include <stdbool.h>

typedef struct
{
	long addres;
	int size;
	enum ak_audio_channel_type ch;
	enum ak_audio_sample_rate rate;
	enum ak_audio_type type;
}audio_info;

bool audio_play_init(audio_info* pinfo,int num);

enum audio_play_policy {
	AUDIO_PLAY_NORMAL,
	AUDIO_PLAY_CLICK,
	AUDIO_PLAY_PROTECTED
};

/* Clicks yield to queued or active protected prompts. Other requests replace as usual. */
void audio_play_with_policy(int index, int vol, void (*start_callback)(void),
                            void (*finish_callback)(void), enum audio_play_policy policy);
void audio_play(int index,int vol,void(*start_callback)(void),void(*finish_callback)(void));

bool is_audio_play_ing(void);
/* Includes the estimated end of queued single-frame clicks. */
bool audio_play_busy_or_tail(void);

void audio_play_stop(void);

#endif

