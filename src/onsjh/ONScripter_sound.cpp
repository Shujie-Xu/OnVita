/* -*- C++ -*-
 * 
 *  ONScripter_sound.cpp - Methods for playing sound
 *
 *  Copyright (c) 2001-2018 Ogapee. All rights reserved.
 *            (C) 2014-2019 jh10001 <jh10001@live.cn>
 *
 *  ogapee@aqua.dti2.ne.jp
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include "ONScripter.h"
#include "Utils.h"
#include "Perf.h"
#include <new>
#include <vorbis/vorbisfile.h>
#if defined(LINUX)
#include <signal.h>
#endif

#if defined(USE_AVIFILE)
#include "AVIWrapper.h"
#endif

extern bool ext_music_play_once_flag;

extern "C"{
    extern void musicFinishCallback();
    extern Uint32 SDLCALL cdaudioCallback( Uint32 interval, void *param );
}
extern void midiCallback( int sig );
extern SDL_TimerID timer_cdaudio_id;

extern SDL_TimerID timer_bgmfade_id;
extern "C" Uint32 SDLCALL bgmfadeCallback( Uint32 interval, void *param );

#define TMP_MUSIC_FILE "tmp.mus"

// An Ogg Vorbis file decoded into a sample by a thread, most of it while the
// sample plays: decoding a spoken line whole takes a Vita a few tenths of a
// second, in which nothing else can happen. The mixer reads the sample as the
// thread writes it, and hears silence if it ever gets ahead.
struct WaveStream {
    unsigned char *data;
    ogg_int64_t length, at;
    OggVorbis_File file;
    SDL_AudioStream *converter;
    Mix_Chunk *chunk;
    Uint32 filled;
    SDL_Thread *thread;
    SDL_atomic_t stopped;

    // Takes the data, unless it returns NULL for what it cannot decode so.
    static WaveStream *open(unsigned char *data, long length, const SDL_AudioSpec &to)
    {
        static const ov_callbacks callbacks = {
            [](void *out, size_t size, size_t count, void *self) -> size_t {
                WaveStream *s = (WaveStream*)self;
                size_t n = size ? SDL_min(count, (size_t)(s->length - s->at) / size) : 0;
                memcpy(out, s->data + s->at, n * size);
                s->at += n * size;
                return n;
            },
            [](void *self, ogg_int64_t offset, int whence) -> int {
                WaveStream *s = (WaveStream*)self;
                ogg_int64_t at = offset + (whence == SEEK_CUR ? s->at : whence == SEEK_END ? s->length : 0);
                if (at < 0 || at > s->length) return -1;
                s->at = at;
                return 0;
            },
            NULL,
            [](void *self) -> long { return ((WaveStream*)self)->at; }
        };
        WaveStream *s = new WaveStream();
        s->data = data;
        s->length = length;
        if (ov_open_callbacks(s, &s->file, NULL, 0, callbacks) != 0){
            s->data = NULL;
            delete s;
            return NULL;
        }
        const vorbis_info *info = ov_info(&s->file, -1);
        ogg_int64_t frames = ov_pcm_total(&s->file, -1);
        // Chained files may change format midway, and more than two channels need reordering: left to the mixer.
        if (frames > 0 && ov_streams(&s->file) == 1 && info->channels <= 2) s->converter = SDL_NewAudioStream(AUDIO_S16SYS, info->channels, info->rate, to.format, to.channels, to.freq);
        const Uint32 frame = SDL_AUDIO_BITSIZE(to.format) / 8 * to.channels;
        const Uint32 size = frames > 0 ? (frames * to.freq / info->rate + 1) * frame : 0;
        Uint8 *samples = s->converter ? (Uint8*)SDL_malloc(size) : NULL;
        if (samples) s->chunk = (Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
        if (!s->chunk){
            SDL_free(samples);
            ov_clear(&s->file);
            s->data = NULL;
            delete s;
            return NULL;
        }
        memset(samples, 0, size); // silence in every format a Vita mixes
        *s->chunk = {1, samples, size, MIX_MAX_VOLUME}; // allocated, so Mix_FreeChunk() frees the samples
        const Uint32 ahead = to.freq / 4 * frame;
        bool more = true;
        while (more && s->filled < ahead) more = s->decode();
        if (more) s->thread = SDL_CreateThreadWithStackSize([](void *self){
            WaveStream *s = (WaveStream*)self;
            while (!SDL_AtomicGet(&s->stopped) && s->decode());
            return 0;
        }, "sound", 256 * 1024, s);
        return s;
    }

    // Whether there is more of the sample to decode.
    bool decode()
    {
        char pcm[4096];
        int section;
        long n = ov_read(&file, pcm, sizeof(pcm), SDL_BYTEORDER == SDL_BIG_ENDIAN, 2, 1, &section);
        if (n == OV_HOLE) return true;
        if (n > 0) SDL_AudioStreamPut(converter, pcm, n);
        else SDL_AudioStreamFlush(converter);
        int got = SDL_AudioStreamGet(converter, chunk->abuf + filled, chunk->alen - filled);
        if (got > 0) filled += got;
        return n > 0 && filled < chunk->alen;
    }

    // Leaves the sample to whoever plays it.
    ~WaveStream()
    {
        SDL_AtomicSet(&stopped, 1);
        if (thread) SDL_WaitThread(thread, NULL);
        if (converter) SDL_FreeAudioStream(converter);
        if (chunk) ov_clear(&file);
        delete[] data;
    }
};

int ONScripter::playSound(const char *filename, int format, bool loop_flag, int channel)
{
    if ( !audio_open_flag ) return SOUND_NONE;

    long length = script_h.cBR->getFileLength( filename );
    if (length == 0) return SOUND_NONE;
    if (!mode_wave_demo_flag &&
        ((skip_mode & SKIP_NORMAL) || ctrl_pressed_status) && (format & SOUND_CHUNK) &&
        ((channel < ONS_MIX_CHANNELS) || (channel == MIX_WAVE_CHANNEL))) {
           return SOUND_NONE;
    }

    unsigned char *buffer;

    if (format & SOUND_MUSIC && 
        length == music_buffer_length &&
        music_buffer ){
        buffer = music_buffer;
    }
    else{
        buffer = new(std::nothrow) unsigned char[length];
        if (buffer == NULL){
            utils::printError("failed to load [%s] because file size [%lu] is too large.\n", filename, length);
            return SOUND_NONE;
        }
        perf::Scope scope(perf::SOUND_READ);
        script_h.cBR->getFile( filename, buffer );
    }
    
    if (format & SOUND_MUSIC){
#if SDL_MIXER_MAJOR_VERSION >= 2
        music_info = Mix_LoadMUS_RW( SDL_RWFromMem( buffer, length ), 0);
#else
        music_info = Mix_LoadMUS_RW(SDL_RWFromMem(buffer, length));
#endif
        if (music_info == NULL) {
            utils::printError("can't load music \"%s\": %s\n", filename, Mix_GetError());
        }
        Mix_VolumeMusic( music_volume );
        if ( Mix_PlayMusic( music_info, (music_play_loop_flag&&music_loopback_offset==0.0)?-1:0 ) == 0 ){
            music_buffer = buffer;
            music_buffer_length = length;
            return SOUND_MUSIC;
        }
        Mix_HookMusicFinished(musicFinishCallback);
    }
    
    if (format & SOUND_CHUNK){
        WaveStream *stream;
        Mix_Chunk *chunk;
        {
            perf::Scope scope(perf::SOUND_DECODE);
            stream = WaveStream::open(buffer, length, audio_format);
            chunk = stream ? stream->chunk : Mix_LoadWAV_RW(SDL_RWFromMem(buffer, length), 1);
        }
        if (chunk == NULL) {
            utils::printError("can't load chunk \"%s\": %s\n", filename, Mix_GetError());
        }
        if (playWave(chunk, format, loop_flag, channel) == 0){
            wave_stream[channel] = stream;
            if (!stream) delete[] buffer;
            return SOUND_CHUNK;
        }
    }

    /* check WMA */
    if ( buffer[0] == 0x30 && buffer[1] == 0x26 &&
         buffer[2] == 0xb2 && buffer[3] == 0x75 ){
        delete[] buffer;
        return SOUND_OTHER;
    }

    if (format & SOUND_MIDI){
        FILE *fp;
        if ( (fp = fopen(TMP_MUSIC_FILE, "wb", true)) == NULL){
            utils::printError("can't open temporaly MIDI file %s\n", TMP_MUSIC_FILE);
        }
        else{
            fwrite(buffer, 1, length, fp);
            fclose( fp );
            ext_music_play_once_flag = !loop_flag;
            if (playMIDI(loop_flag) == 0){
                delete[] buffer;
                return SOUND_MIDI;
            }
        }
    }

    delete[] buffer;
    
    return SOUND_OTHER;
}

void ONScripter::playCDAudio()
{
    if ( cdaudio_flag ){
    }
    else{
        char filename[256];
        sprintf( filename, "cd\\track%2.2d.mp3", current_cd_track );
        int ret = playSound( filename, SOUND_MUSIC, cd_play_loop_flag );
        if (ret == SOUND_MUSIC) return;

        sprintf( filename, "cd\\track%2.2d.ogg", current_cd_track );
        ret = playSound( filename, SOUND_MUSIC, cd_play_loop_flag );
        if (ret == SOUND_MUSIC) return;

        sprintf( filename, "cd\\track%2.2d.wav", current_cd_track );
        ret = playSound( filename, SOUND_MUSIC|SOUND_CHUNK, cd_play_loop_flag, MIX_BGM_CHANNEL );
    }
}

int ONScripter::playWave(Mix_Chunk *chunk, int format, bool loop_flag, int channel)
{
    if (!chunk) return -1;

    Mix_Pause( channel );
    freeWave( channel );
    wave_sample[channel] = chunk;

    if      (channel == 0)               Mix_Volume( channel, voice_volume * MIX_MAX_VOLUME / 100 );
    else if (channel == MIX_BGM_CHANNEL) Mix_Volume( channel, music_volume * MIX_MAX_VOLUME / 100 );
    else                                 Mix_Volume( channel, se_volume * MIX_MAX_VOLUME / 100 );

    if ( !(format & SOUND_PRELOAD) )
        Mix_PlayChannel( channel, wave_sample[channel], loop_flag?-1:0 );

    return 0;
}

void ONScripter::freeWave(int channel)
{
    delete wave_stream[channel];
    wave_stream[channel] = NULL;
    if ( wave_sample[channel] ) Mix_FreeChunk( wave_sample[channel] );
    wave_sample[channel] = NULL;
}

int ONScripter::playMIDI(bool loop_flag)
{
    Mix_SetMusicCMD(midi_cmd);
    
    char midi_filename[256];
    sprintf(midi_filename, "%s%s", save_dir?save_dir:archive_path, TMP_MUSIC_FILE);
    if ((midi_info = Mix_LoadMUS(midi_filename)) == NULL) return -1;

    int midi_looping = loop_flag ? -1 : 0;

#if defined(LINUX)
    signal(SIGCHLD, midiCallback);
    if (midi_cmd) midi_looping = 0;
#endif
    
    Mix_VolumeMusic(music_volume);
    Mix_PlayMusic(midi_info, midi_looping);
    current_cd_track = -2; 
    
    return 0;
}

#if defined(PSV)
// refered from https://github.com/SonicMastr/Vita-Media-Player/blob/main/src/avplayer/avplayer.c
#include <malloc.h>
#include <vitasdk.h>
#define FRAMEBUFFER_ALIGNMENT  0x100000 // 0x40000
#define ALIGN(x, a) (((x) + ((a) - 1)) & ~((a) - 1))
static void *memalloc(void *p, uint32_t alignment, uint32_t size) 
{
	return memalign(alignment, size);
}

static void dealloc(void *p, void *ptr) 
{
	free(ptr);
}

static void *gpu_alloc(void *p, uint32_t alignment, uint32_t size) 
{
	void *base = NULL;
	if (alignment < FRAMEBUFFER_ALIGNMENT) 
    {
		alignment = FRAMEBUFFER_ALIGNMENT;
	}
	size = ALIGN(size, alignment);
#ifdef SYS_APP_MODE
	size = ALIGN(size, 1024 * 1024);
	SceUID memblock = sceKernelAllocMemBlock("Video Memblock", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, size, NULL);
#else
	SceKernelAllocMemBlockOpt opt;
	memset(&opt, 0, sizeof(opt));
	opt.size = sizeof(SceKernelAllocMemBlockOpt);
	opt.attr = SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_ALIGNMENT;
	opt.alignment = alignment;
	SceUID memblock = sceKernelAllocMemBlock("avcblodk", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, size, NULL);
#endif
	sceKernelGetMemBlockBase(memblock, &base);
	int res = sceGxmMapMemory(base, size, SCE_GXM_MEMORY_ATTRIB_RW);
    // printf("## alloc_gpu %p memblock=%x, sceGxmMapMemory res=%x, base=%x, align=0x%x, size=0x%x\n", p, memblock, res, base, alignment, size);
	return base;
}

static void gpu_dealloc(void *p, void *ptr) 
{
	SceUID memblock = sceKernelFindMemBlockByAddr(ptr, 0);
	sceKernelFreeMemBlock(memblock);
}

SceAvPlayerHandle g_avplayer = -1;
static int aacaudio_thread(unsigned int args, void* arg)
{
    static volatile int audio_vol = 32767;
	int ch = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, 1024, 48000, SCE_AUDIO_OUT_MODE_STEREO);
    printf("## sceAudioOutOpenPort %d\n", ch);
	sceAudioOutSetConfig(ch, -1, -1, (SceAudioOutMode)-1);
	
	SceAvPlayerFrameInfo audio_frame;
	memset(&audio_frame, 0, sizeof(SceAvPlayerFrameInfo));
	
	// Setting audio channel volume
	int vol_stereo[] = {audio_vol, audio_vol};
	sceAudioOutSetVolume(ch, (SceAudioOutChannelFlag)(SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH), vol_stereo);
	
	while (g_avplayer) 
    {
		if (sceAvPlayerIsActive(g_avplayer)) 
        {
			if (sceAvPlayerGetAudioData(g_avplayer, &audio_frame))
            {
				sceAudioOutSetConfig(ch, -1, audio_frame.details.audio.sampleRate, 
                    audio_frame.details.audio.channelCount == 1 ? 
                        SCE_AUDIO_OUT_MODE_MONO : SCE_AUDIO_OUT_MODE_STEREO);
				sceAudioOutOutput(ch, audio_frame.pData);
			} 
            else 
            {
				sceKernelDelayThread(1000);
			}
		} 
        else 
        {
			sceKernelDelayThread(1000);
		}
	}
	
	return sceKernelExitDeleteThread(0);
}

#endif

int ONScripter::playAVC(const char *filename, bool click_flag, bool loop_flag)
{
    int ret = 0, _res = 0;
    SDL_Log("## ONScripter::playAVC %s, click_flag=%d, loop_flag=%d\n", filename, click_flag, loop_flag);
#if defined(PSV)
    // checkout the video path
    SceUID fd = -1;
    static char path[256];
    static char basename[256];
    strcpy(basename, filename);
    char *cur = strrchr(basename, '.');
    if(cur) *cur='\0';

    snprintf(path, sizeof(path), "%s%s.mp4", archive_path, basename);
    fd = sceIoOpen(path, SCE_O_RDONLY, 0777);
    if(fd <= 0)
    {
        snprintf(path, sizeof(path), "%s%s", archive_path, filename);
        fd = sceIoOpen(path, SCE_O_RDONLY, 0777);
    }
    if(fd>=0) sceIoClose(fd);

    // initialize the video player
    SDL_Texture *texture = NULL;
    SDL_Rect dst_rect = {
        (960 - screen_device_width)/2, 
        (544 - screen_device_height)/2, 
        screen_device_width, screen_device_height};
    SceAvPlayerInitData avplayer_init;
    SceAvPlayerFrameInfo frameinfo;
    SceUID audio_thread;
    
    memset(&avplayer_init, 0, sizeof(SceAvPlayerInitData));
    avplayer_init.memoryReplacement.allocate = memalloc;
    avplayer_init.memoryReplacement.deallocate = dealloc;
    avplayer_init.memoryReplacement.allocateTexture = gpu_alloc;
    avplayer_init.memoryReplacement.deallocateTexture = gpu_dealloc;
    avplayer_init.basePriority = 0xA0;
	avplayer_init.numOutputVideoFrameBuffers = 2;
    // avplayer_init.debugLevel = 3; //  for debug player
	avplayer_init.autoStart = true;
    _res = sceSysmoduleLoadModule(SCE_SYSMODULE_AVPLAYER);
    SDL_Log("## sceSysmoduleLoadModule res=0x%08x\n", _res);
    if(_res < 0) goto playAVC_end;
    g_avplayer = sceAvPlayerInit(&avplayer_init);
    SDL_Log("## sceAvPlayerInit handle=%p\n", g_avplayer);
    _res = sceAvPlayerAddSource(g_avplayer, path);
    SDL_Log("## sceAvPlayerAddSource [%s] res=0x%08x\n", path, _res);
    if(_res < 0) goto playAVC_end;
    
    // decode the video
    sceAvPlayerSetLooping(g_avplayer, loop_flag);
	sceAvPlayerSetTrickSpeed(g_avplayer, 100);
    sceKernelDelayThread(1000); // must have audio thread
    audio_thread = sceKernelCreateThread("Vid Audio Thread", 
        &aacaudio_thread, 0x10000100, 0x10000, 0, 0, NULL);
    sceKernelStartThread(audio_thread, 0, NULL);
    while(sceAvPlayerIsActive(g_avplayer))
    {
        if(sceAvPlayerGetVideoData(g_avplayer, &frameinfo))
        {
            int w = frameinfo.details.video.width;
            int h = frameinfo.details.video.height;
            uint64_t time = frameinfo.timeStamp;
            uint8_t *framebuf = frameinfo.pData;

            if(!texture)
            {
                texture = SDL_CreateTexture(renderer, 
                    SDL_PIXELFORMAT_YV12, SDL_TEXTUREACCESS_STREAMING, w, h);
            }
            void *pixels = NULL;
            int pitch = 0;
            SDL_LockTexture(texture, NULL, &pixels, &pitch);
            memcpy(pixels, framebuf, w*h + w*h/4 + w*h/4); // for yuv420p, in seperate plane
            SDL_UnlockTexture(texture);
            SDL_RenderClear(renderer);
            SDL_RenderCopy(renderer, texture, NULL, &dst_rect);
            SDL_RenderPresent(renderer);
        }
        if(click_flag)
        {
            SDL_Event event;
            while(SDL_PollEvent(&event))
            {
                if(event.type == SDL_JOYBUTTONDOWN)
                {
                     // press cross or start to skip video
                    Uint8 button = event.jbutton.button;
                    if(button == 2 || button == 11)
                        goto playAVC_end;
                }
            }
        }
    }
    ret = 0;
playAVC_end:
    if(g_avplayer>0)  sceAvPlayerClose(g_avplayer);
    if(g_avplayer) g_avplayer = 0;
    if(texture) SDL_DestroyTexture(texture);
#endif
    return ret;
}

int ONScripter::playMPEG(const char *filename, bool click_flag, bool loop_flag)
{
    unsigned long length = script_h.cBR->getFileLength( filename );
    if (length == 0){
        utils::printError(" *** can't find file [%s] ***\n", filename );
        return 0;
    }

    int ret = 0;
    utils::printError( "mpegplay command is disabled.\n" );

    return ret;
}

int ONScripter::playAVI( const char *filename, bool click_flag )
{
    unsigned long length = script_h.cBR->getFileLength( filename );
    if (length == 0){
        utils::printError( " *** can't find file [%s] ***\n", filename );
        return 0;
    }

    utils::printError( "avi command is disabled.\n" );

    return 0;
}

void ONScripter::stopBGM( bool continue_flag )
{
    removeBGMFadeEvent();
    if (timer_bgmfade_id) SDL_RemoveTimer( timer_bgmfade_id );
    timer_bgmfade_id = NULL;
    mp3fadeout_duration_internal = 0;

    if ( wave_sample[MIX_BGM_CHANNEL] ){
        Mix_Pause( MIX_BGM_CHANNEL );
        freeWave( MIX_BGM_CHANNEL );
    }

    if ( music_info ){
        ext_music_play_once_flag = true;
        Mix_HaltMusic();
        Mix_FreeMusic( music_info );
        music_info = NULL;
    }

    if ( midi_info ){
        ext_music_play_once_flag = true;
        Mix_HaltMusic();
        Mix_FreeMusic( midi_info );
        midi_info = NULL;
    }

    if ( !continue_flag ){
        setStr( &music_file_name, NULL );
        music_play_loop_flag = false;
        if (music_buffer){
            delete[] music_buffer;
            music_buffer = NULL;
        }

        setStr( &midi_file_name, NULL );
        midi_play_loop_flag = false;

        current_cd_track = -1;
    }
}

void ONScripter::stopAllDWAVE()
{
    for (int ch=0; ch<ONS_MIX_CHANNELS ; ch++)
        if ( wave_sample[ch] ){
            Mix_Pause( ch );
            freeWave( ch );
        }
}

void ONScripter::playClickVoice()
{
    if      ( clickstr_state == CLICK_NEWPAGE ){
        if ( clickvoice_file_name[CLICKVOICE_NEWPAGE] )
            playSound(clickvoice_file_name[CLICKVOICE_NEWPAGE], 
                      SOUND_CHUNK, false, MIX_WAVE_CHANNEL);
    }
    else if ( clickstr_state == CLICK_WAIT ){
        if ( clickvoice_file_name[CLICKVOICE_NORMAL] )
            playSound(clickvoice_file_name[CLICKVOICE_NORMAL], 
                      SOUND_CHUNK, false, MIX_WAVE_CHANNEL);
    }
}
