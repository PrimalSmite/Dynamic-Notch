#include "MediaService.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>

namespace dn {

MediaService::~MediaService() {
    shutdown();
}

void MediaService::shutdown() {
    if (loop_ && trackDebounceTimerId_) {
        loop_->cancelTimer(trackDebounceTimerId_);
        trackDebounceTimerId_ = 0;
    }
    players_.clear();
    dbusProxy_.reset();
    conn_ = nullptr;
    loop_ = nullptr;
}

bool MediaService::init(EventLoop& loop, sdbus::IConnection& conn) {
    loop_ = &loop;
    conn_ = &conn;

    try {
        dbusProxy_ = sdbus::createProxy(*conn_,
                                        sdbus::ServiceName{"org.freedesktop.DBus"},
                                        sdbus::ObjectPath{"/org/freedesktop/DBus"});
        dbusProxy_->uponSignal("NameOwnerChanged")
            .onInterface("org.freedesktop.DBus")
            .call([this](const std::string& name, const std::string& oldOwner, const std::string& newOwner) {
                if (name.rfind("org.mpris.MediaPlayer2.", 0) != 0) return;
                if (!newOwner.empty() && oldOwner.empty()) {
                    addPlayer(name);
                } else if (newOwner.empty() && !oldOwner.empty()) {
                    removePlayer(name);
                }
            });
    } catch (const std::exception& e) {
        std::fprintf(stderr, "MediaService: failed to init DBus watcher: %s\n", e.what());
        return false;
    }

    discoverPlayers();
    // Prime lastEmittedTrackKey_ with the initial active track so startup doesn't fire a toast
    if (!players_.empty() && activeIdx_ >= 0 && activeIdx_ < static_cast<int>(players_.size())) {
        const auto& st = players_[static_cast<size_t>(activeIdx_)].state;
        if (!st.title.empty()) {
            lastEmittedTrackKey_ = st.title + "|" + st.artist;
        }
    }
    primed_ = true;
    return true;
}

void MediaService::discoverPlayers() {
    if (!dbusProxy_) return;
    try {
        std::vector<std::string> names;
        dbusProxy_->callMethod("ListNames").onInterface("org.freedesktop.DBus").storeResultsTo(names);
        for (const auto& name : names) {
            if (name.rfind("org.mpris.MediaPlayer2.", 0) == 0) {
                addPlayer(name);
            }
        }
    } catch (...) {}
}

std::string MediaService::friendlyName(const std::string& busName) {
    const std::string prefix = "org.mpris.MediaPlayer2.";
    std::string s = (busName.rfind(prefix, 0) == 0) ? busName.substr(prefix.size()) : busName;
    auto dot = s.find('.');
    if (dot != std::string::npos) s = s.substr(0, dot);
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

void MediaService::addPlayer(const std::string& busName) {
    for (const auto& p : players_) {
        if (p.state.busName == busName) return;
    }
    if (!conn_) return;

    try {
        PlayerEntry entry;
        entry.state.busName = busName;
        entry.state.displayName = friendlyName(busName);
        entry.proxy = sdbus::createProxy(*conn_,
                                         sdbus::ServiceName{busName},
                                         sdbus::ObjectPath{"/org/mpris/MediaPlayer2"});

        entry.proxy->uponSignal("PropertiesChanged")
            .onInterface("org.freedesktop.DBus.Properties")
            .call([this, busName](const std::string& iface,
                                  const std::map<std::string, sdbus::Variant>& changed,
                                  const std::vector<std::string>& /*invalidated*/) {
                if (iface != "org.mpris.MediaPlayer2.Player") return;
                for (size_t i = 0; i < players_.size(); ++i) {
                    if (players_[i].state.busName == busName) {
                        auto& st = players_[i].state;
                        bool gotStatus = false;
                        bool gotMeta = false;

                        auto itStatus = changed.find("PlaybackStatus");
                        if (itStatus != changed.end() && itStatus->second.containsValueOfType<std::string>()) {
                            st.playing = (itStatus->second.get<std::string>() == "Playing");
                            gotStatus = true;
                        }
                        auto itMeta = changed.find("Metadata");
                        if (itMeta != changed.end()) {
                            try {
                                auto meta = itMeta->second.get<std::map<std::string, sdbus::Variant>>();
                                applyMetadataMap(st, meta);
                                gotMeta = true;
                            } catch (...) {}
                        }
                        if (!gotStatus && !gotMeta) {
                            readPlayerProperties(i);
                        }

                        pickBestActive();
                        if (primed_ && static_cast<int>(i) == activeIdx_) {
                            scheduleTrackEmit();
                        }
                        if (onChanged) onChanged();
                        break;
                    }
                }
            });

        players_.push_back(std::move(entry));
        readPlayerProperties(players_.size() - 1);
        pickBestActive();
        if (onChanged) onChanged();
    } catch (...) {}
}

void MediaService::removePlayer(const std::string& busName) {
    auto it = std::remove_if(players_.begin(), players_.end(),
                             [&](const PlayerEntry& p) { return p.state.busName == busName; });
    if (it != players_.end()) {
        players_.erase(it, players_.end());
        if (activeIdx_ >= static_cast<int>(players_.size())) {
            activeIdx_ = std::max(0, static_cast<int>(players_.size()) - 1);
        }
        pickBestActive();
        if (onChanged) onChanged();
    }
}

void MediaService::applyMetadataMap(MprisPlayerState& st, const std::map<std::string, sdbus::Variant>& meta) {
    auto itTitle = meta.find("xesam:title");
    st.title = (itTitle != meta.end() && itTitle->second.containsValueOfType<std::string>())
                   ? itTitle->second.get<std::string>()
                   : "";

    st.artist.clear();
    auto itArt = meta.find("xesam:artist");
    if (itArt != meta.end()) {
        if (itArt->second.containsValueOfType<std::vector<std::string>>()) {
            auto vec = itArt->second.get<std::vector<std::string>>();
            for (size_t i = 0; i < vec.size(); ++i) {
                if (i > 0) st.artist += ", ";
                st.artist += vec[i];
            }
        } else if (itArt->second.containsValueOfType<std::string>()) {
            st.artist = itArt->second.get<std::string>();
        }
    }

    auto itUrl = meta.find("mpris:artUrl");
    st.artUrl = (itUrl != meta.end() && itUrl->second.containsValueOfType<std::string>())
                    ? itUrl->second.get<std::string>()
                    : "";

    auto itLen = meta.find("mpris:length");
    if (itLen != meta.end()) {
        if (itLen->second.containsValueOfType<int64_t>()) {
            st.lengthSec = static_cast<double>(itLen->second.get<int64_t>()) / 1e6;
        } else if (itLen->second.containsValueOfType<uint64_t>()) {
            st.lengthSec = static_cast<double>(itLen->second.get<uint64_t>()) / 1e6;
        }
    } else {
        st.lengthSec = 0.0;
    }
}

void MediaService::scheduleTrackEmit() {
    if (!loop_ || players_.empty()) return;
    const auto& st = players_[static_cast<size_t>(activeIdx_)].state;
    if (st.title.empty()) return;
    if (!st.playing && pendingSkipDir_ == 0) return;

    std::string key = st.title + "|" + st.artist;
    if (key == lastEmittedTrackKey_) return;

    if (trackDebounceTimerId_) {
        loop_->cancelTimer(trackDebounceTimerId_);
        trackDebounceTimerId_ = 0;
    }
    trackDebounceTimerId_ = loop_->addTimer(180, false, [this]() {
        trackDebounceTimerId_ = 0;
        emitTrackNow();
    });
}

void MediaService::emitTrackNow() {
    if (players_.empty()) return;
    const auto& st = players_[static_cast<size_t>(activeIdx_)].state;
    if (st.title.empty()) return;
    if (!st.playing && pendingSkipDir_ == 0) return;

    std::string key = st.title + "|" + st.artist;
    if (key == lastEmittedTrackKey_) return;

    lastEmittedTrackKey_ = key;
    int dir = pendingSkipDir_;
    pendingSkipDir_ = 0;
    if (onTrackChanged) {
        onTrackChanged(dir != 0 ? dir : 1);
    }
}

void MediaService::readPlayerProperties(size_t idx) {
    if (idx >= players_.size() || !players_[idx].proxy) return;
    auto& st = players_[idx].state;
    auto& px = players_[idx].proxy;

    try {
        auto statusVar = px->getProperty("PlaybackStatus").onInterface("org.mpris.MediaPlayer2.Player");
        std::string status = statusVar.get<std::string>();
        st.playing = (status == "Playing");
    } catch (...) {}

    try {
        auto metaVar = px->getProperty("Metadata").onInterface("org.mpris.MediaPlayer2.Player");
        auto meta = metaVar.get<std::map<std::string, sdbus::Variant>>();
        applyMetadataMap(st, meta);
    } catch (...) {}

    try {
        auto posVar = px->getProperty("Position").onInterface("org.mpris.MediaPlayer2.Player");
        if (posVar.containsValueOfType<int64_t>()) {
            st.positionSec = std::max(0.0, static_cast<double>(posVar.get<int64_t>()) / 1e6);
        }
    } catch (...) {}
}

void MediaService::pickBestActive() {
    if (players_.empty()) {
        activeIdx_ = 0;
        return;
    }
    if (activeIdx_ >= 0 && activeIdx_ < static_cast<int>(players_.size()) &&
        players_[static_cast<size_t>(activeIdx_)].state.playing) {
        return;
    }
    for (size_t i = 0; i < players_.size(); ++i) {
        if (players_[i].state.playing) {
            activeIdx_ = static_cast<int>(i);
            return;
        }
    }
    if (activeIdx_ < 0 || activeIdx_ >= static_cast<int>(players_.size())) {
        activeIdx_ = 0;
    }
}

bool MediaService::playing() const {
    if (players_.empty()) return false;
    return players_[static_cast<size_t>(activeIdx_)].state.playing;
}

std::string MediaService::trackTitle() const {
    if (players_.empty()) return "";
    return players_[static_cast<size_t>(activeIdx_)].state.title;
}

std::string MediaService::trackArtist() const {
    if (players_.empty()) return "";
    return players_[static_cast<size_t>(activeIdx_)].state.artist;
}

std::string MediaService::artUrl() const {
    if (players_.empty()) return "";
    return players_[static_cast<size_t>(activeIdx_)].state.artUrl;
}

double MediaService::trackPosSec() const {
    if (players_.empty()) return 0.0;
    return players_[static_cast<size_t>(activeIdx_)].state.positionSec;
}

double MediaService::trackLenSec() const {
    if (players_.empty()) return 0.0;
    return players_[static_cast<size_t>(activeIdx_)].state.lengthSec;
}

std::vector<std::string> MediaService::playerNames() const {
    std::vector<std::string> out;
    out.reserve(players_.size());
    for (const auto& p : players_) out.push_back(p.state.displayName);
    return out;
}

void MediaService::togglePlay() {
    if (players_.empty()) return;
    try {
        players_[static_cast<size_t>(activeIdx_)].proxy
            ->callMethod("PlayPause")
            .onInterface("org.mpris.MediaPlayer2.Player")
            .dontExpectReply();
    } catch (...) {}
}

void MediaService::nextTrack() {
    if (players_.empty()) return;
    pendingSkipDir_ = 1;
    if (onSkipRequested) onSkipRequested(1);
    try {
        players_[static_cast<size_t>(activeIdx_)].proxy
            ->callMethod("Next")
            .onInterface("org.mpris.MediaPlayer2.Player")
            .dontExpectReply();
    } catch (...) {}
}

void MediaService::prevTrack() {
    if (players_.empty()) return;
    pendingSkipDir_ = -1;
    if (onSkipRequested) onSkipRequested(-1);
    try {
        players_[static_cast<size_t>(activeIdx_)].proxy
            ->callMethod("Previous")
            .onInterface("org.mpris.MediaPlayer2.Player")
            .dontExpectReply();
    } catch (...) {}
}

void MediaService::selectPlayer(int idx) {
    if (idx < 0 || idx >= static_cast<int>(players_.size())) return;
    activeIdx_ = idx;
    readPlayerProperties(static_cast<size_t>(activeIdx_));
    if (onChanged) onChanged();
}

void MediaService::tickPosition(double dtSec) {
    if (players_.empty()) return;
    auto& st = players_[static_cast<size_t>(activeIdx_)].state;
    if (!st.playing) return;
    st.positionSec += dtSec;
    if (st.lengthSec > 0.0 && st.positionSec > st.lengthSec) {
        st.positionSec = st.lengthSec;
    }
}

void MediaService::refreshPositionFromBus() {
    if (players_.empty() || activeIdx_ < 0 || activeIdx_ >= static_cast<int>(players_.size())) return;
    auto& entry = players_[static_cast<size_t>(activeIdx_)];
    if (!entry.proxy) return;
    std::string busName = entry.state.busName;
    try {
        entry.proxy
            ->getPropertyAsync("Position")
            .onInterface("org.mpris.MediaPlayer2.Player")
            .uponReplyInvoke([this, busName](std::optional<sdbus::Error> error, sdbus::Variant value) {
                if (error) return;
                if (!value.containsValueOfType<int64_t>()) return;
                double posSec = std::max(0.0, static_cast<double>(value.get<int64_t>()) / 1e6);
                for (size_t i = 0; i < players_.size(); ++i) {
                    if (players_[i].state.busName == busName) {
                        players_[i].state.positionSec = posSec;
                        if (static_cast<int>(i) == activeIdx_ && onChanged) {
                            onChanged();
                        }
                        break;
                    }
                }
            });
    } catch (...) {}
}

std::string MediaService::fmtTime(double sec) {
    if (sec < 0.0) sec = 0.0;
    int s = static_cast<int>(sec);
    int m = s / 60;
    int r = s % 60;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d:%02d", m, r);
    return buf;
}

} // namespace dn
