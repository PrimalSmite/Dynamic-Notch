#pragma once

#include "../core/EventLoop.hpp"
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <pulse/pulseaudio.h>
#include <string>
#include <unordered_set>
#include <vector>

namespace dn {

struct AudioSinkInfo {
    uint32_t index = 0;
    std::string name;        // Pulse sink name
    std::string description; // Human-friendly label
    std::string icon = "speaker";
    double volume = 0.0;
    bool muted = false;
    bool isDefault = false;
};

struct AudioStreamInfo {
    uint32_t index = 0;
    std::string name;
    std::string sub;
    std::string icon = "volume_up";
    double volume = 1.0;
    bool muted = false;
};

// Event-driven PulseAudio / PipeWire-Pulse client using pa_threaded_mainloop,
// marshaling snapshots cleanly onto the main EventLoop via eventfd (0% idle CPU).
class AudioService {
public:
    ~AudioService();

    bool init(EventLoop& loop);
    void shutdown();

    double volume() const { return volume_; }
    bool muted() const { return muted_; }
    double micVolume() const { return micVolume_; }
    bool micMuted() const { return micMuted_; }
    bool micInUse() const { return micInUse_; }
    int activeSinkIdx() const { return activeSinkIdx_; }
    const std::vector<AudioSinkInfo>& sinks() const { return sinks_; }
    const std::vector<AudioStreamInfo>& streams() const { return streams_; }
    std::string audioIcon() const;

    // Actions (safe to call from main thread)
    void setVolume(double v);
    void stepVolume(double delta);
    void toggleMute();
    void setMicVolume(double v);
    void toggleMicMute();
    void setDefaultSinkByIndex(int listIdx);
    void cycleSink();
    void setStreamVolume(uint32_t streamIndex, double v);
    void toggleStreamMute(uint32_t streamIndex);

    // Lazy real-time Discord/call incoming + outgoing voice peak monitor (0% CPU when not in call)
    void setCallMonitorWanted(const void* consumer, bool wanted, bool monitorIncoming,
                              bool monitorOutgoing, const std::string& appHint = "discord");
    bool updateCallWaveSmoothing(double dtMs);
    float callWaveLevel(int band) const;
    float callIncomingPeak() const { return callInPeak_.load(std::memory_order_relaxed); }
    float callOutgoingPeak() const { return callOutPeak_.load(std::memory_order_relaxed); }
    bool callVoiceActive() const {
        return callInPeak_.load(std::memory_order_relaxed) > 0.015f ||
               callOutPeak_.load(std::memory_order_relaxed) > 0.015f;
    }

    // Callbacks (always invoked on main EventLoop thread)
    std::function<void()> onChanged;
    std::function<void(int dir)> onVolumeOsd; // dir: +1 up, -1 down, 0 mute/neutral
    std::function<void(bool muted)> onMicMuteChanged;
    std::function<void(const std::string& sinkDesc, const std::string& sinkIcon)> onSinkChanged;

private:
    struct Snapshot {
        std::string defaultSinkName;
        std::string defaultSourceName;
        double volume = 0.7;
        bool muted = false;
        double micVolume = 0.7;
        bool micMuted = false;
        bool micInUse = false;
        std::vector<AudioSinkInfo> sinks;
        std::vector<AudioStreamInfo> streams;
        bool triggerVolOsd = false;
        int volOsdDir = 0;
    };

    static void onContextState(pa_context* ctx, void* userdata);
    static void onSubscribeEvent(pa_context* ctx, pa_subscription_event_type_t t, uint32_t idx, void* userdata);
    static void onServerInfo(pa_context* ctx, const pa_server_info* info, void* userdata);
    static void onSinkList(pa_context* ctx, const pa_sink_info* info, int eol, void* userdata);
    static void onSourceList(pa_context* ctx, const pa_source_info* info, int eol, void* userdata);
    static void onSinkInputList(pa_context* ctx, const pa_sink_input_info* info, int eol, void* userdata);
    static void onSourceOutputList(pa_context* ctx, const pa_source_output_info* info, int eol, void* userdata);

    void scheduleRefreshLocked(bool allowOsd);
    void finishRefreshIfReadyLocked();
    void syncCallStreamsLocked();
    void stopCallInStreamLocked();
    void stopCallOutStreamLocked();
    static void onCallInRead(pa_stream* s, size_t nbytes, void* userdata);
    static void onCallOutRead(pa_stream* s, size_t nbytes, void* userdata);
    static std::string guessSinkIcon(const std::string& name, const std::string& desc);

    EventLoop* loop_ = nullptr;
    pa_threaded_mainloop* mainloop_ = nullptr;
    pa_context* context_ = nullptr;
    bool ready_ = false;
    bool initialLoaded_ = false;

    // Worker-side staging state (accessed under pa_threaded_mainloop_lock)
    int pendingOps_ = 0;
    bool stagingAllowOsd_ = false;
    std::string stagingDefaultSink_;
    std::string stagingDefaultSource_;
    double stagingVol_ = 0.7;
    bool stagingMuted_ = false;
    double stagingMicVol_ = 0.7;
    bool stagingMicMuted_ = false;
    bool stagingMicInUse_ = false;
    uint32_t defaultSinkPaIdx_ = PA_INVALID_INDEX;
    uint32_t defaultSourcePaIdx_ = PA_INVALID_INDEX;
    uint8_t defaultSinkChannels_ = 2;
    uint8_t defaultSourceChannels_ = 1;
    std::vector<AudioSinkInfo> stagingSinks_;
    std::vector<AudioStreamInfo> stagingStreams_;

    // Main-thread state
    std::string defaultSinkName_;
    double volume_ = 0.7;
    bool muted_ = false;
    double micVolume_ = 0.7;
    bool micMuted_ = false;
    bool micInUse_ = false;
    int activeSinkIdx_ = 0;
    std::vector<AudioSinkInfo> sinks_;
    std::vector<AudioStreamInfo> streams_;

    // Call voice monitor state (PA streams accessed under pa_threaded_mainloop_lock)
    std::unordered_set<const void*> callMonitorConsumers_;
    bool callMonitorWanted_ = false;
    bool callMonitorIn_ = false;
    bool callMonitorOut_ = false;
    std::string callAppHint_ = "discord";
    uint32_t stagingCallSinkInputIdx_ = PA_INVALID_INDEX;
    int stagingCallSinkInputScore_ = -1;
    uint32_t attachedCallSinkInputIdx_ = PA_INVALID_INDEX;
    std::string attachedCallSourceName_;
    pa_stream* callInStream_ = nullptr;
    pa_stream* callOutStream_ = nullptr;
    std::atomic<float> callInPeak_{0.0f};
    std::atomic<float> callOutPeak_{0.0f};
    std::atomic<uint64_t> lastCallWakeMs_{0};
    std::array<float, 4> callBarLevels_ = {0.0f, 0.0f, 0.0f, 0.0f};
    double callWavePhaseMs_ = 0.0;
};

} // namespace dn
