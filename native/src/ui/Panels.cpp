#include "Panels.hpp"
#include "../services/ServiceHub.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace dn {

static std::string popUtf8Char(const std::string& s) {
    if (s.empty()) return s;
    size_t i = s.size() - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    return s.substr(0, i);
}

static std::string trimLauncherStr(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

static bool launcherHasExtPattern(const std::string& t) {
    if (t.size() < 3 || t[0] != '*' || t[1] != '.') return false;
    for (size_t i = 2; i < t.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(t[i]);
        if (!std::isalnum(c) && c != '_' && c != '.' && c != '-') return false;
    }
    return true;
}

static bool launcherHasFilePrefix(const std::string& t) {
    if (launcherHasExtPattern(t)) return true;
    if (!t.empty() && t[0] == '/') return true;
    if (t.size() >= 2 && (t[0] == 'f' || t[0] == 'F') && std::isspace(static_cast<unsigned char>(t[1]))) return true;
    return false;
}

static std::string launcherEffectiveFileQuery(const std::string& t) {
    if (t.size() >= 2 && (t[0] == 'f' || t[0] == 'F') && std::isspace(static_cast<unsigned char>(t[1]))) {
        return trimLauncherStr(t.substr(2));
    }
    if (!t.empty() && t[0] == '/') return trimLauncherStr(t.substr(1));
    return t;
}

PanelManager::PanelManager() = default;
PanelManager::~PanelManager() {
    releaseSysmonSparkTex();
}

void PanelManager::syncLauncherFileSearch() {
    auto& hub = ServiceHub::instance();
    if (launcherShowHidden_) {
        hub.fileSearch.clear();
        return;
    }
    auto calc = Calculator::evaluate(launcherQuery_);
    std::string trimmed = trimLauncherStr(launcherQuery_);
    bool extPat = launcherHasExtPattern(trimmed);
    bool fileMode = launcherFilesOnly_ || launcherHasFilePrefix(trimmed);
    std::string effQ = launcherEffectiveFileQuery(trimmed);
    bool active = !calc.valid && (extPat || effQ.size() >= (fileMode ? 1u : 2u));
    if (active) {
        hub.fileSearch.search(effQ, fileMode ? 25 : 10);
    } else {
        hub.fileSearch.clear();
    }
}

void PanelManager::setLauncherDragHover(bool hovering) {
    launcherDragHovering_ = hovering;
}

void PanelManager::triggerLauncherListTransition() {
    const auto& T = Theme::instance();
    if (T.reducedMotion) {
        launcherListFade_.snap(1.0);
        launcherListSlideY_.snap(0.0);
        return;
    }
    launcherListFade_.restart(0.35, 1.0, 150.0, EasingType::OutCubic);
    launcherListSlideY_.restartFrom(T.pxf(5), 0.0);
}

void PanelManager::launcherPokeScrollbar() {
    if (launcherMaxScroll_ <= 0) return;
    launcherScrollbarHoldMs_ = 900.0;
    launcherScrollbarAlpha_.animateTo(1.0, 120.0, EasingType::OutCubic);
}

std::vector<std::pair<std::string, int>> PanelManager::launcherCaptureRowOrder() const {
    auto& hub = ServiceHub::instance();
    std::vector<std::pair<std::string, int>> order;
    if (launcherShowHidden_) {
        auto hidden = hub.apps.hiddenApps();
        for (size_t i = 0; i < hidden.size(); ++i) {
            order.push_back({"hid:" + hidden[i]->id, static_cast<int>(i)});
        }
        return order;
    }
    std::string trimmed = trimLauncherStr(launcherQuery_);
    auto calc = Calculator::evaluate(launcherQuery_);
    bool fileMode = launcherFilesOnly_ || launcherHasFilePrefix(trimmed);
    bool extPat = launcherHasExtPattern(trimmed);
    std::string effFileQ = launcherEffectiveFileQuery(trimmed);
    bool fileActive = !calc.valid && (extPat || effFileQ.size() >= (fileMode ? 1u : 2u));

    int idx = 0;
    if (!fileMode) {
        auto apps = hub.apps.search(launcherQuery_, 40);
        for (const auto* a : apps) {
            order.push_back({"app:" + a->id, idx++});
        }
    }
    if (fileActive) {
        for (const auto& f : hub.fileSearch.results()) {
            order.push_back({"file:" + f.path, idx++});
        }
    }
    return order;
}

void PanelManager::launcherApplyReorderFlip(const std::vector<std::pair<std::string, int>>& beforeOrder,
                                            const std::string& toggledAppId) {
    const auto& T = Theme::instance();
    const float rowStep = T.pxf(52);
    auto afterOrder = launcherCaptureRowOrder();
    std::unordered_map<std::string, int> oldIndexMap;
    oldIndexMap.reserve(beforeOrder.size());
    for (const auto& kv : beforeOrder) oldIndexMap[kv.first] = kv.second;

    const std::string toggledKey = toggledAppId.empty() ? std::string() : ("app:" + toggledAppId);
    auto& hub = ServiceHub::instance();

    for (const auto& kv : afterOrder) {
        const auto& key = kv.first;
        const int newIdx = kv.second;
        auto& anim = launcherRowAnims_[key];
        auto it = oldIndexMap.find(key);
        if (it != oldIndexMap.end() && it->second != newIdx && !T.reducedMotion) {
            float curOff = anim.offsetY.valuef();
            float deltaY = static_cast<float>(it->second - newIdx) * rowStep + curOff;
            anim.offsetY.restartFrom(deltaY, 0.0);
        }
        anim.lastIdx = newIdx;

        if (!toggledKey.empty() && key == toggledKey) {
            bool nowPinned = hub.apps.isPinned(toggledAppId);
            anim.lastPinned = nowPinned;
            anim.pinMix.setTarget(nowPinned ? 1.0 : 0.0);
            if (!T.reducedMotion) {
                anim.pinScale.restartFrom(nowPinned ? 1.38 : 0.72, 1.0);
                anim.flashColor = nowPinned ? Theme::orange : Color(1.0f, 1.0f, 1.0f, 1.0f);
                anim.flashAlpha.restart(nowPinned ? 0.30 : 0.18, 0.0, 260.0, EasingType::OutCubic);
            }
        }
    }
}

void PanelManager::launcherTogglePinAnimated(const std::string& appId) {
    auto beforeOrder = launcherCaptureRowOrder();
    ServiceHub::instance().apps.togglePin(appId);
    launcherApplyReorderFlip(beforeOrder, appId);
}

void PanelManager::launcherTriggerCalcCopy(const std::string& formatted) {
    const auto& T = Theme::instance();
    Calculator::copyToClipboard(formatted);
    calcJustCopied_ = formatted;
    calcCopiedTimerMs_ = 1600.0;
    if (!T.reducedMotion) {
        calcCopyBtnScale_.restartFrom(0.88, 1.0);
        calcCardScale_.restartFrom(0.982, 1.0);
        calcCheckScale_.restartFrom(0.50, 1.0);
        calcCopyFlash_.restart(0.30, 0.0, 280.0, EasingType::OutCubic);
    }
}

void PanelManager::launcherBeginLaunch(const std::string& rowKey) {
    const auto& T = Theme::instance();
    launcherLaunchKey_ = rowKey;
    launcherPressedKey_.clear();
    launcherPressedBtn_ = -1;

    if (T.reducedMotion) {
        launcherLaunchPendingCollapse_ = false;
        launcherLaunchDelayMs_ = 0.0;
        if (onRequestCollapse) onRequestCollapse();
        return;
    }

    auto& anim = launcherRowAnims_[rowKey];
    anim.rowScale.restartFrom(0.955, 1.0);
    anim.flashColor = Color(1.0f, 1.0f, 1.0f, 1.0f);
    anim.flashAlpha.restart(0.32, 0.0, 190.0, EasingType::OutCubic);
    launcherLaunchDelayMs_ = 105.0;
    launcherLaunchPendingCollapse_ = true;
}

void PanelManager::onPanelOpened(const std::string& panelName) {
    draggingMaster_ = false;
    draggingMic_ = false;
    draggingStreamIdx_ = -1;

    if (panelName == "launcher") {
        launcherQuery_.clear();
        launcherSelected_ = 0;
        launcherScroll_ = 0;
        launcherMaxScroll_ = 0;
        launcherScrollPos_.snap(0.0);
        launcherRubberBand_.snap(0.0);
        launcherSelIdxPos_.snap(0.0);
        launcherSelAlpha_.snap(1.0);
        launcherCapH_.snap(Theme::instance().pxf(22));
        launcherCapColor_.snap(Theme::text);
        launcherScrollbarAlpha_.snap(0.0);
        launcherScrollbarHoldMs_ = 0.0;
        launcherCalcMix_.snap(0.0);
        launcherLastCalcValid_ = false;
        launcherLastCalcExpr_.clear();
        launcherLastCalcExtra_.clear();
        launcherLastCalcFormatted_.clear();
        calcCardHit_ = Rect{};
        calcCopyBtnHit_ = Rect{};
        calcCopyBtnHovered_ = false;
        calcCopyBtnPressed_ = false;
        calcCardPressed_ = false;
        calcCardScale_.snap(1.0);
        calcCopyBtnScale_.snap(1.0);
        calcCheckScale_.snap(1.0);
        calcCapH_.snap(Theme::instance().pxf(34));
        calcCopyFlash_.snap(0.0);
        calcCardBg_.snap(Color::rgba(1, 1, 1, 0.06f));
        calcCardBd_.snap(Color::rgba(1, 1, 1, 0.10f));
        calcCapCol_.snap(Theme::orange);
        calcCopyBg_.snap(Color::rgba(1, 1, 1, 0.09f));
        calcCopyFg_.snap(Theme::text);
        launcherHovered_ = -1;
        launcherFilesOnly_ = false;
        launcherShowHidden_ = false;
        launcherFilesBtnHovered_ = false;
        launcherHiddenBtnHovered_ = false;
        launcherHoverActionIdx_ = -1;
        launcherHoverActionBtn_ = 0;
        launcherPressedKey_.clear();
        launcherPressedBtn_ = -1;
        launcherLaunchKey_.clear();
        launcherLaunchDelayMs_ = 0.0;
        launcherLaunchPendingCollapse_ = false;
        launcherDeleteArmId_.clear();
        launcherDeleteArmTimerMs_ = 0.0;
        launcherRowAnims_.clear();
        if (Theme::instance().reducedMotion) {
            launcherListFade_.snap(1.0);
            launcherListSlideY_.snap(0.0);
        } else {
            launcherListFade_.restart(0.0, 1.0, 160.0, EasingType::OutCubic);
            launcherListSlideY_.restartFrom(Theme::instance().pxf(8), 0.0);
        }
        ServiceHub::instance().fileSearch.clear();
        caret_.resetBlink();
    } else if (panelName == "notifications") {
        notifScroll_ = 0;
        notifHovered_ = -1;
        notifDndHovered_ = false;
        notifClearHovered_ = false;
        ServiceHub::instance().notifs.markRead();
    } else if (panelName == "media") {
        mediaBusSyncAccumMs_ = 0.0;
        mediaSinkMenuOpen_ = false;
        mediaHoveredBtn_ = -1;
        ServiceHub::instance().media.refreshPositionFromBus();
    } else if (panelName == "weather") {
        weatherCityHovered_ = false;
    } else {
        p0OnOpened(panelName);
        p1OnOpened(panelName);
    }
}

void PanelManager::onPanelClosed(const std::string& panelName) {
    draggingMaster_ = false;
    draggingMic_ = false;
    draggingStreamIdx_ = -1;
    if (panelName == "launcher") {
        launcherPressedKey_.clear();
        launcherPressedBtn_ = -1;
        calcCopyBtnPressed_ = false;
        calcCardPressed_ = false;
        launcherLaunchPendingCollapse_ = false;
        launcherLaunchDelayMs_ = 0.0;
        ServiceHub::instance().fileSearch.clear();
    }
    p0OnClosed(panelName);
    p1OnClosed(panelName);
}

bool PanelManager::wantsTextInput(const std::string& panelName) const {
    return panelName == "launcher" || panelName == "clipboard" || panelName == "wallpaper";
}

bool PanelManager::isGeometryAnimating(const std::string& panelName) const {
    if (panelName == "launcher") {
        if (launcherScrollPos_.isRunning() || launcherRubberBand_.isRunning() ||
            launcherSelIdxPos_.isRunning() || launcherCapH_.isRunning() ||
            launcherListSlideY_.isRunning() || launcherCalcMix_.isRunning() ||
            calcCardScale_.isRunning() || calcCopyBtnScale_.isRunning() ||
            calcCheckScale_.isRunning() || calcCapH_.isRunning() ||
            launcherLaunchPendingCollapse_) {
            return true;
        }
        for (const auto& kv : launcherRowAnims_) {
            const auto& a = kv.second;
            if (a.offsetY.isRunning() || a.pinScale.isRunning() ||
                a.rowScale.isRunning() || a.actionAlpha.isRunning()) {
                return true;
            }
        }
        return false;
    }
    if (panelName == "notifications") {
        return notifDndScale_.isRunning() || notifClearScale_.isRunning();
    }
    if (panelName == "mixer") {
        return mixerMuteScale_.isRunning() || mixerMicMuteScale_.isRunning();
    }
    if (panelName == "media") {
        return mediaStarScale_.isRunning() || mediaPrevScale_.isRunning() ||
               mediaPlayScale_.isRunning() || mediaNextScale_.isRunning() ||
               mediaSinkScale_.isRunning();
    }
    if (panelName == "weather") {
        return weatherCityScale_.isRunning();
    }
    return p0IsGeometryAnimating(panelName) || p1IsGeometryAnimating(panelName);
}

void PanelManager::getPanelDimensions(const std::string& panelName, float& outImplicitW, float& outImplicitH) const {
    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();

    // Exact implicit widths & heights from panels/<Key>Panel.qml
    if (panelName == "launcher") {
        outImplicitW = T.pxf(410);
        auto calc = Calculator::evaluate(launcherQuery_);
        int itemCount = 0;
        if (launcherShowHidden_) {
            itemCount = static_cast<int>(hub.apps.hiddenApps().size());
        } else {
            std::string trimmed = trimLauncherStr(launcherQuery_);
            bool fileMode = launcherFilesOnly_ || launcherHasFilePrefix(trimmed);
            if (!fileMode) {
                itemCount += static_cast<int>(hub.apps.search(launcherQuery_, 40).size());
            }
            bool extPat = launcherHasExtPattern(trimmed);
            std::string effQ = launcherEffectiveFileQuery(trimmed);
            bool fileActive = !calc.valid && (extPat || effQ.size() >= (fileMode ? 1u : 2u));
            if (fileActive) {
                itemCount += static_cast<int>(hub.fileSearch.results().size());
            }
        }
        int maxRows = calc.valid ? 4 : 6;
        int rows = std::min<int>(maxRows, itemCount);
        float listH = (calc.valid && itemCount == 0) ? 0.0f : std::max(T.pxf(52), rows * T.pxf(52));
        float calcH = calc.valid ? T.pxf(82) : 0.0f;
        float hintH = T.pxf(22);
        outImplicitH = std::min(T.pxf(456), T.pxf(52) + calcH + listH + hintH);
        return;
    }

    if (panelName == "notifications") {
        outImplicitW = T.pxf(430);
        int count = static_cast<int>(hub.notifs.notifs().size());
        float bodyH = (count == 0) ? T.pxf(120) : std::min(T.pxf(320), count * T.pxf(76) - T.pxf(8));
        outImplicitH = T.pxf(36) + T.pxf(10) + bodyH;
        return;
    }

    if (panelName == "mixer") {
        outImplicitW = T.pxf(390);
        // VolumeCard: header(34) + gap(10) + bar(12) + optional sink pills(10+24) + padding(24)
        bool multiSink = hub.audio.sinks().size() > 1;
        float volCardH = T.pxf(24 + 34 + 10 + 12) + (multiSink ? T.pxf(34) : 0.0f);
        // Mic card: 42 + gap(8)
        float micH = T.pxf(8 + 42);
        // Streams card (only if streams > 0)
        int sc = static_cast<int>(hub.audio.streams().size());
        float streamsH = 0.0f;
        if (sc > 0) {
            float rowsH = std::min(T.pxf(105), sc * T.pxf(34) - T.pxf(6));
            streamsH = T.pxf(8 + 20 + 16 + 8) + rowsH;
        }
        outImplicitH = std::min(T.pxf(440), volCardH + micH + streamsH);
        return;
    }

    if (panelName == "media") {
        outImplicitW = T.pxf(350);
        bool hasPlayer = hub.media.hasPlayer();
        float cardH = hasPlayer ? T.pxf(134) : T.pxf(110);
        if (hasPlayer && mediaSinkMenuOpen_) {
            int sinks = std::min<int>(4, static_cast<int>(hub.audio.sinks().size()));
            cardH += T.pxf(28) + sinks * T.pxf(34);
        }
        float chipsH = (hub.media.playerNames().size() > 1) ? T.pxf(36) : 0.0f;
        outImplicitH = cardH + chipsH;
        return;
    }

    if (panelName == "weather") {
        // Exact WeatherPanel.qml: 540px wide, top row 112px + gap 10px + 7-day card 88px = 210px!
        outImplicitW = T.pxf(540);
        outImplicitH = T.pxf(112 + 10 + 88);
        return;
    }

    if (p0GetDimensions(panelName, outImplicitW, outImplicitH)) {
        return;
    }
    if (p1GetDimensions(panelName, outImplicitW, outImplicitH)) {
        return;
    }

    outImplicitW = T.pxf(340);
    outImplicitH = T.pxf(120);
}

bool PanelManager::update(const std::string& panelName, double dtMs) {
    bool anim = false;
    auto& hub = ServiceHub::instance();

    if (panelName == "launcher") {
        const auto& T = Theme::instance();
        anim |= caret_.update(dtMs, true);
        launcherScrollPos_.setTarget(static_cast<double>(launcherScroll_));
        bool scrollRunning = launcherScrollPos_.update(dtMs);
        anim |= scrollRunning;
        anim |= launcherRubberBand_.update(dtMs);
        anim |= launcherSelIdxPos_.update(dtMs);
        anim |= launcherSelAlpha_.update(dtMs);
        anim |= launcherCapH_.update(dtMs);
        anim |= launcherCapColor_.update(dtMs);
        anim |= launcherListFade_.update(dtMs);
        anim |= launcherListSlideY_.update(dtMs);
        anim |= launcherCalcMix_.update(dtMs);
        calcCardScale_.setTarget(calcCardPressed_ ? 0.985 : 1.0);
        calcCopyBtnScale_.setTarget(calcCopyBtnPressed_ ? 0.91 : (calcCopyBtnHovered_ ? 1.05 : 1.0));
        anim |= calcCardScale_.update(dtMs);
        anim |= calcCopyBtnScale_.update(dtMs);
        anim |= calcCheckScale_.update(dtMs);
        anim |= calcCapH_.update(dtMs);
        anim |= calcCopyFlash_.update(dtMs);
        anim |= calcCardBg_.update(dtMs);
        anim |= calcCardBd_.update(dtMs);
        anim |= calcCapCol_.update(dtMs);
        anim |= calcCopyBg_.update(dtMs);
        anim |= calcCopyFg_.update(dtMs);

        if (scrollRunning || launcherRubberBand_.isRunning()) {
            launcherPokeScrollbar();
        }
        if (launcherScrollbarHoldMs_ > 0.0) {
            launcherScrollbarHoldMs_ -= dtMs;
            if (launcherScrollbarHoldMs_ <= 0.0) {
                launcherScrollbarHoldMs_ = 0.0;
                launcherScrollbarAlpha_.animateTo(0.0, 260.0, EasingType::OutCubic);
            }
            anim = true;
        }
        anim |= launcherScrollbarAlpha_.update(dtMs);

        if (launcherLaunchPendingCollapse_) {
            launcherLaunchDelayMs_ -= dtMs;
            anim = true;
            if (launcherLaunchDelayMs_ <= 0.0) {
                launcherLaunchDelayMs_ = 0.0;
                launcherLaunchPendingCollapse_ = false;
                launcherLaunchKey_.clear();
                if (onRequestCollapse) onRequestCollapse();
                return true;
            }
        }

        for (auto it = launcherRowAnims_.begin(); it != launcherRowAnims_.end();) {
            auto& a = it->second;
            double targetScale = (!launcherPressedKey_.empty() && launcherPressedBtn_ == 0 &&
                                  it->first == launcherPressedKey_) ? 0.968 : 1.0;
            a.rowScale.setTarget(targetScale);
            bool ra = a.offsetY.update(dtMs);
            ra |= a.pinScale.update(dtMs);
            ra |= a.pinMix.update(dtMs);
            ra |= a.actionAlpha.update(dtMs);
            ra |= a.rowScale.update(dtMs);
            ra |= a.flashAlpha.update(dtMs);
            anim |= ra;

            // Prune settled offscreen/removed rows to keep map tiny
            if (!a.seenThisFrame && !ra && std::abs(a.offsetY.value()) < 0.1 &&
                std::abs(a.rowScale.value() - 1.0) < 0.005 && a.flashAlpha.value() < 0.005) {
                it = launcherRowAnims_.erase(it);
            } else {
                ++it;
            }
        }
        (void)T;

        if (calcCopiedTimerMs_ > 0.0) {
            calcCopiedTimerMs_ -= dtMs;
            if (calcCopiedTimerMs_ <= 0.0) {
                calcCopiedTimerMs_ = 0.0;
                calcJustCopied_.clear();
            }
            anim = true;
        }
        if (launcherDeleteArmTimerMs_ > 0.0) {
            launcherDeleteArmTimerMs_ -= dtMs;
            if (launcherDeleteArmTimerMs_ <= 0.0) {
                launcherDeleteArmTimerMs_ = 0.0;
                launcherDeleteArmId_.clear();
            }
            anim = true;
        }
        const auto& stMsg = hub.apps.lastStatusMsg();
        if (!stMsg.empty() && !hub.apps.isInstalling()) {
            if (stMsg != launcherLastSeenStatus_) {
                launcherLastSeenStatus_ = stMsg;
                launcherStatusTimerMs_ = 3500.0;
            }
            if (launcherStatusTimerMs_ > 0.0) {
                launcherStatusTimerMs_ -= dtMs;
                if (launcherStatusTimerMs_ <= 0.0) {
                    launcherStatusTimerMs_ = 0.0;
                    launcherLastSeenStatus_.clear();
                    hub.apps.clearStatus();
                }
                anim = true;
            }
        } else if (stMsg.empty()) {
            launcherLastSeenStatus_.clear();
            launcherStatusTimerMs_ = 0.0;
        }
    } else if (panelName == "notifications") {
        notifDndScale_.setTarget(notifDndHovered_ ? 1.03 : 1.0);
        notifClearScale_.setTarget(notifClearHovered_ ? 1.03 : 1.0);
        anim |= notifDndScale_.update(dtMs);
        anim |= notifClearScale_.update(dtMs);
    } else if (panelName == "mixer") {
        mixerMasterBar_.setValue(hub.audio.muted() ? 0.0 : hub.audio.volume(), draggingMaster_);
        mixerMicBar_.setValue(hub.audio.micMuted() ? 0.0 : hub.audio.micVolume(), draggingMic_);
        mixerMuteScale_.setTarget(mixerMuteHovered_ ? 1.04 : 1.0);
        mixerMicMuteScale_.setTarget(mixerMicMuteHovered_ ? 1.05 : 1.0);
        anim |= mixerMasterBar_.update(dtMs);
        anim |= mixerMicBar_.update(dtMs);
        anim |= mixerMuteScale_.update(dtMs);
        anim |= mixerMicMuteScale_.update(dtMs);
    } else if (panelName == "media") {
        if (hub.media.hasPlayer() && hub.media.playing()) {
            hub.media.tickPosition(dtMs / 1000.0);
            mediaWavePhaseMs_ = std::fmod(mediaWavePhaseMs_ + dtMs, 2400.0);
            mediaBusSyncAccumMs_ += dtMs;
            if (mediaBusSyncAccumMs_ >= 2000.0) {
                mediaBusSyncAccumMs_ = 0.0;
                hub.media.refreshPositionFromBus();
            }
            anim = true;
        }
        double len = hub.media.trackLenSec();
        double prog = (len > 0.5) ? std::clamp(hub.media.trackPosSec() / len, 0.0, 1.0) : 0.0;
        mediaProgBar_.setValue(prog, false);
        anim |= mediaProgBar_.update(dtMs);

        mediaStarScale_.setTarget(mediaHoveredBtn_ == 0 ? 1.08 : 1.0);
        mediaPrevScale_.setTarget(mediaHoveredBtn_ == 1 ? 1.08 : 1.0);
        mediaPlayScale_.setTarget(mediaHoveredBtn_ == 2 ? 1.08 : 1.0);
        mediaNextScale_.setTarget(mediaHoveredBtn_ == 3 ? 1.08 : 1.0);
        mediaSinkScale_.setTarget(mediaHoveredBtn_ == 4 ? 1.08 : 1.0);
        anim |= mediaStarScale_.update(dtMs);
        anim |= mediaPrevScale_.update(dtMs);
        anim |= mediaPlayScale_.update(dtMs);
        anim |= mediaNextScale_.update(dtMs);
        anim |= mediaSinkScale_.update(dtMs);
    } else if (panelName == "weather") {
        weatherCityScale_.setTarget(weatherCityHovered_ ? 1.03 : 1.0);
        anim |= weatherCityScale_.update(dtMs);
    } else {
        anim |= p0Update(panelName, dtMs);
        anim |= p1Update(panelName, dtMs);
    }

    return anim;
}

void PanelManager::draw(GlRenderer& gl, TextRenderer& tr, IconCache& icons,
                        const std::string& panelName, float x, float y, float w, float h) {
    gl.pushTransform(x, y);
    if (panelName == "launcher") {
        drawLauncher(gl, tr, icons, w, h);
    } else if (panelName == "notifications") {
        drawNotifications(gl, tr, icons, w, h);
    } else if (panelName == "mixer") {
        drawMixer(gl, tr, icons, w, h);
    } else if (panelName == "media") {
        drawMedia(gl, tr, icons, w, h);
    } else if (panelName == "weather") {
        drawWeather(gl, tr, w, h);
    } else if (panelName == "calendar") {
        drawCalendar(gl, tr, w, h);
    } else if (panelName == "power") {
        drawPower(gl, tr, w, h);
    } else if (panelName == "timer") {
        drawTimer(gl, tr, w, h);
    } else if (panelName == "clipboard") {
        drawClipboard(gl, tr, icons, w, h);
    } else if (panelName == "sysmon") {
        drawSysmon(gl, tr, w, h);
    } else if (panelName == "wallpaper") {
        drawWallpaper(gl, tr, icons, w, h);
    } else if (panelName == "recorder") {
        drawRecorder(gl, tr, w, h);
    } else {
        drawPlaceholder(gl, tr, panelName, w, h);
    }
    gl.popTransform();
}

// ───────────────────────── Launcher Panel (LauncherPanel.qml) ─────────────────────────

void PanelManager::drawLauncher(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float h) {
    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();
    auto calc = Calculator::evaluate(launcherQuery_);
    std::string trimmed = trimLauncherStr(launcherQuery_);
    bool fileMode = !launcherShowHidden_ && (launcherFilesOnly_ || launcherHasFilePrefix(trimmed));
    bool extPat = launcherHasExtPattern(trimmed);
    std::string effFileQ = launcherEffectiveFileQuery(trimmed);
    bool fileActive = !launcherShowHidden_ && !calc.valid && (extPat || effFileQ.size() >= (fileMode ? 1u : 2u));

    // 1. Search bar (height 36px)
    float barH = T.pxf(36);
    float barCy = barH * 0.5f;
    std::string leadIcon = launcherShowHidden_ ? "visibility_off"
                         : fileMode ? "folder"
                         : calc.valid ? "calculate" : "search";
    Color leadCol = launcherShowHidden_ ? Theme::orange
                  : fileMode ? Theme::blue
                  : calc.valid ? Theme::orange : Theme::text2;
    tr.drawIcon(gl, leadIcon, T.pxf(14), barCy, T.px(17), leadCol);

    // Right-side action buttons in search bar: [Clear] [Hidden] [Files]
    float btnS = T.pxf(24);
    float btnY = (barH - btnS) * 0.5f;
    float rx = w - T.pxf(4);

    launcherClearBtn_ = Rect{};
    if (!launcherQuery_.empty()) {
        rx -= btnS;
        launcherClearBtn_ = Rect{rx, btnY, btnS, btnS};
        gl.drawRoundedRect(rx, btnY, btnS, btnS, T.pxf(7), Color::rgba(1, 1, 1, 0.08f));
        tr.drawIcon(gl, "close", rx + btnS * 0.5f, barCy, T.px(15), Theme::text2);
        rx -= T.pxf(4);
    }

    launcherHiddenBtn_ = Rect{};
    if (hub.apps.hiddenCount() > 0 || launcherShowHidden_) {
        rx -= btnS;
        launcherHiddenBtn_ = Rect{rx, btnY, btnS, btnS};
        Color bg = launcherShowHidden_ ? Theme::orange.withAlpha(0.24f)
                 : (launcherHiddenBtnHovered_ ? Color::rgba(1, 1, 1, 0.12f) : Color::rgba(1, 1, 1, 0.06f));
        gl.drawRoundedRect(rx, btnY, btnS, btnS, T.pxf(7), bg);
        tr.drawIcon(gl, launcherShowHidden_ ? "visibility" : "visibility_off",
                    rx + btnS * 0.5f, barCy, T.px(14),
                    launcherShowHidden_ ? Theme::orange : Theme::text2);
        rx -= T.pxf(4);
    }

    rx -= btnS;
    launcherFilesBtn_ = Rect{rx, btnY, btnS, btnS};
    {
        Color bg = launcherFilesOnly_ ? Theme::blue.withAlpha(0.24f)
                 : (launcherFilesBtnHovered_ ? Color::rgba(1, 1, 1, 0.12f) : Color::rgba(1, 1, 1, 0.06f));
        gl.drawRoundedRect(rx, btnY, btnS, btnS, T.pxf(7), bg);
        tr.drawIcon(gl, "folder", rx + btnS * 0.5f, barCy, T.px(14),
                    launcherFilesOnly_ ? Theme::blue : Theme::text2);
    }
    rx -= T.pxf(6);

    float textX = T.pxf(33);
    float maxInpW = std::max(T.pxf(40), rx - textX);
    TextStyle inpStyle{T.fontFamily, T.px(13), FontWeight::Regular, false, 0, static_cast<int>(maxInpW)};
    if (launcherQuery_.empty()) {
        const char* ph = launcherShowHidden_ ? "Hidden apps (click eye to restore)..."
                       : launcherFilesOnly_ ? "Search files in ~..."
                       : "Search apps, files, or calculate...";
        TextStyle phStyle{T.fontFamily, T.px(12), FontWeight::Regular, false, 0, static_cast<int>(maxInpW)};
        tr.drawTextVCentered(gl, ph, textX, barCy, phStyle, Theme::text3);
        caret_.draw(gl, textX, barCy, T.pxf(16));
    } else {
        tr.drawTextVCentered(gl, launcherQuery_, textX, barCy, inpStyle, Theme::text);
        int tw = 0, th = 0;
        tr.measureText(launcherQuery_, inpStyle, tw, th);
        caret_.draw(gl, std::min(rx, textX + static_cast<float>(tw) + 1.0f), barCy, T.pxf(16));
    }

    // Thin separator
    float curY = barH + T.pxf(8);
    gl.drawRoundedRect(0, curY, w, 1.0f, 0.0f, Color::rgba(1, 1, 1, 0.08f));
    curY += T.pxf(9);

    // 2. Live Calculator Card (74px, radius 13px) with smooth enter/exit
    bool calcShown = (!launcherShowHidden_ && calc.valid);
    if (calcShown) {
        launcherLastCalcExpr_ = calc.expr;
        launcherLastCalcExtra_ = calc.extra;
        launcherLastCalcFormatted_ = calc.formatted;
    }
    if (calcShown != launcherLastCalcValid_) {
        launcherLastCalcValid_ = calcShown;
        launcherCalcMix_.animateTo(calcShown ? 1.0 : 0.0,
                                   calcShown ? 180.0 : 110.0,
                                   calcShown ? EasingType::OutCubic : EasingType::InQuad);
    }
    float calcMix = launcherCalcMix_.valuef();
    if (!calcShown || calcMix <= 0.01f) {
        calcCardHit_ = Rect{};
        calcCopyBtnHit_ = Rect{};
    }
    if (calcMix > 0.01f && !launcherLastCalcFormatted_.empty()) {
        float cardH = T.pxf(74);
        bool focusedCard = (launcherSelected_ == -1);
        bool justCopied = (!calcJustCopied_.empty() && calcJustCopied_ == launcherLastCalcFormatted_);
        Color targetCardBg = justCopied ? Theme::ok.withAlpha(0.22f)
                           : focusedCard ? Theme::orange.withAlpha(0.14f)
                           : Color::rgba(1, 1, 1, 0.06f);
        Color targetCardBd = justCopied ? Theme::ok.withAlpha(0.65f)
                           : focusedCard ? Theme::orange.withAlpha(0.45f)
                           : Color::rgba(1, 1, 1, 0.10f);
        Color targetCapCol = justCopied ? Theme::ok : Theme::orange;
        Color targetCopyBg = justCopied ? Theme::green.withAlpha(0.24f)
                           : (calcCopyBtnHovered_ ? Color::rgba(1, 1, 1, 0.16f) : Color::rgba(1, 1, 1, 0.09f));
        Color targetCopyFg = justCopied ? Theme::green : Theme::text;

        calcCardBg_.animateTo(targetCardBg, 160.0, EasingType::OutCubic);
        calcCardBd_.animateTo(targetCardBd, 160.0, EasingType::OutCubic);
        calcCapCol_.animateTo(targetCapCol, 140.0, EasingType::OutCubic);
        calcCapH_.setTarget(focusedCard ? T.pxf(34) : T.pxf(16));
        calcCopyBg_.animateTo(targetCopyBg, 140.0, EasingType::OutCubic);
        calcCopyFg_.animateTo(targetCopyFg, 140.0, EasingType::OutCubic);

        float cScale = (0.96f + 0.04f * calcMix) * calcCardScale_.valuef();
        float cSlide = (1.0f - calcMix) * -T.pxf(6);
        if (calcShown) {
            calcCardHit_ = Rect{0, curY, w, cardH};
        }
        gl.pushTransform(0.0f, cSlide, cScale, cScale, w * 0.5f, curY + cardH * 0.5f, calcMix);
        gl.drawRoundedRect(0, curY, w, cardH, T.pxf(13), calcCardBg_.value(), 1.0f, calcCardBd_.value());

        float flashA = calcCopyFlash_.valuef();
        if (flashA > 0.005f) {
            gl.drawRoundedRect(0, curY, w, cardH, T.pxf(13), Theme::green.withAlpha(flashA));
        }

        float capH = std::max(T.pxf(4), calcCapH_.valuef());
        gl.drawRoundedRect(T.pxf(5), curY + (cardH - capH) * 0.5f, T.pxf(3), capH,
                           T.pxf(1.5f), calcCapCol_.value());

        TextStyle exprSt{T.fontFamily, T.px(11), FontWeight::Medium, false, 0, static_cast<int>(w - T.pxf(120))};
        std::string exprLabel = launcherLastCalcExpr_ + " =";
        if (!launcherLastCalcExtra_.empty()) exprLabel += "  (" + launcherLastCalcExtra_ + ")";
        tr.drawTextVCentered(gl, exprLabel, T.pxf(16), curY + T.pxf(20), exprSt, Theme::text2);

        TextStyle valSt{T.fontFamily, T.px(22), FontWeight::Bold, true, 0, static_cast<int>(w - T.pxf(115))};
        tr.drawTextVCentered(gl, launcherLastCalcFormatted_, T.pxf(16), curY + T.pxf(49), valSt, Theme::text);

        float btnW = T.pxf(74);
        float btnH = T.pxf(32);
        float bx = w - btnW - T.pxf(12);
        float by = curY + (cardH - btnH) * 0.5f;
        if (calcShown) {
            calcCopyBtnHit_ = Rect{bx, by, btnW, btnH};
        }
        float btnSc = calcCopyBtnScale_.valuef();
        float icoSc = justCopied ? calcCheckScale_.valuef() : 1.0f;
        Color copyFg = calcCopyFg_.value();
        gl.pushTransform(0.0f, 0.0f, btnSc, btnSc, bx + btnW * 0.5f, by + btnH * 0.5f, 1.0f);
        gl.drawRoundedRect(bx, by, btnW, btnH, T.pxf(9), calcCopyBg_.value());
        gl.pushTransform(0.0f, 0.0f, icoSc, icoSc, bx + T.pxf(16), by + btnH * 0.5f, 1.0f);
        tr.drawIcon(gl, justCopied ? "check" : "content_copy",
                    bx + T.pxf(16), by + btnH * 0.5f, T.px(14), copyFg);
        gl.popTransform();
        TextStyle btnSt{T.fontFamily, T.px(11), FontWeight::DemiBold};
        tr.drawTextVCentered(gl, justCopied ? "Copied" : "Copy",
                             bx + T.pxf(27), by + btnH * 0.5f, btnSt, copyFg);
        gl.popTransform();
        gl.popTransform();

        curY += (cardH + T.pxf(8)) * calcMix;
    }

    // 3. Build unified list: apps + files (or hidden apps)
    struct UnifiedRow {
        int kind = 0; // 0=app, 1=file, 2=hiddenApp
        const DesktopApp* app = nullptr;
        const FileSearchItem* file = nullptr;
    };
    std::vector<UnifiedRow> rows;
    auto appMatches = (!launcherShowHidden_ && !fileMode) ? hub.apps.search(launcherQuery_, 40) : std::vector<const DesktopApp*>{};
    auto hiddenList = launcherShowHidden_ ? hub.apps.hiddenApps() : std::vector<const DesktopApp*>{};

    if (launcherShowHidden_) {
        for (const auto* a : hiddenList) rows.push_back(UnifiedRow{2, a, nullptr});
    } else {
        for (const auto* a : appMatches) rows.push_back(UnifiedRow{0, a, nullptr});
        if (fileActive) {
            for (const auto& f : hub.fileSearch.results()) rows.push_back(UnifiedRow{1, nullptr, &f});
        }
    }

    launcherRowHits_.clear();

    float hintH = T.pxf(22);
    float listBottom = h - hintH;

    auto drawBottomHintAndOverlay = [&]() {
        // 4. Persistent Drag & Drop hint (or live install status) — LauncherPanel.qml:1635-1654
        float hintCy = h - T.pxf(9);
        const auto& statusMsg = hub.apps.lastStatusMsg();
        if (!statusMsg.empty()) {
            bool isErr = hub.apps.lastStatusIsError();
            bool isBusy = hub.apps.isInstalling();
            Color col = isBusy ? Theme::blue : (isErr ? Theme::red : Theme::green);
            std::string ico = isBusy ? "downloading" : (isErr ? "error_outline" : "check_circle");
            TextStyle sSt{T.fontFamily, T.px(10), FontWeight::DemiBold, false, 0, static_cast<int>(w - T.pxf(30))};
            int tw = 0, th = 0;
            tr.measureText(statusMsg, sSt, tw, th);
            float totalW = T.pxf(12) + T.pxf(5) + std::min(w - T.pxf(30), static_cast<float>(tw));
            float sx = (w - totalW) * 0.5f;
            tr.drawIcon(gl, ico, sx + T.pxf(6), hintCy, T.px(12), col);
            tr.drawTextVCentered(gl, statusMsg, sx + T.pxf(17), hintCy, sSt, col);
        } else {
            const char* hintTxt = "Drag & drop .AppImage or executable to install";
            TextStyle hSt{T.fontFamily, T.px(10), FontWeight::Regular};
            int tw = 0, th = 0;
            tr.measureText(hintTxt, hSt, tw, th);
            float totalW = T.pxf(12) + T.pxf(5) + static_cast<float>(tw);
            float sx = (w - totalW) * 0.5f;
            gl.pushOpacity(0.65f);
            tr.drawIcon(gl, "install_desktop", sx + T.pxf(6), hintCy, T.px(12), Theme::text3);
            tr.drawTextVCentered(gl, hintTxt, sx + T.pxf(17), hintCy, hSt, Theme::text3);
            gl.popTransform();
        }

        // 5. Full-panel AppImage Drag & Drop overlay — LauncherPanel.qml:1704-1751
        if (launcherDragHovering_) {
            gl.drawRoundedRect(0.0f, 0.0f, w, h, T.pxf(14), Theme::bg.withAlpha(0.90f), 2.0f, Theme::blue);

            float boxS = T.pxf(44);
            float contentH = boxS + T.pxf(8) + T.pxf(18) + T.pxf(8) + T.pxf(14);
            float topY = (h - contentH) * 0.5f;

            gl.drawRoundedRect((w - boxS) * 0.5f, topY, boxS, boxS, T.pxf(12), Theme::blue.withAlpha(0.18f));
            tr.drawIcon(gl, "install_desktop", w * 0.5f, topY + boxS * 0.5f, T.px(24), Theme::blue);

            TextStyle titleSt{T.fontFamily, T.px(14), FontWeight::Bold};
            tr.drawTextCentered(gl, "Drop AppImage or executable to add",
                                w * 0.5f, topY + boxS + T.pxf(8) + T.pxf(9), titleSt, Theme::text);

            TextStyle subSt{T.fontFamily, T.px(11), FontWeight::Regular};
            tr.drawTextCentered(gl, "Copies to ~/.local/share & creates launcher entry",
                                w * 0.5f, topY + boxS + T.pxf(8) + T.pxf(18) + T.pxf(8) + T.pxf(7),
                                subSt, Theme::text2);
        }
    };

    if (rows.empty()) {
        launcherMaxScroll_ = 0;
        launcherSelAlpha_.setTarget(0.0);
        if (!(!launcherShowHidden_ && calc.valid)) {
            const char* emptyMsg = launcherShowHidden_ ? "No hidden applications"
                                 : (fileActive && hub.fileSearch.searching()) ? "Searching files..."
                                 : fileMode ? "No matching files"
                                 : "No matching applications";
            TextStyle emptySt{T.fontFamily, T.px(12), FontWeight::Regular};
            gl.pushTransform(0.0f, launcherListSlideY_.valuef(), 1.0f, 1.0f, 0.0f, 0.0f, launcherListFade_.valuef());
            tr.drawTextCentered(gl, emptyMsg, w * 0.5f, curY + T.pxf(24), emptySt, Theme::text3);
            gl.popTransform();
        }
        drawBottomHintAndOverlay();
        return;
    }

    float rowH = T.pxf(50);
    float rowStep = T.pxf(52);
    float availH = std::max(rowH, listBottom - curY);
    int visibleRows = std::max(1, static_cast<int>(std::floor((availH + T.pxf(2)) / rowStep)));
    int maxScroll = std::max(0, static_cast<int>(rows.size()) - visibleRows);
    launcherVisibleRows_ = visibleRows;
    launcherMaxScroll_ = maxScroll;
    launcherScroll_ = std::clamp(launcherScroll_, 0, maxScroll);
    launcherScrollPos_.setTarget(static_cast<double>(launcherScroll_));
    if (launcherSelected_ >= static_cast<int>(rows.size())) {
        launcherSelected_ = static_cast<int>(rows.size()) - 1;
    }

    // Update moving selection indicator targets
    bool hasValidSel = (launcherSelected_ >= 0 && launcherSelected_ < static_cast<int>(rows.size()));
    launcherSelAlpha_.setTarget(hasValidSel ? 1.0 : 0.0);
    if (hasValidSel) {
        launcherSelIdxPos_.setTarget(static_cast<double>(launcherSelected_));
        const auto& selU = rows[static_cast<size_t>(launcherSelected_)];
        launcherCapColor_.animateTo((selU.kind == 1) ? Theme::blue : Theme::text, 140.0, EasingType::OutCubic);
        launcherCapH_.setTarget(T.pxf(22));
    } else {
        launcherCapH_.setTarget(T.pxf(6));
    }

    // Mark row animations unseen before rendering
    for (auto& kv : launcherRowAnims_) kv.second.seenThisFrame = false;

    float baseScrollOffset = static_cast<float>(launcherScrollPos_.value());
    float rubberOffset = static_cast<float>(launcherRubberBand_.value());
    float scrollOffset = baseScrollOffset + rubberOffset;
    int firstIdx = std::max(0, static_cast<int>(std::floor(scrollOffset)) - 2);
    int lastIdx = std::min(static_cast<int>(rows.size()) - 1,
                           static_cast<int>(std::ceil(scrollOffset)) + visibleRows + 1);

    float listFade = launcherListFade_.valuef();
    float listSlideY = launcherListSlideY_.valuef();

    gl.pushClip(0.0f, curY, w, availH);
    gl.pushTransform(0.0f, listSlideY, 1.0f, 1.0f, 0.0f, 0.0f, listFade);

    // Unified sliding selection highlight pill (drawn behind rows)
    float selAlpha = launcherSelAlpha_.valuef();
    if (selAlpha > 0.01f) {
        float selIdxF = launcherSelIdxPos_.valuef();
        float selY = curY + (selIdxF - scrollOffset) * rowStep;
        float selScale = 1.0f;
        if (hasValidSel) {
            const auto& su = rows[static_cast<size_t>(launcherSelected_)];
            std::string sk = (su.kind == 0 && su.app) ? ("app:" + su.app->id)
                           : (su.kind == 1 && su.file) ? ("file:" + su.file->path)
                           : (su.kind == 2 && su.app) ? ("hid:" + su.app->id) : "";
            auto sit = launcherRowAnims_.find(sk);
            if (sit != launcherRowAnims_.end() && std::abs(sit->second.offsetY.valuef()) <= 0.5f) {
                selScale = sit->second.rowScale.valuef();
            }
        }
        gl.pushTransform(0.0f, 0.0f, selScale, selScale, w * 0.5f, selY + rowH * 0.5f, selAlpha);
        gl.drawRoundedRect(0, selY, w, rowH, T.pxf(11), Color::rgba(1, 1, 1, 0.11f));
        float capH = std::max(T.pxf(4), launcherCapH_.valuef());
        gl.drawRoundedRect(T.pxf(4), selY + (rowH - capH) * 0.5f, T.pxf(3), capH,
                           T.pxf(1.5f), launcherCapColor_.value());
        gl.popTransform();
    }

    int iconPx = T.px(22);
    float actS = T.pxf(24);
    float sbReserve = (maxScroll > 0 && launcherScrollbarAlpha_.valuef() > 0.01f) ? T.pxf(5) : 0.0f;

    auto getRowKey = [](const UnifiedRow& u) -> std::string {
        if (u.kind == 0 && u.app) return "app:" + u.app->id;
        if (u.kind == 1 && u.file) return "file:" + u.file->path;
        if (u.kind == 2 && u.app) return "hid:" + u.app->id;
        return "";
    };

    // Prepare row animation states & split into stationary vs flying/elevated pass
    std::vector<int> normalPass;
    std::vector<int> elevatedPass;
    normalPass.reserve(static_cast<size_t>(std::max(0, lastIdx - firstIdx + 1)));

    for (int idx = firstIdx; idx <= lastIdx; ++idx) {
        const auto& u = rows[static_cast<size_t>(idx)];
        std::string key = getRowKey(u);
        auto& anim = launcherRowAnims_[key];
        anim.seenThisFrame = true;
        if (!anim.initialized) {
            anim.initialized = true;
            anim.lastIdx = idx;
            bool isPinned = (u.kind == 0 && u.app && u.app->pinned);
            anim.lastPinned = isPinned;
            anim.pinMix.snap(isPinned ? 1.0 : 0.0);
            bool showInit = (idx == launcherSelected_ || idx == launcherHovered_);
            anim.actionAlpha.snap(showInit ? 1.0 : 0.0);
        }

        float ry = curY + (static_cast<float>(idx) - scrollOffset) * rowStep + anim.offsetY.valuef();
        if (ry + rowH < curY - T.pxf(8) || ry > curY + availH + T.pxf(8)) continue;

        bool elevated = (std::abs(anim.offsetY.valuef()) > 0.5f) ||
                        (key == launcherPressedKey_) || (key == launcherLaunchKey_);
        if (elevated) elevatedPass.push_back(idx);
        else normalPass.push_back(idx);
    }

    auto renderRow = [&](int idx, bool elevated) {
        const auto& u = rows[static_cast<size_t>(idx)];
        std::string key = getRowKey(u);
        auto& anim = launcherRowAnims_[key];
        float offY = anim.offsetY.valuef();
        float ry = curY + (static_cast<float>(idx) - scrollOffset) * rowStep + offY;
        float rcy = ry + rowH * 0.5f;
        bool sel = (idx == launcherSelected_);
        bool hov = (idx == launcherHovered_);
        float rScale = anim.rowScale.valuef();
        float flashA = anim.flashAlpha.valuef();

        bool showActs = false;
        if (u.kind == 0 && u.app) {
            showActs = sel || hov || (launcherDeleteArmId_ == u.app->id);
            bool isPinned = u.app->pinned;
            if (isPinned != anim.lastPinned) {
                anim.lastPinned = isPinned;
                anim.pinMix.setTarget(isPinned ? 1.0 : 0.0);
            }
        } else if (u.kind == 1 && u.file) {
            showActs = sel || hov;
        } else if (u.kind == 2 && u.app) {
            showActs = true;
        }
        anim.actionAlpha.setTarget(showActs ? 1.0 : 0.0);
        float actAlpha = anim.actionAlpha.valuef();
        float actSlide = (1.0f - actAlpha) * T.pxf(6);

        gl.pushTransform(0.0f, 0.0f, rScale, rScale, w * 0.5f, rcy, 1.0f);

        // Elevated/flying rows draw a subtle opaque-ish backdrop so they glide cleanly over others
        if (elevated && std::abs(offY) > 0.5f) {
            gl.drawRoundedRect(0, ry, w, rowH, T.pxf(11), Color::rgba(0.09f, 0.09f, 0.10f, 0.92f),
                               1.0f, Color::rgba(1, 1, 1, 0.10f));
        } else if (hov && !sel) {
            gl.drawRoundedRect(0, ry, w, rowH, T.pxf(11), Color::rgba(1, 1, 1, 0.055f));
        }

        // Launch / pin flash highlight
        if (flashA > 0.005f) {
            gl.drawRoundedRect(0, ry, w, rowH, T.pxf(11), anim.flashColor.withAlpha(flashA));
        }

        // Icon backdrop (34x34, radius 9)
        float boxS = T.pxf(34);
        float boxX = T.pxf(14);
        float boxY = ry + (rowH - boxS) * 0.5f;
        gl.drawRoundedRect(boxX, boxY, boxS, boxS, T.pxf(9), Color::rgba(1, 1, 1, 0.06f));

        LauncherRowHit hit;
        hit.kind = u.kind;
        hit.key = key;
        hit.index = idx;
        hit.rowRect = Rect{0, ry, w, rowH};

        float rightLimit = w - T.pxf(12) - sbReserve;
        if (u.kind == 0 && u.app) {
            hit.idOrPath = u.app->id;
            GLuint tex = icons.getTexture(u.app->icon, iconPx * 2);
            if (tex != 0) {
                float ix = boxX + (boxS - static_cast<float>(iconPx)) * 0.5f;
                float iy = boxY + (boxS - static_cast<float>(iconPx)) * 0.5f;
                gl.drawTexture(tex, ix, iy, static_cast<float>(iconPx), static_cast<float>(iconPx),
                               Color(1, 1, 1, 1), T.pxf(5));
            } else {
                tr.drawIcon(gl, "apps", boxX + boxS * 0.5f, boxY + boxS * 0.5f, T.px(18), Theme::text2);
            }

            float pinMix = anim.pinMix.valuef();
            float pinSc = anim.pinScale.valuef();
            Color pinIconCol = Color::lerp(Theme::text3, Theme::orange, pinMix);

            // Right action buttons: Pin + Hide + Delete (if user-deletable)
            if (showActs || actAlpha > 0.01f) {
                float rightEdge = w - T.pxf(10) - sbReserve;
                Rect delR{};
                float delW = 0.0f;
                bool confirming = (launcherDeleteArmId_ == u.app->id);
                if (u.app->userDeletable) {
                    bool delHov = (launcherHoverActionIdx_ == idx && launcherHoverActionBtn_ == 3);
                    float delH = T.pxf(26);
                    delW = T.pxf(26);
                    TextStyle delSt{T.fontFamily, T.px(10), FontWeight::Bold};
                    if (confirming) {
                        int dtw = 0, dth = 0;
                        tr.measureText("Delete?", delSt, dtw, dth);
                        delW = static_cast<float>(dtw) + T.pxf(12);
                    }
                    delR = Rect{rightEdge - delW, rcy - delH * 0.5f, delW, delH};
                    if (showActs) hit.deleteRect = delR;
                    rightEdge = delR.x - T.pxf(4);

                    gl.pushTransform(actSlide, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, actAlpha);
                    Color delBg = confirming ? Theme::red.withAlpha(0.28f)
                                : (delHov ? Theme::red.withAlpha(0.18f) : Color::rgba(1, 1, 1, 0.08f));
                    gl.drawRoundedRect(delR.x, delR.y, delW, delH, T.pxf(7), delBg);
                    if (confirming) {
                        tr.drawTextCentered(gl, "Delete?", delR.x + delW * 0.5f, rcy, delSt, Theme::red);
                    } else {
                        tr.drawIcon(gl, "delete_outline", delR.x + delW * 0.5f, rcy, T.px(14),
                                    delHov ? Theme::red : Theme::text2);
                    }
                    gl.popTransform();
                }

                Rect hideR{rightEdge - actS, rcy - actS * 0.5f, actS, actS};
                Rect pinR{hideR.x - T.pxf(4) - actS, rcy - actS * 0.5f, actS, actS};
                if (showActs) {
                    hit.pinOrFolderRect = pinR;
                    hit.hideOrUnhideRect = hideR;
                    hit.rowRect.w = pinR.x - T.pxf(4);
                    rightLimit = pinR.x - T.pxf(6);
                } else if (pinMix > 0.05f) {
                    rightLimit = w - T.pxf(34) - sbReserve;
                }

                bool pinHov = (launcherHoverActionIdx_ == idx && launcherHoverActionBtn_ == 1);
                bool hideHov = (launcherHoverActionIdx_ == idx && launcherHoverActionBtn_ == 2);
                bool pinPressed = (launcherPressedKey_ == key && launcherPressedBtn_ == 1);
                float pBtnSc = pinPressed ? 0.86f : (pinHov ? 1.08f : 1.0f);

                gl.pushTransform(actSlide, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, actAlpha);
                if (pinHov || pinMix > 0.02f) {
                    Color pBg = Color::lerp(pinHov ? Color::rgba(1, 1, 1, 0.10f) : Color::rgba(1, 1, 1, 0.0f),
                                            Theme::orange.withAlpha(0.20f), pinMix);
                    gl.pushTransform(0.0f, 0.0f, pBtnSc, pBtnSc, pinR.x + actS * 0.5f, rcy, 1.0f);
                    gl.drawRoundedRect(pinR.x, pinR.y, actS, actS, T.pxf(6), pBg);
                    gl.popTransform();
                }
                gl.pushTransform(0.0f, 0.0f, pinSc * pBtnSc, pinSc * pBtnSc, pinR.x + actS * 0.5f, rcy, 1.0f);
                tr.drawIcon(gl, "push_pin", pinR.x + actS * 0.5f, rcy, T.px(14),
                            (pinHov && pinMix < 0.5f) ? Theme::text : pinIconCol);
                gl.popTransform();

                bool hidePressed = (launcherPressedKey_ == key && launcherPressedBtn_ == 2);
                float hBtnSc = hidePressed ? 0.86f : (hideHov ? 1.08f : 1.0f);
                gl.pushTransform(0.0f, 0.0f, hBtnSc, hBtnSc, hideR.x + actS * 0.5f, rcy, 1.0f);
                if (hideHov) {
                    gl.drawRoundedRect(hideR.x, hideR.y, actS, actS, T.pxf(6), Theme::red.withAlpha(0.16f));
                }
                tr.drawIcon(gl, "visibility_off", hideR.x + actS * 0.5f, rcy, T.px(14),
                            hideHov ? Theme::red : Theme::text3);
                gl.popTransform();
                gl.popTransform();
            }

            // Resting pinned badge (cross-fades inversely with action buttons)
            if (pinMix > 0.02f && actAlpha < 0.99f) {
                float badgeA = (1.0f - actAlpha) * pinMix * 0.88f;
                float bx = w - T.pxf(20) - sbReserve;
                gl.pushTransform(0.0f, 0.0f, pinSc, pinSc, bx, rcy, badgeA);
                tr.drawIcon(gl, "push_pin", bx, rcy, T.px(13), Theme::orange);
                gl.popTransform();
                if (!showActs) rightLimit = w - T.pxf(34) - sbReserve;
            }

            float tx = boxX + boxS + T.pxf(12);
            int textMaxW = std::max(T.px(40), static_cast<int>(rightLimit - tx));
            TextStyle nameSt{T.fontFamily, T.px(13), FontWeight::DemiBold, false, 0, textMaxW};
            tr.drawTextVCentered(gl, u.app->name, tx, ry + T.pxf(17), nameSt, Theme::text);

            const std::string& sub = !u.app->genericName.empty() ? u.app->genericName
                                   : (!u.app->comment.empty() ? u.app->comment : u.app->id);
            TextStyle subSt{T.fontFamily, T.px(11), FontWeight::Regular, false, 0, textMaxW};
            tr.drawTextVCentered(gl, sub, tx, ry + T.pxf(34), subSt, Theme::text2);
        } else if (u.kind == 1 && u.file) {
            hit.idOrPath = u.file->path;
            hit.dirPath = u.file->dirPath;
            hit.isDir = u.file->isDir;
            tr.drawIcon(gl, u.file->icon, boxX + boxS * 0.5f, boxY + boxS * 0.5f, T.px(18), u.file->iconColor);

            Rect fldR{w - T.pxf(10) - sbReserve - actS, rcy - actS * 0.5f, actS, actS};
            if (showActs) {
                hit.pinOrFolderRect = fldR;
                hit.rowRect.w = fldR.x - T.pxf(4);
                rightLimit = fldR.x - T.pxf(6);
            }
            bool fldHov = (launcherHoverActionIdx_ == idx && launcherHoverActionBtn_ == 1);
            if (showActs || actAlpha > 0.01f) {
                gl.pushTransform(actSlide, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, actAlpha);
                if (fldHov) gl.drawRoundedRect(fldR.x, fldR.y, actS, actS, T.pxf(6), Color::rgba(1, 1, 1, 0.12f));
                tr.drawIcon(gl, "folder_open", fldR.x + actS * 0.5f, rcy, T.px(14),
                            fldHov ? Theme::blue : Theme::text3);
                gl.popTransform();
            }

            float tx = boxX + boxS + T.pxf(12);
            int textMaxW = std::max(T.px(40), static_cast<int>(rightLimit - tx));
            TextStyle nameSt{T.fontFamily, T.px(13), FontWeight::DemiBold, false, 0, textMaxW};
            tr.drawTextVCentered(gl, u.file->name, tx, ry + T.pxf(17), nameSt, Theme::text);

            TextStyle subSt{T.fontFamily, T.px(11), FontWeight::Regular, false, 0, textMaxW};
            tr.drawTextVCentered(gl, u.file->relDir, tx, ry + T.pxf(34), subSt, Theme::text3);
        } else if (u.kind == 2 && u.app) {
            hit.idOrPath = u.app->id;
            GLuint tex = icons.getTexture(u.app->icon, iconPx * 2);
            if (tex != 0) {
                float ix = boxX + (boxS - static_cast<float>(iconPx)) * 0.5f;
                float iy = boxY + (boxS - static_cast<float>(iconPx)) * 0.5f;
                gl.drawTexture(tex, ix, iy, static_cast<float>(iconPx), static_cast<float>(iconPx),
                               Color(1, 1, 1, 0.65f), T.pxf(5));
            } else {
                tr.drawIcon(gl, "apps", boxX + boxS * 0.5f, boxY + boxS * 0.5f, T.px(18), Theme::text3);
            }

            float rightEdge = w - T.pxf(10) - sbReserve;
            if (u.app->userDeletable) {
                bool confirming = (launcherDeleteArmId_ == u.app->id);
                bool delHov = (launcherHoverActionIdx_ == idx && launcherHoverActionBtn_ == 3);
                float delH = T.pxf(26);
                float delW = T.pxf(26);
                TextStyle delSt{T.fontFamily, T.px(10), FontWeight::Bold};
                if (confirming) {
                    int dtw = 0, dth = 0;
                    tr.measureText("Delete?", delSt, dtw, dth);
                    delW = static_cast<float>(dtw) + T.pxf(12);
                }
                Rect delR{rightEdge - delW, rcy - delH * 0.5f, delW, delH};
                hit.deleteRect = delR;
                Color delBg = confirming ? Theme::red.withAlpha(0.28f)
                            : (delHov ? Theme::red.withAlpha(0.18f) : Color::rgba(1, 1, 1, 0.08f));
                gl.drawRoundedRect(delR.x, delR.y, delW, delH, T.pxf(7), delBg);
                if (confirming) {
                    tr.drawTextCentered(gl, "Delete?", delR.x + delW * 0.5f, rcy, delSt, Theme::red);
                } else {
                    tr.drawIcon(gl, "delete_outline", delR.x + delW * 0.5f, rcy, T.px(14),
                                delHov ? Theme::red : Theme::text2);
                }
                rightEdge = delR.x - T.pxf(4);
            }

            Rect unhideR{rightEdge - actS, rcy - actS * 0.5f, actS, actS};
            hit.hideOrUnhideRect = unhideR;
            hit.rowRect.w = unhideR.x - T.pxf(4);
            rightLimit = unhideR.x - T.pxf(6);
            bool uHov = (launcherHoverActionIdx_ == idx && launcherHoverActionBtn_ == 2);
            gl.drawRoundedRect(unhideR.x, unhideR.y, actS, actS, T.pxf(6),
                               uHov ? Theme::green.withAlpha(0.22f) : Color::rgba(1, 1, 1, 0.08f));
            tr.drawIcon(gl, "visibility", unhideR.x + actS * 0.5f, rcy, T.px(14),
                        uHov ? Theme::green : Theme::text2);

            float tx = boxX + boxS + T.pxf(12);
            int textMaxW = std::max(T.px(40), static_cast<int>(rightLimit - tx));
            TextStyle nameSt{T.fontFamily, T.px(13), FontWeight::DemiBold, false, 0, textMaxW};
            tr.drawTextVCentered(gl, u.app->name, tx, ry + T.pxf(17), nameSt, Theme::text2);
            TextStyle subSt{T.fontFamily, T.px(11), FontWeight::Regular, false, 0, textMaxW};
            tr.drawTextVCentered(gl, "Hidden · click eye or Enter to restore", tx, ry + T.pxf(34), subSt, Theme::text3);
        }

        gl.popTransform();
        launcherRowHits_.push_back(std::move(hit));
    };

    for (int idx : normalPass) renderRow(idx, false);
    for (int idx : elevatedPass) renderRow(idx, true);

    gl.popTransform(); // listFade + listSlideY

    // Soft top & bottom edge fades when content extends past clip bounds
    float fadeH = T.pxf(18);
    float topHiddenPx = std::max(0.0f, scrollOffset * rowStep);
    float botHiddenPx = std::max(0.0f, (static_cast<float>(maxScroll) - scrollOffset) * rowStep);
    float topFadeMix = std::clamp(topHiddenPx / fadeH, 0.0f, 1.0f);
    float botFadeMix = std::clamp(botHiddenPx / fadeH, 0.0f, 1.0f);
    constexpr int kFadeBands = 8;
    float bandH = fadeH / static_cast<float>(kFadeBands);
    if (topFadeMix > 0.02f) {
        for (int b = 0; b < kFadeBands; ++b) {
            float t = static_cast<float>(b) / static_cast<float>(kFadeBands);
            float a = (1.0f - t) * (1.0f - t) * topFadeMix * 0.85f;
            gl.drawRoundedRect(0.0f, curY + static_cast<float>(b) * bandH, w, bandH + 0.5f, 0.0f,
                               Theme::bg.withAlpha(a));
        }
    }
    if (botFadeMix > 0.02f) {
        for (int b = 0; b < kFadeBands; ++b) {
            float t = static_cast<float>(b + 1) / static_cast<float>(kFadeBands);
            float a = t * t * botFadeMix * 0.85f;
            gl.drawRoundedRect(0.0f, curY + availH - fadeH + static_cast<float>(b) * bandH, w, bandH + 0.5f, 0.0f,
                               Theme::bg.withAlpha(a));
        }
    }

    // Thin auto-hiding scrollbar on the right edge
    float sbAlpha = launcherScrollbarAlpha_.valuef();
    if (maxScroll > 0 && sbAlpha > 0.01f) {
        float totalContentH = static_cast<float>(rows.size()) * rowStep;
        float trackPad = T.pxf(4);
        float trackH = std::max(T.pxf(20), availH - trackPad * 2.0f);
        float thumbH = std::max(T.pxf(22), trackH * (availH / std::max(availH, totalContentH)));
        float frac = std::clamp(scrollOffset / std::max(1.0f, static_cast<float>(maxScroll)), 0.0f, 1.0f);
        float thumbY = curY + trackPad + frac * (trackH - thumbH);
        float sbW = T.pxf(3);
        gl.drawRoundedRect(w - sbW - T.pxf(1), thumbY, sbW, thumbH, sbW * 0.5f,
                           Color::rgba(1.0f, 1.0f, 1.0f, 0.30f * sbAlpha));
    }

    gl.popClip();

    drawBottomHintAndOverlay();
}

// ───────────────────────── Notifications Panel (NotificationsPanel.qml) ─────────────────────────

void PanelManager::drawNotifications(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float h) {
    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();
    const auto& list = hub.notifs.notifs();

    // Header (height 36px, exact NotificationsPanel.qml lines 37-123)
    float headH = T.pxf(36);
    TextStyle titleSt{T.fontFamily, T.px(16), FontWeight::Bold};
    tr.drawTextVCentered(gl, "Notifications", 0, headH * 0.5f, titleSt, Theme::text);
    int titleW = 0, titleH = 0;
    tr.measureText("Notifications", titleSt, titleW, titleH);

    // "Do Not Disturb: On/Off [D]" rounded-full pill
    bool dnd = hub.notifs.dnd();
    std::string dndText = dnd ? "Do Not Disturb: On [D]" : "Do Not Disturb: Off [D]";
    TextStyle pillSt{T.fontFamily, T.px(11), FontWeight::Medium};
    int dndTw = 0, dndTh = 0;
    tr.measureText(dndText, pillSt, dndTw, dndTh);
    float pillH = T.pxf(28);
    float dndW = static_cast<float>(dndTw) + T.pxf(38);
    notifDndBtn_ = Rect{static_cast<float>(titleW) + T.pxf(10), (headH - pillH) * 0.5f, dndW, pillH};
    {
        float sc = notifDndScale_.valuef();
        gl.pushTransform(notifDndBtn_.x, notifDndBtn_.y, sc, sc, dndW * 0.5f, pillH * 0.5f);
        gl.drawRoundedRect(0, 0, dndW, pillH, pillH * 0.5f,
                           dnd ? Theme::purple : (notifDndHovered_ ? Theme::cardHover : Theme::card));
        tr.drawIcon(gl, dnd ? "do_not_disturb_on" : "notifications_active",
                    T.pxf(16), pillH * 0.5f, T.px(14), Theme::text);
        tr.drawTextVCentered(gl, dndText, T.pxf(28), pillH * 0.5f, pillSt, Theme::text);
        gl.popTransform();
    }

    // "Clear All [C]" rounded-full pill (visible when list non-empty)
    if (!list.empty()) {
        int clrTw = 0, clrTh = 0;
        tr.measureText("Clear All [C]", pillSt, clrTw, clrTh);
        float clrW = static_cast<float>(clrTw) + T.pxf(22);
        notifClearBtn_ = Rect{w - clrW, (headH - pillH) * 0.5f, clrW, pillH};
        float sc = notifClearScale_.valuef();
        gl.pushTransform(notifClearBtn_.x, notifClearBtn_.y, sc, sc, clrW * 0.5f, pillH * 0.5f);
        gl.drawRoundedRect(0, 0, clrW, pillH, pillH * 0.5f,
                           notifClearHovered_ ? Theme::cardHover : Theme::card);
        tr.drawTextCentered(gl, "Clear All [C]", clrW * 0.5f, pillH * 0.5f, pillSt, Theme::text2);
        gl.popTransform();
    } else {
        notifClearBtn_ = Rect{};
    }

    float curY = headH + T.pxf(10);
    notifDismissHits_.clear();

    // Empty state (height 120px, radius 20px, Theme.card)
    if (list.empty()) {
        float eh = T.pxf(120);
        gl.drawRoundedRect(0, curY, w, eh, T.pxf(20), Theme::card);
        tr.drawIcon(gl, dnd ? "do_not_disturb_on" : "notifications_none",
                    w * 0.5f, curY + T.pxf(46), T.px(28), Theme::text3);
        TextStyle st{T.fontFamily, T.px(13), FontWeight::Regular};
        tr.drawTextCentered(gl, "No notifications", w * 0.5f, curY + T.pxf(80), st, Theme::text2);
        return;
    }

    // Notification cards (height 68px, radius 16px, spacing 8px)
    float cardH = T.pxf(68);
    float cardStep = T.pxf(76);
    int visible = std::max(1, static_cast<int>(std::floor((h - curY + T.pxf(8)) / cardStep)));
    notifScroll_ = std::clamp(notifScroll_, 0, std::max(0, static_cast<int>(list.size()) - visible));

    for (int i = 0; i < visible; ++i) {
        int idx = notifScroll_ + i;
        if (idx >= static_cast<int>(list.size())) break;
        const auto& n = list[static_cast<size_t>(idx)];
        float ry = curY + i * cardStep;
        bool hov = (idx == notifHovered_);

        gl.drawRoundedRect(0, ry, w, cardH, T.pxf(16), hov ? Theme::cardHover : Theme::card);

        // 40x40 rounded icon box (radius 10)
        float iconS = T.pxf(40);
        float ix = T.pxf(12);
        float iy = ry + (cardH - iconS) * 0.5f;
        gl.drawRoundedRect(ix, iy, iconS, iconS, T.pxf(10), Color::rgba(1, 1, 1, 0.08f));
        GLuint tex = n.iconPath.empty() ? 0 : icons.getTexture(n.iconPath, T.px(80));
        if (tex == 0 && !n.pixRgba.empty()) {
            tex = icons.getOrUploadRgba("notif:" + std::to_string(n.id) + "#" + std::to_string(n.iconRev),
                                        n.pixW, n.pixH, n.pixRgba.data());
        }
        if (tex != 0) {
            gl.drawTexture(tex, ix, iy, iconS, iconS, Color(1, 1, 1, 1), T.pxf(10));
        } else {
            tr.drawIcon(gl, "notifications", ix + iconS * 0.5f, iy + iconS * 0.5f, T.px(20), Theme::text);
        }

        float tx = ix + iconS + T.pxf(12);
        float rightEdge = w - T.pxf(40);
        int sumMaxW = static_cast<int>(rightEdge - tx - T.pxf(44));
        TextStyle sumSt{T.fontFamily, T.px(13), FontWeight::DemiBold, false, 0, sumMaxW};
        tr.drawTextVCentered(gl, n.summary.empty() ? n.appName : n.summary,
                             tx, ry + T.pxf(23), sumSt, Theme::text);

        TextStyle timeSt{T.fontFamily, T.px(10), FontWeight::Regular, true};
        tr.drawTextRightVCentered(gl, n.time, rightEdge, ry + T.pxf(23), timeSt, Theme::text3);

        TextStyle bodySt{T.fontFamily, T.px(11), FontWeight::Regular, false, 0, static_cast<int>(rightEdge - tx)};
        tr.drawTextVCentered(gl, n.body.empty() ? n.appName : n.body,
                             tx, ry + T.pxf(44), bodySt, Theme::text2);

        Rect closeHit{w - T.pxf(34), ry + (cardH - T.pxf(24)) * 0.5f, T.pxf(24), T.pxf(24)};
        notifDismissHits_.push_back({n.id, closeHit});
        tr.drawIcon(gl, "close", closeHit.x + closeHit.w * 0.5f, closeHit.y + closeHit.h * 0.5f,
                    T.px(14), hov ? Theme::text : Theme::text3);
    }
}

// ───────────────────────── Mixer Panel (MixerPanel.qml + VolumeCard.qml) ─────────────────────────

void PanelManager::drawMixer(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float /*h*/) {
    const auto& T = Theme::instance();
    const auto& aud = ServiceHub::instance().audio;
    float curY = 0.0f;

    // 1. VolumeCard (radius 18px, padding 12px — exact VolumeCard.qml)
    const auto& sinks = aud.sinks();
    bool multiSink = sinks.size() > 1;
    float volCardH = T.pxf(24 + 34 + 10 + 12) + (multiSink ? T.pxf(34) : 0.0f);
    gl.drawRoundedRect(0, curY, w, volCardH, T.pxf(18), Theme::card);

    float inX = T.pxf(12);
    float inW = w - T.pxf(24);
    float inY = curY + T.pxf(12);

    // Header (34px): 32x32 mute button + "Volume" & sink name + 17px bold percentage
    mixerMasterMuteHit_ = Rect{inX, inY + T.pxf(1), T.pxf(32), T.pxf(32)};
    {
        float sc = mixerMuteScale_.valuef();
        gl.pushTransform(mixerMasterMuteHit_.x, mixerMasterMuteHit_.y, sc, sc, T.pxf(16), T.pxf(16));
        gl.drawRoundedRect(0, 0, T.pxf(32), T.pxf(32), T.pxf(10),
                           aud.muted() ? Theme::alert : Color::rgba(1, 1, 1, 0.10f));
        tr.drawIcon(gl, aud.audioIcon(), T.pxf(16), T.pxf(16), T.px(17),
                    aud.muted() ? Theme::text : T.accentColor);
        gl.popTransform();
    }

    char pctBuf[16];
    std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(std::lround(aud.volume() * 100.0)));
    TextStyle pctBigSt{T.fontFamily, T.px(17), FontWeight::Bold, true};
    int pctW = 0, pctH = 0;
    tr.measureText(pctBuf, pctBigSt, pctW, pctH);
    tr.drawTextRightVCentered(gl, pctBuf, inX + inW, inY + T.pxf(17),
                              pctBigSt, aud.muted() ? Theme::alert : T.accentColor);

    float lblX = inX + T.pxf(42);
    int lblMaxW = static_cast<int>(inW - T.pxf(52) - static_cast<float>(pctW));
    TextStyle volTitleSt{T.fontFamily, T.px(13), FontWeight::DemiBold};
    tr.drawTextVCentered(gl, "Volume", lblX, inY + T.pxf(9), volTitleSt, Theme::text);

    std::string sinkLabel = aud.muted() ? "Muted [M]" : "Default Output";
    if (!aud.muted() && aud.activeSinkIdx() >= 0 && aud.activeSinkIdx() < static_cast<int>(sinks.size())) {
        sinkLabel = sinks[static_cast<size_t>(aud.activeSinkIdx())].description;
    }
    TextStyle sinkSubSt{T.fontFamily, T.px(11), FontWeight::Regular, false, 0, lblMaxW};
    tr.drawTextVCentered(gl, sinkLabel, lblX, inY + T.pxf(25),
                         sinkSubSt, aud.muted() ? Theme::alert : Theme::text2);

    // 12px sleek interactive Bar slider
    float barY = inY + T.pxf(44);
    float barH = T.pxf(12);
    mixerMasterHit_ = Rect{inX, barY - T.pxf(6), inW, barH + T.pxf(12)};
    mixerMasterBar_.draw(gl, inX, barY, inW, barH,
                         aud.muted() ? Theme::alert : T.accentColor);

    // Horizontal rounded-full sink pills (white active + black text, exact VolumeCard.qml lines 134-182)
    sinkPillHits_.clear();
    if (multiSink) {
        float py = barY + barH + T.pxf(10);
        float ph = T.pxf(24);
        float px = inX;
        TextStyle chipSt{T.fontFamily, T.px(11), FontWeight::Medium, false, 0, T.px(130)};
        for (size_t i = 0; i < sinks.size(); ++i) {
            const auto& s = sinks[i];
            int tw = 0, th = 0;
            tr.measureText(s.description, chipSt, tw, th);
            float cw = std::min(T.pxf(160), static_cast<float>(tw) + T.pxf(34));
            if (px + cw > inX + inW + 1.0f && i > 0) break;
            sinkPillHits_.push_back(Rect{px, py, cw, ph});
            gl.drawRoundedRect(px, py, cw, ph, ph * 0.5f,
                               s.isDefault ? Theme::text : Color::rgba(1, 1, 1, 0.08f));
            tr.drawIcon(gl, s.icon, px + T.pxf(14), py + ph * 0.5f, T.px(13),
                        s.isDefault ? Color::hex(0x000000) : Theme::text2);
            tr.drawTextVCentered(gl, s.description, px + T.pxf(24), py + ph * 0.5f,
                                 chipSt, s.isDefault ? Color::hex(0x000000) : Theme::text);
            px += cw + T.pxf(6);
        }
    }

    curY += volCardH + T.pxf(8);

    // 2. Compact single-row Microphone Card (height 42px, radius 14px — exact MixerPanel.qml lines 78-157)
    float micH = T.pxf(42);
    gl.drawRoundedRect(0, curY, w, micH, T.pxf(14), Theme::card);
    float mcy = curY + micH * 0.5f;

    mixerMicMuteHit_ = Rect{T.pxf(8), mcy - T.pxf(13), T.pxf(26), T.pxf(26)};
    {
        float sc = mixerMicMuteScale_.valuef();
        gl.pushTransform(mixerMicMuteHit_.x, mixerMicMuteHit_.y, sc, sc, T.pxf(13), T.pxf(13));
        gl.drawRoundedRect(0, 0, T.pxf(26), T.pxf(26), T.pxf(8),
                           aud.micMuted() ? Theme::alert : Color::rgba(1, 1, 1, 0.10f));
        tr.drawIcon(gl, aud.micMuted() ? "mic_off" : "mic", T.pxf(13), T.pxf(13), T.px(15),
                    aud.micMuted() ? Theme::text : T.accentColor);
        gl.popTransform();
    }

    TextStyle micLblSt{T.fontFamily, T.px(11), FontWeight::DemiBold};
    tr.drawTextVCentered(gl, "Microphone", T.pxf(43), mcy, micLblSt,
                         aud.micMuted() ? Theme::alert : Theme::text2);

    float mbx = T.pxf(120);
    float mbw = w - mbx - T.pxf(48);
    mixerMicHit_ = Rect{mbx, curY + T.pxf(6), mbw, micH - T.pxf(12)};
    mixerMicBar_.draw(gl, mbx, mcy - T.pxf(3), mbw, T.pxf(6),
                      aud.micMuted() ? Theme::alert : T.accentColor);

    std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(std::lround(aud.micVolume() * 100.0)));
    TextStyle micPctSt{T.fontFamily, T.px(11), FontWeight::DemiBold, true};
    tr.drawTextRightVCentered(gl, pctBuf, w - T.pxf(10), mcy, micPctSt,
                              aud.micMuted() ? Theme::alert : Theme::text2);

    curY += micH + T.pxf(8);

    // 3. Applications Card (only visible when streams > 0 — exact MixerPanel.qml lines 160-330)
    streamHits_.clear();
    const auto& streams = aud.streams();
    if (streams.empty()) return;

    int showCount = std::min<int>(3, static_cast<int>(streams.size()));
    float rowsH = showCount * T.pxf(34) - T.pxf(6);
    float appCardH = T.pxf(20 + 16 + 8) + rowsH;
    gl.drawRoundedRect(0, curY, w, appCardH, T.pxf(16), Theme::card);

    float sx = T.pxf(10);
    float sw = w - T.pxf(20);
    float sy = curY + T.pxf(10);

    tr.drawIcon(gl, "tune", sx + T.pxf(7), sy + T.pxf(8), T.px(13), Theme::text3);
    TextStyle appHeadSt{T.fontFamily, T.px(11), FontWeight::Bold};
    tr.drawTextVCentered(gl, "Applications", sx + T.pxf(19), sy + T.pxf(8), appHeadSt, Theme::text2);
    TextStyle cntSt{T.fontFamily, T.px(10), FontWeight::Medium, true};
    tr.drawTextRightVCentered(gl, std::to_string(streams.size()), sx + sw, sy + T.pxf(8), cntSt, Theme::text3);

    sy += T.pxf(24);
    for (int i = 0; i < showCount; ++i) {
        const auto& st = streams[static_cast<size_t>(i)];
        float rowH = T.pxf(28);
        float rcy = sy + rowH * 0.5f;

        Rect muteRect{sx, rcy - T.pxf(11), T.pxf(22), T.pxf(22)};
        gl.drawRoundedRect(muteRect.x, muteRect.y, muteRect.w, muteRect.h, T.pxf(6),
                           st.muted ? Theme::alert : Color::rgba(1, 1, 1, 0.08f));
        GLuint stTex = st.muted ? 0 : icons.getTexture(st.name, T.px(28));
        if (stTex != 0) {
            gl.drawTexture(stTex, muteRect.x + T.pxf(4), muteRect.y + T.pxf(4),
                           T.pxf(14), T.pxf(14), Color(1, 1, 1, 1), T.pxf(3));
        } else {
            tr.drawIcon(gl, st.muted ? "volume_off" : "music_note",
                        muteRect.x + T.pxf(11), muteRect.y + T.pxf(11), T.px(12), Theme::text);
        }

        TextStyle sNameSt{T.fontFamily, T.px(11), FontWeight::Medium, false, 0, T.px(85)};
        tr.drawTextVCentered(gl, st.name, sx + T.pxf(30), rcy, sNameSt, st.muted ? Theme::text3 : Theme::text);

        float sbx = sx + T.pxf(122);
        float sbw = sw - T.pxf(162);
        Rect barRect{sbx, sy, sbw, rowH};
        gl.drawRoundedRect(sbx, rcy - T.pxf(2.5f), sbw, T.pxf(5), T.pxf(2.5f), Theme::controlTrack);
        float fillW = sbw * static_cast<float>(std::clamp(st.muted ? 0.0 : st.volume, 0.0, 1.0));
        if (fillW > 1.0f) {
            gl.drawRoundedRect(sbx, rcy - T.pxf(2.5f), fillW, T.pxf(5), T.pxf(2.5f),
                               st.muted ? Theme::alert : T.accentColor);
        }

        std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(std::lround(st.volume * 100.0)));
        TextStyle spSt{T.fontFamily, T.px(10), FontWeight::DemiBold, true};
        tr.drawTextRightVCentered(gl, pctBuf, sx + sw, rcy, spSt, st.muted ? Theme::text3 : Theme::text2);

        streamHits_.push_back({st.index, barRect, muteRect});
        sy += T.pxf(34);
    }
}

// ───────────────────────── Media Panel (MediaPanel.qml + MediaCard.qml) ─────────────────────────

void PanelManager::drawMedia(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float /*h*/) {
    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();
    const auto& med = hub.media;

    float curY = 0.0f;

    if (!med.hasPlayer()) {
        float eh = T.pxf(110);
        gl.drawRoundedRect(0, curY, w, eh, T.pxf(20), Theme::card);
        tr.drawIcon(gl, "music_off", w * 0.5f, curY + T.pxf(40), T.px(30), Theme::text3);
        TextStyle st{T.fontFamily, T.px(13), FontWeight::Regular};
        tr.drawTextCentered(gl, "No active player", w * 0.5f, curY + T.pxf(76), st, Theme::text2);
        mediaPlayerPillHits_.clear();
        return;
    }

    // iOS Dynamic Island MediaCard (pure black #000000, radius 20px, 8px margins)
    float cardH = T.pxf(134);
    const auto& sinks = hub.audio.sinks();
    int showSinks = mediaSinkMenuOpen_ ? std::min<int>(4, static_cast<int>(sinks.size())) : 0;
    if (mediaSinkMenuOpen_) cardH += T.pxf(28) + showSinks * T.pxf(34);

    gl.drawRoundedRect(0, curY, w, cardH, T.pxf(20), Theme::bg);

    float inX = T.pxf(8);
    float inW = w - T.pxf(16);
    float y = curY + T.pxf(8);

    // 1. Top Row (50px): 50x50 album art + Bold 14px title / 12px artist + 4-band AudioWave
    float artS = T.pxf(50);
    gl.drawRoundedRect(inX, y, artS, artS, T.pxf(12), Color::rgba(1, 1, 1, 0.08f));
    GLuint artTex = icons.getTexture(med.artUrl(), T.px(112));
    if (artTex != 0) {
        gl.drawTexture(artTex, inX, y, artS, artS, Color(1, 1, 1, 1), T.pxf(12));
    } else {
        tr.drawIcon(gl, "music_note", inX + artS * 0.5f, y + artS * 0.5f, T.px(22), Theme::text3);
    }

    // 4-band AudioWave on right (cava-driven via SpectrumService)
    float waveW = T.pxf(16);
    float waveX = inX + inW - waveW;
    float waveCy = y + artS * 0.5f;
    Color waveCol = med.playing() ? icons.getAccentColor(med.artUrl()) : Theme::text3;
    for (int b = 0; b < 4; ++b) {
        float lvl = med.playing() ? (hub.spectrum.available()
                                         ? hub.spectrum.level(b)
                                         : (0.30f + 0.70f * (0.5f + 0.5f * std::sin(static_cast<float>(mediaWavePhaseMs_ / 380.0) + b * 1.15f))))
                                  : 0.0f;
        float bh = T.pxf(3.5f) + T.pxf(14.5f) * lvl;
        gl.drawRoundedRect(waveX + b * T.pxf(3.8f), waveCy - bh * 0.5f, T.pxf(2.2f), bh,
                           T.pxf(1.1f), waveCol);
    }

    float tx = inX + artS + T.pxf(12);
    int maxW = static_cast<int>(waveX - tx - T.pxf(10));
    TextStyle titleSt{T.fontFamily, T.px(14), FontWeight::Bold, false, 0, maxW};
    tr.drawTextVCentered(gl, med.trackTitle().empty() ? "No media playing" : med.trackTitle(),
                         tx, y + T.pxf(17), titleSt, Theme::text);
    TextStyle artSt{T.fontFamily, T.px(12), FontWeight::Regular, false, 0, maxW};
    tr.drawTextVCentered(gl, med.trackArtist(), tx, y + T.pxf(35), artSt, Color::rgba(1, 1, 1, 0.58f));

    y += artS + T.pxf(8);

    // 2. Middle Row (18px): elapsed | 6px Bar | -remaining
    float midCy = y + T.pxf(9);
    std::string elapsedStr = MediaService::fmtTime(med.trackPosSec());
    double remSec = std::max(0.0, med.trackLenSec() - med.trackPosSec());
    std::string remStr = "-" + MediaService::fmtTime(remSec);
    TextStyle timeSt{T.fontFamily, T.px(11), FontWeight::Regular, true};
    int ew = 0, eh = 0, rw = 0, rh = 0;
    tr.measureText(elapsedStr, timeSt, ew, eh);
    tr.measureText(remStr, timeSt, rw, rh);

    tr.drawTextVCentered(gl, elapsedStr, inX, midCy, timeSt, Color::rgba(1, 1, 1, 0.52f));
    tr.drawTextRightVCentered(gl, remStr, inX + inW, midCy, timeSt, Color::rgba(1, 1, 1, 0.52f));

    float barX = inX + static_cast<float>(ew) + T.pxf(8);
    float barW = std::max(T.pxf(40), inW - static_cast<float>(ew + rw) - T.pxf(16));
    mediaProgBar_.draw(gl, barX, midCy - T.pxf(3), barW, T.pxf(6), Color::rgba(1, 1, 1, 0.62f));

    y += T.pxf(18 + 8);

    // 3. Bottom Row (34px): Star | fast_rewind | pause/play | fast_forward | podcasts (output sink)
    float botCy = y + T.pxf(17);
    float smallS = T.pxf(32);
    float sideS = T.pxf(34);
    float playS = T.pxf(38);
    float cx = inX + inW * 0.5f;

    mediaStarHit_ = Rect{inX + T.pxf(6), botCy - smallS * 0.5f, smallS, smallS};
    mediaPrevHit_ = Rect{cx - playS * 0.5f - T.pxf(22) - sideS, botCy - sideS * 0.5f, sideS, sideS};
    mediaPlayHit_ = Rect{cx - playS * 0.5f, botCy - playS * 0.5f, playS, playS};
    mediaNextHit_ = Rect{cx + playS * 0.5f + T.pxf(22), botCy - sideS * 0.5f, sideS, sideS};
    mediaSinkBtnHit_ = Rect{inX + inW - T.pxf(6) - smallS, botCy - smallS * 0.5f, smallS, smallS};

    // Star
    {
        float sc = mediaStarScale_.valuef();
        gl.pushTransform(mediaStarHit_.x, mediaStarHit_.y, sc, sc, smallS * 0.5f, smallS * 0.5f);
        if (mediaHoveredBtn_ == 0) gl.drawRoundedRect(0, 0, smallS, smallS, smallS * 0.5f, Color::rgba(1, 1, 1, 0.08f));
        tr.drawIcon(gl, "star", smallS * 0.5f, smallS * 0.5f, T.px(20),
                    mediaStarred_ ? Theme::green : Color::rgba(1, 1, 1, 0.42f));
        gl.popTransform();
    }
    // Rewind
    {
        float sc = mediaPrevScale_.valuef();
        gl.pushTransform(mediaPrevHit_.x, mediaPrevHit_.y, sc, sc, sideS * 0.5f, sideS * 0.5f);
        if (mediaHoveredBtn_ == 1) gl.drawRoundedRect(0, 0, sideS, sideS, sideS * 0.5f, Color::rgba(1, 1, 1, 0.08f));
        tr.drawIcon(gl, "fast_rewind", sideS * 0.5f, sideS * 0.5f, T.px(24), Theme::text);
        gl.popTransform();
    }
    // Play / Pause (pure white icon, subtle hover halo — exact MediaCard.qml lines 242-265)
    {
        float sc = mediaPlayScale_.valuef();
        gl.pushTransform(mediaPlayHit_.x, mediaPlayHit_.y, sc, sc, playS * 0.5f, playS * 0.5f);
        if (mediaHoveredBtn_ == 2) gl.drawRoundedRect(0, 0, playS, playS, playS * 0.5f, Color::rgba(1, 1, 1, 0.10f));
        tr.drawIcon(gl, med.playing() ? "pause" : "play_arrow", playS * 0.5f, playS * 0.5f, T.px(28), Theme::text);
        gl.popTransform();
    }
    // Forward
    {
        float sc = mediaNextScale_.valuef();
        gl.pushTransform(mediaNextHit_.x, mediaNextHit_.y, sc, sc, sideS * 0.5f, sideS * 0.5f);
        if (mediaHoveredBtn_ == 3) gl.drawRoundedRect(0, 0, sideS, sideS, sideS * 0.5f, Color::rgba(1, 1, 1, 0.08f));
        tr.drawIcon(gl, "fast_forward", sideS * 0.5f, sideS * 0.5f, T.px(24), Theme::text);
        gl.popTransform();
    }
    // Audio Output Sink toggle
    {
        float sc = mediaSinkScale_.valuef();
        gl.pushTransform(mediaSinkBtnHit_.x, mediaSinkBtnHit_.y, sc, sc, smallS * 0.5f, smallS * 0.5f);
        if (mediaSinkMenuOpen_ || mediaHoveredBtn_ == 4) {
            gl.drawRoundedRect(0, 0, smallS, smallS, smallS * 0.5f,
                               mediaSinkMenuOpen_ ? Color::rgba(1, 1, 1, 0.16f) : Color::rgba(1, 1, 1, 0.08f));
        }
        tr.drawIcon(gl, "podcasts", smallS * 0.5f, smallS * 0.5f, T.px(20),
                    mediaSinkMenuOpen_ ? Theme::text : Color::rgba(1, 1, 1, 0.55f));
        gl.popTransform();
    }

    // 4. Expandable Audio Output Sink List (inside MediaCard)
    mediaSinkRowHits_.clear();
    if (mediaSinkMenuOpen_) {
        y += T.pxf(34 + 8);
        gl.drawRoundedRect(inX, y, inW, 1.0f, 0.0f, Color::rgba(1, 1, 1, 0.10f));
        y += T.pxf(6);
        TextStyle hdrSt{T.fontFamily, T.px(10), FontWeight::Medium};
        tr.drawTextVCentered(gl, "Audio Output", inX, y + T.pxf(6), hdrSt, Color::rgba(1, 1, 1, 0.45f));
        y += T.pxf(16);

        for (int i = 0; i < showSinks; ++i) {
            const auto& s = sinks[static_cast<size_t>(i)];
            float rh2 = T.pxf(30);
            Rect r{inX, y, inW, rh2};
            mediaSinkRowHits_.push_back(r);
            gl.drawRoundedRect(r.x, r.y, r.w, r.h, T.pxf(8),
                               s.isDefault ? Color::rgba(1, 1, 1, 0.14f) : Color::rgba(1, 1, 1, 0.04f));
            tr.drawIcon(gl, s.icon, r.x + T.pxf(15), r.y + rh2 * 0.5f, T.px(14),
                        s.isDefault ? Theme::text : Color::rgba(1, 1, 1, 0.55f));
            TextStyle sSt{T.fontFamily, T.px(11), s.isDefault ? FontWeight::DemiBold : FontWeight::Regular,
                          false, 0, static_cast<int>(inW - T.pxf(50))};
            tr.drawTextVCentered(gl, s.description, r.x + T.pxf(30), r.y + rh2 * 0.5f,
                                 sSt, s.isDefault ? Theme::text : Color::rgba(1, 1, 1, 0.72f));
            if (s.isDefault) {
                tr.drawIcon(gl, "check", r.x + r.w - T.pxf(15), r.y + rh2 * 0.5f, T.px(14), Theme::text);
            }
            y += T.pxf(34);
        }
    }

    // 5. Player switcher chips below card (white active / Theme.card inactive)
    mediaPlayerPillHits_.clear();
    auto players = med.playerNames();
    if (players.size() > 1) {
        float py = curY + cardH + T.pxf(10);
        float px = 0.0f;
        float ph = T.pxf(26);
        TextStyle cSt{T.fontFamily, T.px(11), FontWeight::Medium};
        for (size_t i = 0; i < players.size(); ++i) {
            int tw = 0, th = 0;
            tr.measureText(players[i], cSt, tw, th);
            float pw = static_cast<float>(tw) + T.pxf(22);
            bool active = (static_cast<int>(i) == med.activePlayerIdx());
            gl.drawRoundedRect(px, py, pw, ph, ph * 0.5f, active ? Theme::text : Theme::card);
            tr.drawTextCentered(gl, players[i], px + pw * 0.5f, py + ph * 0.5f,
                                cSt, active ? Color::hex(0x000000) : Theme::text);
            mediaPlayerPillHits_.push_back(Rect{px, py, pw, ph});
            px += pw + T.pxf(6);
        }
    }
}

// ───────────────────────── Weather Panel (WeatherPanel.qml) ─────────────────────────

void PanelManager::drawWeather(GlRenderer& gl, TextRenderer& tr, float w, float /*h*/) {
    const auto& T = Theme::instance();
    const auto& wth = ServiceHub::instance().weather;

    // Top row: Left Current card (210x112) + Right Hourly card (w-220 x 112), gap 10px
    float topH = T.pxf(112);
    float leftW = T.pxf(210);
    float gap = T.pxf(10);
    float rightW = w - leftW - gap;

    // 1. Current weather card (radius 20px, Theme.card)
    gl.drawRoundedRect(0, 0, leftW, topH, T.pxf(20), Theme::card);

    // City pill button (height 24px, radius 12px)
    TextStyle citySt{T.fontFamily, T.px(11), FontWeight::DemiBold, false, 0, T.px(135)};
    int ctw = 0, cth = 0;
    tr.measureText(wth.city(), citySt, ctw, cth);
    float pillW = std::min(leftW - T.pxf(24), static_cast<float>(ctw) + T.pxf(42));
    float pillH = T.pxf(24);
    weatherCityBtn_ = Rect{T.pxf(12), T.pxf(12), pillW, pillH};
    {
        float sc = weatherCityScale_.valuef();
        gl.pushTransform(weatherCityBtn_.x, weatherCityBtn_.y, sc, sc, pillW * 0.5f, pillH * 0.5f);
        gl.drawRoundedRect(0, 0, pillW, pillH, pillH * 0.5f,
                           weatherCityHovered_ ? Color::rgba(1, 1, 1, 0.14f) : Color::rgba(1, 1, 1, 0.06f),
                           1.0f, weatherCityHovered_ ? Color::rgba(1, 1, 1, 0.24f) : Color::rgba(1, 1, 1, 0.10f));
        tr.drawIcon(gl, "location_on", T.pxf(13), pillH * 0.5f, T.px(13), T.accentColor);
        tr.drawTextVCentered(gl, wth.city(), T.pxf(23), pillH * 0.5f, citySt, Theme::text);
        tr.drawIcon(gl, "refresh", pillW - T.pxf(12), pillH * 0.5f, T.px(13),
                    wth.loading() ? Theme::blue : Theme::text2);
        gl.popTransform();
    }

    // Large icon (30px) + Bold 30px temp
    tr.drawIcon(gl, wth.icon(), T.pxf(27), T.pxf(62), T.px(30), wth.iconColor());
    char tbuf[32];
    std::snprintf(tbuf, sizeof(tbuf), "%d°", wth.temp());
    TextStyle bigTempSt{T.fontFamily, T.px(30), FontWeight::Bold, true};
    tr.drawTextVCentered(gl, wth.ready() ? tbuf : "--°", T.pxf(50), T.pxf(62), bigTempSt, Theme::text);

    // Summary line: desc · Feels X° · Y m/s
    char sbuf[96];
    std::snprintf(sbuf, sizeof(sbuf), "%s · Feels %d° · %.1f m/s",
                  wth.desc().c_str(), wth.feelsLike(), wth.wind() / 3.6);
    TextStyle sumSt{T.fontFamily, T.px(10), FontWeight::Regular, false, 0, static_cast<int>(leftW - T.pxf(24))};
    tr.drawTextVCentered(gl, sbuf, T.pxf(12), T.pxf(94), sumSt, Theme::text2);

    // 2. Hourly forecast card (right, 7 columns side-by-side — exact WeatherPanel.qml lines 207-249)
    float hx = leftW + gap;
    gl.drawRoundedRect(hx, 0, rightW, topH, T.pxf(20), Theme::card);
    const auto& hourly = wth.hourly();
    if (!hourly.empty()) {
        int cnt = std::min<int>(7, static_cast<int>(hourly.size()));
        float innerW = rightW - T.pxf(20);
        float colW = innerW / static_cast<float>(cnt);
        float startX = hx + T.pxf(10);
        TextStyle hTimeSt{T.fontFamily, T.px(10), FontWeight::Regular, true};
        TextStyle hTempSt{T.fontFamily, T.px(12), FontWeight::DemiBold, true};
        for (int i = 0; i < cnt; ++i) {
            float cx = startX + (static_cast<float>(i) + 0.5f) * colW;
            const auto& hItem = hourly[static_cast<size_t>(i)];
            tr.drawTextCentered(gl, hItem.time, cx, T.pxf(28), hTimeSt, Theme::text2);
            tr.drawIcon(gl, hItem.icon, cx, T.pxf(56), T.px(19), hItem.iconColor);
            std::snprintf(tbuf, sizeof(tbuf), "%d°", hItem.temp);
            tr.drawTextCentered(gl, tbuf, cx, T.pxf(84), hTempSt, Theme::text);
        }
    }

    // 3. 7-day forecast card (bottom, full width, height 88px, radius 20px — exact WeatherPanel.qml lines 253-295)
    float dy = topH + gap;
    float dailyH = T.pxf(88);
    gl.drawRoundedRect(0, dy, w, dailyH, T.pxf(20), Theme::card);
    const auto& daily = wth.daily();
    if (!daily.empty()) {
        int dcnt = std::min<int>(7, static_cast<int>(daily.size()));
        float innerW = w - T.pxf(20);
        float colW = innerW / static_cast<float>(dcnt);
        float startX = T.pxf(10);
        TextStyle dDaySt{T.fontFamily, T.px(12), FontWeight::DemiBold};
        TextStyle dTempSt{T.fontFamily, T.px(11), FontWeight::Regular, true};
        for (int i = 0; i < dcnt; ++i) {
            float cx = startX + (static_cast<float>(i) + 0.5f) * colW;
            const auto& d = daily[static_cast<size_t>(i)];
            tr.drawTextCentered(gl, d.day, cx, dy + T.pxf(22), dDaySt, Theme::text);
            tr.drawIcon(gl, d.icon, cx, dy + T.pxf(46), T.px(18), d.iconColor);
            std::snprintf(tbuf, sizeof(tbuf), "%d° / %d°", d.maxTemp, d.minTemp);
            tr.drawTextCentered(gl, tbuf, cx, dy + T.pxf(68), dTempSt, Theme::text2);
        }
    }
}

// ───────────────────────── Placeholder Panel ─────────────────────────

void PanelManager::drawPlaceholder(GlRenderer& gl, TextRenderer& tr, const std::string& panelName, float w, float h) {
    const auto& T = Theme::instance();
    std::string icon = "widgets";
    std::string title = panelName;
    if (panelName == "sysmon") { icon = "speed"; title = "System Monitor"; }
    else if (panelName == "recorder") { icon = "videocam"; title = "Screen Recorder"; }
    else if (panelName == "timer") { icon = "timer"; title = "Timer"; }
    else if (panelName == "wallpaper") { icon = "wallpaper"; title = "Wallpapers"; }
    else if (panelName == "clipboard") { icon = "content_paste"; title = "Clipboard"; }
    else if (panelName == "notes") { icon = "edit_note"; title = "Notes"; }
    else if (panelName == "settings") { icon = "settings"; title = "Settings"; }
    else if (panelName == "power") { icon = "power_settings_new"; title = "Power"; }

    gl.drawRoundedRect(0, 0, w, h, T.pxf(18), Theme::card);
    tr.drawIcon(gl, icon, w * 0.5f, h * 0.36f, T.px(26), Theme::text2);
    TextStyle titleSt{T.fontFamily, T.px(13), FontWeight::DemiBold};
    tr.drawTextCentered(gl, title, w * 0.5f, h * 0.62f, titleSt, Theme::text);
    TextStyle subSt{T.fontFamily, T.px(11), FontWeight::Regular};
    tr.drawTextCentered(gl, "Placeholder · Coming in next milestone", w * 0.5f, h * 0.80f, subSt, Theme::text3);
}

// ───────────────────────── Input Handling ─────────────────────────

bool PanelManager::onPointerMove(const std::string& panelName, float lx, float ly, float w, float h) {
    const auto& T = Theme::instance();
    auto& hub = ServiceHub::instance();

    if (panelName == "launcher") {
        bool fh = launcherFilesBtn_.contains(lx, ly);
        bool hh = launcherHiddenBtn_.w > 0 && launcherHiddenBtn_.contains(lx, ly);
        bool ch = calcCopyBtnHit_.w > 0 && calcCopyBtnHit_.contains(lx, ly);
        bool changed = (fh != launcherFilesBtnHovered_ || hh != launcherHiddenBtnHovered_ ||
                        ch != calcCopyBtnHovered_);
        launcherFilesBtnHovered_ = fh;
        launcherHiddenBtnHovered_ = hh;
        calcCopyBtnHovered_ = ch;

        int nextHov = -1;
        int nextActIdx = -1;
        int nextActBtn = 0;
        for (const auto& rh : launcherRowHits_) {
            if (rh.deleteRect.w > 0 && rh.deleteRect.contains(lx, ly)) {
                nextHov = rh.index;
                nextActIdx = rh.index;
                nextActBtn = 3;
                break;
            }
            if (rh.pinOrFolderRect.w > 0 && rh.pinOrFolderRect.contains(lx, ly)) {
                nextHov = rh.index;
                nextActIdx = rh.index;
                nextActBtn = 1;
                break;
            }
            if (rh.hideOrUnhideRect.w > 0 && rh.hideOrUnhideRect.contains(lx, ly)) {
                nextHov = rh.index;
                nextActIdx = rh.index;
                nextActBtn = 2;
                break;
            }
            if (rh.rowRect.contains(lx, ly)) {
                nextHov = rh.index;
                break;
            }
        }
        if (nextHov != launcherHovered_ || nextActIdx != launcherHoverActionIdx_ ||
            nextActBtn != launcherHoverActionBtn_) {
            launcherHovered_ = nextHov;
            if (nextHov >= 0) launcherSelected_ = nextHov;
            launcherHoverActionIdx_ = nextActIdx;
            launcherHoverActionBtn_ = nextActBtn;
            changed = true;
        }
        return changed;
    }

    if (panelName == "notifications") {
        bool dndH = notifDndBtn_.contains(lx, ly);
        bool clrH = notifClearBtn_.contains(lx, ly);
        bool changed = (dndH != notifDndHovered_) || (clrH != notifClearHovered_);
        notifDndHovered_ = dndH;
        notifClearHovered_ = clrH;

        float listTop = T.pxf(46);
        int nextHov = -1;
        if (ly >= listTop) {
            int row = static_cast<int>((ly - listTop) / T.pxf(76));
            int idx = notifScroll_ + row;
            if (idx >= 0 && idx < static_cast<int>(hub.notifs.notifs().size())) {
                nextHov = idx;
            }
        }
        if (nextHov != notifHovered_) {
            notifHovered_ = nextHov;
            changed = true;
        }
        return changed;
    }

    if (panelName == "mixer") {
        bool mh = mixerMasterMuteHit_.contains(lx, ly);
        bool mch = mixerMicMuteHit_.contains(lx, ly);
        bool changed = (mh != mixerMuteHovered_) || (mch != mixerMicMuteHovered_);
        mixerMuteHovered_ = mh;
        mixerMicMuteHovered_ = mch;

        if (draggingMaster_ && mixerMasterHit_.w > 1.0f) {
            double v = std::clamp(static_cast<double>((lx - mixerMasterHit_.x) / mixerMasterHit_.w), 0.0, 1.0);
            hub.audio.setVolume(v);
            return true;
        }
        if (draggingMic_ && mixerMicHit_.w > 1.0f) {
            double v = std::clamp(static_cast<double>((lx - mixerMicHit_.x) / mixerMicHit_.w), 0.0, 1.0);
            hub.audio.setMicVolume(v);
            return true;
        }
        if (draggingStreamIdx_ >= 0 && draggingStreamIdx_ < static_cast<int>(streamHits_.size())) {
            const auto& sh = streamHits_[static_cast<size_t>(draggingStreamIdx_)];
            if (sh.barRect.w > 1.0f) {
                double v = std::clamp(static_cast<double>((lx - sh.barRect.x) / sh.barRect.w), 0.0, 1.0);
                hub.audio.setStreamVolume(sh.paIndex, v);
                return true;
            }
        }
        (void)w;
        return changed;
    }

    if (panelName == "media") {
        int prev = mediaHoveredBtn_;
        if (mediaStarHit_.contains(lx, ly)) mediaHoveredBtn_ = 0;
        else if (mediaPrevHit_.contains(lx, ly)) mediaHoveredBtn_ = 1;
        else if (mediaPlayHit_.contains(lx, ly)) mediaHoveredBtn_ = 2;
        else if (mediaNextHit_.contains(lx, ly)) mediaHoveredBtn_ = 3;
        else if (mediaSinkBtnHit_.contains(lx, ly)) mediaHoveredBtn_ = 4;
        else mediaHoveredBtn_ = -1;
        return mediaHoveredBtn_ != prev;
    }

    if (panelName == "weather") {
        bool ch = weatherCityBtn_.contains(lx, ly);
        bool changed = (ch != weatherCityHovered_);
        weatherCityHovered_ = ch;
        return changed;
    }

    if (panelName == "sysmon" || panelName == "wallpaper" || panelName == "recorder") {
        return p1PointerMove(panelName, lx, ly, w, h);
    }
    return p0PointerMove(panelName, lx, ly, w, h);
}

bool PanelManager::onPointerButton(const std::string& panelName, float lx, float ly, float w, float h,
                                   int button, bool pressed) {
    if (button != BTN_LEFT) return false;
    auto& hub = ServiceHub::instance();

    if (panelName == "calendar" || panelName == "power" ||
        panelName == "timer" || panelName == "clipboard") {
        return p0PointerButton(panelName, lx, ly, w, h, button, pressed);
    }
    if (panelName == "sysmon" || panelName == "wallpaper" || panelName == "recorder") {
        return p1PointerButton(panelName, lx, ly, w, h, button, pressed);
    }

    if (!pressed) {
        draggingMaster_ = false;
        draggingMic_ = false;
        draggingStreamIdx_ = -1;

        if (panelName == "launcher" && (calcCopyBtnPressed_ || calcCardPressed_)) {
            bool wasCopyBtn = calcCopyBtnPressed_;
            bool wasCard = calcCardPressed_;
            calcCopyBtnPressed_ = false;
            calcCardPressed_ = false;
            auto calc = Calculator::evaluate(launcherQuery_);
            if (!launcherShowHidden_ && calc.valid) {
                if ((wasCopyBtn && calcCopyBtnHit_.contains(lx, ly)) ||
                    (wasCard && calcCardHit_.contains(lx, ly))) {
                    launcherSelected_ = -1;
                    launcherTriggerCalcCopy(calc.formatted);
                }
            }
            return true;
        }

        if (panelName == "launcher" && !launcherPressedKey_.empty()) {
            std::string pressedKey = launcherPressedKey_;
            int pressedBtn = launcherPressedBtn_;
            launcherPressedKey_.clear();
            launcherPressedBtn_ = -1;

            if (launcherLaunchPendingCollapse_) return true;

            for (const auto& rh : launcherRowHits_) {
                if (rh.key != pressedKey) continue;
                if (pressedBtn == 3 && (rh.kind == 0 || rh.kind == 2) &&
                    rh.deleteRect.w > 0 && rh.deleteRect.contains(lx, ly)) {
                    if (launcherDeleteArmId_ == rh.idOrPath) {
                        auto before = launcherCaptureRowOrder();
                        launcherDeleteArmId_.clear();
                        launcherDeleteArmTimerMs_ = 0.0;
                        hub.apps.removeUserApp(rh.idOrPath);
                        launcherApplyReorderFlip(before, "");
                        if (launcherShowHidden_ && hub.apps.hiddenCount() == 0) {
                            launcherShowHidden_ = false;
                            triggerLauncherListTransition();
                        }
                    } else {
                        launcherDeleteArmId_ = rh.idOrPath;
                        launcherDeleteArmTimerMs_ = 3000.0;
                    }
                    return true;
                }
                if (rh.kind == 0) {
                    if (pressedBtn == 1 && rh.pinOrFolderRect.w > 0 && rh.pinOrFolderRect.contains(lx, ly)) {
                        launcherTogglePinAnimated(rh.idOrPath);
                        return true;
                    }
                    if (pressedBtn == 2 && rh.hideOrUnhideRect.w > 0 && rh.hideOrUnhideRect.contains(lx, ly)) {
                        auto before = launcherCaptureRowOrder();
                        hub.apps.hideApp(rh.idOrPath);
                        launcherApplyReorderFlip(before, "");
                        return true;
                    }
                    if (pressedBtn == 0 && rh.rowRect.contains(lx, ly)) {
                        for (const auto& a : hub.apps.allApps()) {
                            if (a.id == rh.idOrPath) {
                                hub.apps.launch(a);
                                launcherBeginLaunch(rh.key);
                                return true;
                            }
                        }
                    }
                } else if (rh.kind == 1) {
                    if (pressedBtn == 1 && rh.pinOrFolderRect.w > 0 && rh.pinOrFolderRect.contains(lx, ly)) {
                        hub.fileSearch.open(rh.isDir ? rh.idOrPath : rh.dirPath);
                        launcherBeginLaunch(rh.key);
                        return true;
                    }
                    if (pressedBtn == 0 && rh.rowRect.contains(lx, ly)) {
                        hub.fileSearch.open(rh.idOrPath);
                        launcherBeginLaunch(rh.key);
                        return true;
                    }
                } else if (rh.kind == 2) {
                    bool hitBtn = (pressedBtn == 2 && rh.hideOrUnhideRect.w > 0 && rh.hideOrUnhideRect.contains(lx, ly));
                    bool hitRow = (pressedBtn == 0 && rh.rowRect.contains(lx, ly));
                    if (hitBtn || hitRow) {
                        auto before = launcherCaptureRowOrder();
                        hub.apps.unhideApp(rh.idOrPath);
                        launcherApplyReorderFlip(before, "");
                        if (hub.apps.hiddenCount() == 0) {
                            launcherShowHidden_ = false;
                            triggerLauncherListTransition();
                        }
                        return true;
                    }
                }
                break;
            }
            return true;
        }
        return false;
    }

    if (panelName == "launcher") {
        if (launcherLaunchPendingCollapse_) return true;

        if (!launcherQuery_.empty() && launcherClearBtn_.contains(lx, ly)) {
            launcherQuery_.clear();
            launcherSelected_ = 0;
            launcherScroll_ = 0;
            launcherScrollPos_.setTarget(0.0);
            syncLauncherFileSearch();
            triggerLauncherListTransition();
            return true;
        }
        if (launcherFilesBtn_.contains(lx, ly)) {
            launcherFilesOnly_ = !launcherFilesOnly_;
            launcherShowHidden_ = false;
            launcherSelected_ = 0;
            launcherScroll_ = 0;
            launcherScrollPos_.setTarget(0.0);
            syncLauncherFileSearch();
            triggerLauncherListTransition();
            return true;
        }
        if (launcherHiddenBtn_.w > 0 && launcherHiddenBtn_.contains(lx, ly)) {
            launcherShowHidden_ = !launcherShowHidden_;
            launcherFilesOnly_ = false;
            launcherSelected_ = 0;
            launcherScroll_ = 0;
            launcherScrollPos_.setTarget(0.0);
            syncLauncherFileSearch();
            triggerLauncherListTransition();
            return true;
        }
        auto calc = Calculator::evaluate(launcherQuery_);
        if (!launcherShowHidden_ && calc.valid && calcCopyBtnHit_.w > 0 && calcCopyBtnHit_.contains(lx, ly)) {
            calcCopyBtnPressed_ = true;
            calcCardPressed_ = false;
            launcherSelected_ = -1;
            return true;
        }
        if (!launcherShowHidden_ && calc.valid && calcCardHit_.w > 0 && calcCardHit_.contains(lx, ly)) {
            calcCardPressed_ = true;
            calcCopyBtnPressed_ = false;
            launcherSelected_ = -1;
            return true;
        }
        for (const auto& rh : launcherRowHits_) {
            if ((rh.kind == 0 || rh.kind == 2) && rh.deleteRect.w > 0 && rh.deleteRect.contains(lx, ly)) {
                launcherPressedKey_ = rh.key;
                launcherPressedBtn_ = 3;
                launcherSelected_ = rh.index;
                return true;
            }
            if ((rh.kind == 0 || rh.kind == 1) && rh.pinOrFolderRect.w > 0 && rh.pinOrFolderRect.contains(lx, ly)) {
                launcherPressedKey_ = rh.key;
                launcherPressedBtn_ = 1;
                launcherSelected_ = rh.index;
                return true;
            }
            if ((rh.kind == 0 || rh.kind == 2) && rh.hideOrUnhideRect.w > 0 && rh.hideOrUnhideRect.contains(lx, ly)) {
                launcherPressedKey_ = rh.key;
                launcherPressedBtn_ = 2;
                launcherSelected_ = rh.index;
                return true;
            }
            if (rh.rowRect.contains(lx, ly)) {
                launcherPressedKey_ = rh.key;
                launcherPressedBtn_ = 0;
                launcherSelected_ = rh.index;
                return true;
            }
        }
        return false;
    }

    if (panelName == "notifications") {
        if (notifDndBtn_.contains(lx, ly)) {
            notifDndScale_.restartFrom(0.93, 1.0);
            hub.notifs.toggleDnd();
            return true;
        }
        if (notifClearBtn_.contains(lx, ly)) {
            notifClearScale_.restartFrom(0.93, 1.0);
            hub.notifs.clearAll();
            return true;
        }
        for (const auto& hit : notifDismissHits_) {
            if (hit.rect.contains(lx, ly)) {
                hub.notifs.dismissNotif(hit.id);
                return true;
            }
        }
        return false;
    }

    if (panelName == "mixer") {
        if (mixerMasterMuteHit_.contains(lx, ly)) {
            mixerMuteScale_.restartFrom(0.90, 1.0);
            hub.audio.toggleMute();
            return true;
        }
        if (mixerMasterHit_.contains(lx, ly)) {
            draggingMaster_ = true;
            double v = std::clamp(static_cast<double>((lx - mixerMasterHit_.x) / mixerMasterHit_.w), 0.0, 1.0);
            hub.audio.setVolume(v);
            return true;
        }
        if (mixerMicMuteHit_.contains(lx, ly)) {
            mixerMicMuteScale_.restartFrom(0.88, 1.0);
            hub.audio.toggleMicMute();
            return true;
        }
        if (mixerMicHit_.contains(lx, ly)) {
            draggingMic_ = true;
            double v = std::clamp(static_cast<double>((lx - mixerMicHit_.x) / mixerMicHit_.w), 0.0, 1.0);
            hub.audio.setMicVolume(v);
            return true;
        }
        for (size_t i = 0; i < sinkPillHits_.size(); ++i) {
            if (sinkPillHits_[i].contains(lx, ly)) {
                hub.audio.setDefaultSinkByIndex(static_cast<int>(i));
                return true;
            }
        }
        for (size_t i = 0; i < streamHits_.size(); ++i) {
            if (streamHits_[i].muteRect.contains(lx, ly)) {
                hub.audio.toggleStreamMute(streamHits_[i].paIndex);
                return true;
            }
            if (streamHits_[i].barRect.contains(lx, ly)) {
                draggingStreamIdx_ = static_cast<int>(i);
                double v = std::clamp(
                    static_cast<double>((lx - streamHits_[i].barRect.x) / streamHits_[i].barRect.w), 0.0, 1.0);
                hub.audio.setStreamVolume(streamHits_[i].paIndex, v);
                return true;
            }
        }
        return false;
    }

    if (panelName == "media") {
        if (mediaStarHit_.contains(lx, ly)) {
            mediaStarScale_.restartFrom(0.88, 1.0);
            mediaStarred_ = !mediaStarred_;
            return true;
        }
        if (mediaPrevHit_.contains(lx, ly)) {
            mediaPrevScale_.restartFrom(0.86, 1.0);
            hub.media.prevTrack();
            return true;
        }
        if (mediaPlayHit_.contains(lx, ly)) {
            mediaPlayScale_.restartFrom(0.86, 1.0);
            hub.media.togglePlay();
            return true;
        }
        if (mediaNextHit_.contains(lx, ly)) {
            mediaNextScale_.restartFrom(0.86, 1.0);
            hub.media.nextTrack();
            return true;
        }
        if (mediaSinkBtnHit_.contains(lx, ly)) {
            mediaSinkScale_.restartFrom(0.88, 1.0);
            mediaSinkMenuOpen_ = !mediaSinkMenuOpen_;
            return true;
        }
        for (size_t i = 0; i < mediaSinkRowHits_.size(); ++i) {
            if (mediaSinkRowHits_[i].contains(lx, ly)) {
                hub.audio.setDefaultSinkByIndex(static_cast<int>(i));
                mediaSinkMenuOpen_ = false;
                return true;
            }
        }
        for (size_t i = 0; i < mediaPlayerPillHits_.size(); ++i) {
            if (mediaPlayerPillHits_[i].contains(lx, ly)) {
                hub.media.selectPlayer(static_cast<int>(i));
                return true;
            }
        }
        return false;
    }

    if (panelName == "weather") {
        if (weatherCityBtn_.contains(lx, ly)) {
            weatherCityScale_.restartFrom(0.95, 1.0);
            hub.weather.refresh();
            return true;
        }
        return false;
    }

    return false;
}

bool PanelManager::onWheel(const std::string& panelName, float deltaY) {
    int step = (deltaY > 0.0f) ? -1 : 1;
    if (panelName == "launcher") {
        if (step < 0 && launcherScroll_ <= 0) {
            if (!Theme::instance().reducedMotion) launcherRubberBand_.restartFrom(-0.34, 0.0);
        } else if (step > 0 && launcherScroll_ >= launcherMaxScroll_) {
            if (!Theme::instance().reducedMotion) launcherRubberBand_.restartFrom(0.34, 0.0);
        } else {
            launcherScroll_ = std::clamp(launcherScroll_ + step, 0, launcherMaxScroll_);
        }
        launcherPokeScrollbar();
        return true;
    }
    if (panelName == "notifications") {
        notifScroll_ = std::max(0, notifScroll_ + step);
        return true;
    }
    if (panelName == "mixer" || panelName == "media") {
        ServiceHub::instance().audio.stepVolume(deltaY > 0.0f ? 0.03 : -0.03);
        return true;
    }
    if (p1Wheel(panelName, deltaY)) return true;
    return p0Wheel(panelName, deltaY);
}

bool PanelManager::onKeyPress(const std::string& panelName, uint32_t keysym, uint32_t modifiers,
                              const std::string& utf8) {
    auto& hub = ServiceHub::instance();

    if (panelName == "calendar" || panelName == "power" ||
        panelName == "timer" || panelName == "clipboard") {
        return p0KeyPress(panelName, keysym, modifiers, utf8);
    }
    if (panelName == "sysmon" || panelName == "wallpaper" || panelName == "recorder") {
        return p1KeyPress(panelName, keysym, modifiers, utf8);
    }

    if (panelName == "notifications") {
        if (keysym == XKB_KEY_d || keysym == XKB_KEY_D || utf8 == "d" || utf8 == "в") {
            hub.notifs.toggleDnd();
            return true;
        }
        if (keysym == XKB_KEY_c || keysym == XKB_KEY_C || keysym == XKB_KEY_Delete ||
            utf8 == "c" || utf8 == "с") {
            hub.notifs.clearAll();
            return true;
        }
        return false;
    }

    if (panelName == "mixer") {
        if (keysym == XKB_KEY_m || keysym == XKB_KEY_M || utf8 == "m" || utf8 == "ь") {
            hub.audio.toggleMute();
            return true;
        }
        if (keysym == XKB_KEY_i || keysym == XKB_KEY_I || utf8 == "i" || utf8 == "ш") {
            hub.audio.toggleMicMute();
            return true;
        }
        if (keysym == XKB_KEY_Left || keysym == XKB_KEY_Down) {
            hub.audio.stepVolume(-0.04);
            return true;
        }
        if (keysym == XKB_KEY_Right || keysym == XKB_KEY_Up) {
            hub.audio.stepVolume(0.04);
            return true;
        }
        return false;
    }

    if (panelName == "media") {
        if (keysym == XKB_KEY_space) { hub.media.togglePlay(); return true; }
        if (keysym == XKB_KEY_Left) { hub.media.prevTrack(); return true; }
        if (keysym == XKB_KEY_Right) { hub.media.nextTrack(); return true; }
        if (keysym == XKB_KEY_Up) { hub.audio.stepVolume(0.04); return true; }
        if (keysym == XKB_KEY_Down) { hub.audio.stepVolume(-0.04); return true; }
        if (keysym == XKB_KEY_m || keysym == XKB_KEY_M || utf8 == "m" || utf8 == "ь") {
            hub.audio.toggleMute();
            return true;
        }
        return false;
    }

    if (panelName == "weather") {
        if (keysym == XKB_KEY_r || keysym == XKB_KEY_R || utf8 == "r" || utf8 == "к") {
            hub.weather.refresh();
            return true;
        }
        return false;
    }

    if (panelName != "launcher") return false;
    if (launcherLaunchPendingCollapse_) return true;

    bool ctrl = (modifiers & 4u) != 0;
    auto calc = Calculator::evaluate(launcherQuery_);
    std::string trimmed = trimLauncherStr(launcherQuery_);
    bool fileMode = !launcherShowHidden_ && (launcherFilesOnly_ || launcherHasFilePrefix(trimmed));
    bool extPat = launcherHasExtPattern(trimmed);
    std::string effFileQ = launcherEffectiveFileQuery(trimmed);
    bool fileActive = !launcherShowHidden_ && !calc.valid && (extPat || effFileQ.size() >= (fileMode ? 1u : 2u));

    auto appMatches = (!launcherShowHidden_ && !fileMode) ? hub.apps.search(launcherQuery_, 40) : std::vector<const DesktopApp*>{};
    auto hiddenList = launcherShowHidden_ ? hub.apps.hiddenApps() : std::vector<const DesktopApp*>{};
    const auto& fileResults = fileActive ? hub.fileSearch.results() : std::vector<FileSearchItem>{};
    int totalItems = launcherShowHidden_
                         ? static_cast<int>(hiddenList.size())
                         : (static_cast<int>(appMatches.size()) + static_cast<int>(fileResults.size()));

    if (ctrl && (keysym == XKB_KEY_f || keysym == XKB_KEY_F)) {
        launcherFilesOnly_ = !launcherFilesOnly_;
        launcherShowHidden_ = false;
        launcherSelected_ = 0;
        launcherScroll_ = 0;
        launcherScrollPos_.setTarget(0.0);
        syncLauncherFileSearch();
        triggerLauncherListTransition();
        return true;
    }
    if (ctrl && (keysym == XKB_KEY_p || keysym == XKB_KEY_P) && !launcherShowHidden_) {
        if (launcherSelected_ >= 0 && launcherSelected_ < static_cast<int>(appMatches.size())) {
            launcherTogglePinAnimated(appMatches[static_cast<size_t>(launcherSelected_)]->id);
        }
        return true;
    }
    if (ctrl && (keysym == XKB_KEY_h || keysym == XKB_KEY_H)) {
        if (launcherShowHidden_) {
            launcherShowHidden_ = false;
            launcherSelected_ = 0;
            launcherScroll_ = 0;
            launcherScrollPos_.setTarget(0.0);
            syncLauncherFileSearch();
            triggerLauncherListTransition();
        } else if (launcherSelected_ >= 0 && launcherSelected_ < static_cast<int>(appMatches.size())) {
            auto before = launcherCaptureRowOrder();
            hub.apps.hideApp(appMatches[static_cast<size_t>(launcherSelected_)]->id);
            launcherApplyReorderFlip(before, "");
        }
        return true;
    }

    if (keysym == XKB_KEY_BackSpace) {
        if (!launcherQuery_.empty()) {
            launcherQuery_ = popUtf8Char(launcherQuery_);
            auto nextCalc = Calculator::evaluate(launcherQuery_);
            launcherSelected_ = nextCalc.valid ? -1 : 0;
            launcherScroll_ = 0;
            launcherScrollPos_.setTarget(0.0);
            caret_.resetBlink();
            syncLauncherFileSearch();
            triggerLauncherListTransition();
            return true;
        }
        return false;
    }
    if (keysym == XKB_KEY_Down) {
        int maxIdx = totalItems - 1;
        if (maxIdx >= 0) {
            launcherSelected_ = std::min(maxIdx, launcherSelected_ + 1);
            int maxRows = std::max(1, launcherVisibleRows_);
            if (launcherSelected_ >= launcherScroll_ + maxRows) {
                launcherScroll_ = launcherSelected_ - (maxRows - 1);
                launcherPokeScrollbar();
            }
        }
        return true;
    }
    if (keysym == XKB_KEY_Up) {
        int minIdx = (!launcherShowHidden_ && calc.valid) ? -1 : 0;
        launcherSelected_ = std::max(minIdx, launcherSelected_ - 1);
        if (launcherSelected_ >= 0 && launcherSelected_ < launcherScroll_) {
            launcherScroll_ = launcherSelected_;
            launcherPokeScrollbar();
        }
        return true;
    }
    if (keysym == XKB_KEY_Return || keysym == XKB_KEY_KP_Enter) {
        if (!launcherShowHidden_ && calc.valid && (totalItems == 0 || launcherSelected_ == -1)) {
            launcherTriggerCalcCopy(calc.formatted);
            return true;
        }
        if (launcherShowHidden_) {
            if (launcherSelected_ >= 0 && launcherSelected_ < static_cast<int>(hiddenList.size())) {
                auto before = launcherCaptureRowOrder();
                hub.apps.unhideApp(hiddenList[static_cast<size_t>(launcherSelected_)]->id);
                launcherApplyReorderFlip(before, "");
                if (hub.apps.hiddenCount() == 0) {
                    launcherShowHidden_ = false;
                    triggerLauncherListTransition();
                }
            }
            return true;
        }
        if (launcherSelected_ >= 0 && launcherSelected_ < static_cast<int>(appMatches.size())) {
            const auto& app = *appMatches[static_cast<size_t>(launcherSelected_)];
            hub.apps.launch(app);
            launcherBeginLaunch("app:" + app.id);
            return true;
        }
        int fileIdx = launcherSelected_ - static_cast<int>(appMatches.size());
        if (fileIdx >= 0 && fileIdx < static_cast<int>(fileResults.size())) {
            const auto& fi = fileResults[static_cast<size_t>(fileIdx)];
            if (ctrl) hub.fileSearch.openFolder(fi);
            else hub.fileSearch.open(fi.path);
            launcherBeginLaunch("file:" + fi.path);
            return true;
        }
        return true;
    }
    if (!ctrl && !utf8.empty() && static_cast<unsigned char>(utf8[0]) >= 0x20) {
        launcherQuery_ += utf8;
        auto nextCalc = Calculator::evaluate(launcherQuery_);
        launcherSelected_ = nextCalc.valid ? -1 : 0;
        launcherScroll_ = 0;
        launcherScrollPos_.setTarget(0.0);
        caret_.resetBlink();
        syncLauncherFileSearch();
        triggerLauncherListTransition();
        return true;
    }
    return false;
}

} // namespace dn
