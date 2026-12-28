#include "platform/player_internal.h"

#include <chrono>

#include "platform/action_log.h"
#include "platform/decoder_internal.h"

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
    std::lock_guard<std::mutex> lk(impl_->m_);
    if (impl_->state_ == PlayerState::Playing)
        impl_->state_ = PlayerState::Paused;
    // Sticky: if an async open is in flight, the fresh file starts paused.
    impl_->pending_pause_ = true;
    lm_log(L"player", L"pause");
}

void Player::resume()
{
    std::lock_guard<std::mutex> lk(impl_->m_);
    impl_->pending_pause_ = false;
    if (impl_->state_ == PlayerState::Paused)
        impl_->state_ = PlayerState::Playing;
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
