#pragma once

#include "../core/EventLoop.hpp"
#include <functional>
#include <memory>
#include <sdbus-c++/sdbus-c++.h>
#include <string>
#include <vector>

namespace dn {

struct MprisPlayerState {
    std::string busName;
    std::string displayName;
    bool playing = false;
    std::string title;
    std::string artist;
    std::string artUrl;
    double lengthSec = 0.0;
    double positionSec = 0.0;
};

// Event-driven MPRIS2 client via sdbus-c++ integrated into EventLoop.
class MediaService {
public:
    ~MediaService();

    bool init(EventLoop& loop, sdbus::IConnection& conn);
    void shutdown();

    bool hasPlayer() const { return !players_.empty(); }
    bool playing() const;
    std::string trackTitle() const;
    std::string trackArtist() const;
    std::string artUrl() const;
    double trackPosSec() const;
    double trackLenSec() const;
    int activePlayerIdx() const { return activeIdx_; }
    std::vector<std::string> playerNames() const;

    void togglePlay();
    void nextTrack();
    void prevTrack();
    void selectPlayer(int idx);

    // Lazy position tick (only called when MediaPanel is visible & playing)
    void tickPosition(double dtSec);
    void refreshPositionFromBus();

    static std::string fmtTime(double sec);

    std::function<void()> onChanged;
    std::function<void(int dir)> onSkipRequested;
    std::function<void(int dir)> onTrackChanged;

private:
    void discoverPlayers();
    void addPlayer(const std::string& busName);
    void removePlayer(const std::string& busName);
    void readPlayerProperties(size_t idx);
    void applyMetadataMap(MprisPlayerState& st, const std::map<std::string, sdbus::Variant>& meta);
    void scheduleTrackEmit();
    void emitTrackNow();
    void pickBestActive();
    static std::string friendlyName(const std::string& busName);

    EventLoop* loop_ = nullptr;
    sdbus::IConnection* conn_ = nullptr;
    std::unique_ptr<sdbus::IProxy> dbusProxy_;

    struct PlayerEntry {
        MprisPlayerState state;
        std::unique_ptr<sdbus::IProxy> proxy;
    };
    std::vector<PlayerEntry> players_;
    int activeIdx_ = 0;
    int pendingSkipDir_ = 0;
    uint64_t trackDebounceTimerId_ = 0;
    std::string lastEmittedTrackKey_;
    bool primed_ = false;
};

} // namespace dn
