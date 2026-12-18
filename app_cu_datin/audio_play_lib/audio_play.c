#include "mad.h"
#include "ak_thread.h"
#include "audio_play_api.h"
#include "ak_mem.h"
#include "key_diag.h"
#include <string.h>
#include <stdint.h>
#include <time.h>

extern bool audio_output_tone_open(enum ak_audio_channel_type ch, enum ak_audio_sample_rate rate,
                                   int vol, int gain, struct key_trace *trace);
extern bool audio_output_tone_write(unsigned char *data, int len, int *written, struct key_trace *trace);
extern bool audio_output_tone_flush(void);
extern void audio_output_tone_close(void);
extern unsigned char *rom_base_addres;

struct play_request {
	int index, volume;
	enum audio_play_policy policy;
	void (*start)(void);
	void (*finish)(void);
	struct key_trace *trace;
#if KEY_DIAG
	uint32_t request_us, signal_us;
#endif
};

/* One worker owns the current request. Only the latest pending sound is useful.
 * Never hold this lock over AO, libmad, or an application callback. */
static ak_cond_t audio_play_cond;
static ak_mutex_t audio_play_mutex = PTHREAD_MUTEX_INITIALIZER;
static struct play_request pending = {.index = -1};
static bool active, close_requested;
static enum audio_play_policy active_policy;
static audio_info *audio_play_info;
static int audio_play_number;
static int64_t click_until_ms;

static int64_t monotonic_ms(void)
{
	struct timespec now;
	if(clock_gettime(CLOCK_MONOTONIC, &now) != 0) return -1;
	return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* AO can queue several short clicks. Estimate their end without stalling
 * playback or treating the SDK's reported byte count as a drain signal. */
static void note_click_tail(const audio_info *info)
{
	int64_t now = monotonic_ms();
	if(now < 0 || !info->rate || !info->ch) return;
	int bytes_per_sec = 2 * info->rate * info->ch;
	int ms = (info->size * 1000 + bytes_per_sec - 1) / bytes_per_sec;
	ak_thread_mutex_lock(&audio_play_mutex);
	if(click_until_ms < now) click_until_ms = now;
	click_until_ms += ms;
	ak_thread_mutex_unlock(&audio_play_mutex);
}

bool audio_play_busy_or_tail(void)
{
	ak_thread_mutex_lock(&audio_play_mutex);
	bool busy = active || pending.index >= 0 || (click_until_ms && monotonic_ms() < click_until_ms);
	ak_thread_mutex_unlock(&audio_play_mutex);
	return busy;
}

static bool interrupted(void)
{
	ak_thread_mutex_lock(&audio_play_mutex);
	bool cancel = pending.index >= 0 || close_requested;
	ak_thread_mutex_unlock(&audio_play_mutex);
	return cancel;
}

/* A successful send can leave samples in AO. Keep the worker interruptible
 * through the nominal tail, without waiting on the device from the UI. */
static bool wait_for_tail(struct timespec start, long ms)
{
	start.tv_sec += ms / 1000;
	start.tv_nsec += ms % 1000 * 1000000L;
	if(start.tv_nsec >= 1000000000L)
	{
		start.tv_sec++;
		start.tv_nsec -= 1000000000L;
	}
	ak_thread_mutex_lock(&audio_play_mutex);
	while(pending.index < 0 && !close_requested)
	{
		if(ak_thread_cond_timedwait(&audio_play_cond, &audio_play_mutex, &start) != 0)
			break;
	}
	bool cancel = pending.index >= 0 || close_requested;
	ak_thread_mutex_unlock(&audio_play_mutex);
	return cancel;
}

#if KEY_DIAG
/* Release the audio reference exactly once, including failed or superseded requests. */
static void trace_result(struct play_request *req, const char *result, bool sent)
{
	key_diag_audio_done(req->trace, result, sent);
	req->trace = NULL;
}
#endif

/* Keep local prompts on the click's 16 kHz output. The resource rate still
 * describes the source, including for duration calculations. */
static bool upsample_prompt(const audio_info *info)
{
	return info->rate == AK_AUDIO_SAMPLE_RATE_8000 && info->ch == AUDIO_CHANNEL_MONO;
}

struct interpolator {
	int previous;
	bool started;
};

static void put_sample(unsigned char *out, int sample)
{
	out[0] = sample & 0xff;
	out[1] = (sample >> 8) & 0xff;
}

/* Two output samples per input. Preserve the midpoint across PCM blocks
 * and libmad callbacks. Extend the first sample for the initial half step. */
static void upsample_mono(struct interpolator *state, unsigned char *out, int sample)
{
	int midpoint = state->started ? (state->previous + sample) / 2 : sample;
	put_sample(out, midpoint);
	put_sample(out + 2, sample);
	state->previous = sample;
	state->started = true;
}

static void audio_play_pcm(struct play_request *req, const audio_info *info)
{
	bool convert = upsample_prompt(info);
	struct interpolator state = {0};
	unsigned char converted[4096];
	if(convert && (info->size & 1)) return; /* Incomplete 16-bit sample. */
	unsigned char *data = rom_base_addres + info->addres;
	int offset = 0;
	struct timespec start;
	bool timed = clock_gettime(CLOCK_MONOTONIC, &start) == 0;
#if KEY_DIAG
	bool tone = req->index == key_diag_tone;
#endif
	while(offset < info->size)
	{
		if(interrupted()) break;
		int source_len = info->size - offset;
		int limit = convert ? 2048 : 4096;
		if(source_len > limit) source_len = limit;
		unsigned char *frame = data + offset;
		int len = source_len;
		if(convert)
		{
			for(int i = 0; i < source_len; i += 2)
			{
				int sample = (short)(frame[i] | (frame[i + 1] << 8));
				upsample_mono(&state, converted + 2 * i, sample);
			}
			frame = converted;
			len *= 2;
		}
		int written;
		if(!audio_output_tone_write(frame, len, &written, req->trace))
		{
#if KEY_DIAG
			if(tone)
			{
				KD_INC(KD_WRITE_FAIL);
				trace_result(req, "write_err", false);
			}
#endif
			return;
		}
#if KEY_DIAG
		if(tone)
		{
			if(offset == 0)
			{
				if(!req->trace) KD_ELAPSED(KD_FIRST_US, req->request_us);
				trace_result(req, "submitted", true);
			}
			KD_INC(KD_FRAME);
			key_diag_add(KD_SEND_BYTES, len);
			if(written == 0) KD_INC(KD_ZERO_LEN);
			if(written > 0 && written < len) KD_INC(KD_SHORT);
			if(written > 0) key_diag_add(KD_BYTES, written);
		}
#endif
		/* This SDK can report zero play_pcm_len even on success. */
		offset += source_len;
	}
	if(offset == info->size)
	{
#if KEY_DIAG
		if(tone) KD_INC(KD_COMPLETE);
#endif
		/* Leave a single-frame click queued in AO, as on the original panel.
		 * A following key must not clear its tail or wait for a timer. */
		if(info->size <= 4096)
		{
			if(req->policy == AUDIO_PLAY_CLICK) note_click_tail(info);
			return;
		}
		/* AO is configured for signed 16-bit PCM. Count time spent sending. */
		if(!timed || !info->rate || !info->ch) return;
		long ms = ((long long)info->size * 1000) / (2 * info->rate * info->ch);
		if(!wait_for_tail(start, ms)) return;
#if KEY_DIAG
		if(tone) KD_INC(KD_TAIL_CUT);
#endif
	}
#if KEY_DIAG
	else if(tone) KD_INC(KD_INTERRUPTED);
#endif
	if(offset > 0)
	{
		bool flushed = audio_output_tone_flush();
#if KEY_DIAG
		if(tone) KD_INC(flushed ? KD_FLUSH : KD_FLUSH_FAIL);
#else
		(void)flushed;
#endif
	}
}

typedef struct {
	unsigned char const *start;
	unsigned long length;
	bool convert;
	struct interpolator state;
} mp3_mad;

static enum mad_flow mp3_input(void *data, struct mad_stream *stream)
{
	mp3_mad *buffer = data;
	if(!buffer->length || interrupted()) return MAD_FLOW_STOP;
	mad_stream_buffer(stream, buffer->start, buffer->length);
	buffer->length = 0;
	return MAD_FLOW_CONTINUE;
}

static inline signed int mp3_scale(mad_fixed_t sample)
{
  /* round */
  sample += (1L << (MAD_F_FRACBITS - 16));

  /* clip */
  if (sample >= MAD_F_ONE)
    sample = MAD_F_ONE - 1;
  else if (sample < -MAD_F_ONE)
    sample = -MAD_F_ONE;

  /* quantize */
  return sample >> (MAD_F_FRACBITS + 1 - 16);
}

static enum mad_flow mp3_output(void *data, struct mad_header const *header, struct mad_pcm *pcm)
{
	mp3_mad *buffer = data;
	if(buffer->convert && (pcm->channels != 1 || pcm->samplerate != 8000))
		return MAD_FLOW_STOP;
	unsigned char sample_buffer[4096];
	unsigned size = 0;
	for(unsigned i = 0; i < pcm->length; ++i)
	{
		if(buffer->convert)
		{
			upsample_mono(&buffer->state, sample_buffer + size, mp3_scale(pcm->samples[0][i]));
			size += 4;
		}
		else
		{
			for(unsigned ch = 0; ch < pcm->channels; ++ch)
			{
				put_sample(sample_buffer + size, mp3_scale(pcm->samples[ch][i]));
				size += 2;
			}
		}
		if(size == sizeof(sample_buffer) || i + 1 == pcm->length)
		{
			int written;
			if(interrupted() || !audio_output_tone_write(sample_buffer, size, &written, NULL))
				return MAD_FLOW_STOP;
			size = 0;
		}
	}
	return MAD_FLOW_CONTINUE;
}

static enum mad_flow mp3_error(void *data,struct mad_stream *stream,struct mad_frame *frame)
{
	return MAD_FLOW_CONTINUE;
}

static void audio_play_mp3(const audio_info *info)
{
	mp3_mad buffer = {
		.start = rom_base_addres + info->addres,
		.length = info->size,
		.convert = upsample_prompt(info)
	};
	struct mad_decoder decoder;
	mad_decoder_init(&decoder, &buffer, mp3_input, 0, 0, mp3_output, mp3_error, 0);
	mad_decoder_run(&decoder, MAD_DECODER_MODE_SYNC);
	mad_decoder_finish(&decoder);
	struct timespec now;
	if(clock_gettime(CLOCK_MONOTONIC, &now) == 0 && wait_for_tail(now, 100))
		audio_output_tone_flush();
}

static void audio_play_start(struct play_request *req)
{
	const audio_info *info = &audio_play_info[req->index];
	KD_BEGIN(open_us);
	enum ak_audio_sample_rate rate = upsample_prompt(info) ? AK_AUDIO_SAMPLE_RATE_16000 : info->rate;
	bool opened = audio_output_tone_open(info->ch, rate, req->volume - 80, 5, req->trace);
#if KEY_DIAG
	if(req->index == key_diag_tone)
	{
		KD_ELAPSED(KD_OPEN_US, open_us);
		if(!opened)
		{
			KD_INC(KD_OPEN_FAIL);
			trace_result(req, "open_err", false);
		}
	}
#endif
	if(!opened) return;
	if(interrupted())
	{
#if KEY_DIAG
		if(req->index == key_diag_tone) KD_INC(KD_INTERRUPTED);
#endif
		return;
	}
	if(req->start) req->start();
	if(info->type == AK_AUDIO_TYPE_PCM)
		audio_play_pcm(req, info);
	else
		audio_play_mp3(info);
	/* Finish the old amplifier callback before starting a newer request. */
	if(req->finish) req->finish();
}

static void *audio_play_task(void *arg)
{
	ak_thread_mutex_lock(&audio_play_mutex);
	for(;;)
	{
		while(pending.index < 0 && !close_requested)
			ak_thread_cond_wait(&audio_play_cond, &audio_play_mutex);
		if(close_requested)
		{
			close_requested = false;
			ak_thread_mutex_unlock(&audio_play_mutex);
			audio_output_tone_close();
			ak_thread_mutex_lock(&audio_play_mutex);
			continue;
		}
		struct play_request req = pending;
		pending.index = -1;
		pending.trace = NULL;
		active_policy = req.policy;
		active = true;
		ak_thread_mutex_unlock(&audio_play_mutex);
#if KEY_DIAG
		if(req.index == key_diag_tone)
		{
			KD_INC(KD_WORK);
			key_diag_audio_wake(req.trace, key_diag_us() - req.signal_us);
		}
#endif
		audio_play_start(&req);
#if KEY_DIAG
		if(req.index == key_diag_tone)
		{
			/* A request interrupted before the first write still owns its trace. */
			if(req.trace) trace_result(&req, "interrupted", false);
			KD_INC(KD_END);
			KD_ELAPSED(KD_END_US, req.request_us);
		}
#endif
		ak_thread_mutex_lock(&audio_play_mutex);
		active = false;
	}
	return NULL;
}

bool audio_play_init(audio_info *pinfo, int num)
{
	ak_pthread_t thread_id;
	pthread_condattr_t attr;
	if(!pinfo || num <= 0 || audio_play_info) return false;
	if(pthread_condattr_init(&attr) != 0) return false;
	int err = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
	if(!err) err = pthread_cond_init(&audio_play_cond, &attr);
	pthread_condattr_destroy(&attr);
	if(err) return false;

	audio_play_info = ak_mem_alloc(MODULE_ID_AO, sizeof(audio_info) * num);
	if(audio_play_info)
	{
		memcpy(audio_play_info, pinfo, sizeof(audio_info) * num);
		if(ak_thread_create(&thread_id, audio_play_task, NULL, ANYKA_THREAD_NORMAL_STACK_SIZE, -1) == 0)
		{
			audio_play_number = num;
			return true;
		}
		ak_mem_free(audio_play_info);
		audio_play_info = NULL;
	}
	pthread_cond_destroy(&audio_play_cond);
	return false;
}

void audio_play(int index, int vol, void (*start_callback)(void), void (*finish_callback)(void))
{
	audio_play_with_policy(index, vol, start_callback, finish_callback, AUDIO_PLAY_NORMAL);
}

void audio_play_with_policy(int index, int vol, void (*start_callback)(void),
                            void (*finish_callback)(void), enum audio_play_policy policy)
{
	if(index < 0 || index >= audio_play_number) return;
	KD_BEGIN(begin_us);
	ak_thread_mutex_lock(&audio_play_mutex);
	/* Check both sides of the worker handoff under the request lock. Never
	 * enqueue a deferred click or signal the worker during a protected prompt. */
	if(policy == AUDIO_PLAY_CLICK &&
	   ((pending.index >= 0 && pending.policy == AUDIO_PLAY_PROTECTED) ||
	    (active && !close_requested && active_policy == AUDIO_PLAY_PROTECTED)))
	{
		KD_INC(KD_YIELD_PROMPT);
		ak_thread_mutex_unlock(&audio_play_mutex);
		return;
	}
#if KEY_DIAG
	if(policy == AUDIO_PLAY_PROTECTED) KD_INC(KD_PROTECTED_PROMPT);
	if(index == key_diag_tone)
	{
		KD_INC(KD_REQUEST);
		KD_ELAPSED(KD_LOCK_US, begin_us);
	}
	if(pending.index >= 0 && pending.index == key_diag_tone)
	{
		KD_INC(KD_REPLACED);
		trace_result(&pending, "replaced", false);
	}
	pending.trace = index == key_diag_tone ? key_diag_audio_request(begin_us) : NULL;
	pending.request_us = begin_us;
	pending.signal_us = key_diag_us();
#endif
	pending.index = index;
	pending.policy = policy;
	pending.volume = vol;
	pending.start = start_callback;
	pending.finish = finish_callback;
	ak_thread_cond_signal(&audio_play_cond);
	ak_thread_mutex_unlock(&audio_play_mutex);
}

bool is_audio_play_ing(void)
{
	ak_thread_mutex_lock(&audio_play_mutex);
	bool playing = pending.index >= 0 || (active && !close_requested);
	ak_thread_mutex_unlock(&audio_play_mutex);
	return playing;
}

void audio_play_stop(void)
{
	if(!audio_play_number) return;
	ak_thread_mutex_lock(&audio_play_mutex);
#if KEY_DIAG
	if(pending.index >= 0 && pending.index == key_diag_tone)
	{
		KD_INC(KD_STOPPED);
		trace_result(&pending, "stopped", false);
	}
#endif
	pending.index = -1;
	close_requested = true;
	ak_thread_cond_signal(&audio_play_cond);
	ak_thread_mutex_unlock(&audio_play_mutex);
}
