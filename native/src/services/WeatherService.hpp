#pragma once

#include "../core/EventLoop.hpp"
#include "../core/Theme.hpp"
#include "PrefsService.hpp"
#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace dn {

struct WeatherHour {
    std::string time; // "Now", "14:00", etc.
    int temp = 0;
    std::string icon = "cloud";
    Color iconColor = Theme::text2;
};

struct WeatherDay {
    std::string day; // "Mon", "Tue", etc.
    int minTemp = 0;
    int maxTemp = 0;
    std::string icon = "cloud";
    Color iconColor = Theme::text2;
    std::string desc;
};

// Open-Meteo weather service sharing cache files with services/Weather.qml:
//   ${XDG_CACHE_HOME:-~/.cache}/dynamic-notch/weather/weather-loc.json
//   ${XDG_CACHE_HOME:-~/.cache}/dynamic-notch/weather/weather-cache.json
class WeatherService {
public:
    ~WeatherService();

    void init(EventLoop& loop, PrefsService& prefs);
    void shutdown();
    void refresh();

    bool ready() const { return ready_; }
    bool loading() const { return loading_; }
    int temp() const { return temp_; }
    int feelsLike() const { return feelsLike_; }
    int humidity() const { return humidity_; }
    double wind() const { return wind_; }
    int code() const { return code_; }
    bool isDay() const { return isDay_; }
    const std::string& icon() const { return icon_; }
    Color iconColor() const { return iconColor_; }
    const std::string& desc() const { return desc_; }
    const std::string& city() const { return city_; }
    const std::vector<WeatherHour>& hourly() const { return hourly_; }
    const std::vector<WeatherDay>& daily() const { return daily_; }

    std::function<void()> onChanged;

private:
    struct CodeMeta {
        std::string icon;
        std::string desc;
        Color color;
    };
    static CodeMeta codeInfo(int c, bool day);

    void loadLocCache();
    void loadWeatherCache();
    void saveWeatherCache() const;
    static std::string httpGet(const std::string& url);

    EventLoop* loop_ = nullptr;
    std::string cacheDir_;
    uint64_t refreshTimerId_ = 0;
    std::atomic<bool> shuttingDown_{false};
    std::atomic<bool> fetchInFlight_{false};

    bool ready_ = false;
    bool loading_ = false;
    bool hasLocCache_ = false;
    int temp_ = 0;
    int feelsLike_ = 0;
    int humidity_ = 0;
    double wind_ = 0.0;
    int code_ = 0;
    bool isDay_ = true;
    std::string icon_ = "cloud";
    Color iconColor_ = Theme::text2;
    std::string desc_ = "Loading...";
    std::string city_ = "London";
    double lat_ = 51.5074;
    double lon_ = -0.1278;

    std::vector<WeatherHour> hourly_;
    std::vector<WeatherDay> daily_;
};

} // namespace dn
