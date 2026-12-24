#pragma once

// Internal decoder contracts shared by decoder.cpp and the backends.

#include <memory>

#include "platform/decoder.h"

extern "C" {
// Implemented in third_party/stb_vorbis_wrap.c (compiled as C).
void* lmVorbisOpen(const wchar_t* path, int* out_rate, int* out_channels, double* out_duration, char* err, int err_cap);
int lmVorbisRead(void* handle, float* out, int max_frames); // >0 frames, 0 EOF, <0 error
int lmVorbisSeek(void* handle, double seconds);             // 1 ok, 0 fail
void lmVorbisClose(void* handle);
}

std::unique_ptr<AudioDecoder> make_mf_decoder();
std::unique_ptr<AudioDecoder> make_vorbis_decoder();
std::unique_ptr<AudioDecoder> make_aiff_decoder();
std::unique_ptr<AudioDecoder> make_wav_decoder();
