#include "ak_ao.h"
#include <stdbool.h>
#include "ak_thread.h"
#include "key_diag.h"

static int audio_output_handle_id = -1;

static enum ak_audio_sample_rate auido_output_rate = AK_AUDIO_SAMPLE_RATE_64000;
static enum ak_audio_channel_type audio_ouput_channel = AUDIO_CHANNEL_RESERVED;

static bool audio_output_settings_valid = false;
static int audio_output_volume;
static int audio_output_gain;
static ak_mutex_t audio_output_mutex = PTHREAD_MUTEX_INITIALIZER;
/* Raw audio and video share AO. A later non-tone open/write revokes tone cleanup. */
static bool tone_owner;

static bool audio_output_devices_open(enum ak_audio_channel_type ch,enum ak_audio_sample_rate rate)
{
	struct ak_audio_out_param param;
	param.dev_id = DEV_DAC;
	param.pcm_data_attr.channel_num = ch;
	param.pcm_data_attr.sample_bits = AK_AUDIO_SMPLE_BIT_16;
	param.pcm_data_attr.sample_rate = rate;
	printf("=============>>%d \n\r",param.dev_id);
	int handle_id = -1;
	if (ak_ao_open(&param, &handle_id) != 0)
	{
		return false;
	}
	audio_output_handle_id = handle_id;
	return true;
}
static bool audio_output_restart_devices(enum ak_audio_channel_type ch,enum ak_audio_sample_rate rate)
{
	struct ak_audio_out_param param;
	param.dev_id = DEV_DAC;
	param.pcm_data_attr.channel_num = ch;
	param.pcm_data_attr.sample_bits = AK_AUDIO_SMPLE_BIT_16;
	param.pcm_data_attr.sample_rate = rate;
	return ak_ao_reset_params(audio_output_handle_id, &param)?false:true;
}
static bool audio_output_devices_open_check(void)
{
	return (audio_output_handle_id == -1)?false:true;
}
/* 调用方持有 audio_output_mutex。 */
static void audio_output_devices_close(void)
{
	tone_owner = false;
	if (audio_output_devices_open_check())
	{
		ak_ao_close(audio_output_handle_id);
		audio_output_handle_id = -1;
	}
	audio_output_settings_valid = false;
	auido_output_rate = AK_AUDIO_SAMPLE_RATE_64000;
	audio_ouput_channel = AUDIO_CHANNEL_RESERVED;
}

static bool audio_output_volume_set(int vol,int gain)
{
	/* 同一输出配置下连续播放按键音，不重复设置音量或切换 DAC 音源。 */
	if (((!audio_output_settings_valid || gain != audio_output_gain) && ak_ao_set_gain(audio_output_handle_id, gain) != 0) ||
	    ((!audio_output_settings_valid || vol != audio_output_volume) && ak_ao_set_volume(audio_output_handle_id, vol) != 0) ||
	    (!audio_output_settings_valid && ak_ao_set_speaker(audio_output_handle_id, 1) != 0))
	{
		audio_output_settings_valid = false;
		return false;
	}
	audio_output_gain = gain;
	audio_output_volume = vol;
	audio_output_settings_valid = true;
	return true;
}




static bool output_open(enum ak_audio_channel_type ch, enum ak_audio_sample_rate rate,
                        int vol, int gain, bool tone, struct key_trace *trace)
{
	KD_BEGIN(begin);
	ak_thread_mutex_lock(&audio_output_mutex);
	bool opened = audio_output_devices_open_check();
	bool change = !opened || auido_output_rate != rate || audio_ouput_channel != ch;
#if KEY_DIAG
	KD_BEGIN(locked);
	struct key_ao config = { .from_hz = opened ? auido_output_rate : 0, .to_hz = rate,
	                         .change = change, .lock_us = locked - begin };
#endif
	bool configured = true;
	if(change)
	{
		audio_output_settings_valid = false;
		configured = opened ? audio_output_restart_devices(ch, rate) : audio_output_devices_open(ch, rate);
		if(configured)
		{
			auido_output_rate = rate;
			audio_ouput_channel = ch;
		}
		else
		{
			/* reset 失败后驱动可能仍保留旧格式，下一次必须重新打开。 */
			audio_output_devices_close();
		}
	}
	KD_BEGIN(settings);
	if(configured) configured = audio_output_volume_set(vol, gain);
	tone_owner = configured && tone;
#if KEY_DIAG
	config.format_us = settings - locked;
	config.settings_us = key_diag_us() - settings;
	config.ok = configured;
#endif
	ak_thread_mutex_unlock(&audio_output_mutex);
#if KEY_DIAG
	key_diag_audio_config(trace, &config);
#endif
	return configured;
}

bool audio_output_open(enum ak_audio_channel_type ch,enum ak_audio_sample_rate rate,int vol,int gain)
{
	return output_open(ch, rate, vol, gain, false, NULL);
}

bool audio_output_tone_open(enum ak_audio_channel_type ch, enum ak_audio_sample_rate rate,
                            int vol, int gain, struct key_trace *trace)
{
	return output_open(ch, rate, vol, gain, true, trace);
}

static bool output_write(unsigned char *data, int len, int *written, bool tone,
                         struct key_trace *trace)
{
	*written = 0;
	ak_thread_mutex_lock(&audio_output_mutex);
	if(!tone) tone_owner = false;
	bool ok = audio_output_devices_open_check() && (!tone || tone_owner);
	if(ok)
	{
#if KEY_DIAG
		uint32_t start = trace ? key_diag_us() : 0;
#endif
		ok = ak_ao_send_frame(audio_output_handle_id, data, len, written) == 0;
#if KEY_DIAG
		if(trace)
		{
			uint32_t end = key_diag_us();
			struct ak_dev_buf_status buf = {0};
			bool known = ok && ak_ao_get_buf_status(audio_output_handle_id, &buf) == 0;
			key_diag_audio_send(trace, start, end, known ? buf.buf_total_len : -1,
			                    known ? buf.buf_remain_len : -1, ok ? key_diag_us() - end : 0, ok);
		}
#endif
	}
	ak_thread_mutex_unlock(&audio_output_mutex);
	return ok;
}

bool audio_output_write(unsigned char *data, int len)
{
	int written;
	return output_write(data, len, &written, false, NULL);
}

bool audio_output_tone_write(unsigned char *data, int len, int *written, struct key_trace *trace)
{
	return output_write(data, len, written, true, trace);
}

bool audio_output_tone_flush(void)
{
	ak_thread_mutex_lock(&audio_output_mutex);
	bool ok = tone_owner && ak_ao_clear_frame_buffer(audio_output_handle_id) == 0;
	ak_thread_mutex_unlock(&audio_output_mutex);
	return ok;
}

void audio_output_tone_close(void)
{
	ak_thread_mutex_lock(&audio_output_mutex);
	if(tone_owner) audio_output_devices_close();
	ak_thread_mutex_unlock(&audio_output_mutex);
}

bool audio_output_close(void)
{
	ak_thread_mutex_lock(&audio_output_mutex);
	audio_output_devices_close();
	ak_thread_mutex_unlock(&audio_output_mutex);
	return true;
}


