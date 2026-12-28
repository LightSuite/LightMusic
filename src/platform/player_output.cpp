#include "platform/player_internal.h"

#include <objbase.h>
#include <mmdeviceapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>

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

} // namespace

namespace player_internal {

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

} // namespace player_internal

// ---------------------------------------------------------------------------
// Resource helpers (worker thread only)

void Player::Impl::release_output()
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

bool Player::Impl::init_output(uint32_t src_rate, uint32_t src_ch, std::wstring& err)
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
        if (!player_internal::parse_mix_format(mix, is_float, bits, out_ch, out_rate)) {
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

// ---------------------------------------------------------------------------
// Source FIFO / conversion helpers

size_t Player::Impl::src_frames() const
{
    if (src_channels_ == 0 || src_pos_ >= src_fifo_.size())
        return 0;
    return (src_fifo_.size() - src_pos_) / src_channels_;
}

const float* Player::Impl::src_data() const { return src_fifo_.data() + src_pos_; }

void Player::Impl::drop_src_frames(size_t frames)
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

bool Player::Impl::decode_chunk()
{
    if (!decoder_ || decoder_eof_)
        return true;
    size_t need = static_cast<size_t>(player_internal::kDecodeFrames) * src_channels_;
    if (decode_tmp_.size() < need)
        decode_tmp_.resize(need);
    int got = decoder_->read(decode_tmp_.data(), player_internal::kDecodeFrames);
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

float Player::Impl::map_channel(const float* frame, uint32_t out_c) const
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

UINT32 Player::Impl::produce_frames(UINT32 max_out)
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
