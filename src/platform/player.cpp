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

#include "platform/decoder.h"
#include "platform/util.h"

namespace {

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
    bool quit_ = false;

    PlayerState state_ = PlayerState::Stopped;
    double position_ = 0.0;
    double duration_ = 0.0;
    uint32_t sample_rate_ = 0;
    uint32_t channels_ = 0;
    std::wstring path_;
    std::wstring format_ext_;
    std::wstring error_;
    bool finished_pending_ = false;
    float volume_ = 0.8f;
    std::wstring next_file_;

    // Play request / response handshake.
    std::mutex play_call_m_;
    std::wstring req_play_path_;
    bool req_play_pending_ = false;
    bool play_done_ = false;
    bool play_ok_ = false;
    std::wstring play_error_;

    // Small control commands consumed by the worker.
    bool req_stop_ = false;
    bool req_seek_ = false;
    double req_seek_sec_ = 0.0;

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
    double resample_cursor_ = 0.0;
    uint64_t written_frames_ = 0;
    double base_sec_ = 0.0;
    float gain_ = 0.8f;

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
                req_play_pending_ = false;
                req_stop_ = false;
                req_seek_ = false;
                lk.unlock();

                std::wstring err;
                bool ok = start_playback(path, err);

                lk.lock();
                play_ok_ = ok;
                play_error_ = err;
                play_done_ = true;
                cv_.notify_all();
                lk.unlock();
                if (ok)
                    run_playback();
                lk.lock();
                continue;
            }
            if (req_stop_) {
                // Already idle: acknowledge the stop request. A pending
                // natural-end notification is kept for take_track_finished().
                req_stop_ = false;
                cv_.notify_all();
            }
            cv_.wait_for(lk, std::chrono::milliseconds(50));
        }
        lk.unlock();
        release_playback();
        clear_source();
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

    void clear_source()
    {
        src_fifo_.clear();
        src_pos_ = 0;
        decode_tmp_.clear();
        mix_scratch_.clear();
        decoder_eof_ = false;
        decode_failed_ = false;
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
        const REFERENCE_TIME kBufferDuration = 2000000; // 200 ms in 100 ns units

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

    bool start_playback(const std::wstring& path, std::wstring& err)
    {
        err.clear();
        release_playback();
        clear_source();
        {
            std::lock_guard<std::mutex> lk(m_);
            state_ = PlayerState::Stopped;
            error_.clear();
            position_ = 0.0;
            duration_ = 0.0;
            sample_rate_ = 0;
            channels_ = 0;
            path_ = path;
            format_ext_ = extension_lower(path);
            finished_pending_ = false;
            gain_ = volume_;
        }

        std::wstring dec_err;
        std::unique_ptr<AudioDecoder> dec = open_audio_decoder(path, dec_err);
        if (!dec) {
            std::lock_guard<std::mutex> lk(m_);
            state_ = PlayerState::Stopped;
            error_ = dec_err.empty() ? L"Failed to open file" : dec_err;
            return false;
        }
        DecodedFormat fmt = dec->format();
        if (fmt.sample_rate == 0 || fmt.channels == 0 || fmt.channels > 32) {
            dec.reset();
            std::lock_guard<std::mutex> lk(m_);
            state_ = PlayerState::Stopped;
            error_ = L"Unsupported audio format";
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
            return false;
        }
        {
            std::lock_guard<std::mutex> lk(m_);
            state_ = PlayerState::Playing;
            error_.clear();
            position_ = 0.0;
            gain_ = volume_;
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
        release_playback();
        clear_source();
        std::lock_guard<std::mutex> lk(m_);
        state_ = PlayerState::Stopped;
        if (duration_ > 0.0)
            position_ = duration_;
        error_.clear();
        finished_pending_ = true;
        cv_.notify_all();
    }

    void abort_playback(const std::wstring& msg)
    {
        release_playback();
        clear_source();
        std::lock_guard<std::mutex> lk(m_);
        state_ = PlayerState::Stopped;
        error_ = msg;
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
            }

            if (quit || new_play) {
                release_playback();
                clear_source();
                return;
            }
            if (do_stop) {
                release_playback();
                clear_source();
                {
                    std::lock_guard<std::mutex> lk(m_);
                    state_ = PlayerState::Stopped;
                    position_ = 0.0;
                    error_.clear();
                    finished_pending_ = false;
                    req_stop_ = false;
                }
                cv_.notify_all();
                return;
            }
            if (do_seek && decoder_) {
                bool ok = decoder_->seek(seek_sec);
                if (ok) {
                    clear_source();
                    base_sec_ = seek_sec;
                    if (client_) {
                        client_->Stop();
                        client_->Reset();
                        client_->Start();
                    }
                    std::lock_guard<std::mutex> lk(m_);
                    if (state_ != PlayerState::Stopped)
                        position_ = seek_sec;
                }
                continue;
            }
            if (!client_ || !render_ || !decoder_)
                return;
            if (st == PlayerState::Stopped)
                return;

            if (st == PlayerState::Paused) {
                UINT32 pad = 0;
                HRESULT hr = client_->GetCurrentPadding(&pad);
                if (FAILED(hr)) {
                    fail_device(hr);
                    return;
                }
                UINT32 avail = buffer_frames_ > pad ? buffer_frames_ - pad : 0;
                if (avail > 0) {
                    BYTE* dev = nullptr;
                    hr = render_->GetBuffer(avail, &dev);
                    if (FAILED(hr)) {
                        fail_device(hr);
                        return;
                    }
                    size_t bytes_per_frame = static_cast<size_t>(out_channels_) * (out_is_float_ ? 4u : out_bits_ / 8u);
                    std::memset(dev, 0, static_cast<size_t>(avail) * bytes_per_frame);
                    hr = render_->ReleaseBuffer(avail, 0);
                    if (FAILED(hr)) {
                        fail_device(hr);
                        return;
                    }
                }
                WaitForSingleObject(audio_event_, 20);
                continue;
            }

            // Playing. Once the decoder hit EOF and the source FIFO is empty we
            // only wait for the device buffer to drain, then finish naturally.
            if (decoder_eof_ && src_frames() == 0) {
                UINT32 pad = 0;
                HRESULT hr = client_->GetCurrentPadding(&pad);
                if (FAILED(hr)) {
                    fail_device(hr);
                    return;
                }
                if (pad == 0) {
                    finish_natural();
                    return;
                }
                WaitForSingleObject(audio_event_, 10);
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
                fail_device(hr);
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
                fail_device(hr);
                return;
            }
            const float target = target_vol;
            float g = gain_;
            const float step = (target - g) / static_cast<float>(produced);
            const uint32_t ch = out_channels_;
            const float* src = mix_scratch_.data();
            if (identity_mode_ || out_is_float_) {
                float* dst = reinterpret_cast<float*>(dev);
                for (UINT32 f = 0; f < produced; ++f) {
                    g += step;
                    for (uint32_t c = 0; c < ch; ++c)
                        dst[static_cast<size_t>(f) * ch + c] = src[static_cast<size_t>(f) * ch + c] * g;
                }
            } else if (out_bits_ == 16) {
                int16_t* dst = reinterpret_cast<int16_t*>(dev);
                for (UINT32 f = 0; f < produced; ++f) {
                    g += step;
                    for (uint32_t c = 0; c < ch; ++c) {
                        float v = src[static_cast<size_t>(f) * ch + c] * g;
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
                    for (uint32_t c = 0; c < ch; ++c) {
                        double v = static_cast<double>(src[static_cast<size_t>(f) * ch + c]) * g;
                        if (v > 1.0)
                            v = 1.0;
                        else if (v < -1.0)
                            v = -1.0;
                        dst[static_cast<size_t>(f) * ch + c] = static_cast<int32_t>(std::llround(v * 2147483647.0));
                    }
                }
            }
            gain_ = target;
            hr = render_->ReleaseBuffer(produced, 0);
            if (FAILED(hr)) {
                fail_device(hr);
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
                if (state_ != PlayerState::Stopped) {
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
}

Player::~Player()
{
    {
        std::lock_guard<std::mutex> lk(impl_->m_);
        impl_->quit_ = true;
    }
    impl_->cv_.notify_all();
    if (impl_->worker_.joinable())
        impl_->worker_.join();
}

bool Player::play_file(const std::wstring& path, std::wstring& error)
{
    error.clear();
    std::lock_guard<std::mutex> call_lock(impl_->play_call_m_);
    std::unique_lock<std::mutex> lk(impl_->m_);
    if (impl_->quit_) {
        error = L"Player is shutting down";
        return false;
    }
    impl_->req_play_path_ = path;
    impl_->req_play_pending_ = true;
    impl_->play_done_ = false;
    impl_->play_ok_ = false;
    impl_->play_error_.clear();
    impl_->req_stop_ = false;
    impl_->req_seek_ = false;
    impl_->cv_.notify_all();
    bool done = impl_->cv_.wait_for(lk, std::chrono::seconds(15), [this]() { return impl_->play_done_; });
    if (!done) {
        error = L"Timed out opening audio file";
        return false;
    }
    if (!impl_->play_ok_) {
        error = impl_->play_error_.empty() ? L"Failed to open file" : impl_->play_error_;
        return false;
    }
    return true;
}

void Player::pause()
{
    std::lock_guard<std::mutex> lk(impl_->m_);
    if (impl_->state_ == PlayerState::Playing)
        impl_->state_ = PlayerState::Paused;
}

void Player::resume()
{
    std::lock_guard<std::mutex> lk(impl_->m_);
    if (impl_->state_ == PlayerState::Paused)
        impl_->state_ = PlayerState::Playing;
}

void Player::stop()
{
    std::unique_lock<std::mutex> lk(impl_->m_);
    if (impl_->quit_)
        return;
    impl_->req_stop_ = true;
    impl_->cv_.notify_all();
    impl_->cv_.wait_for(lk, std::chrono::seconds(2), [this]() {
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
    impl_->cv_.notify_all();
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
