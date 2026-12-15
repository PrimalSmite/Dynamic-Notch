#include "AudioService.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace dn {

static std::string lowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

AudioService::~AudioService() {
    shutdown();
}

void AudioService::shutdown() {
    if (mainloop_) {
        pa_threaded_mainloop_lock(mainloop_);
        if (context_) {
            pa_context_set_state_callback(context_, nullptr, nullptr);
            pa_context_set_subscribe_callback(context_, nullptr, nullptr);
            pa_context_disconnect(context_);
            pa_context_unref(context_);
            context_ = nullptr;
        }
        pa_threaded_mainloop_unlock(mainloop_);
        pa_threaded_mainloop_stop(mainloop_);
        pa_threaded_mainloop_free(mainloop_);
        mainloop_ = nullptr;
    }
    ready_ = false;
}

bool AudioService::init(EventLoop& loop) {
    loop_ = &loop;
    mainloop_ = pa_threaded_mainloop_new();
    if (!mainloop_) return false;

    pa_mainloop_api* api = pa_threaded_mainloop_get_api(mainloop_);
    context_ = pa_context_new(api, "Dynamic Notch");
    if (!context_) {
        pa_threaded_mainloop_free(mainloop_);
        mainloop_ = nullptr;
        return false;
    }

    pa_context_set_state_callback(context_, onContextState, this);
    if (pa_context_connect(context_, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0) {
        std::fprintf(stderr, "AudioService: pa_context_connect failed\n");
        pa_context_unref(context_);
        context_ = nullptr;
        pa_threaded_mainloop_free(mainloop_);
        mainloop_ = nullptr;
        return false;
    }

    if (pa_threaded_mainloop_start(mainloop_) < 0) {
        pa_context_disconnect(context_);
        pa_context_unref(context_);
        context_ = nullptr;
        pa_threaded_mainloop_free(mainloop_);
        mainloop_ = nullptr;
        return false;
    }
    return true;
}

std::string AudioService::audioIcon() const {
    if (muted_ || volume_ <= 0.005) return "volume_off";
    if (volume_ < 0.35) return "volume_down";
    return "volume_up";
}

std::string AudioService::guessSinkIcon(const std::string& name, const std::string& desc) {
    std::string s = lowerCopy(name + " " + desc);
    if (s.find("headphone") != std::string::npos || s.find("headset") != std::string::npos ||
        s.find("earbud") != std::string::npos || s.find("airpod") != std::string::npos ||
        s.find("bluez") != std::string::npos) {
        return "headphones";
    }
    if (s.find("hdmi") != std::string::npos || s.find("displayport") != std::string::npos ||
        s.find("monitor") != std::string::npos) {
        return "tv";
    }
    return "speaker";
}

void AudioService::onContextState(pa_context* ctx, void* userdata) {
    auto* self = static_cast<AudioService*>(userdata);
    pa_context_state_t st = pa_context_get_state(ctx);
    if (st == PA_CONTEXT_READY) {
        self->ready_ = true;
        pa_context_set_subscribe_callback(ctx, onSubscribeEvent, self);
        pa_operation* op = pa_context_subscribe(
            ctx,
            static_cast<pa_subscription_mask_t>(
                PA_SUBSCRIPTION_MASK_SINK | PA_SUBSCRIPTION_MASK_SOURCE |
                PA_SUBSCRIPTION_MASK_SINK_INPUT | PA_SUBSCRIPTION_MASK_SOURCE_OUTPUT |
                PA_SUBSCRIPTION_MASK_SERVER),
            nullptr, nullptr);
        if (op) pa_operation_unref(op);
        self->scheduleRefreshLocked(false);
    } else if (st == PA_CONTEXT_FAILED || st == PA_CONTEXT_TERMINATED) {
        self->ready_ = false;
    }
}

void AudioService::onSubscribeEvent(pa_context* /*ctx*/, pa_subscription_event_type_t t, uint32_t /*idx*/, void* userdata) {
    auto* self = static_cast<AudioService*>(userdata);
    auto facility = static_cast<pa_subscription_event_type_t>(t & PA_SUBSCRIPTION_EVENT_FACILITY_MASK);
    bool isAudioStateChange = (facility == PA_SUBSCRIPTION_EVENT_SINK ||
                               facility == PA_SUBSCRIPTION_EVENT_SOURCE ||
                               facility == PA_SUBSCRIPTION_EVENT_SERVER);
    self->scheduleRefreshLocked(isAudioStateChange);
}

void AudioService::scheduleRefreshLocked(bool allowOsd) {
    if (!context_ || !ready_) return;
    if (allowOsd) stagingAllowOsd_ = true;
    if (pendingOps_ > 0) return;

    stagingSinks_.clear();
    stagingStreams_.clear();
    stagingMicInUse_ = false;
    pendingOps_ = 5;

    if (auto* op = pa_context_get_server_info(context_, onServerInfo, this)) pa_operation_unref(op);
    else --pendingOps_;

    if (auto* op = pa_context_get_sink_info_list(context_, onSinkList, this)) pa_operation_unref(op);
    else --pendingOps_;

    if (auto* op = pa_context_get_source_info_list(context_, onSourceList, this)) pa_operation_unref(op);
    else --pendingOps_;

    if (auto* op = pa_context_get_sink_input_info_list(context_, onSinkInputList, this)) pa_operation_unref(op);
    else --pendingOps_;

    if (auto* op = pa_context_get_source_output_info_list(context_, onSourceOutputList, this)) pa_operation_unref(op);
    else --pendingOps_;

    finishRefreshIfReadyLocked();
}

void AudioService::onServerInfo(pa_context* /*ctx*/, const pa_server_info* info, void* userdata) {
    auto* self = static_cast<AudioService*>(userdata);
    if (info) {
        self->stagingDefaultSink_ = info->default_sink_name ? info->default_sink_name : "";
        self->stagingDefaultSource_ = info->default_source_name ? info->default_source_name : "";
    }
    --self->pendingOps_;
    self->finishRefreshIfReadyLocked();
}

void AudioService::onSinkList(pa_context* /*ctx*/, const pa_sink_info* info, int eol, void* userdata) {
    auto* self = static_cast<AudioService*>(userdata);
    if (eol > 0) {
        --self->pendingOps_;
        self->finishRefreshIfReadyLocked();
        return;
    }
    if (!info) return;

    AudioSinkInfo item;
    item.index = info->index;
    item.name = info->name ? info->name : "";
    item.description = info->description ? info->description : item.name;
    item.icon = guessSinkIcon(item.name, item.description);
    pa_volume_t avg = pa_cvolume_avg(&info->volume);
    item.volume = std::clamp(static_cast<double>(avg) / static_cast<double>(PA_VOLUME_NORM), 0.0, 1.5);
    item.muted = (info->mute != 0);
    self->stagingSinks_.push_back(std::move(item));

    if (!self->stagingDefaultSink_.empty() && info->name && self->stagingDefaultSink_ == info->name) {
        self->defaultSinkPaIdx_ = info->index;
        self->defaultSinkChannels_ = info->volume.channels > 0 ? info->volume.channels : 2;
        self->stagingVol_ = self->stagingSinks_.back().volume;
        self->stagingMuted_ = self->stagingSinks_.back().muted;
    }
}

void AudioService::onSourceList(pa_context* /*ctx*/, const pa_source_info* info, int eol, void* userdata) {
    auto* self = static_cast<AudioService*>(userdata);
    if (eol > 0) {
        --self->pendingOps_;
        self->finishRefreshIfReadyLocked();
        return;
    }
    if (!info) return;

    if (!self->stagingDefaultSource_.empty() && info->name && self->stagingDefaultSource_ == info->name) {
        self->defaultSourcePaIdx_ = info->index;
        self->defaultSourceChannels_ = info->volume.channels > 0 ? info->volume.channels : 1;
        pa_volume_t avg = pa_cvolume_avg(&info->volume);
        self->stagingMicVol_ = std::clamp(static_cast<double>(avg) / static_cast<double>(PA_VOLUME_NORM), 0.0, 1.5);
        self->stagingMicMuted_ = (info->mute != 0);
    }
}

void AudioService::onSinkInputList(pa_context* /*ctx*/, const pa_sink_input_info* info, int eol, void* userdata) {
    auto* self = static_cast<AudioService*>(userdata);
    if (eol > 0) {
        --self->pendingOps_;
        self->finishRefreshIfReadyLocked();
        return;
    }
    if (!info) return;

    AudioStreamInfo st;
    st.index = info->index;
    const char* appName = info->proplist ? pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_NAME) : nullptr;
    const char* mediaName = info->proplist ? pa_proplist_gets(info->proplist, PA_PROP_MEDIA_NAME) : nullptr;
    st.name = (appName && appName[0]) ? appName : (info->name ? info->name : "Audio Stream");
    st.sub = (mediaName && mediaName[0]) ? mediaName : "";
    st.icon = "music_note";
    pa_volume_t avg = pa_cvolume_avg(&info->volume);
    st.volume = std::clamp(static_cast<double>(avg) / static_cast<double>(PA_VOLUME_NORM), 0.0, 1.5);
    st.muted = (info->mute != 0);
    self->stagingStreams_.push_back(std::move(st));
}

void AudioService::onSourceOutputList(pa_context* /*ctx*/, const pa_source_output_info* info, int eol, void* userdata) {
    auto* self = static_cast<AudioService*>(userdata);
    if (eol > 0) {
        --self->pendingOps_;
        self->finishRefreshIfReadyLocked();
        return;
    }
    if (!info) return;
    // Ignore monitor/peak-detect streams
    const char* appId = info->proplist ? pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_ID) : nullptr;
    if (appId && std::string(appId) == "org.PulseAudio.pavucontrol") return;
    if (info->corked == 0) {
        self->stagingMicInUse_ = true;
    }
}

void AudioService::finishRefreshIfReadyLocked() {
    if (pendingOps_ > 0) return;

    // Resolve default sink in stagingSinks_ (server_info may have arrived after sink_list)
    for (auto& s : stagingSinks_) {
        if (!stagingDefaultSink_.empty() && s.name == stagingDefaultSink_) {
            s.isDefault = true;
            defaultSinkPaIdx_ = s.index;
            stagingVol_ = s.volume;
            stagingMuted_ = s.muted;
        }
    }

    Snapshot snap;
    snap.defaultSinkName = stagingDefaultSink_;
    snap.defaultSourceName = stagingDefaultSource_;
    snap.volume = stagingVol_;
    snap.muted = stagingMuted_;
    snap.micVolume = stagingMicVol_;
    snap.micMuted = stagingMicMuted_;
    snap.micInUse = stagingMicInUse_;
    snap.sinks = stagingSinks_;
    snap.streams = stagingStreams_;
    snap.triggerVolOsd = stagingAllowOsd_ && initialLoaded_;
    stagingAllowOsd_ = false;
    initialLoaded_ = true;

    if (!loop_) return;
    loop_->post([this, snap = std::move(snap)]() mutable {
        bool volChanged = std::abs(snap.volume - volume_) > 0.004 || snap.muted != muted_;
        bool micMuteChanged = (snap.micMuted != micMuted_);
        bool sinkChanged = (!defaultSinkName_.empty() && !snap.defaultSinkName.empty() &&
                            snap.defaultSinkName != defaultSinkName_);
        int dir = 0;
        if (snap.volume > volume_ + 0.004) dir = 1;
        else if (snap.volume < volume_ - 0.004) dir = -1;

        defaultSinkName_ = std::move(snap.defaultSinkName);
        volume_ = snap.volume;
        muted_ = snap.muted;
        micVolume_ = snap.micVolume;
        micMuted_ = snap.micMuted;
        micInUse_ = snap.micInUse;
        sinks_ = std::move(snap.sinks);
        streams_ = std::move(snap.streams);

        activeSinkIdx_ = 0;
        for (size_t i = 0; i < sinks_.size(); ++i) {
            if (sinks_[i].isDefault) {
                activeSinkIdx_ = static_cast<int>(i);
                break;
            }
        }

        if (snap.triggerVolOsd) {
            if (sinkChanged && onSinkChanged && activeSinkIdx_ < static_cast<int>(sinks_.size())) {
                const auto& sk = sinks_[static_cast<size_t>(activeSinkIdx_)];
                onSinkChanged(sk.description, sk.icon);
            } else if (micMuteChanged && onMicMuteChanged) {
                onMicMuteChanged(micMuted_);
            } else if (volChanged && onVolumeOsd) {
                onVolumeOsd(dir);
            }
        }
        if (onChanged) onChanged();
    });
}

void AudioService::setVolume(double v) {
    v = std::clamp(v, 0.0, 1.0);
    if (!mainloop_ || !context_ || !ready_) return;
    pa_threaded_mainloop_lock(mainloop_);
    if (defaultSinkPaIdx_ != PA_INVALID_INDEX) {
        pa_cvolume cvol;
        pa_cvolume_set(&cvol, defaultSinkChannels_, static_cast<pa_volume_t>(std::lround(v * PA_VOLUME_NORM)));
        if (auto* op = pa_context_set_sink_volume_by_index(context_, defaultSinkPaIdx_, &cvol, nullptr, nullptr)) {
            pa_operation_unref(op);
        }
        if (muted_ && v > 0.005) {
            if (auto* op = pa_context_set_sink_mute_by_index(context_, defaultSinkPaIdx_, 0, nullptr, nullptr)) {
                pa_operation_unref(op);
            }
        }
    }
    pa_threaded_mainloop_unlock(mainloop_);
}

void AudioService::stepVolume(double delta) {
    setVolume(std::clamp(volume_ + delta, 0.0, 1.0));
}

void AudioService::toggleMute() {
    if (!mainloop_ || !context_ || !ready_) return;
    int nextMute = muted_ ? 0 : 1;
    pa_threaded_mainloop_lock(mainloop_);
    if (defaultSinkPaIdx_ != PA_INVALID_INDEX) {
        if (auto* op = pa_context_set_sink_mute_by_index(context_, defaultSinkPaIdx_, nextMute, nullptr, nullptr)) {
            pa_operation_unref(op);
        }
    }
    pa_threaded_mainloop_unlock(mainloop_);
}

void AudioService::setMicVolume(double v) {
    v = std::clamp(v, 0.0, 1.0);
    if (!mainloop_ || !context_ || !ready_) return;
    pa_threaded_mainloop_lock(mainloop_);
    if (defaultSourcePaIdx_ != PA_INVALID_INDEX) {
        pa_cvolume cvol;
        pa_cvolume_set(&cvol, defaultSourceChannels_, static_cast<pa_volume_t>(std::lround(v * PA_VOLUME_NORM)));
        if (auto* op = pa_context_set_source_volume_by_index(context_, defaultSourcePaIdx_, &cvol, nullptr, nullptr)) {
            pa_operation_unref(op);
        }
    }
    pa_threaded_mainloop_unlock(mainloop_);
}

void AudioService::toggleMicMute() {
    if (!mainloop_ || !context_ || !ready_) return;
    int nextMute = micMuted_ ? 0 : 1;
    pa_threaded_mainloop_lock(mainloop_);
    if (defaultSourcePaIdx_ != PA_INVALID_INDEX) {
        if (auto* op = pa_context_set_source_mute_by_index(context_, defaultSourcePaIdx_, nextMute, nullptr, nullptr)) {
            pa_operation_unref(op);
        }
    }
    pa_threaded_mainloop_unlock(mainloop_);
}

void AudioService::setDefaultSinkByIndex(int listIdx) {
    if (listIdx < 0 || listIdx >= static_cast<int>(sinks_.size())) return;
    if (!mainloop_ || !context_ || !ready_) return;
    std::string targetName = sinks_[static_cast<size_t>(listIdx)].name;
    pa_threaded_mainloop_lock(mainloop_);
    if (auto* op = pa_context_set_default_sink(context_, targetName.c_str(), nullptr, nullptr)) {
        pa_operation_unref(op);
    }
    pa_threaded_mainloop_unlock(mainloop_);
}

void AudioService::cycleSink() {
    if (sinks_.size() < 2) return;
    int next = (activeSinkIdx_ + 1) % static_cast<int>(sinks_.size());
    setDefaultSinkByIndex(next);
}

void AudioService::setStreamVolume(uint32_t streamIndex, double v) {
    v = std::clamp(v, 0.0, 1.0);
    if (!mainloop_ || !context_ || !ready_) return;
    pa_threaded_mainloop_lock(mainloop_);
    pa_cvolume cvol;
    pa_cvolume_set(&cvol, 2, static_cast<pa_volume_t>(std::lround(v * PA_VOLUME_NORM)));
    if (auto* op = pa_context_set_sink_input_volume(context_, streamIndex, &cvol, nullptr, nullptr)) {
        pa_operation_unref(op);
    }
    pa_threaded_mainloop_unlock(mainloop_);
}

void AudioService::toggleStreamMute(uint32_t streamIndex) {
    if (!mainloop_ || !context_ || !ready_) return;
    bool currentlyMuted = false;
    for (const auto& s : streams_) {
        if (s.index == streamIndex) {
            currentlyMuted = s.muted;
            break;
        }
    }
    pa_threaded_mainloop_lock(mainloop_);
    if (auto* op = pa_context_set_sink_input_mute(context_, streamIndex, currentlyMuted ? 0 : 1, nullptr, nullptr)) {
        pa_operation_unref(op);
    }
    pa_threaded_mainloop_unlock(mainloop_);
}

} // namespace dn
