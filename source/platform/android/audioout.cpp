// platform/audioout.hpp on Android: OpenSL ES, a queue of blocks filled by the mixer as each has played
#include "platform/audioout.hpp"
#include "platform/android/app.hpp"
#include "mwsound/mixer.hpp"
#include "components/debug/debuglog.hpp"

#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>

namespace
{
const int kRate = 44100, kGrain = 1024, kBlocks = 3;
SLObjectItf s_engine = nullptr, s_mix = nullptr, s_player = nullptr;
SLPlayItf s_play = nullptr;
SLAndroidSimpleBufferQueueItf s_queue = nullptr;
s16 s_buf[kBlocks][kGrain * 2];
int s_next = 0;
bool s_on = false;

void more(SLAndroidSimpleBufferQueueItf q, void*)
{
	mixerRender(s_buf[s_next], kGrain, kRate);
	(*q)->Enqueue(q, s_buf[s_next], sizeof(s_buf[0]));
	s_next = (s_next + 1) % kBlocks;
}

bool start()
{
	SLEngineItf engine;
	if (slCreateEngine(&s_engine, 0, nullptr, 0, nullptr, nullptr) != SL_RESULT_SUCCESS || (*s_engine)->Realize(s_engine, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS
		|| (*s_engine)->GetInterface(s_engine, SL_IID_ENGINE, &engine) != SL_RESULT_SUCCESS)
		return false;
	if ((*engine)->CreateOutputMix(engine, &s_mix, 0, nullptr, nullptr) != SL_RESULT_SUCCESS || (*s_mix)->Realize(s_mix, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS)
		return false;
	SLDataLocator_AndroidSimpleBufferQueue from = { SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, kBlocks };
	SLDataFormat_PCM pcm = { SL_DATAFORMAT_PCM, 2, (SLuint32)kRate * 1000, SL_PCMSAMPLEFORMAT_FIXED_16, SL_PCMSAMPLEFORMAT_FIXED_16,
		SL_SPEAKER_FRONT_LEFT | SL_SPEAKER_FRONT_RIGHT, SL_BYTEORDER_LITTLEENDIAN };
	SLDataSource source = { &from, &pcm };
	SLDataLocator_OutputMix to = { SL_DATALOCATOR_OUTPUTMIX, s_mix };
	SLDataSink sink = { &to, nullptr };
	const SLInterfaceID ids[1] = { SL_IID_ANDROIDSIMPLEBUFFERQUEUE };
	const SLboolean need[1] = { SL_BOOLEAN_TRUE };
	if ((*engine)->CreateAudioPlayer(engine, &s_player, &source, &sink, 1, ids, need) != SL_RESULT_SUCCESS
		|| (*s_player)->Realize(s_player, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS
		|| (*s_player)->GetInterface(s_player, SL_IID_PLAY, &s_play) != SL_RESULT_SUCCESS
		|| (*s_player)->GetInterface(s_player, SL_IID_ANDROIDSIMPLEBUFFERQUEUE, &s_queue) != SL_RESULT_SUCCESS)
		return false;
	(*s_queue)->RegisterCallback(s_queue, more, nullptr);
	for (int i = 0; i < kBlocks; i++)
		(*s_queue)->Enqueue(s_queue, s_buf[i], sizeof(s_buf[0]));
	return (*s_play)->SetPlayState(s_play, SL_PLAYSTATE_PLAYING) == SL_RESULT_SUCCESS;
}
}

bool audioOutStart()
{
	if (s_on)
		return true;
	s_on = start();
	if (!s_on)
	{
		logf("audio: OpenSL ES gave no output");
		audioOutStop();
		return false;
	}
	logf("audio: %d Hz stereo, %d blocks of %d samples", kRate, kBlocks, kGrain);
	return true;
}

void audioOutStop()
{
	s_on = false;
	if (s_play)
		(*s_play)->SetPlayState(s_play, SL_PLAYSTATE_STOPPED);
	for (SLObjectItf* o : { &s_player, &s_mix, &s_engine })
	{
		if (*o)
			(**o)->Destroy(*o);
		*o = nullptr;
	}
	s_play = nullptr;
	s_queue = nullptr;
}

void audioOutPause(bool paused)
{
	if (s_on && s_play)
		(*s_play)->SetPlayState(s_play, paused ? SL_PLAYSTATE_PAUSED : SL_PLAYSTATE_PLAYING);
}
