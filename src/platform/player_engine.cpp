#include "platform/player_internal.h"

#include <objbase.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

#include "platform/action_log.h"
#include "platform/decoder_internal.h"
#include "platform/util.h"

namespace player_internal {

// Log-safe path: stream URLs are cut at the query (signed params are
// per-request noise and carry the egress IP).
std::wstring log_path_of(const std::wstring& path)
{
    const size_t q = path.find(L'?');
    return q == std::wstring::npos ? path : path.substr(0, q);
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

} // namespace player_internal

uint64_t Player::Impl::soft_frames_for(int ms) const
{
    if (out_rate_ == 0)
        return 1;
    return std::max<uint64_t>(1, static_cast<uint64_t>(ms) * out_rate_ / 1000);
}

bool Player::Impl::soft_settled() const { return std::fabs(soft_lin_ - soft_target_) < 0.0005f; }

void Player::Impl::start()
{
    worker_ = std::thread([this]() { worker_main(); });
}

void Player::Impl::worker_main()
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
            bool ok = start_playback(path, err, info);
            lm_log(L"player", std::wstring(ok ? L"open ok " : L"open FAIL ") +
                                 player_internal::log_path_of(path) +
                                 (ok ? std::wstring() : L" err=" + err));

            lk.lock();
            // Only the still-current request may publish its result.
            if (play_req_id_ == my_id) {
                play_ok_ = ok;
                play_error_ = err;
                play_done_id_ = my_id;
                play_done_ = true;
            }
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
        cv_.wait(lk, [this]() { return quit_ || req_play_pending_ || req_stop_; });
    }
    lk.unlock();
    release_playback();
    clear_source();
    if (com_ok)
        CoUninitialize();
}

// -----------------------------------------------------------------------
// Resource helpers (worker thread only)

void Player::Impl::release_playback()
{
    release_output();
    decoder_.reset();
}

void Player::Impl::clear_source()
{
    src_fifo_.clear();
    src_pos_ = 0;
    decode_tmp_.clear();
    mix_scratch_.clear();
    decoder_eof_ = false;
    decode_failed_ = false;
    starved_ = false;
    resample_cursor_ = 0.0;
    written_frames_ = 0;
    base_sec_ = 0.0;
}

bool Player::Impl::start_playback(const std::wstring& path, std::wstring& err,
                     const DecoderOpenInfo& info)
{
    err.clear();
    release_playback();
    clear_source();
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
        format_ext_ = player_internal::extension_lower(path);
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
// Playback loop (worker thread)

void Player::Impl::finish_natural()
{
    lm_log(L"player", L"track finished naturally");
    release_playback();
    clear_source();
    std::lock_guard<std::mutex> lk(m_);
    state_ = PlayerState::Stopped;
    if (duration_ > 0.0)
        position_ = duration_;
    error_.clear();
    ++error_seq_;
    finished_pending_ = true;
    cv_.notify_all();
}

void Player::Impl::abort_playback(const std::wstring& msg)
{
    lm_log(L"player", L"abort: " + msg);
    release_playback();
    clear_source();
    std::lock_guard<std::mutex> lk(m_);
    state_ = PlayerState::Stopped;
    error_ = msg;
    ++error_seq_;
    finished_pending_ = false;
    cv_.notify_all();
}

void Player::Impl::fail_device(HRESULT hr)
{
    if (hr == AUDCLNT_E_DEVICE_INVALIDATED)
        abort_playback(L"Audio output device lost");
    else
        abort_playback(L"Audio playback error");
}

void Player::Impl::run_playback()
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
            clear_source();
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
                clear_source();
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

        // Playing (or rendering a short fade-out for pause/seek/switch).
        // Once the decoder hit EOF and the source FIFO is empty we only
        // wait for the device buffer to drain, then finish naturally.
        if (decoder_eof_ && src_frames() == 0) {
            if (st == PlayerState::Playing && !exit_pending && !pending_seek_) {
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
                ? 1.0f / static_cast<float>(soft_frames_for(player_internal::kSoftFadeInMs))
                : 1.0f / static_cast<float>(soft_frames_for(player_internal::kSoftFadeOutMs));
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
            if (state_ != PlayerState::Stopped && !req_seek_ && !pending_seek_) {
                if (duration_ > 0.0 && pos > duration_)
                    pos = duration_;
                position_ = pos;
            }
        }
    }
}
