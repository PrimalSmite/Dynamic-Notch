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
        stopCallInStreamLocked();
        stopCallOutStreamLocked();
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
    stagingCallSinkInputIdx_ = PA_INVALID_INDEX;
    stagingCallSinkInputScore_ = -1;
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
    const char* procBin = info->proplist ? pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_PROCESS_BINARY) : nullptr;
    st.name = (appName && appName[0]) ? appName : (info->name ? info->name : "Audio Stream");
    st.sub = (mediaName && mediaName[0]) ? mediaName : "";
    st.icon = "music_note";
    pa_volume_t avg = pa_cvolume_avg(&info->volume);
    st.volume = std::clamp(static_cast<double>(avg) / static_cast<double>(PA_VOLUME_NORM), 0.0, 1.5);
    st.muted = (info->mute != 0);

    // Detect Discord / call app incoming voice playback stream
    std::string combined = lowerCopy(st.name + " " + st.sub + " " + (procBin ? procBin : ""));
    bool isDiscordOrHint =
        combined.find("discord") != std::string::npos ||
        combined.find("vesktop") != std::string::npos ||
        combined.find("vencord") != std::string::npos ||
        combined.find("webrtc") != std::string::npos ||
        (!self->callAppHint_.empty() && combined.find(self->callAppHint_) != std::string::npos);
    if (isDiscordOrHint) {
        int score = 10;
        if (combined.find("webrtc") != std::string::npos || combined.find("voice") != std::string::npos) score += 20;
        if (combined.find("discord") != std::string::npos || combined.find("vesktop") != std::string::npos) score += 10;
        if (info->corked == 0) score += 5;
        if (info->mute == 0) score += 3;
        if (score > self->stagingCallSinkInputScore_) {
            self->stagingCallSinkInputScore_ = score;
            self->stagingCallSinkInputIdx_ = info->index;
        }
    }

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
    // Ignore monitor/peak-detect streams (including our own Dynamic Notch call voice monitor)
    const char* appId = info->proplist ? pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_ID) : nullptr;
    const char* appName = info->proplist ? pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_NAME) : nullptr;
    if (appId && std::string(appId) == "org.PulseAudio.pavucontrol") return;
    if (appName && std::string(appName) == "Dynamic Notch") return;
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

    // Keep lazy Discord call voice peak-detect monitors synced with live sink-input / default source
    syncCallStreamsLocked();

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

// ───────────────────────── Lazy Discord Call Voice Peak Monitor ─────────────────────────

static float extractPeakFromStream(pa_stream* s) {
    float maxAbs = 0.0f;
    while (pa_stream_readable_size(s) > 0) {
        const void* data = nullptr;
        size_t nbytes = 0;
        if (pa_stream_peek(s, &data, &nbytes) < 0) break;
        if (data && nbytes >= sizeof(float)) {
            const float* samples = static_cast<const float*>(data);
            size_t count = nbytes / sizeof(float);
            for (size_t i = 0; i < count; ++i) {
                float a = std::abs(samples[i]);
                if (std::isfinite(a) && a > maxAbs) maxAbs = a;
            }
        }
        if (nbytes > 0) pa_stream_drop(s);
        else break;
    }
    // Soft noise gate + speech dynamics curve
    if (maxAbs < 0.015f) return 0.0f;
    float boosted = std::clamp((maxAbs - 0.012f) * 2.6f, 0.0f, 1.0f);
    return std::clamp(std::pow(boosted, 0.72f), 0.0f, 1.0f);
}

void AudioService::onCallInRead(pa_stream* s, size_t /*nbytes*/, void* userdata) {
    auto* self = static_cast<AudioService*>(userdata);
    float peak = extractPeakFromStream(s);
    float prev = self->callInPeak_.exchange(peak, std::memory_order_relaxed);
    if ((peak > 0.01f || prev > 0.01f) && self->loop_) {
        uint64_t nowMs = EventLoop::monotonicNs() / 1000000ULL;
        uint64_t last = self->lastCallWakeMs_.load(std::memory_order_relaxed);
        if (nowMs >= last + 32 && self->lastCallWakeMs_.compare_exchange_strong(last, nowMs)) {
            self->loop_->post([self]() {
                if (self->onChanged) self->onChanged();
            });
        }
    }
}

void AudioService::onCallOutRead(pa_stream* s, size_t /*nbytes*/, void* userdata) {
    auto* self = static_cast<AudioService*>(userdata);
    float peak = extractPeakFromStream(s);
    float prev = self->callOutPeak_.exchange(peak, std::memory_order_relaxed);
    if ((peak > 0.01f || prev > 0.01f) && self->loop_) {
        uint64_t nowMs = EventLoop::monotonicNs() / 1000000ULL;
        uint64_t last = self->lastCallWakeMs_.load(std::memory_order_relaxed);
        if (nowMs >= last + 32 && self->lastCallWakeMs_.compare_exchange_strong(last, nowMs)) {
            self->loop_->post([self]() {
                if (self->onChanged) self->onChanged();
            });
        }
    }
}

void AudioService::stopCallInStreamLocked() {
    if (callInStream_) {
        pa_stream_set_read_callback(callInStream_, nullptr, nullptr);
        pa_stream_disconnect(callInStream_);
        pa_stream_unref(callInStream_);
        callInStream_ = nullptr;
    }
    attachedCallSinkInputIdx_ = PA_INVALID_INDEX;
    callInPeak_.store(0.0f, std::memory_order_relaxed);
}

void AudioService::stopCallOutStreamLocked() {
    if (callOutStream_) {
        pa_stream_set_read_callback(callOutStream_, nullptr, nullptr);
        pa_stream_disconnect(callOutStream_);
        pa_stream_unref(callOutStream_);
        callOutStream_ = nullptr;
    }
    attachedCallSourceName_.clear();
    callOutPeak_.store(0.0f, std::memory_order_relaxed);
}

void AudioService::syncCallStreamsLocked() {
    if (!context_ || !ready_ || !callMonitorWanted_) {
        stopCallInStreamLocked();
        stopCallOutStreamLocked();
        return;
    }

    const pa_sample_spec spec { PA_SAMPLE_FLOAT32NE, 25, 1 };
    pa_buffer_attr attr {};
    attr.maxlength = static_cast<uint32_t>(-1);
    attr.fragsize = sizeof(float);

    // 1. Incoming Discord voice playback stream monitor
    if (callMonitorIn_ && stagingCallSinkInputIdx_ != PA_INVALID_INDEX) {
        if (!callInStream_ || attachedCallSinkInputIdx_ != stagingCallSinkInputIdx_) {
            stopCallInStreamLocked();
            callInStream_ = pa_stream_new(context_, "Dynamic Notch Call In", &spec, nullptr);
            if (callInStream_) {
                pa_stream_set_monitor_stream(callInStream_, stagingCallSinkInputIdx_);
                pa_stream_set_read_callback(callInStream_, onCallInRead, this);
                auto flags = static_cast<pa_stream_flags_t>(
                    PA_STREAM_PEAK_DETECT | PA_STREAM_ADJUST_LATENCY |
                    PA_STREAM_DONT_MOVE | PA_STREAM_DONT_INHIBIT_AUTO_SUSPEND);
                if (pa_stream_connect_record(callInStream_, nullptr, &attr, flags) == 0) {
                    attachedCallSinkInputIdx_ = stagingCallSinkInputIdx_;
                } else {
                    stopCallInStreamLocked();
                }
            }
        }
    } else {
        stopCallInStreamLocked();
    }

    // 2. Outgoing microphone voice stream monitor
    if (callMonitorOut_ && !stagingMicMuted_) {
        if (!callOutStream_ || attachedCallSourceName_ != stagingDefaultSource_) {
            stopCallOutStreamLocked();
            callOutStream_ = pa_stream_new(context_, "Dynamic Notch Call Out", &spec, nullptr);
            if (callOutStream_) {
                pa_stream_set_read_callback(callOutStream_, onCallOutRead, this);
                auto flags = static_cast<pa_stream_flags_t>(
                    PA_STREAM_PEAK_DETECT | PA_STREAM_ADJUST_LATENCY |
                    PA_STREAM_DONT_INHIBIT_AUTO_SUSPEND);
                const char* srcDev = stagingDefaultSource_.empty() ? nullptr : stagingDefaultSource_.c_str();
                if (pa_stream_connect_record(callOutStream_, srcDev, &attr, flags) == 0) {
                    attachedCallSourceName_ = stagingDefaultSource_;
                } else {
                    stopCallOutStreamLocked();
                }
            }
        }
    } else {
        stopCallOutStreamLocked();
    }
}

void AudioService::setCallMonitorWanted(const void* consumer, bool wanted, bool monitorIncoming,
                                        bool monitorOutgoing, const std::string& appHint) {
    if (wanted) callMonitorConsumers_.insert(consumer);
    else callMonitorConsumers_.erase(consumer);

    bool nextWanted = !callMonitorConsumers_.empty();
    std::string nextHint = lowerCopy(appHint);
    if (nextHint.empty()) nextHint = "discord";

    if (nextWanted == callMonitorWanted_ &&
        monitorIncoming == callMonitorIn_ &&
        monitorOutgoing == callMonitorOut_ &&
        nextHint == callAppHint_) {
        return;
    }

    callMonitorWanted_ = nextWanted;
    callMonitorIn_ = monitorIncoming;
    callMonitorOut_ = monitorOutgoing;
    callAppHint_ = nextHint;

    if (!mainloop_ || !context_ || !ready_) return;
    pa_threaded_mainloop_lock(mainloop_);
    syncCallStreamsLocked();
    pa_threaded_mainloop_unlock(mainloop_);
}

bool AudioService::updateCallWaveSmoothing(double dtMs) {
    float dt = static_cast<float>(std::clamp(dtMs, 0.0, 50.0) / 1000.0);
    float inP = (callMonitorWanted_ && callMonitorIn_) ? callInPeak_.load(std::memory_order_relaxed) : 0.0f;
    float outP = (callMonitorWanted_ && callMonitorOut_) ? callOutPeak_.load(std::memory_order_relaxed) : 0.0f;
    float energy = std::max(inP, outP);

    if (energy > 0.01f) {
        callWavePhaseMs_ = std::fmod(callWavePhaseMs_ + dtMs, 60000.0);
    }

    // 4-bar voice wave: outer/inner formant weights modulated by live incoming vs outgoing energy
    static constexpr float kBaseWeight[4] = {0.62f, 1.00f, 0.92f, 0.58f};
    static constexpr float kPhase[4] = {0.0f, 1.4f, 2.7f, 4.1f};
    static constexpr float kSpeed[4] = {150.0f, 115.0f, 135.0f, 165.0f};

    bool moving = false;
    for (int i = 0; i < 4; ++i) {
        float mod = 0.72f + 0.28f * std::sin(static_cast<float>(callWavePhaseMs_ / kSpeed[i]) + kPhase[i]);
        // Slight directional bias: left bars lean toward outgoing mic, right bars toward incoming voice
        float barEnergy = (i < 2) ? std::max(outP, inP * 0.88f) : std::max(inP, outP * 0.88f);
        float tgt = std::clamp(barEnergy * kBaseWeight[i] * mod, 0.0f, 1.0f);
        if (tgt < 0.01f) tgt = 0.0f;

        float cur = callBarLevels_[static_cast<size_t>(i)];
        float rate = (tgt > cur) ? 32.0f : 14.0f; // snappy speech attack, natural decay
        float k = 1.0f - std::exp(-rate * dt);
        float next = cur + (tgt - cur) * k;
        if (std::abs(next - tgt) < 0.004f) {
            next = tgt;
        } else {
            moving = true;
        }
        callBarLevels_[static_cast<size_t>(i)] = next;
    }

    return moving || energy > 0.01f;
}

float AudioService::callWaveLevel(int band) const {
    if (band < 0 || band >= 4) return 0.0f;
    return std::clamp(callBarLevels_[static_cast<size_t>(band)], 0.0f, 1.0f);
}

} // namespace dn
