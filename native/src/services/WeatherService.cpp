#include "WeatherService.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <curl/curl.h>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <thread>
#include <unistd.h>

namespace dn {

namespace fs = std::filesystem;

static size_t curlWriteCb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    out->append(ptr, size * nmemb);
    return size * nmemb;
}

WeatherService::~WeatherService() {
    shutdown();
}

void WeatherService::shutdown() {
    shuttingDown_.store(true);
    if (loop_ && refreshTimerId_) {
        loop_->cancelTimer(refreshTimerId_);
        refreshTimerId_ = 0;
    }
    loop_ = nullptr;
}

WeatherService::CodeMeta WeatherService::codeInfo(int c, bool day) {
    if (c == 0) {
        return {day ? "sunny" : "clear_night", "Sunny",
                day ? Color::hex(0xFFD60A) : Color::hex(0xA0C4FF)};
    }
    if (c == 1 || c == 2) {
        return {day ? "partly_cloudy_day" : "partly_cloudy_night", "Partly Cloudy",
                day ? Color::hex(0xFFD60A) : Color::hex(0xA0C4FF)};
    }
    if (c == 3) return {"cloud", "Overcast", Theme::text2};
    if (c == 45 || c == 48) return {"foggy", "Fog", Theme::text2};
    if (c >= 51 && c <= 57) return {"grain", "Drizzle", Theme::blue};
    if ((c >= 61 && c <= 67) || (c >= 80 && c <= 82)) return {"rainy", "Rain", Theme::blue};
    if ((c >= 71 && c <= 77) || c == 85 || c == 86) return {"weather_snowy", "Snow", Color::hex(0x90CAF9)};
    if (c >= 95) return {"thunderstorm", "Thunderstorm", Theme::purple};
    return {"cloud", "Cloudy", Theme::text2};
}

void WeatherService::init(EventLoop& loop, PrefsService& prefs) {
    loop_ = &loop;
    cacheDir_ = prefs.xdgCacheHome() + "/dynamic-notch/weather";

    loadLocCache();
    loadWeatherCache();
    refresh();

    // Periodic refresh every 15 minutes (0% idle CPU between refreshes)
    refreshTimerId_ = loop_->addTimer(15 * 60 * 1000, true, [this]() {
        refresh();
    });
}

void WeatherService::loadLocCache() {
    std::ifstream f(cacheDir_ + "/weather-loc.json");
    if (!f.is_open()) return;
    try {
        auto j = nlohmann::json::parse(f);
        if (j.is_object() && j.contains("lat") && j.contains("lon")) {
            lat_ = j["lat"].get<double>();
            lon_ = j["lon"].get<double>();
            if (j.contains("city") && j["city"].is_string()) {
                std::string c = j["city"].get<std::string>();
                if (!c.empty()) city_ = c;
            }
            hasLocCache_ = true;
        }
    } catch (...) {}
}

void WeatherService::loadWeatherCache() {
    std::ifstream f(cacheDir_ + "/weather-cache.json");
    if (!f.is_open()) return;
    try {
        auto j = nlohmann::json::parse(f);
        if (!j.is_object()) return;

        if (j.contains("lat") && j.contains("lon")) {
            if (std::abs(j["lat"].get<double>() - lat_) > 0.05 ||
                std::abs(j["lon"].get<double>() - lon_) > 0.05) {
                return;
            }
        }
        if (j.contains("temp") && j["temp"].is_number()) {
            temp_ = static_cast<int>(std::lround(j["temp"].get<double>()));
            feelsLike_ = j.contains("feelsLike") && j["feelsLike"].is_number()
                             ? static_cast<int>(std::lround(j["feelsLike"].get<double>()))
                             : temp_;
            humidity_ = j.value("humidity", 0);
            wind_ = j.value("wind", 0.0);
            code_ = j.value("code", 0);
            isDay_ = j.value("isDay", true);
            auto meta = codeInfo(code_, isDay_);
            icon_ = meta.icon;
            iconColor_ = meta.color;
            desc_ = meta.desc;

            hourly_.clear();
            if (j.contains("hourly") && j["hourly"].is_array()) {
                for (const auto& h : j["hourly"]) {
                    if (!h.is_object()) continue;
                    WeatherHour wh;
                    wh.time = h.value("time", "");
                    wh.temp = static_cast<int>(std::lround(h.value("temp", 0.0)));
                    wh.icon = h.value("icon", "cloud");
                    wh.iconColor = Theme::text2;
                    if (wh.icon == "sunny" || wh.icon == "partly_cloudy_day") wh.iconColor = Theme::yellow;
                    else if (wh.icon == "rainy" || wh.icon == "grain") wh.iconColor = Theme::blue;
                    else if (wh.icon == "weather_snowy") wh.iconColor = Color::hex(0x90CAF9);
                    else if (wh.icon == "thunderstorm") wh.iconColor = Theme::purple;
                    hourly_.push_back(std::move(wh));
                }
            }

            daily_.clear();
            if (j.contains("daily") && j["daily"].is_array()) {
                for (const auto& d : j["daily"]) {
                    if (!d.is_object()) continue;
                    WeatherDay wd;
                    wd.day = d.value("day", "");
                    wd.minTemp = static_cast<int>(std::lround(d.value("min", 0.0)));
                    wd.maxTemp = static_cast<int>(std::lround(d.value("max", 0.0)));
                    wd.icon = d.value("icon", "cloud");
                    wd.desc = d.value("desc", "");
                    wd.iconColor = Theme::text2;
                    if (wd.icon == "sunny" || wd.icon == "partly_cloudy_day") wd.iconColor = Theme::yellow;
                    else if (wd.icon == "rainy" || wd.icon == "grain") wd.iconColor = Theme::blue;
                    else if (wd.icon == "weather_snowy") wd.iconColor = Color::hex(0x90CAF9);
                    else if (wd.icon == "thunderstorm") wd.iconColor = Theme::purple;
                    daily_.push_back(std::move(wd));
                }
            }

            ready_ = true;
        }
    } catch (...) {}
}

void WeatherService::saveWeatherCache() const {
    try {
        std::error_code ec;
        fs::create_directories(cacheDir_, ec);
        auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();

        nlohmann::json j;
        j["lat"] = lat_;
        j["lon"] = lon_;
        j["temp"] = temp_;
        j["feelsLike"] = feelsLike_;
        j["humidity"] = humidity_;
        j["wind"] = wind_;
        j["code"] = code_;
        j["isDay"] = isDay_;
        j["ts"] = nowMs;

        nlohmann::json hj = nlohmann::json::array();
        for (const auto& h : hourly_) {
            hj.push_back({{"time", h.time}, {"temp", h.temp}, {"icon", h.icon}});
        }
        j["hourly"] = hj;

        nlohmann::json dj = nlohmann::json::array();
        for (const auto& d : daily_) {
            dj.push_back({{"day", d.day}, {"min", d.minTemp}, {"max", d.maxTemp},
                          {"icon", d.icon}, {"desc", d.desc}});
        }
        j["daily"] = dj;

        std::string target = cacheDir_ + "/weather-cache.json";
        std::string tmp = target + ".tmp." + std::to_string(getpid());
        {
            std::ofstream f(tmp, std::ios::trunc);
            if (!f.is_open()) return;
            f << j.dump();
        }
        fs::rename(tmp, target, ec);
    } catch (...) {}
}

std::string WeatherService::httpGet(const std::string& url) {
    CURL* curl = curl_easy_init();
    if (!curl) return {};
    std::string resp;
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "dynamic-notch-native/1.1");
    CURLcode res = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    if (res != CURLE_OK) return {};
    return resp;
}

void WeatherService::refresh() {
    if (!loop_ || fetchInFlight_.exchange(true)) return;
    loading_ = true;

    bool needGeo = !hasLocCache_;
    double lat = lat_;
    double lon = lon_;
    std::string city = city_;

    std::thread([this, needGeo, lat, lon, city]() mutable {
        if (shuttingDown_.load()) {
            fetchInFlight_.store(false);
            return;
        }

        if (needGeo) {
            std::string geoBody = httpGet("https://ipwho.is/");
            if (!geoBody.empty()) {
                try {
                    auto g = nlohmann::json::parse(geoBody);
                    if (g.value("success", false) && g.contains("latitude") && g.contains("longitude")) {
                        lat = g["latitude"].get<double>();
                        lon = g["longitude"].get<double>();
                        city = g.value("city", city);
                    }
                } catch (...) {}
            }
        }

        char urlBuf[512];
        std::snprintf(
            urlBuf, sizeof(urlBuf),
            "https://api.open-meteo.com/v1/forecast?"
            "latitude=%.4f&longitude=%.4f"
            "&current=temperature_2m,apparent_temperature,relative_humidity_2m,weather_code,wind_speed_10m,is_day"
            "&hourly=temperature_2m,weather_code,is_day"
            "&daily=weather_code,temperature_2m_max,temperature_2m_min"
            "&timezone=auto&forecast_days=7",
            lat, lon);

        std::string body = httpGet(urlBuf);
        if (shuttingDown_.load()) {
            fetchInFlight_.store(false);
            return;
        }

        struct Result {
            bool ok = false;
            std::string city;
            double lat = 0.0, lon = 0.0;
            int temp = 0, feels = 0, hum = 0, code = 0;
            double wind = 0.0;
            bool isDay = true;
            std::vector<WeatherHour> hourly;
            std::vector<WeatherDay> daily;
        } r;
        r.city = city;
        r.lat = lat;
        r.lon = lon;

        if (!body.empty()) {
            try {
                auto j = nlohmann::json::parse(body);
                if (j.contains("current") && j["current"].is_object()) {
                    const auto& cur = j["current"];
                    r.temp = static_cast<int>(std::lround(cur.value("temperature_2m", 0.0)));
                    r.feels = static_cast<int>(std::lround(cur.value("apparent_temperature", static_cast<double>(r.temp))));
                    r.hum = static_cast<int>(std::lround(cur.value("relative_humidity_2m", 0.0)));
                    r.wind = cur.value("wind_speed_10m", 0.0);
                    r.code = cur.value("weather_code", 0);
                    r.isDay = (cur.value("is_day", 1) != 0);
                    r.ok = true;

                    // Parse next 6 hourly slots starting from current hour
                    if (j.contains("hourly") && j["hourly"].is_object()) {
                        const auto& h = j["hourly"];
                        const auto& times = h["time"];
                        const auto& temps = h["temperature_2m"];
                        const auto& codes = h["weather_code"];
                        const auto& isDays = h["is_day"];
                        std::string curTime = cur.value("time", "");
                        size_t startIdx = 0;
                        for (size_t i = 0; i < times.size(); ++i) {
                            if (times[i].get<std::string>() >= curTime) {
                                startIdx = i;
                                break;
                            }
                        }
                        for (size_t k = 0; k < 7 && (startIdx + k) < times.size(); ++k) {
                            size_t idx = startIdx + k;
                            std::string ts = times[idx].get<std::string>();
                            auto tPos = ts.find('T');
                            std::string hh = (k == 0) ? "Now" : (tPos != std::string::npos ? ts.substr(tPos + 1, 5) : ts);
                            int hc = codes[idx].get<int>();
                            bool hd = isDays[idx].get<int>() != 0;
                            auto meta = codeInfo(hc, hd);
                            r.hourly.push_back({hh, static_cast<int>(std::lround(temps[idx].get<double>())),
                                                meta.icon, meta.color});
                        }
                    }

                    // Parse daily forecast
                    if (j.contains("daily") && j["daily"].is_object()) {
                        const auto& d = j["daily"];
                        const auto& dtimes = d["time"];
                        const auto& dcodes = d["weather_code"];
                        const auto& dmin = d["temperature_2m_min"];
                        const auto& dmax = d["temperature_2m_max"];
                        static const char* kDays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
                        for (size_t i = 0; i < dtimes.size() && i < 7; ++i) {
                            std::string ds = dtimes[i].get<std::string>();
                            std::string label = (i == 0) ? "Today" : ds;
                            if (i > 0 && ds.size() >= 10) {
                                std::tm tm {};
                                if (std::sscanf(ds.c_str(), "%d-%d-%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) == 3) {
                                    tm.tm_year -= 1900;
                                    tm.tm_mon -= 1;
                                    std::mktime(&tm);
                                    label = kDays[tm.tm_wday % 7];
                                }
                            }
                            auto meta = codeInfo(dcodes[i].get<int>(), true);
                            r.daily.push_back({label,
                                               static_cast<int>(std::lround(dmin[i].get<double>())),
                                               static_cast<int>(std::lround(dmax[i].get<double>())),
                                               meta.icon, meta.color, meta.desc});
                        }
                    }
                }
            } catch (...) {}
        }

        if (shuttingDown_.load() || !loop_) {
            fetchInFlight_.store(false);
            return;
        }

        loop_->post([this, r = std::move(r)]() mutable {
            fetchInFlight_.store(false);
            loading_ = false;
            if (r.ok) {
                city_ = std::move(r.city);
                lat_ = r.lat;
                lon_ = r.lon;
                hasLocCache_ = true;
                temp_ = r.temp;
                feelsLike_ = r.feels;
                humidity_ = r.hum;
                wind_ = r.wind;
                code_ = r.code;
                isDay_ = r.isDay;
                auto meta = codeInfo(code_, isDay_);
                icon_ = meta.icon;
                iconColor_ = meta.color;
                desc_ = meta.desc;
                hourly_ = std::move(r.hourly);
                daily_ = std::move(r.daily);
                ready_ = true;
                saveWeatherCache();
            }
            if (onChanged) onChanged();
        });
    }).detach();
}

} // namespace dn
