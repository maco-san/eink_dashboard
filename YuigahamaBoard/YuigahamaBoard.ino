#include <ArduinoJson.h>
#include <GxEPD2_BW.h>
#include <Fonts/FreeMonoBold18pt7b.h>
#include <HTTPClient.h>
#include <SPI.h>
#include <U8g2_for_Adafruit_GFX.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <math.h>
#include <time.h>

#include "rail_update.h"
#include "weather_ca.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

constexpr int epdPower = 7;
constexpr int epdCs = 45;
constexpr int epdDc = 46;
constexpr int epdReset = 47;
constexpr int epdBusy = 48;
constexpr int epdClock = 12;
constexpr int epdMosi = 11;
constexpr int panelRotation = 0;
constexpr int jstOffset = 9 * 3600;
constexpr int hourSeconds = 3600;
constexpr int daySeconds = 24 * hourSeconds;
constexpr int weatherTodayX = 16;
constexpr int weatherHoursX = 272;
constexpr int trainsX = 528;
constexpr int columnWidth = 248;
constexpr int dailyIllustrationSize = 132;
constexpr int forecastRows = 3;
constexpr time_t earliestValidClock = 1735689600;  // 2025-01-01 UTC
constexpr char forecastUrl[] =
    "https://api.open-meteo.com/v1/forecast?latitude=35.31&longitude=139.54"
    "&hourly=temperature_2m,precipitation_probability,weather_code"
    "&daily=weather_code"
    "&timezone=Asia%2FTokyo&timeformat=unixtime&forecast_days=2";

using Panel = GxEPD2_579_GDEY0579T93;
GxEPD2_BW<Panel, Panel::HEIGHT> panel(Panel(epdCs, epdDc, epdReset, epdBusy));
U8G2_FOR_ADAFRUIT_GFX jp;
rail::ScheduleUpdates railUpdates;

struct ForecastHour {
    time_t hour;
    float temperature;
    int rain;
    int code;
};

const ForecastHour* atHour(time_t hour);
void label(int x, int baseline, const char* value, uint16_t color = GxEPD_BLACK);

ForecastHour forecast[48] = {};
size_t forecastCount = 0;
time_t forecastDates[2] = {};
int dailyCodes[2] = {-1, -1};
time_t lastForecastSuccess = 0;
time_t lastForecastAttempt = 0;
time_t displayedMinute = -2;

bool fetchForecast() {
    WiFiClientSecure tls;
    tls.setCACert(weatherCa);
    tls.setHandshakeTimeout(8);

    HTTPClient http;
    http.setConnectTimeout(5000);
    http.setTimeout(5000);
    if (!http.begin(tls, forecastUrl)) {
        return false;
    }
    http.useHTTP10(true);
    const int status = http.GET();
    if (status != HTTP_CODE_OK) {
        Serial.printf("Weather HTTP: %d\n", status);
        return false;
    }

    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, http.getStream());
    if (error) {
        Serial.printf("Weather JSON: %s\n", error.c_str());
        return false;
    }
    const JsonObjectConst hourly = doc["hourly"].as<JsonObjectConst>();
    const JsonArrayConst hours = hourly["time"].as<JsonArrayConst>();
    const JsonArrayConst temperatures = hourly["temperature_2m"].as<JsonArrayConst>();
    const JsonArrayConst rain = hourly["precipitation_probability"].as<JsonArrayConst>();
    const JsonArrayConst codes = hourly["weather_code"].as<JsonArrayConst>();
    const size_t count = hours.size();
    if (count == 0 || count > sizeof(forecast) / sizeof(*forecast) ||
        temperatures.size() != count || rain.size() != count || codes.size() != count) {
        return false;
    }

    for (size_t i = 0; i < count; ++i) {
        const time_t hour = hours[i].as<int64_t>();
        if (hour < earliestValidClock || hour % hourSeconds != 0 ||
            (i && hour != hours[i - 1].as<int64_t>() + hourSeconds)) {
            return false;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        forecast[i] = {
            static_cast<time_t>(hours[i].as<int64_t>()),
            temperatures[i] | NAN,
            rain[i] | -1,
            codes[i] | -1,
        };
    }
    const JsonObjectConst daily = doc["daily"].as<JsonObjectConst>();
    for (size_t i = 0; i < 2; ++i) {
        forecastDates[i] = daily["time"][i] | int64_t(0);
        dailyCodes[i] = daily["weather_code"][i] | -1;
    }
    forecastCount = count;
    return true;
}

const ForecastHour* atHour(time_t hour) {
    for (size_t i = 0; i < forecastCount; ++i) {
        if (forecast[i].hour == hour) {
            return &forecast[i];
        }
    }
    return nullptr;
}

const char* weatherName(int code) {
    if (code < 0) return "--";
    if (code <= 1) return "晴れ";
    if (code <= 3) return "くもり";
    if (code == 45 || code == 48) return "霧";
    if (code >= 95) return "雷雨";
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return "雪";
    if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) return "雨";
    return "--";
}

void label(int x, int baseline, const char* value, uint16_t color) {
    jp.setForegroundColor(color);
    jp.setCursor(x, baseline);
    jp.print(value);
}

void largeTime(int x, int baseline, const char* value) {
    panel.setFont(&FreeMonoBold18pt7b);
    panel.setTextColor(GxEPD_BLACK);
    panel.setCursor(x, baseline);
    panel.print(value);
    panel.setFont(nullptr);
}

void heading(int x, int width, const char* value) {
    panel.fillRect(x, 55, width, 28, GxEPD_BLACK);
    label(x + 10, 75, value, GxEPD_WHITE);
}

void drawWeatherIcon(Adafruit_GFX& surface, int x, int y, int code, uint16_t ink) {
    if (code < 0) {
        return;
    }
    if (code <= 1) {
        surface.drawCircle(x + 10, y + 10, 5, ink);
        surface.drawFastHLine(x, y + 10, 3, ink);
        surface.drawFastHLine(x + 18, y + 10, 3, ink);
        surface.drawFastVLine(x + 10, y, 3, ink);
        surface.drawFastVLine(x + 10, y + 18, 3, ink);
        surface.drawLine(x + 3, y + 3, x + 5, y + 5, ink);
        surface.drawLine(x + 15, y + 15, x + 17, y + 17, ink);
        surface.drawLine(x + 3, y + 17, x + 5, y + 15, ink);
        surface.drawLine(x + 15, y + 5, x + 17, y + 3, ink);
        return;
    }
    if (code == 45 || code == 48) {
        surface.drawFastHLine(x + 4, y + 6, 12, ink);
        surface.drawFastHLine(x, y + 10, 21, ink);
        surface.drawFastHLine(x + 4, y + 14, 12, ink);
        return;
    }
    surface.fillCircle(x + 5, y + 8, 4, ink);
    surface.fillCircle(x + 10, y + 5, 5, ink);
    surface.fillCircle(x + 16, y + 8, 4, ink);
    surface.fillRect(x + 5, y + 8, 12, 5, ink);
    if (code >= 95) {
        surface.drawLine(x + 11, y + 14, x + 8, y + 17, ink);
        surface.drawFastHLine(x + 8, y + 17, 5, ink);
        surface.drawLine(x + 12, y + 17, x + 9, y + 21, ink);
    } else if ((code >= 71 && code <= 77) || code == 85 || code == 86) {
        surface.drawCircle(x + 6, y + 17, 1, ink);
        surface.drawCircle(x + 11, y + 20, 1, ink);
        surface.drawCircle(x + 16, y + 17, 1, ink);
    } else if (code >= 51) {
        for (int offset = 5; offset <= 15; offset += 5) {
            surface.drawLine(x + offset + 2, y + 15, x + offset, y + 20, ink);
        }
    }
}

void drawDailyIllustration(int x, int y, int code) {
    constexpr auto ink = GxEPD_BLACK;
    constexpr auto paper = GxEPD_WHITE;

    // Local coordinates are relative to the 132 x 132 illustration.
    const auto circle = [&](int cx, int cy, int r, uint16_t color) {
        panel.fillCircle(x + cx, y + cy, r, color);
    };
    const auto line = [&](int ax, int ay, int bx, int by) {
        panel.drawLine(x + ax, y + ay, x + bx, y + by, ink);
    };
    const auto stroke = [&](int ax, int ay, int bx, int by) {
        for (int offset = -1; offset <= 1; ++offset) {
            line(ax + offset, ay, bx + offset, by);
            line(ax, ay + offset, bx, by + offset);
        }
    };
    const auto triangle = [&](int ax, int ay, int bx, int by, int cx, int cy) {
        panel.fillTriangle(x + ax, y + ay, x + bx, y + by, x + cx, y + cy, ink);
    };
    const auto smile = [&](int cx, int cy) {
        circle(cx - 13, cy, 3, ink);
        circle(cx + 13, cy, 3, ink);
        stroke(cx - 6, cy + 8, cx - 3, cy + 12);
        stroke(cx - 3, cy + 12, cx + 3, cy + 12);
        stroke(cx + 3, cy + 12, cx + 6, cy + 8);
    };

    if (code <= 1) {
        circle(66, 66, 37, ink);
        circle(66, 66, 33, paper);
        constexpr int rays[][4] = {
            {66, 4, 66, 19}, {66, 113, 66, 128},
            {4, 66, 19, 66}, {113, 66, 128, 66},
            {22, 22, 33, 33}, {99, 33, 110, 22},
            {22, 110, 33, 99}, {99, 99, 110, 110},
        };
        for (const auto& ray : rays) {
            stroke(ray[0], ray[1], ray[2], ray[3]);
        }
        smile(66, 61);
        return;
    }

    if ((code >= 71 && code <= 77) || code == 85 || code == 86) {
        // Snowman and a snowflake.
        circle(60, 97, 29, ink);
        circle(60, 97, 25, paper);
        circle(60, 51, 23, ink);
        circle(60, 51, 19, paper);
        circle(54, 48, 2, ink);
        circle(66, 48, 2, ink);
        triangle(60, 52, 60, 57, 72, 54);
        panel.fillRoundRect(x + 35, y + 68, 51, 8, 3, ink);
        panel.fillRoundRect(x + 73, y + 73, 7, 17, 2, ink);
        circle(59, 94, 2, ink);
        circle(59, 108, 2, ink);
        stroke(36, 91, 18, 81);
        stroke(84, 91, 101, 80);
        stroke(105, 13, 105, 39);
        stroke(94, 20, 116, 32);
        stroke(94, 32, 116, 20);
        return;
    }

    // The overlapping silhouettes form one continuous cloud outline.
    panel.fillRoundRect(x + 14, y + 44, 104, 36, 17, ink);
    circle(43, 45, 22, ink);
    circle(68, 38, 28, ink);
    circle(96, 49, 20, ink);
    panel.fillRoundRect(x + 18, y + 48, 96, 28, 13, paper);
    circle(43, 45, 18, paper);
    circle(68, 38, 24, paper);
    circle(96, 49, 16, paper);

    if (code <= 3) {
        // Sleepy eyelids and a small yawn.
        stroke(48, 53, 53, 56);
        stroke(53, 56, 58, 53);
        stroke(73, 53, 78, 56);
        stroke(78, 56, 83, 53);
        circle(66, 65, 3, ink);
    } else if (code == 45 || code == 48) {
        smile(66, 51);
        stroke(16, 85, 92, 85);
        stroke(42, 100, 116, 100);
        stroke(25, 115, 101, 115);
    } else if (code >= 95) {
        circle(53, 52, 4, ink);
        circle(79, 52, 4, ink);
        circle(66, 65, 5, ink);
        triangle(66, 84, 82, 84, 58, 108);
        triangle(66, 84, 58, 108, 72, 108);
        triangle(82, 101, 68, 101, 57, 128);
    } else {
        smile(66, 51);
        for (int drop = 27; drop <= 59; drop += 16) {
            stroke(drop + 5, 88, drop, 97);
        }
        // Umbrella canopy with scallops and a hooked handle.
        circle(92, 106, 18, ink);
        panel.fillRect(x + 74, y + 106, 37, 20, paper);
        for (int scallop = 80; scallop <= 104; scallop += 12) {
            circle(scallop, 108, 4, paper);
        }
        stroke(92, 87, 92, 123);
        stroke(92, 123, 96, 127);
        stroke(96, 127, 101, 124);
    }
}

void drawToday(time_t now) {
    heading(weatherTodayX, columnWidth, "今日の天気");
    if (!now) {
        label(weatherTodayX + 10, 112, "時刻を同期中");
        return;
    }

    const time_t localMidnight = now - (now + jstOffset) % daySeconds;
    int code = -1;
    for (size_t i = 0; i < 2; ++i) {
        if (forecastDates[i] == localMidnight) {
            code = dailyCodes[i];
            break;
        }
    }
    if (code < 0) {
        label(weatherTodayX + 10, 112, "天気データなし");
        return;
    }

    constexpr int x = weatherTodayX + (columnWidth - dailyIllustrationSize) / 2;
    drawDailyIllustration(x, 92, code);
    const char* name = weatherName(code);
    label(weatherTodayX + (columnWidth - jp.getUTF8Width(name)) / 2, 239, name);
}

void drawWeather(time_t now) {
    constexpr int x = weatherHoursX;
    heading(x, columnWidth, "時間別の天気");
    if (!now) {
        label(x + 10, 112, "時刻を同期中");
        return;
    }
    label(x + 10, 107, "時刻");
    label(x + 88, 107, "天気");
    label(x + 140, 107, "気温");
    label(x + 204, 107, "降水");
    panel.drawFastHLine(x + 10, 115, 228, GxEPD_BLACK);
    const time_t currentHour = now - now % hourSeconds;
    for (int i = 0; i < forecastRows; ++i) {
        const time_t hour = currentHour + i * hourSeconds;
        const auto* entry = atHour(hour);
        // Open-Meteo reports precipitation for the hour ending at its timestamp.
        const auto* periodEnd = atHour(hour + hourSeconds);
        const int y = 140 + i * 33;
        char value[20];
        snprintf(value, sizeof(value), "%02d時台", int((hour + jstOffset) / hourSeconds % 24));
        label(x + 10, y, value);
        const int code = periodEnd ? periodEnd->code : -1;
        drawWeatherIcon(panel, x + 62, y - 17, code, GxEPD_BLACK);
        label(x + 88, y, weatherName(code));
        if (entry && isfinite(entry->temperature)) {
            snprintf(value, sizeof(value), "%.0f C", entry->temperature);
        } else {
            snprintf(value, sizeof(value), "--");
        }
        label(x + 140, y, value);
        if (periodEnd && periodEnd->rain >= 0 && periodEnd->rain <= 100) {
            snprintf(value, sizeof(value), "%d%%", periodEnd->rain);
        } else {
            snprintf(value, sizeof(value), "--");
        }
        label(x + 204, y, value);
    }
    if (!atHour(currentHour)) {
        label(x + 10, 241, "天気データなし");
    } else if (lastForecastAttempt > lastForecastSuccess || WiFi.status() != WL_CONNECTED) {
        label(x + 10, 241, "前回取得した予報");
    }
}

void drawTrains(int nowMinute) {
    constexpr int x = trainsX;
    heading(x, columnWidth, "鎌倉方面");
    if (nowMinute < 0) {
        label(x + 10, 112, "時刻を同期中");
        return;
    }
    const auto& schedule = railUpdates.schedule();
    uint16_t departures[rail::maxVisibleDepartures];
    size_t row = 0;
    for (int offset = 0; offset < 60; ++offset) {
        const uint16_t minute = (nowMinute + offset) % 1440;
        if (std::binary_search(schedule.minutes, schedule.minutes + schedule.count, minute)) {
            departures[row++] = minute;
        }
    }
    const bool compact = row > 5;
    for (size_t i = 0; i < row; ++i) {
        char value[8];
        snprintf(value, sizeof(value), "%02d:%02d", departures[i] / 60, departures[i] % 60);
        if (compact) {
            label(x + 10, 105 + 18 * i, value);
        } else {
            largeTime(x + 8, 113 + 29 * i, value);
        }
    }
    if (row == 0) {
        label(x + 10, 112, "60分以内の発車なし");
    }
}

void drawBoard(time_t now) {
    tm local = {};
    if (now) {
        localtime_r(&now, &local);
    }
    const int nowMinute = now ? local.tm_hour * 60 + local.tm_min : -1;
    if (displayedMinute < 0 || local.tm_min % 15 == 0) {
        panel.setFullWindow();
    } else {
        panel.setPartialWindow(0, 0, panel.width(), panel.height());
    }
    panel.firstPage();
    do {
        panel.fillScreen(GxEPD_WHITE);
        label(16, 27, "由比ヶ浜駅  EN13");
        label(167, 27, "江ノ電  今から60分の発車");
        if (now) {
            char timestamp[22];
            strftime(timestamp, sizeof(timestamp), "%m/%d  %H:%M JST", &local);
            label(645, 27, timestamp);
        } else {
            label(645, 27, "時刻未同期");
        }
        panel.drawFastHLine(16, 39, 760, GxEPD_BLACK);
        drawToday(now);
        drawWeather(now);
        drawTrains(nowMinute);
        panel.drawFastHLine(16, 248, 760, GxEPD_BLACK);
        label(16, 266, "Open-Meteo");
        label(trainsX, 266, railUpdates.showNotice(now)
                               ? "時刻表を更新しました" : "江ノ島電鉄  通常ダイヤ");
        if (WiFi.status() != WL_CONNECTED) {
            label(weatherHoursX, 266, "Wi-Fi 未接続");
        }
    } while (panel.nextPage());
    panel.powerOff();
}

void setup() {
    Serial.begin(115200);
    pinMode(epdPower, OUTPUT);
    digitalWrite(epdPower, HIGH);
    delay(50);
    SPI.begin(epdClock, -1, epdMosi, epdCs);
    panel.init(115200, true, 2, false);
    panel.setRotation(panelRotation);
    jp.begin(panel);
    jp.setFont(u8g2_font_unifont_t_japanese3);
    // Selecting a font resets U8g2 to opaque drawing.
    jp.setFontMode(1);

    railUpdates.begin();
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(wifiSsid, wifiPassword);
    configTzTime("JST-9", "time.google.com", "ntp.nict.jp", "pool.ntp.org");
}

void loop() {
    time_t now = time(nullptr);
    if (now < earliestValidClock) {
        now = 0;
    }
    if (now && WiFi.status() == WL_CONNECTED) {
        if (railUpdates.check(now)) {
            displayedMinute = -2;
        }
        now = time(nullptr);
        const int interval = lastForecastAttempt == lastForecastSuccess ? 15 * 60 : 60;
        if (!lastForecastAttempt || now - lastForecastAttempt >= interval) {
            lastForecastAttempt = now;
            if (fetchForecast()) {
                lastForecastSuccess = now;
            }
            now = time(nullptr);
        }
    }

    const time_t minute = now ? now / 60 : -1;
    if (minute != displayedMinute) {
        drawBoard(now);
        displayedMinute = minute;
    }
    delay(250);
}
