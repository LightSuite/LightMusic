#include "platform/player.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <mmreg.h>
#include <mmdeviceapi.h>
#include <audioclient.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "platform/action_log.h"
#include "platform/decoder.h"
#include "platform/decoder_internal.h"
#include "platform/util.h"

namespace {

// Log-safe path: stream URLs are cut at the query (signed params are
// per-request noise and carry the egress IP).
std::wstring log_path_of(const std::wstring& path)
{
    const size_t q = path.find(L'?');
    return q == std::wstring::npos ? path : path.substr(0, q);
}

// Local GUID copies so the platform layer does not depend on which GUIDs the
// toolchain's import libraries happen to export.
const GUID kCLSID_MMDeviceEnumerator = {
    0xbcde0395, 0xe52f, 0x467c, { 0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e }
};
const GUID kIID_IMMDeviceEnumerator = {
    0xa95664d2, 0x9614, 0x4f35, { 0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6 }
};
const GUID kIID_IAudioClient = {
    0x1cb9ad4c, 0xdbfa, 0x4c32, { 0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2 }
};
const GUID kIID_IAudioRenderClient = {
    0xf294acfc, 0x3146, 0x4483, { 0xa7, 0xbf, 0xad, 0xdc, 0xa7, 0xc2, 0x60, 0xe2 }
};

const uint32_t kDecodeFrames = 2048;
// Short fades around transport actions (pause/resume, seek, start, next/prev):
// long enough to be heard as a soft transition, short enough to stay snappy.
const int kSoftFadeOutMs = 120;
const int kSoftFadeInMs = 180;

bool path_has_http_scheme(const std::wstring& path)
{
    auto match = [&path](const wchar_t* prefix) {
        const size_t n = wcslen(prefix);
        if (path.size() < n)
            return false;
        for (size_t i = 0; i < n; ++i) {
            wchar_t c = path[i];
            if (c >= L'A' && c <= L'Z')
                c = static_cast<wchar_t>(c - L'A' + L'a');
            if (c != prefix[i])
                return false;
        }
        return true;
    };
    return match(L"http://") || match(L"https://");
}

// Streams (radio/YouTube URLs) cannot be transparently reopened after a
// pause, so only local files are suspended to free the decoder/output while
// paused.
bool is_local_playback_path(const std::wstring& path)
{
    return !path.empty() && !path_has_http_scheme(path) &&
           path.rfind(L"youtube:", 0) != 0;
}

std::wstring extension_lower(const std::wstring& path)
{
    std::wstring name = file_name_of(path);
    size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos || dot + 1 >= name.size())
        return std::wstring();
    std::wstring ext = name.substr(dot + 1);
    for (wchar_t& c : ext) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return ext;
}

bool parse_mix_format(const WAVEFORMATEX* mix, bool& is_float, uint32_t& bits, uint32_t& channels, uint32_t& rate)
{
    if (!mix)
        return false;
    channels = mix->nChannels;
    rate = mix->nSamplesPerSec;
    bits = mix->wBitsPerSample;
    WORD tag = mix->wFormatTag;
    if (tag == WAVE_FORMAT_EXTENSIBLE) {
        if (mix->cbSize < 22)
            return false;
        const WAVEFORMATEXTENSIBLE* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mix);
        tag = static_cast<WORD>(ext->SubFormat.Data1 & 0xFFFFu);
    }
    if (tag == WAVE_FORMAT_IEEE_FLOAT) {
        if (bits != 32)
            return false;
        is_float = true;
    } else if (tag == WAVE_FORMAT_PCM) {
        if (bits != 16 && bits != 32)
            return false;
        is_float = false;
    } else {
        return false;
    }
    if (channels == 0 || channels > 32)
        return false;
    if (rate == 0 || rate > 1536000)
        return false;
    return true;
}

} // namespace

struct Player::Impl {
    // ---- Shared state, protected by m_ ----
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::thread worker_;
    std::thread async_thread_;
    bool quit_ = false;

    PlayerState state_ = PlayerState::Stopped;
    double position_ = 0.0;
    double duration_ = 0.0;
    uint32_t sample_rate_ = 0;
    uint32_t channels_ = 0;
    std::wstring path_;
    std::wstring format_ext_;
    std::wstring error_;
    uint64_t media_seq_ = 0;
    uint64_t error_seq_ = 0;
    bool finished_pending_ = false;
    float volume_ = 0.8f;
    float track_gain_ = 1.0f;
    int fade_ms_ = 0;
    std::wstring next_file_;

    // Async open request (latest wins) and result, under m_.
    bool async_has_req_ = false;
    uint64_t async_req_gen_ = 0;
    std::wstring async_req_path_;
    DecoderOpenInfo async_req_info_;
    bool async_result_ready_ = false;
    std::wstring async_result_path_;
    bool async_result_ok_ = false;
    std::wstring async_result_error_;

    // Play request / response handshake, tagged by request id so a
    // superseding request can never receive the previous request's result.
    std::mutex play_call_m_;
    std::wstring req_play_path_;
    DecoderOpenInfo req_play_info_;
    bool req_play_pending_ = false;
    uint64_t play_req_id_ = 0;
    uint64_t play_done_id_ = 0;
    bool play_done_ = false;
    bool play_ok_ = false;
    std::wstring play_error_;

    // Small control commands consumed by the worker.
    bool req_stop_ = false;
    bool req_seek_ = false;
    double req_seek_sec_ = 0.0;
    // Sticky pause intent: pause() during an in-flight async open must keep
    // the freshly opened file paused (reopening a stream for a seek while
    // paused would otherwise jump back to Playing and position 0).
    bool pending_pause_ = false;

    // ---- Worker-thread-only state ----
    std::unique_ptr<AudioDecoder> decoder_;
    IAudioClient* client_ = nullptr;
    IAudioRenderClient* render_ = nullptr;
    HANDLE audio_event_ = nullptr;
    UINT32 buffer_frames_ = 0;

    bool identity_mode_ = true; // client runs in source float format, WASAPI converts
    bool out_is_float_ = true;
    uint32_t out_bits_ = 32;
    uint32_t out_channels_ = 0;
    uint32_t out_rate_ = 0;
    uint32_t src_channels_ = 0;
    uint32_t src_rate_ = 0;

    std::vector<float> src_fifo_; // interleaved source frames
    size_t src_pos_ = 0;          // float offset into src_fifo_
    std::vector<float> decode_tmp_;
    std::vector<float> mix_scratch_;
    bool decoder_eof_ = false;
    bool decode_failed_ = false;
    bool starved_ = false; // last decode_chunk: producer buffering, no data yet
    double resample_cursor_ = 0.0;
    uint64_t written_frames_ = 0;
    double base_sec_ = 0.0;
    float gain_ = 0.8f;
    uint64_t fade_frames_ = 0; // output frames rendered since start/seek (fade-in clock)
    float soft_lin_ = 0.0f;    // short-fade linear progress 0..1 (shaped with smoothstep)
    float soft_target_ = 1.0f; // 1 = fade in / full, 0 = fade out / silence
    bool pending_seek_ = false;
    double pending_seek_sec_ = 0.0;

    // Local pause-suspend: after a short paused dwell release WASAPI, the
    // decoder (and Media Foundation when it was the last user) so a paused
    // player keeps no audio device handles or decoder buffers; resume reopens
    // the same file and seeks back to the paused position.
    std::wstring current_path_;
    DecoderOpenInfo current_info_;
    bool suspended_ = false;
    double suspended_position_ = 0.0;
    uint64_t paused_since_ms_ = 0;
    int device_recoveries_ = 0; // consecutive reopen attempts for one play request

    uint64_t soft_frames_for(int ms) const
    {
        if (out_rate_ == 0)
            return 1;
        return std::max<uint64_t>(1, static_cast<uint64_t>(ms) * out_rate_ / 1000);
    }

    bool soft_settled() const { return std::fabs(soft_lin_ - soft_target_) < 0.0005f; }

    void start()
    {
        worker_ = std::thread([this]() { worker_main(); });
    }

    void worker_main()
    {
        HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool com_ok = SUCCEEDED(co_hr);
        std::unique_lock<std::mutex> lk(m_);
        for (;;) {
            if (quit_)
                break;
            if (req_play_pending_) {
                std::wstring path = req_play_path_;
                DecoderOpenInfo info = req_play_info_;
                const uint64_t my_id = play_req_id_;
                req_play_pending_ = false;
                req_stop_ = false;
                req_seek_ = false;
                lk.unlock();

                std::wstring err;
                device_recoveries_ = 0;
                bool ok = start_playback(path, err, info);
                lm_log(L"player", std::wstring(ok ? L"open ok " : L"open FAIL ") +
                                     log_path_of(path) +
                                     (ok ? std::wstring() : L" err=" + err));

                lk.lock();
                // Only the still-current request may publish its result and
                // start playback: a timed-out or superseded open that finishes
                // late must be closed instead of playing under the new state.
                const bool still_wanted = play_req_id_ == my_id;
                if (still_wanted) {
                    play_ok_ = ok;
                    play_error_ = err;
                    play_done_id_ = my_id;
                    play_done_ = true;
                }
                cv_.notify_all();
                lk.unlock();
                if (ok && still_wanted) {
                    run_playback();
                } else if (ok) {
                    release_playback();
                    clear_source(true);
                    lk.lock();
                    state_ = PlayerState::Stopped;
                    position_ = 0.0;
                    error_.clear();
                    ++error_seq_;
                    lk.unlock();
                }
                lk.lock();
                continue;
            }
            if (req_stop_) {
                // Already idle: acknowledge the stop request. A pending
                // natural-end notification is kept for take_track_finished().
                req_stop_ = false;
                cv_.notify_all();
            }
            cv_.wait(lk, [this]() { return quit_ || req_play_pending_ || req_stop_; });
        }
        lk.unlock();
        release_playback();
        clear_source(true);
        if (com_ok)
            CoUninitialize();
    }

    // -----------------------------------------------------------------------
    // Resource helpers (worker thread only)

    void release_output()
    {
        if (client_)
            client_->Stop();
        if (render_) {
            render_->Release();
            render_ = nullptr;
        }
        if (client_) {
            client_->Release();
            client_ = nullptr;
        }
        if (audio_event_) {
            CloseHandle(audio_event_);
            audio_event_ = nullptr;
        }
        buffer_frames_ = 0;
    }

    void release_playback()
    {
        release_output();
        decoder_.reset();
    }

    void clear_source(bool release_buffers = false)
    {
        src_fifo_.clear();
        src_pos_ = 0;
        decode_tmp_.clear();
        mix_scratch_.clear();
        if (release_buffers) {
            src_fifo_.shrink_to_fit();
            decode_tmp_.shrink_to_fit();
            mix_scratch_.shrink_to_fit();
        }
        decoder_eof_ = false;
        decode_failed_ = false;
        starved_ = false;
        resample_cursor_ = 0.0;
        written_frames_ = 0;
        base_sec_ = 0.0;
    }

    bool init_output(uint32_t src_rate, uint32_t src_ch, std::wstring& err)
    {
        err.clear();
        release_output();

        IMMDeviceEnumerator* enumerator = nullptr;
        HRESULT hr = CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator,
                                      reinterpret_cast<void**>(&enumerator));
        if (FAILED(hr) || !enumerator) {
            err = L"No audio output device";
            return false;
        }
        IMMDevice* device = nullptr;
        hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        enumerator->Release();
        enumerator = nullptr;
        if (FAILED(hr) || !device) {
            if (device)
                device->Release();
            err = L"No audio output device";
            return false;
        }

        IAudioClient* client = nullptr;
        hr = device->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
        if (FAILED(hr) || !client) {
            device->Release();
            err = L"No audio output device";
            return false;
        }

        const DWORD flags_auto = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                 AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        const REFERENCE_TIME kBufferDuration = 600000; // 60 ms in 100 ns units (snappier pause/seek fades)

        WAVEFORMATEX src_fmt = {};
        src_fmt.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        src_fmt.nChannels = static_cast<WORD>(src_ch);
        src_fmt.nSamplesPerSec = src_rate;
        src_fmt.wBitsPerSample = 32;
        src_fmt.nBlockAlign = static_cast<WORD>(src_ch * 4);
        src_fmt.nAvgBytesPerSec = src_rate * src_ch * 4;
        src_fmt.cbSize = 0;

        bool identity = true;
        bool is_float = true;
        uint32_t bits = 32;
        uint32_t out_ch = src_ch;
        uint32_t out_rate = src_rate;

        // Preferred: shared-mode client in the source format; AUTOCONVERTPCM and
        // the default SRC convert to the device mix format in the audio engine.
        hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags_auto, kBufferDuration, 0, &src_fmt, nullptr);
        if (FAILED(hr)) {
            // Fallback: client in the device mix format, converted in software.
            identity = false;
            client->Release();
            client = nullptr;
            hr = device->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
            if (FAILED(hr) || !client) {
                device->Release();
                err = L"No audio output device";
                return false;
            }
            WAVEFORMATEX* mix = nullptr;
            hr = client->GetMixFormat(&mix);
            if (FAILED(hr) || !mix) {
                if (mix)
                    CoTaskMemFree(mix);
                client->Release();
                device->Release();
                err = L"Failed to initialize audio output";
                return false;
            }
            if (!parse_mix_format(mix, is_float, bits, out_ch, out_rate)) {
                CoTaskMemFree(mix);
                client->Release();
                device->Release();
                err = L"Unsupported audio output format";
                return false;
            }
            hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, kBufferDuration, 0, mix,
                                    nullptr);
            CoTaskMemFree(mix);
            if (FAILED(hr)) {
                client->Release();
                device->Release();
                err = L"Failed to initialize audio output";
                return false;
            }
        }
        device->Release();
        device = nullptr;

        HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!ev) {
            client->Release();
            err = L"Failed to initialize audio output";
            return false;
        }
        hr = client->SetEventHandle(ev);
        if (FAILED(hr)) {
            CloseHandle(ev);
            client->Release();
            err = L"Failed to initialize audio output";
            return false;
        }
        IAudioRenderClient* render = nullptr;
        hr = client->GetService(kIID_IAudioRenderClient, reinterpret_cast<void**>(&render));
        if (FAILED(hr) || !render) {
            CloseHandle(ev);
            client->Release();
            err = L"Failed to initialize audio output";
            return false;
        }
        UINT32 frames = 0;
        hr = client->GetBufferSize(&frames);
        if (FAILED(hr) || frames == 0) {
            render->Release();
            CloseHandle(ev);
            client->Release();
            err = L"Failed to initialize audio output";
            return false;
        }
        // Fill the shared buffer with silence before starting the stream so
        // WASAPI never plays stale/uninitialized frames before the first fade-in.
        BYTE* initial = nullptr;
        if (SUCCEEDED(render->GetBuffer(frames, &initial)) && initial) {
            const size_t bytes_per_frame =
                static_cast<size_t>(out_ch) * (is_float ? 4u : bits / 8u);
            std::memset(initial, 0, static_cast<size_t>(frames) * bytes_per_frame);
            render->ReleaseBuffer(frames, 0);
        }
        hr = client->Start();
        if (FAILED(hr)) {
            render->Release();
            CloseHandle(ev);
            client->Release();
            err = L"Failed to start audio output";
            return false;
        }

        client_ = client;
        render_ = render;
        audio_event_ = ev;
        buffer_frames_ = frames;
        identity_mode_ = identity;
        out_is_float_ = is_float;
        out_bits_ = bits;
        out_channels_ = out_ch;
        out_rate_ = out_rate;
        return true;
    }

    bool start_playback(const std::wstring& path, std::wstring& err,
                         const DecoderOpenInfo& info)
    {
        err.clear();
        release_playback();
        clear_source(true);
        current_path_ = path;
        current_info_ = info;
        suspended_ = false;
        suspended_position_ = 0.0;
        paused_since_ms_ = 0;
        {
            std::lock_guard<std::mutex> lk(m_);
            state_ = PlayerState::Stopped;
            error_.clear();
            ++error_seq_;
            position_ = 0.0;
            duration_ = 0.0;
            sample_rate_ = 0;
            channels_ = 0;
            path_ = path;
            format_ext_ = extension_lower(path);
            ++media_seq_;
            finished_pending_ = false;
            gain_ = volume_ * track_gain_;
            fade_frames_ = 0;
            soft_lin_ = 0.0f;
            soft_target_ = 1.0f;
            pending_seek_ = false;
        }

        std::wstring dec_err;
        std::unique_ptr<AudioDecoder> dec = open_audio_decoder(path, dec_err, info);
        if (!dec) {
            std::lock_guard<std::mutex> lk(m_);
            state_ = PlayerState::Stopped;
            error_ = dec_err.empty() ? L"Failed to open file" : dec_err;
            ++error_seq_;
            return false;
        }
        DecodedFormat fmt = dec->format();
        if (fmt.sample_rate == 0 || fmt.channels == 0 || fmt.channels > 32) {
            dec.reset();
            std::lock_guard<std::mutex> lk(m_);
            state_ = PlayerState::Stopped;
            error_ = L"Unsupported audio format";
            ++error_seq_;
            return false;
        }
        decoder_ = std::move(dec);
        src_rate_ = fmt.sample_rate;
        src_channels_ = fmt.channels;
        {
            std::lock_guard<std::mutex> lk(m_);
            duration_ = fmt.duration_sec > 0.0 ? fmt.duration_sec : 0.0;
            sample_rate_ = fmt.sample_rate;
            channels_ = fmt.channels;
            position_ = 0.0;
        }

        std::wstring out_err;
        if (!init_output(src_rate_, src_channels_, out_err)) {
            decoder_.reset();
            std::lock_guard<std::mutex> lk(m_);
            state_ = PlayerState::Stopped;
            error_ = out_err.empty() ? L"No audio output device" : out_err;
            ++error_seq_;
            return false;
        }
        {
            std::lock_guard<std::mutex> lk(m_);
            state_ = pending_pause_ ? PlayerState::Paused : PlayerState::Playing;
            pending_pause_ = false;
            error_.clear();
            ++error_seq_;
            position_ = 0.0;
            gain_ = volume_ * track_gain_;
            fade_frames_ = 0;
            soft_lin_ = 0.0f;
            soft_target_ = state_ == PlayerState::Playing ? 1.0f : 0.0f;
            pending_seek_ = false;
        }
        return true;
    }

    // -----------------------------------------------------------------------
    // Source FIFO / conversion helpers

    size_t src_frames() const
    {
        if (src_channels_ == 0 || src_pos_ >= src_fifo_.size())
            return 0;
        return (src_fifo_.size() - src_pos_) / src_channels_;
    }

    const float* src_data() const { return src_fifo_.data() + src_pos_; }

    void drop_src_frames(size_t frames)
    {
        if (src_channels_ == 0)
            return;
        src_pos_ += frames * src_channels_;
        if (src_pos_ >= src_fifo_.size()) {
            src_fifo_.clear();
            src_pos_ = 0;
        } else if (src_pos_ >= 16384u * src_channels_) {
            src_fifo_.erase(src_fifo_.begin(), src_fifo_.begin() + static_cast<std::ptrdiff_t>(src_pos_));
            src_pos_ = 0;
        }
    }

    bool decode_chunk()
    {
        if (!decoder_ || decoder_eof_)
            return true;
        size_t need = static_cast<size_t>(kDecodeFrames) * src_channels_;
        if (decode_tmp_.size() < need)
            decode_tmp_.resize(need);
        int got = decoder_->read(decode_tmp_.data(), kDecodeFrames);
        if (got == kDecodeStarved) {
            starved_ = true; // producer still buffering: not EOF, not error
            return true;
        }
        starved_ = false;
        if (got < 0)
            return false;
        if (got == 0) {
            decoder_eof_ = true;
            return true;
        }
        src_fifo_.insert(src_fifo_.end(), decode_tmp_.data(),
                         decode_tmp_.data() + static_cast<size_t>(got) * src_channels_);
        return true;
    }

    float map_channel(const float* frame, uint32_t out_c) const
    {
        if (src_channels_ == out_channels_)
            return frame[out_c];
        if (src_channels_ == 1)
            return frame[0]; // mono -> every output channel
        if (out_channels_ == 1)
            return 0.5f * (frame[0] + frame[1]);
        if (out_c < 2)
            return out_c < src_channels_ ? frame[out_c] : 0.0f; // >2 channels: first two
        if (out_c < src_channels_)
            return frame[out_c];
        return 0.0f;
    }

    UINT32 produce_frames(UINT32 max_out)
    {
        if (max_out == 0 || out_channels_ == 0)
            return 0;
        size_t scratch_need = static_cast<size_t>(max_out) * out_channels_;
        if (mix_scratch_.size() < scratch_need)
            mix_scratch_.resize(scratch_need);
        UINT32 produced = 0;

        if (identity_mode_) {
            while (produced < max_out) {
                size_t avail = src_frames();
                if (avail == 0) {
                    if (decoder_eof_)
                        break;
                    if (!decode_chunk()) {
                        decode_failed_ = true;
                        break;
                    }
                    if (starved_)
                        break;
                    continue;
                }
                size_t take = std::min<size_t>(max_out - produced, avail);
                std::memcpy(mix_scratch_.data() + static_cast<size_t>(produced) * out_channels_, src_data(),
                            take * out_channels_ * sizeof(float));
                drop_src_frames(take);
                produced += static_cast<UINT32>(take);
            }
            return produced;
        }

        // Software linear resampling + channel mapping into the mix format.
        const double ratio = static_cast<double>(src_rate_) / static_cast<double>(out_rate_);
        while (produced < max_out) {
            size_t avail = src_frames();
            bool can = false;
            if (avail >= 1) {
                double cursor = resample_cursor_ > 0.0 ? resample_cursor_ : 0.0;
                size_t idx = static_cast<size_t>(cursor);
                if (idx < avail && (decoder_eof_ || idx + 1 < avail))
                    can = true;
            }
            if (!can) {
                if (decoder_eof_)
                    break;
                if (!decode_chunk()) {
                    decode_failed_ = true;
                    break;
                }
                if (starved_)
                    break;
                continue;
            }
            double cursor = resample_cursor_ > 0.0 ? resample_cursor_ : 0.0;
            size_t idx = static_cast<size_t>(cursor);
            if (idx >= avail)
                idx = avail - 1;
            size_t idx2 = idx + 1 < avail ? idx + 1 : idx;
            double frac = cursor - static_cast<double>(idx);
            if (idx2 == idx)
                frac = 0.0;
            const float* f0 = src_data() + idx * src_channels_;
            const float* f1 = src_data() + idx2 * src_channels_;
            float* dst = mix_scratch_.data() + static_cast<size_t>(produced) * out_channels_;
            for (uint32_t c = 0; c < out_channels_; ++c) {
                float a = map_channel(f0, c);
                float b = map_channel(f1, c);
                dst[c] = a + (b - a) * static_cast<float>(frac);
            }
            ++produced;
            resample_cursor_ = cursor + ratio;
            size_t drop = static_cast<size_t>(resample_cursor_);
            if (drop > 0) {
                avail = src_frames();
                if (drop > avail)
                    drop = avail;
                drop_src_frames(drop);
                resample_cursor_ -= static_cast<double>(drop);
                if (resample_cursor_ < 0.0)
                    resample_cursor_ = 0.0;
            }
        }
        return produced;
    }

    // -----------------------------------------------------------------------
    // Playback loop (worker thread)

    void finish_natural()
    {
        lm_log(L"player", L"track finished naturally");
        release_playback();
        clear_source(true);
        std::lock_guard<std::mutex> lk(m_);
        state_ = PlayerState::Stopped;
        if (duration_ > 0.0)
            position_ = duration_;
        error_.clear();
        ++error_seq_;
        finished_pending_ = true;
        cv_.notify_all();
    }

    void abort_playback(const std::wstring& msg)
    {
        lm_log(L"player", L"abort: " + msg);
        release_playback();
        clear_source(true);
        std::lock_guard<std::mutex> lk(m_);
        state_ = PlayerState::Stopped;
        error_ = msg;
        ++error_seq_;
        finished_pending_ = false;
        cv_.notify_all();
    }

    void fail_device(HRESULT hr)
    {
        if (hr == AUDCLNT_E_DEVICE_INVALIDATED)
            abort_playback(L"Audio output device lost");
        else
            abort_playback(L"Audio playback error");
    }

    // Default output changes (headphones/Bluetooth/USB) invalidate the active
    // WASAPI client. Reopen the output on the new default device and resume at
    // the same position instead of surfacing an error that makes App skip the
    // track. Bounded per play request so a flapping endpoint still terminates.
    bool try_recover_output()
    {
        if (device_recoveries_ >= 4 || current_path_.empty())
            return false;
        ++device_recoveries_;
        double resume_sec = 0.0;
        bool was_paused = false;
        {
            std::lock_guard<std::mutex> lk(m_);
            resume_sec = position_ > 0.0 ? position_ : 0.0;
            if (duration_ > 0.0 && resume_sec > duration_)
                resume_sec = duration_;
            was_paused = state_ == PlayerState::Paused;
            pending_pause_ = was_paused;
        }
        const std::wstring path = current_path_;
        const DecoderOpenInfo info = current_info_;
        std::wstring err;
        if (!start_playback(path, err, info))
            return false;
        if (resume_sec > 0.0 && decoder_ && !decoder_->seek(resume_sec))
            return false;
        clear_source();
        base_sec_ = resume_sec;
        written_frames_ = 0;
        fade_frames_ = 0;
        soft_lin_ = 0.0f;
        soft_target_ = was_paused ? 0.0f : 1.0f;
        std::lock_guard<std::mutex> lk(m_);
        if (state_ != PlayerState::Stopped)
            position_ = resume_sec;
        return true;
    }

    bool handle_device_error(HRESULT hr)
    {
        if (hr == AUDCLNT_E_DEVICE_INVALIDATED && try_recover_output())
            return true;
        fail_device(hr);
        return false;
    }

    void run_playback()
    {
        for (;;) {
            bool quit = false;
            bool new_play = false;
            bool do_stop = false;
            bool do_seek = false;
            double seek_sec = 0.0;
            PlayerState st = PlayerState::Stopped;
            float target_vol = 0.8f;
            float target_gain_mult = 1.0f;
            int fade_ms_snap = 0;
            double duration_snap = 0.0;
            {
                std::lock_guard<std::mutex> lk(m_);
                quit = quit_;
                new_play = req_play_pending_;
                do_stop = req_stop_;
                if (req_seek_) {
                    do_seek = true;
                    seek_sec = req_seek_sec_;
                    req_seek_ = false;
                }
                st = state_;
                target_vol = volume_;
                target_gain_mult = track_gain_;
                fade_ms_snap = fade_ms_;
                duration_snap = duration_;
            }

            if (quit) {
                release_playback();
                clear_source(true);
                return;
            }

            const bool exit_pending = new_play || do_stop;
            const bool have_output = client_ && render_ && decoder_ && out_rate_ > 0;

            auto drain_tail = [&](int max_ms) {
                if (!client_)
                    return;
                const ULONGLONG start = GetTickCount64();
                for (;;) {
                    UINT32 pad = 0;
                    if (FAILED(client_->GetCurrentPadding(&pad)) || pad == 0)
                        break;
                    if (GetTickCount64() - start >= static_cast<ULONGLONG>(max_ms))
                        break;
                    WaitForSingleObject(audio_event_, 4);
                }
            };

            if (exit_pending) {
                if (have_output && st == PlayerState::Playing && soft_lin_ > 0.001f) {
                    soft_target_ = 0.0f;
                    // Fall through: render the short fade-out tail, then exit.
                } else {
                    drain_tail(120);
                    release_playback();
                    clear_source(true);
                    suspended_ = false;
                    suspended_position_ = 0.0;
                    paused_since_ms_ = 0;
                    if (do_stop) {
                        std::lock_guard<std::mutex> lk(m_);
                        state_ = PlayerState::Stopped;
                        position_ = 0.0;
                        error_.clear();
                        ++error_seq_;
                        finished_pending_ = false;
                        req_stop_ = false;
                        cv_.notify_all();
                    }
                    return;
                }
            }

            if (suspended_) {
                if (do_seek) {
                    if (seek_sec < 0.0)
                        seek_sec = 0.0;
                    if (duration_snap > 0.0 && seek_sec > duration_snap)
                        seek_sec = duration_snap;
                    suspended_position_ = seek_sec;
                    std::lock_guard<std::mutex> lk(m_);
                    if (state_ != PlayerState::Stopped)
                        position_ = seek_sec;
                    continue;
                }
                if (st == PlayerState::Playing) {
                    suspended_ = false;
                    paused_since_ms_ = 0;
                    device_recoveries_ = 0;
                    const double resume_sec = suspended_position_;
                    suspended_position_ = 0.0;
                    std::wstring reopen_err;
                    if (!start_playback(current_path_, reopen_err, current_info_)) {
                        std::lock_guard<std::mutex> lk(m_);
                        state_ = PlayerState::Stopped;
                        error_ = reopen_err.empty() ? L"Failed to reopen audio" : reopen_err;
                        ++error_seq_;
                        finished_pending_ = false;
                        cv_.notify_all();
                        return;
                    }
                    if (resume_sec > 0.0 && decoder_ && !decoder_->seek(resume_sec)) {
                        abort_playback(L"Failed to seek audio");
                        return;
                    }
                    clear_source();
                    base_sec_ = resume_sec;
                    written_frames_ = 0;
                    fade_frames_ = 0;
                    soft_lin_ = 0.0f;
                    soft_target_ = 1.0f;
                    std::lock_guard<std::mutex> lk(m_);
                    if (state_ != PlayerState::Stopped)
                        position_ = resume_sec;
                    continue;
                }
                if (st == PlayerState::Stopped)
                    return;
                // Wait for resume/seek/stop/new play instead of polling: the
                // suspended pause state must not wake the worker periodically.
                std::unique_lock<std::mutex> lk(m_);
                cv_.wait(lk, [this]() {
                    return quit_ || req_play_pending_ || req_stop_ || req_seek_ ||
                           state_ == PlayerState::Playing;
                });
                continue;
            }

            if (st != PlayerState::Paused)
                paused_since_ms_ = 0;

            if (!exit_pending && pending_seek_ && soft_settled() && soft_lin_ <= 0.001f) {
                pending_seek_ = false;
                if (decoder_) {
                    const double target = pending_seek_sec_;
                    if (decoder_->seek(target)) {
                        UINT32 pad_before = 0;
                        if (client_)
                            client_->GetCurrentPadding(&pad_before);
                        const double old_tail =
                            out_rate_ > 0 ? static_cast<double>(pad_before) / out_rate_ : 0.0;
                        clear_source();
                        base_sec_ = std::max(0.0, target - old_tail);
                        written_frames_ = pad_before;
                        fade_frames_ = fade_ms_snap > 0 && out_rate_ > 0
                                           ? static_cast<uint64_t>(fade_ms_snap) * out_rate_ / 1000
                                           : 0;
                        soft_lin_ = 0.0f;
                        soft_target_ = st == PlayerState::Playing ? 1.0f : 0.0f;
                        std::lock_guard<std::mutex> lk(m_);
                        if (state_ != PlayerState::Stopped)
                            position_ = target;
                    }
                }
                continue;
            }

            if (!exit_pending && do_seek && decoder_) {
                const bool soft_seek =
                    have_output && st == PlayerState::Playing && soft_lin_ > 0.002f;
                if (soft_seek) {
                    pending_seek_ = true;
                    pending_seek_sec_ = seek_sec;
                    soft_target_ = 0.0f;
                    // Fall through: render the short fade-out before seeking.
                } else {
                    bool ok = decoder_->seek(seek_sec);
                    if (ok) {
                        clear_source();
                        base_sec_ = seek_sec;
                        fade_frames_ = fade_ms_snap > 0 && out_rate_ > 0
                                           ? static_cast<uint64_t>(fade_ms_snap) * out_rate_ / 1000
                                           : 0;
                        if (client_) {
                            client_->Stop();
                            client_->Reset();
                            client_->Start();
                        }
                        soft_lin_ = 0.0f;
                        soft_target_ = st == PlayerState::Playing ? 1.0f : 0.0f;
                        std::lock_guard<std::mutex> lk(m_);
                        if (state_ != PlayerState::Stopped)
                            position_ = seek_sec;
                    }
                    continue;
                }
            }

            if (!client_ || !render_ || !decoder_)
                return;
            if (st == PlayerState::Stopped)
                return;

            if (exit_pending || pending_seek_)
                soft_target_ = 0.0f;
            else if (st == PlayerState::Playing)
                soft_target_ = 1.0f;
            else
                soft_target_ = 0.0f;
            // Starved (no PCM arriving): the fade-out only advances while
            // frames are produced, so force it to settle or a pending
            // seek/exit would never be serviced.
            if (starved_ && (exit_pending || pending_seek_))
                soft_lin_ = 0.0f;

            const bool fading_paused = st == PlayerState::Paused && soft_lin_ > 0.002f;
            if (st == PlayerState::Paused && !fading_paused) {
                const uint64_t now = GetTickCount64();
                if (paused_since_ms_ == 0)
                    paused_since_ms_ = now;
                if (is_local_playback_path(current_path_) &&
                    now - paused_since_ms_ >= 700) {
                    double pos = 0.0;
                    {
                        std::lock_guard<std::mutex> lk(m_);
                        pos = position_;
                    }
                    if (duration_snap > 0.0 && pos > duration_snap)
                        pos = duration_snap;
                    release_playback();
                    clear_source(true);
                    suspended_ = true;
                    suspended_position_ = pos >= 0.0 ? pos : 0.0;
                    paused_since_ms_ = 0;
                    continue;
                }
                UINT32 pad = 0;
                HRESULT hr = client_->GetCurrentPadding(&pad);
                if (FAILED(hr)) {
                    if (handle_device_error(hr))
                        continue;
                    return;
                }
                UINT32 avail = buffer_frames_ > pad ? buffer_frames_ - pad : 0;
                if (avail > 0) {
                    BYTE* dev = nullptr;
                    hr = render_->GetBuffer(avail, &dev);
                    if (FAILED(hr)) {
                        if (handle_device_error(hr))
                            continue;
                        return;
                    }
                    size_t bytes_per_frame = static_cast<size_t>(out_channels_) * (out_is_float_ ? 4u : out_bits_ / 8u);
                    std::memset(dev, 0, static_cast<size_t>(avail) * bytes_per_frame);
                    hr = render_->ReleaseBuffer(avail, 0);
                    if (FAILED(hr)) {
                        if (handle_device_error(hr))
                            continue;
                        return;
                    }
                }
                WaitForSingleObject(audio_event_, 20);
                continue;
            }

            // Playing (or rendering a short fade-out for pause/seek/switch).
            // Once the decoder hit EOF and the source FIFO is empty we only
            // wait for the device buffer to drain, then finish naturally.
            if (decoder_eof_ && src_frames() == 0) {
                if (st == PlayerState::Playing && !exit_pending && !pending_seek_) {
                    UINT32 pad = 0;
                    HRESULT hr = client_->GetCurrentPadding(&pad);
                    if (FAILED(hr)) {
                        if (handle_device_error(hr))
                            continue;
                        return;
                    }
                    if (pad == 0) {
                        finish_natural();
                        return;
                    }
                    WaitForSingleObject(audio_event_, 10);
                    continue;
                }
                soft_lin_ = 0.0f;
                continue;
            }

            if (src_frames() == 0 && !decoder_eof_) {
                if (!decode_chunk()) {
                    abort_playback(L"Failed to decode audio");
                    return;
                }
                if (src_frames() == 0 && decoder_eof_)
                    continue;
            }

            UINT32 pad = 0;
            HRESULT hr = client_->GetCurrentPadding(&pad);
            if (FAILED(hr)) {
                if (handle_device_error(hr))
                    continue;
                return;
            }
            UINT32 avail = buffer_frames_ > pad ? buffer_frames_ - pad : 0;
            if (avail == 0) {
                WaitForSingleObject(audio_event_, 20);
                continue;
            }

            UINT32 produced = produce_frames(avail);
            if (decode_failed_) {
                abort_playback(L"Failed to decode audio");
                return;
            }
            if (produced == 0) {
                if (decoder_eof_ && src_frames() == 0)
                    continue;
                WaitForSingleObject(audio_event_, 5);
                continue;
            }

            BYTE* dev = nullptr;
            hr = render_->GetBuffer(produced, &dev);
            if (FAILED(hr)) {
                if (handle_device_error(hr))
                    continue;
                return;
            }
            const float target = target_vol * target_gain_mult;
            if (std::fabs(target - gain_) < 0.0005f)
                gain_ = target;
            const float gain_diff = target - gain_;
            // Smooth gain changes (ReplayGain arriving, options or volume edits)
            // over ~250 ms instead of snapping across a single buffer.
            const float gain_ramp_frames =
                std::max(1.0f, static_cast<float>(out_rate_) * 0.25f);
            const float step =
                gain_diff == 0.0f
                    ? 0.0f
                    : gain_diff /
                          std::max(static_cast<float>(produced), gain_ramp_frames);
            float g = gain_;
            // Fade envelope: in from playback start, out into the natural
            // end. Manual next/prev/stop stay hard cuts (no crossfade).
            const uint64_t fade_total =
                fade_ms_snap > 0 && out_rate_ > 0
                    ? static_cast<uint64_t>(fade_ms_snap) * out_rate_ / 1000
                    : 0;
            const double fade_sec = static_cast<double>(fade_ms_snap) / 1000.0;
            auto env_at = [&](uint32_t f) -> float {
                if (fade_total == 0)
                    return 1.0f;
                float env = 1.0f;
                if (fade_frames_ + f < fade_total) {
                    env = std::min(env, static_cast<float>(fade_frames_ + f) /
                                            static_cast<float>(fade_total));
                }
                if (duration_snap > 0.0 && out_rate_ > 0) {
                    const double pos_sec =
                        base_sec_ + static_cast<double>(written_frames_ + f) / out_rate_;
                    const double remaining = duration_snap - pos_sec;
                    if (remaining < fade_sec) {
                        env = std::min(env, static_cast<float>(std::max(0.0, remaining / fade_sec)));
                    }
                }
                return env;
            };
            // Short transport fade: smoothstep-shaped ramp towards soft_target_
            // (fade-in on start/resume/after seek, fade-out on pause/seek/switch).
            const float soft_step =
                soft_target_ > soft_lin_
                    ? 1.0f / static_cast<float>(soft_frames_for(kSoftFadeInMs))
                    : 1.0f / static_cast<float>(soft_frames_for(kSoftFadeOutMs));
            float s_lin = soft_lin_;
            auto soft_env = [&]() -> float {
                if (s_lin < soft_target_)
                    s_lin = std::min(soft_target_, s_lin + soft_step);
                else if (s_lin > soft_target_)
                    s_lin = std::max(soft_target_, s_lin - soft_step);
                return s_lin * s_lin * (3.0f - 2.0f * s_lin);
            };

            const uint32_t ch = out_channels_;
            const float* src = mix_scratch_.data();
            // Steady state (no fade ramps running and gain already at target):
            // skip both envelope lambdas and their per-frame branches.
            const bool track_fade_active =
                fade_total > 0 &&
                (fade_frames_ < fade_total ||
                 (duration_snap > 0.0 && out_rate_ > 0 &&
                  base_sec_ + static_cast<double>(written_frames_ + produced) / out_rate_ >
                      duration_snap - fade_sec));
            const bool plain_gain =
                !track_fade_active && soft_lin_ == soft_target_ && gain_ == target;
            if (identity_mode_ || out_is_float_) {
                float* dst = reinterpret_cast<float*>(dev);
                if (plain_gain) {
                    const float gf = target;
                    for (UINT32 f = 0; f < produced; ++f) {
                        for (uint32_t c = 0; c < ch; ++c)
                            dst[static_cast<size_t>(f) * ch + c] =
                                src[static_cast<size_t>(f) * ch + c] * gf;
                    }
                } else {
                    for (UINT32 f = 0; f < produced; ++f) {
                        g += step;
                        const float gf = g * env_at(f) * soft_env();
                        for (uint32_t c = 0; c < ch; ++c)
                            dst[static_cast<size_t>(f) * ch + c] = src[static_cast<size_t>(f) * ch + c] * gf;
                    }
                }
            } else if (out_bits_ == 16) {
                int16_t* dst = reinterpret_cast<int16_t*>(dev);
                for (UINT32 f = 0; f < produced; ++f) {
                    g += step;
                    const float gf = plain_gain ? target : g * env_at(f) * soft_env();
                    for (uint32_t c = 0; c < ch; ++c) {
                        float v = src[static_cast<size_t>(f) * ch + c] * gf;
                        if (v > 1.0f)
                            v = 1.0f;
                        else if (v < -1.0f)
                            v = -1.0f;
                        dst[static_cast<size_t>(f) * ch + c] = static_cast<int16_t>(std::lrintf(v * 32767.0f));
                    }
                }
            } else {
                int32_t* dst = reinterpret_cast<int32_t*>(dev);
                for (UINT32 f = 0; f < produced; ++f) {
                    g += step;
                    const float gf = plain_gain ? target : g * env_at(f) * soft_env();
                    for (uint32_t c = 0; c < ch; ++c) {
                        double v = static_cast<double>(src[static_cast<size_t>(f) * ch + c]) * gf;
                        if (v > 1.0)
                            v = 1.0;
                        else if (v < -1.0)
                            v = -1.0;
                        dst[static_cast<size_t>(f) * ch + c] = static_cast<int32_t>(std::llround(v * 2147483647.0));
                    }
                }
            }
            soft_lin_ = s_lin;
            gain_ = (step == 0.0f) ? target : g;
            fade_frames_ += produced;
            hr = render_->ReleaseBuffer(produced, 0);
            if (FAILED(hr)) {
                if (handle_device_error(hr))
                    continue;
                return;
            }
            written_frames_ += produced;

            UINT32 pad_after = 0;
            if (SUCCEEDED(client_->GetCurrentPadding(&pad_after))) {
                double played = written_frames_ > pad_after
                                    ? static_cast<double>(written_frames_ - pad_after) / static_cast<double>(out_rate_)
                                    : 0.0;
                double pos = base_sec_ + played;
                if (pos < 0.0)
                    pos = 0.0;
                std::lock_guard<std::mutex> lk(m_);
                if (state_ != PlayerState::Stopped && !req_seek_ && !pending_seek_) {
                    if (duration_ > 0.0 && pos > duration_)
                        pos = duration_;
                    position_ = pos;
                }
            }
        }
    }
};

Player::Player() : impl_(new Impl())
{
    impl_->start();
    impl_->async_thread_ = std::thread([this]() { async_open_loop(); });
}

Player::~Player()
{
    {
        std::lock_guard<std::mutex> lk(impl_->m_);
        impl_->quit_ = true;
        impl_->async_has_req_ = false;
    }
    impl_->cv_.notify_all();
    abort_pending_audio_opens();
    // Never join: a worker stuck in a network open/read must not keep the
    // process alive. Detach both threads and leak the Impl so the detached
    // threads keep touching valid memory until process exit reclaims them.
    if (impl_->worker_.joinable())
        impl_->worker_.detach();
    if (impl_->async_thread_.joinable())
        impl_->async_thread_.detach();
    impl_.release();
}

bool Player::play_file(const std::wstring& path, std::wstring& error)
{
    return play_file_sync(path, error, 0, false, {});
}

bool Player::play_file_sync(const std::wstring& path, std::wstring& error, uint64_t async_gen,
                            bool from_async, const DecoderOpenInfo& info)
{
    error.clear();
    std::lock_guard<std::mutex> call_lock(impl_->play_call_m_);
    std::unique_lock<std::mutex> lk(impl_->m_);
    if (impl_->quit_) {
        error = L"Player is shutting down";
        return false;
    }
    if (from_async && async_gen != impl_->async_req_gen_) {
        error = L"Open request superseded";
        return false;
    }
    const uint64_t my_id = ++impl_->play_req_id_;
    impl_->req_play_path_ = path;
    impl_->req_play_info_ = info;
    impl_->req_play_pending_ = true;
    impl_->play_done_ = false;
    impl_->play_ok_ = false;
    impl_->play_error_.clear();
    impl_->req_stop_ = false;
    impl_->req_seek_ = false;
    impl_->cv_.notify_all();
    // Network stream opens (e.g. long YouTube files) can need far longer
    // than a local file to locate the container index; give them room. But
    // never wait out the whole timeout when this async request was
    // superseded by a newer one (user picked another song mid-open).
    const bool is_http = path.rfind(L"http://", 0) == 0 || path.rfind(L"https://", 0) == 0;
    const auto budget = std::chrono::seconds(is_http ? 60 : 15);
    const auto deadline = std::chrono::steady_clock::now() + budget;
    while ((!impl_->play_done_ || impl_->play_done_id_ != my_id) && !impl_->quit_) {
        if (from_async && async_gen != impl_->async_req_gen_)
            break; // superseded: report quickly, the newer open owns the outcome
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline)
            break;
        impl_->cv_.wait_for(lk, std::chrono::milliseconds(50),
                            [this, my_id]() {
                                return (impl_->play_done_ && impl_->play_done_id_ == my_id) ||
                                       impl_->quit_;
                            });
    }
    if (!impl_->play_done_ || impl_->play_done_id_ != my_id) {
        // Abandon the request so a slow open that lands after this failure
        // cannot start playing behind the caller's back.
        if (!impl_->quit_ && impl_->play_req_id_ == my_id) {
            impl_->req_play_pending_ = false;
            ++impl_->play_req_id_;
        }
        error = impl_->quit_ ? L"Player is shutting down" : L"Timed out opening audio file";
        return false;
    }
    if (!impl_->play_ok_) {
        error = impl_->play_error_.empty() ? L"Failed to open file" : impl_->play_error_;
        return false;
    }
    return true;
}

void Player::play_file_async(const std::wstring& path)
{
    play_file_async(path, {});
}

void Player::play_file_async(const std::wstring& path, const DecoderOpenInfo& info)
{
    std::lock_guard<std::mutex> lk(impl_->m_);
    if (impl_->quit_)
        return;
    // An explicit pause() issued after this call decides the start state.
    impl_->pending_pause_ = false;
    // Let any in-flight slow open unwind immediately; the worker picks the
    // latest request right after.
    abort_pending_audio_opens();
    impl_->async_req_path_ = path;
    impl_->async_req_info_ = info;
    ++impl_->async_req_gen_;
    impl_->async_has_req_ = true;
    impl_->async_result_ready_ = false;
    impl_->cv_.notify_all();
}

bool Player::take_async_play_result(std::wstring& path, bool& ok, std::wstring& error)
{
    std::lock_guard<std::mutex> lk(impl_->m_);
    if (!impl_->async_result_ready_)
        return false;
    path = impl_->async_result_path_;
    ok = impl_->async_result_ok_;
    error = impl_->async_result_error_;
    impl_->async_result_ready_ = false;
    return true;
}

void Player::async_open_loop()
{
    for (;;) {
        std::wstring path;
        DecoderOpenInfo info;
        uint64_t gen = 0;
        {
            std::unique_lock<std::mutex> lk(impl_->m_);
            impl_->cv_.wait(lk, [this]() { return impl_->quit_ || impl_->async_has_req_; });
            if (impl_->quit_)
                return;
            path = impl_->async_req_path_;
            info = impl_->async_req_info_;
            gen = impl_->async_req_gen_;
            impl_->async_has_req_ = false;
        }
        std::wstring error;
        const bool ok = play_file_sync(path, error, gen, true, info);
        std::lock_guard<std::mutex> lk(impl_->m_);
        if (impl_->quit_)
            return;
        if (gen == impl_->async_req_gen_) {
            impl_->async_result_ready_ = true;
            impl_->async_result_path_ = path;
            impl_->async_result_ok_ = ok;
            impl_->async_result_error_ = error;
        }
    }
}

void Player::pause()
{
    {
        std::lock_guard<std::mutex> lk(impl_->m_);
        if (impl_->state_ == PlayerState::Playing)
            impl_->state_ = PlayerState::Paused;
        // Sticky: if an async open is in flight, the fresh file starts paused.
        impl_->pending_pause_ = true;
    }
    impl_->cv_.notify_all();
    lm_log(L"player", L"pause");
}

void Player::resume()
{
    {
        std::lock_guard<std::mutex> lk(impl_->m_);
        impl_->pending_pause_ = false;
        if (impl_->state_ == PlayerState::Paused)
            impl_->state_ = PlayerState::Playing;
    }
    impl_->cv_.notify_all();
    lm_log(L"player", L"resume");
}

void Player::stop()
{
    std::unique_lock<std::mutex> lk(impl_->m_);
    if (impl_->quit_)
        return;
    impl_->async_has_req_ = false;
    ++impl_->async_req_gen_;
    impl_->async_result_ready_ = false;
    impl_->pending_pause_ = false;
    abort_pending_audio_opens();
    impl_->req_stop_ = true;
    impl_->cv_.notify_all();
    impl_->cv_.wait_for(lk, std::chrono::milliseconds(250), [this]() {
        return !impl_->req_stop_ && impl_->state_ == PlayerState::Stopped;
    });
}

bool Player::seek(double seconds)
{
    std::lock_guard<std::mutex> lk(impl_->m_);
    if (impl_->state_ == PlayerState::Stopped || impl_->quit_)
        return false;
    if (!(seconds >= 0.0))
        seconds = 0.0;
    if (impl_->duration_ > 0.0 && seconds > impl_->duration_)
        seconds = impl_->duration_;
    impl_->req_seek_ = true;
    impl_->req_seek_sec_ = seconds;
    // Report the destination immediately: the worker only republishes the
    // true position after the (possibly slow) decoder relaunch, and the
    // seek bar would otherwise paint the stale pre-seek position meanwhile.
    impl_->position_ = seconds;
    impl_->cv_.notify_all();
    lm_log(L"player", L"seek to " + std::to_wstring(static_cast<long long>(seconds)) + L"s");
    return true;
}

void Player::set_volume(float volume)
{
    if (!(volume >= 0.0f))
        volume = 0.0f;
    if (volume > 1.0f)
        volume = 1.0f;
    std::lock_guard<std::mutex> lk(impl_->m_);
    impl_->volume_ = volume;
}

float Player::volume() const
{
    std::lock_guard<std::mutex> lk(impl_->m_);
    return impl_->volume_;
}

void Player::set_track_gain(float linear_gain)
{
    if (!(linear_gain >= 0.0f))
        linear_gain = 0.0f;
    if (linear_gain > 8.0f)
        linear_gain = 8.0f;
    std::lock_guard<std::mutex> lk(impl_->m_);
    impl_->track_gain_ = linear_gain;
}

void Player::set_fade_ms(int fade_ms)
{
    if (fade_ms < 0)
        fade_ms = 0;
    std::lock_guard<std::mutex> lk(impl_->m_);
    impl_->fade_ms_ = fade_ms;
}

PlayerInfo Player::info() const
{
    std::lock_guard<std::mutex> lk(impl_->m_);
    PlayerInfo out;
    out.state = impl_->state_;
    out.position_sec = impl_->position_;
    out.duration_sec = impl_->duration_;
    out.sample_rate = impl_->sample_rate_;
    out.channels = impl_->channels_;
    out.bitrate_kbps = 0;
    out.format_ext = impl_->format_ext_;
    out.path = impl_->path_;
    out.error = impl_->error_;
    return out;
}

PlayerFastInfo Player::info_fast() const
{
    std::lock_guard<std::mutex> lk(impl_->m_);
    PlayerFastInfo out;
    out.state = impl_->state_;
    out.position_sec = impl_->position_;
    out.duration_sec = impl_->duration_;
    out.sample_rate = impl_->sample_rate_;
    out.channels = impl_->channels_;
    out.media_seq = impl_->media_seq_;
    out.error_seq = impl_->error_seq_;
    return out;
}

bool Player::take_track_finished()
{
    std::lock_guard<std::mutex> lk(impl_->m_);
    bool result = impl_->finished_pending_;
    impl_->finished_pending_ = false;
    return result;
}

void Player::set_next_file(const std::wstring& path)
{
    std::lock_guard<std::mutex> lk(impl_->m_);
    impl_->next_file_ = path;
}

bool Player::active() const
{
    std::lock_guard<std::mutex> lk(impl_->m_);
    return impl_->state_ != PlayerState::Stopped;
}
