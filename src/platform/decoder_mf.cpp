#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include "platform/decoder_internal.h"

namespace {

using MFStartupFn = HRESULT(STDAPICALLTYPE*)(ULONG, DWORD);
using MFShutdownFn = HRESULT(STDAPICALLTYPE*)();
using MFCreateMediaTypeFn = HRESULT(STDAPICALLTYPE*)(IMFMediaType**);
using MFCreateSourceReaderFromByteStreamFn =
    HRESULT(STDAPICALLTYPE*)(IMFByteStream*, IMFAttributes*, IMFSourceReader**);
using MFCreateSourceReaderFromURLFn = HRESULT(STDAPICALLTYPE*)(LPCWSTR, IMFAttributes*,
                                                              IMFSourceReader**);

// Media Foundation is loaded at runtime so the app launches on Windows N/KN
// editions without the optional Media Feature Pack. It is also unloaded as
// soon as the last decoder closes: the full platform starts work-queue worker
// threads, ~150 handles and ~6 MB of private pages that an idle/stopped player
// should not keep alive between tracks.
struct MfApi {
    HMODULE plat = nullptr;
    HMODULE readwrite = nullptr;
    MFStartupFn startup = nullptr;
    MFShutdownFn shutdown = nullptr;
    MFCreateMediaTypeFn create_media_type = nullptr;
    MFCreateSourceReaderFromURLFn create_source_reader_from_url = nullptr;
    MFCreateSourceReaderFromByteStreamFn create_source_reader_from_byte_stream = nullptr;
};

MfApi& mf_api()
{
    static MfApi api;
    return api;
}

std::mutex g_mf_life_mutex;
int g_mf_refs = 0;
bool g_mf_started = false;

void unload_mf_locked()
{
    MfApi& api = mf_api();
    if (api.readwrite) {
        FreeLibrary(api.readwrite);
        api.readwrite = nullptr;
    }
    if (api.plat) {
        FreeLibrary(api.plat);
        api.plat = nullptr;
    }
    api.startup = nullptr;
    api.shutdown = nullptr;
    api.create_media_type = nullptr;
    api.create_source_reader_from_url = nullptr;
    api.create_source_reader_from_byte_stream = nullptr;
}

HRESULT mf_acquire()
{
    std::lock_guard<std::mutex> lock(g_mf_life_mutex);
    if (g_mf_refs > 0) {
        ++g_mf_refs;
        return S_OK;
    }
    MfApi& api = mf_api();
    api.plat = LoadLibraryW(L"MFPlat.dll");
    if (!api.plat)
        return E_FAIL;
    api.startup = reinterpret_cast<MFStartupFn>(
        reinterpret_cast<void*>(GetProcAddress(api.plat, "MFStartup")));
    api.shutdown = reinterpret_cast<MFShutdownFn>(
        reinterpret_cast<void*>(GetProcAddress(api.plat, "MFShutdown")));
    api.create_media_type = reinterpret_cast<MFCreateMediaTypeFn>(
        reinterpret_cast<void*>(GetProcAddress(api.plat, "MFCreateMediaType")));
    if (!api.startup || !api.shutdown || !api.create_media_type) {
        unload_mf_locked();
        return E_FAIL;
    }
    api.readwrite = LoadLibraryW(L"MFReadWrite.dll");
    if (!api.readwrite) {
        unload_mf_locked();
        return E_FAIL;
    }
    api.create_source_reader_from_url = reinterpret_cast<MFCreateSourceReaderFromURLFn>(
        reinterpret_cast<void*>(GetProcAddress(api.readwrite, "MFCreateSourceReaderFromURL")));
    api.create_source_reader_from_byte_stream =
        reinterpret_cast<MFCreateSourceReaderFromByteStreamFn>(reinterpret_cast<void*>(
            GetProcAddress(api.readwrite, "MFCreateSourceReaderFromByteStream")));
    if (!api.create_source_reader_from_url) {
        unload_mf_locked();
        return E_FAIL;
    }
    const HRESULT hr = api.startup(MF_VERSION, MFSTARTUP_FULL);
    if (FAILED(hr)) {
        unload_mf_locked();
        return hr;
    }
    g_mf_refs = 1;
    g_mf_started = true;
    return S_OK;
}

void mf_release()
{
    std::lock_guard<std::mutex> lock(g_mf_life_mutex);
    if (g_mf_refs <= 0)
        return;
    if (--g_mf_refs == 0) {
        if (g_mf_started && mf_api().shutdown)
            mf_api().shutdown();
        g_mf_started = false;
        unload_mf_locked();
    }
}

// Cooperative abort for in-flight audio opens: when a new play request
// supersedes the current one (e.g. the user picks another song while a slow
// network stream open is running), the blocked open unwinds immediately
// instead of holding the player worker for the full network timeout.


// IMFByteStream over WinHTTP with on-demand Range requests, for direct
// googlevideo media URLs. MF's built-in HTTP source downloads/caches
// sequentially: seeking a hours-long MP4 through it stalls for minutes and
// freezes playback. Here Seek() only records the offset; the next Read()
// issues one ranged request at that offset, and sequential reads stream

class MfDecoder final : public AudioDecoder {
public:
    ~MfDecoder() override { close(); }

    bool open(const std::wstring& path, std::wstring& error, const DecoderOpenInfo&) override
    {
        error.clear();
        close();
        if (FAILED(mf_acquire())) {
            error = L"Media Foundation unavailable";
            return false;
        }
        mf_ref_ = true;
        IMFSourceReader* reader = nullptr;
        HRESULT hr = mf_api().create_source_reader_from_url(path.c_str(), nullptr, &reader);
        if (FAILED(hr) || !reader) {
            error = L"Failed to open file";
            return false;
        }
        reader_ = reader;

        // Keep only the first audio stream selected (drops video/other streams).
        reader_->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
        hr = reader_->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), TRUE);
        if (FAILED(hr)) {
            close();
            error = L"No audio stream";
            return false;
        }
        IMFMediaType* native = nullptr;
        hr = reader_->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, &native);
        if (native)
            native->Release();
        if (FAILED(hr)) {
            close();
            error = L"No audio stream";
            return false;
        }

        // Preferred output: 32-bit float. Fall back to 16-bit PCM.
        hr = request_output(MFAudioFormat_Float, 0);
        if (FAILED(hr))
            hr = request_output(MFAudioFormat_PCM, 16);
        if (FAILED(hr)) {
            close();
            error = L"Unsupported audio format";
            return false;
        }

        IMFMediaType* actual = nullptr;
        hr = reader_->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), &actual);
        if (FAILED(hr) || !actual) {
            close();
            error = L"Unsupported audio format";
            return false;
        }
        bool params_ok = read_media_type(actual);
        actual->Release();
        if (!params_ok) {
            close();
            error = L"Unsupported audio format";
            return false;
        }

        // Duration from the presentation attribute (100 ns units).
        fmt_.duration_sec = 0.0;
        PROPVARIANT var;
        ZeroMemory(&var, sizeof(var));
        hr = reader_->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &var);
        if (SUCCEEDED(hr)) {
            LONGLONG hns = 0;
            if (var.vt == VT_UI8)
                hns = static_cast<LONGLONG>(var.uhVal.QuadPart);
            else if (var.vt == VT_I8)
                hns = var.hVal.QuadPart;
            else if (var.vt == VT_UI4)
                hns = static_cast<LONGLONG>(var.ulVal);
            if (hns > 0)
                fmt_.duration_sec = static_cast<double>(hns) / 10000000.0;
        }

        pcm_carry_.clear();
        fifo_.clear();
        fifo_pos_ = 0;
        eof_ = false;
        return true;
    }

    DecodedFormat format() const override { return fmt_; }

    int read(float* out, uint32_t max_frames) override
    {
        if (!reader_ || !out)
            return -1;
        if (max_frames == 0)
            return 0;
        const size_t ch = fmt_.channels;
        if (ch == 0 || frame_bytes_ == 0)
            return -1;
        const size_t need = static_cast<size_t>(max_frames) * ch;
        size_t written = 0;

        for (;;) {
            if (fifo_pos_ < fifo_.size()) {
                size_t avail_floats = fifo_.size() - fifo_pos_;
                size_t remaining = need - written;
                size_t take = std::min(avail_floats, remaining);
                if (take > 0) {
                    std::memcpy(out + written, fifo_.data() + fifo_pos_, take * sizeof(float));
                    fifo_pos_ += take;
                    written += take;
                }
                if (fifo_pos_ == fifo_.size()) {
                    fifo_.clear();
                    fifo_pos_ = 0;
                } else if (fifo_pos_ >= 4096 * ch) {
                    fifo_.erase(fifo_.begin(), fifo_.begin() + static_cast<std::ptrdiff_t>(fifo_pos_));
                    fifo_pos_ = 0;
                }
            }
            if (written >= need)
                break;
            if (eof_)
                break;
            if (!pull_sample())
                return -1;
        }
        return static_cast<int>(written / ch);
    }

    bool seek(double seconds) override
    {
        if (!reader_)
            return false;
        if (!(seconds >= 0.0))
            seconds = 0.0;
        if (fmt_.duration_sec > 0.0 && seconds > fmt_.duration_sec)
            seconds = fmt_.duration_sec;
        double hns_d = seconds * 10000000.0;
        if (hns_d > 9.0e18)
            hns_d = 9.0e18;
        PROPVARIANT var;
        ZeroMemory(&var, sizeof(var));
        var.vt = VT_I8;
        var.hVal.QuadPart = static_cast<LONGLONG>(std::llround(hns_d));
        // The synchronous source reader rejects a seek while internal
        // read-ahead requests are in flight (MF_E_INVALIDREQUEST); flushing
        // clears them. Retry once after the flush, then report failure so
        // the player keeps the current position instead of a dead seek.
        HRESULT hr = reader_->SetCurrentPosition(GUID_NULL, var);
        if (FAILED(hr)) {
            reader_->Flush(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS));
            hr = reader_->SetCurrentPosition(GUID_NULL, var);
        }
        if (FAILED(hr))
            return false;
        pcm_carry_.clear();
        fifo_.clear();
        fifo_pos_ = 0;
        eof_ = false;
        return true;
    }

    void close() override
    {
        if (reader_) {
            reader_->Release();
            reader_ = nullptr;
        }
        pcm_carry_.clear();
        fifo_.clear();
        fifo_pos_ = 0;
        fmt_ = DecodedFormat{};
        is_float_ = true;
        bits_ = 32;
        frame_bytes_ = 0;
        eof_ = false;
        if (mf_ref_) {
            mf_ref_ = false;
            mf_release();
        }
    }

private:
    HRESULT request_output(REFGUID subtype, UINT32 bits)
    {
        IMFMediaType* type = nullptr;
        HRESULT hr = mf_api().create_media_type(&type);
        if (FAILED(hr) || !type)
            return hr;
        type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        type->SetGUID(MF_MT_SUBTYPE, subtype);
        if (bits != 0)
            type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, bits);
        hr = reader_->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, type);
        type->Release();
        return hr;
    }

    bool read_media_type(IMFMediaType* type)
    {
        GUID sub = GUID_NULL;
        if (FAILED(type->GetGUID(MF_MT_SUBTYPE, &sub)))
            return false;
        UINT32 ch = 0;
        UINT32 rate = 0;
        UINT32 bits = 0;
        if (FAILED(type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch)) || ch == 0 || ch > 32)
            return false;
        if (FAILED(type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate)) || rate == 0 || rate > 1536000)
            return false;
        if (FAILED(type->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits)) || bits == 0)
            bits = (sub == MFAudioFormat_Float) ? 32 : 16;

        bool is_float = false;
        if (IsEqualGUID(sub, MFAudioFormat_Float)) {
            if (bits != 32)
                return false;
            is_float = true;
        } else if (IsEqualGUID(sub, MFAudioFormat_PCM)) {
            if (bits != 16 && bits != 32)
                return false;
            is_float = false;
        } else {
            return false;
        }
        fmt_.channels = ch;
        fmt_.sample_rate = rate;
        is_float_ = is_float;
        bits_ = bits;
        frame_bytes_ = ch * (bits / 8);
        return true;
    }

    bool pull_sample()
    {
        for (int guard = 0; guard < 4096; ++guard) {
            DWORD flags = 0;
            LONGLONG timestamp = 0;
            IMFSample* sample = nullptr;
            HRESULT hr = reader_->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, nullptr, &flags,
                                             &timestamp, &sample);
            if (FAILED(hr))
                return false;
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
                IMFMediaType* actual = nullptr;
                if (SUCCEEDED(reader_->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), &actual)) &&
                    actual) {
                    read_media_type(actual);
                    actual->Release();
                }
            }
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
                if (sample)
                    sample->Release();
                eof_ = true;
                return true;
            }
            if (!sample)
                continue; // stream gap / stream tick without data

            IMFMediaBuffer* buffer = nullptr;
            hr = sample->ConvertToContiguousBuffer(&buffer);
            sample->Release();
            if (FAILED(hr) || !buffer)
                return false;

            BYTE* data = nullptr;
            DWORD length = 0;
            hr = buffer->Lock(&data, nullptr, &length);
            if (FAILED(hr)) {
                buffer->Release();
                return false;
            }
            if (data && length > 0)
                append_samples(data, static_cast<size_t>(length));
            buffer->Unlock();
            buffer->Release();
            return true;
        }
        return false;
    }

    void append_samples(const uint8_t* data, size_t bytes)
    {
        const size_t ch = fmt_.channels;
        if (ch == 0 || frame_bytes_ == 0 || bytes == 0)
            return;

        if (!pcm_carry_.empty()) {
            pcm_carry_.insert(pcm_carry_.end(), data, data + bytes);
            data = pcm_carry_.data();
            bytes = pcm_carry_.size();
        }
        const size_t frames = bytes / frame_bytes_;
        const size_t used = frames * frame_bytes_;
        if (frames > 0) {
            size_t base = fifo_.size();
            fifo_.resize(base + frames * ch);
            convert(data, fifo_.data() + base, frames);
        }
        if (!pcm_carry_.empty()) {
            if (used >= pcm_carry_.size())
                pcm_carry_.clear();
            else
                pcm_carry_.erase(pcm_carry_.begin(), pcm_carry_.begin() + static_cast<std::ptrdiff_t>(used));
        } else if (used < bytes) {
            pcm_carry_.assign(data + used, data + bytes);
        }
    }

    void convert(const uint8_t* data, float* dst, size_t frames) const
    {
        const size_t samples = frames * fmt_.channels;
        if (is_float_) {
            std::memcpy(dst, data, samples * sizeof(float));
            for (size_t i = 0; i < samples; ++i) {
                if (!std::isfinite(dst[i]))
                    dst[i] = 0.0f;
            }
        } else if (bits_ == 16) {
            const int16_t* src = reinterpret_cast<const int16_t*>(data);
            for (size_t i = 0; i < samples; ++i)
                dst[i] = static_cast<float>(src[i]) / 32768.0f;
        } else if (bits_ == 32) {
            const int32_t* src = reinterpret_cast<const int32_t*>(data);
            for (size_t i = 0; i < samples; ++i)
                dst[i] = static_cast<float>(static_cast<double>(src[i]) / 2147483648.0);
        } else {
            for (size_t i = 0; i < samples; ++i)
                dst[i] = 0.0f;
        }
    }

    IMFSourceReader* reader_ = nullptr;
    bool mf_ref_ = false;
    DecodedFormat fmt_;
    bool is_float_ = true;
    uint32_t bits_ = 32;
    uint32_t frame_bytes_ = 0;
    bool eof_ = false;
    std::vector<uint8_t> pcm_carry_;
    std::vector<float> fifo_;
    size_t fifo_pos_ = 0; // floats
};

} // namespace

std::unique_ptr<AudioDecoder> make_mf_decoder()
{
    return std::unique_ptr<AudioDecoder>(new MfDecoder());
}
