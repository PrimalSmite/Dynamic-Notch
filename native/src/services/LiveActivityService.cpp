#include "LiveActivityService.hpp"
#include "../core/Theme.hpp"

#include <algorithm>
#include <cmath>

namespace dn {

void LiveActivityService::init(EventLoop& loop) {
    loop_ = &loop;
}

void LiveActivityService::shutdown() {
    if (loop_) {
        if (mediaGraceTimerId_) {
            loop_->cancelTimer(mediaGraceTimerId_);
            mediaGraceTimerId_ = 0;
        }
        if (ipcClearTimerId_) {
            loop_->cancelTimer(ipcClearTimerId_);
            ipcClearTimerId_ = 0;
        }
    }
    loop_ = nullptr;
}

void LiveActivityService::syncMediaState(bool hasPlayer, bool playing) {
    if (!hasPlayer) {
        if (loop_ && mediaGraceTimerId_) {
            loop_->cancelTimer(mediaGraceTimerId_);
            mediaGraceTimerId_ = 0;
        }
        bool changed = mediaGrace_ || lastMediaPlaying_;
        mediaGrace_ = false;
        lastMediaPlaying_ = false;
        if (changed && onChanged) onChanged();
        return;
    }

    if (playing) {
        if (loop_ && mediaGraceTimerId_) {
            loop_->cancelTimer(mediaGraceTimerId_);
            mediaGraceTimerId_ = 0;
        }
        mediaGrace_ = true;
        lastMediaPlaying_ = true;
        return;
    }

    // Transitioned from playing -> paused: keep artwork visible for configurable grace window
    if (lastMediaPlaying_ && !playing) {
        lastMediaPlaying_ = false;
        int graceMs = static_cast<int>(std::lround(Theme::instance().mediaPauseGraceMs));
        if (graceMs <= 0) {
            mediaGrace_ = false;
            if (onChanged) onChanged();
            return;
        }
        mediaGrace_ = true;
        if (loop_) {
            if (mediaGraceTimerId_) loop_->cancelTimer(mediaGraceTimerId_);
            mediaGraceTimerId_ = loop_->addTimer(graceMs, false, [this]() {
                mediaGraceTimerId_ = 0;
                mediaGrace_ = false;
                if (onChanged) onChanged();
            });
        }
    }
}

void LiveActivityService::startTask(const std::string& id, const std::string& label,
                                    const std::string& icon, double progress) {
    if (loop_ && ipcClearTimerId_) {
        loop_->cancelTimer(ipcClearTimerId_);
        ipcClearTimerId_ = 0;
    }
    LiveIpcTask t;
    t.id = id.empty() ? "task" : id;
    t.label = label.empty() ? "Task" : label;
    t.icon = icon.empty() ? "sync" : icon;
    t.progress = std::isfinite(progress) ? std::min(1.0, progress) : -1.0;
    t.done = false;
    t.ok = true;
    ipcTask_ = std::move(t);
    if (onChanged) onChanged();
}

void LiveActivityService::updateTask(const std::string& id, double progress, const std::string& label) {
    if (!ipcTask_) {
        startTask(id, label, "sync", progress);
        return;
    }
    if (!id.empty() && ipcTask_->id != id) return;
    if (loop_ && ipcClearTimerId_) {
        loop_->cancelTimer(ipcClearTimerId_);
        ipcClearTimerId_ = 0;
    }
    if (std::isfinite(progress)) ipcTask_->progress = std::min(1.0, progress);
    if (!label.empty()) ipcTask_->label = label;
    ipcTask_->done = false;
    ipcTask_->ok = true;
    if (onChanged) onChanged();
}

void LiveActivityService::finishTask(const std::string& id, bool ok) {
    if (!ipcTask_) return;
    if (!id.empty() && ipcTask_->id != id) return;
    ipcTask_->done = true;
    ipcTask_->ok = ok;
    ipcTask_->progress = 1.0;
    ipcTask_->icon = ok ? "check_circle" : "error";
    if (loop_) {
        if (ipcClearTimerId_) loop_->cancelTimer(ipcClearTimerId_);
        int clearMs = std::max(200, static_cast<int>(std::lround(Theme::instance().ipcDoneClearMs)));
        ipcClearTimerId_ = loop_->addTimer(clearMs, false, [this]() {
            ipcClearTimerId_ = 0;
            ipcTask_.reset();
            if (onChanged) onChanged();
        });
    }
    if (onChanged) onChanged();
}

void LiveActivityService::clearTask(const std::string& id) {
    if (!ipcTask_) return;
    if (!id.empty() && ipcTask_->id != id) return;
    if (loop_ && ipcClearTimerId_) {
        loop_->cancelTimer(ipcClearTimerId_);
        ipcClearTimerId_ = 0;
    }
    ipcTask_.reset();
    if (onChanged) onChanged();
}

std::vector<std::string> LiveActivityService::activeItems(const ActiveInputs& in) const {
    const auto& T = Theme::instance();
    std::vector<std::string> list;
    if (!T.liveWingsEnabled) return list;

    if (in.callActive) list.push_back("call");
    if (T.liveRecorder && in.recorderActive) list.push_back("recorder");
    if (in.submapActive) list.push_back("submap");
    if (T.liveMediaEnabled && in.hasPlayer && (in.mediaPlaying || mediaGrace_)) list.push_back("media");
    if (in.timerRunning) list.push_back("timer");
    if (T.liveMicPrivacy && (in.micInUse || in.micMuted)) list.push_back("mic");
    if (T.liveThermalAlert && in.thermalAlert) list.push_back("thermal");
    if (ipcTask_.has_value()) list.push_back("ipc");
    if (T.liveSystemModes && in.modesActive) list.push_back("modes");
    if (T.liveAudioMuted && in.audioMuted) list.push_back("muted");
    return list;
}

} // namespace dn
