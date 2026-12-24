/* C wrapper around the vendored stb_vorbis decoder for LightMusic.
 * Compiled by build.bat with gcc; keeps stb_vorbis.c unmodified and exposes a
 * tiny handle-based API to the C++ decoder wrapper. */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#define _WIN32
#endif
#include <windows.h>

#include "stb_vorbis.c"

typedef struct LmVorbis {
    stb_vorbis* v;
    int channels;
    int rate;
    double duration;
} LmVorbis;

static void lm_set_err(char* err, int err_cap, const char* msg)
{
    if (err && err_cap > 0)
        snprintf(err, (size_t)err_cap, "%s", msg ? msg : "");
}

/* ASCII path: open through stb_vorbis_open_filename with a UTF-8 copy. Any
 * non-ASCII path goes through _wfopen + stb_vorbis_open_file so Unicode file
 * names work on Windows regardless of the ANSI code page. */
static stb_vorbis* lm_open_wide(const wchar_t* path, int* out_error)
{
    int ascii = 1;
    const wchar_t* p;
    for (p = path; *p; ++p) {
        if (*p > 0x7f) {
            ascii = 0;
            break;
        }
    }
    if (ascii) {
        int len = WideCharToMultiByte(CP_UTF8, 0, path, -1, NULL, 0, NULL, NULL);
        if (len > 0) {
            char* utf8 = (char*)malloc((size_t)len);
            if (utf8) {
                stb_vorbis* v = NULL;
                if (WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8, len, NULL, NULL) > 0)
                    v = stb_vorbis_open_filename(utf8, out_error, NULL);
                free(utf8);
                return v;
            }
        }
    }
    {
        FILE* f = _wfopen(path, L"rb");
        if (!f) {
            if (out_error)
                *out_error = VORBIS_file_open_failure;
            return NULL;
        }
        stb_vorbis* v = stb_vorbis_open_file(f, TRUE, out_error, NULL);
        if (!v)
            fclose(f);
        return v;
    }
}

void* lmVorbisOpen(const wchar_t* path, int* out_rate, int* out_channels, double* out_duration, char* err, int err_cap)
{
    stb_vorbis* v;
    stb_vorbis_info info;
    LmVorbis* h;
    int error = 0;
    unsigned int total;

    if (err && err_cap > 0)
        err[0] = '\0';
    if (out_rate)
        *out_rate = 0;
    if (out_channels)
        *out_channels = 0;
    if (out_duration)
        *out_duration = 0.0;
    if (!path || !path[0]) {
        lm_set_err(err, err_cap, "Failed to open file");
        return NULL;
    }

    v = lm_open_wide(path, &error);
    if (!v) {
        char msg[128];
        snprintf(msg, sizeof(msg), "Failed to open Vorbis stream (error %d)", error);
        lm_set_err(err, err_cap, msg);
        return NULL;
    }

    info = stb_vorbis_get_info(v);
    if (info.channels <= 0 || info.sample_rate <= 0) {
        stb_vorbis_close(v);
        lm_set_err(err, err_cap, "Unsupported Vorbis stream");
        return NULL;
    }

    h = (LmVorbis*)calloc(1, sizeof(LmVorbis));
    if (!h) {
        stb_vorbis_close(v);
        lm_set_err(err, err_cap, "Out of memory");
        return NULL;
    }
    h->v = v;
    h->channels = info.channels;
    h->rate = info.sample_rate;

    total = stb_vorbis_stream_length_in_samples(v);
    if (total > 0)
        h->duration = (double)total / (double)h->rate;
    else
        h->duration = 0.0;

    if (out_rate)
        *out_rate = h->rate;
    if (out_channels)
        *out_channels = h->channels;
    if (out_duration)
        *out_duration = h->duration;
    return h;
}

int lmVorbisRead(void* handle, float* out, int max_frames)
{
    LmVorbis* h = (LmVorbis*)handle;
    int frames;
    if (!h || !h->v || !out)
        return -1;
    if (max_frames <= 0)
        return 0;
    if (max_frames > INT_MAX / h->channels)
        max_frames = INT_MAX / h->channels;
    if (max_frames <= 0)
        return -1;
    frames = stb_vorbis_get_samples_float_interleaved(h->v, h->channels, out, max_frames * h->channels);
    if (frames < 0)
        return -1;
    return frames;
}

int lmVorbisSeek(void* handle, double seconds)
{
    LmVorbis* h = (LmVorbis*)handle;
    unsigned int target;
    unsigned int total;
    if (!h || !h->v || seconds < 0.0)
        return 0;
    if (seconds > 1.0e9)
        seconds = 1.0e9;
    target = (unsigned int)(seconds * (double)h->rate + 0.5);
    total = stb_vorbis_stream_length_in_samples(h->v);
    if (total > 0 && target >= total)
        target = total - 1; /* decode the final frame, then hit EOF naturally */
    return stb_vorbis_seek(h->v, target) ? 1 : 0;
}

void lmVorbisClose(void* handle)
{
    LmVorbis* h = (LmVorbis*)handle;
    if (!h)
        return;
    if (h->v)
        stb_vorbis_close(h->v);
    free(h);
}
