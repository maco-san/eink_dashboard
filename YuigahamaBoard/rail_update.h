#pragma once

#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFiClientSecure.h>
#include <memory>
#include <new>

#include "rail_ca.h"
#include "rail_schedule.h"
#include "timetable.h"

namespace rail {

class TimetableBody : public Stream {
public:
    static constexpr size_t capacity = 96 * 1024;
    std::unique_ptr<char[]> data{new (std::nothrow) char[capacity]};
    size_t length = 0;

    size_t write(uint8_t byte) override { return write(&byte, 1); }

    size_t write(const uint8_t* bytes, size_t count) override {
        if (count >= capacity - length) return 0;
        std::memcpy(data.get() + length, bytes, count);
        length += count;
        return count;
    }

    int available() override { return 0; }
    int read() override { return -1; }
    int peek() override { return -1; }
};

inline bool fetchOfficialSchedule(Schedule& result) {
    WiFiClientSecure tls;
    tls.setCACert(railCa);
    tls.setHandshakeTimeout(8);
    HTTPClient http;
    http.setConnectTimeout(5000);
    http.setTimeout(5000);
    http.setReuse(false);
    if (!http.begin(tls, "https://www.enoden.co.jp/train/station/yuigahama/time-table/") ||
        http.GET() != HTTP_CODE_OK) {
        return false;
    }
    TimetableBody body;
    if (!body.data || http.getSize() >= int(TimetableBody::capacity)) return false;
    const int transferred = http.writeToStream(&body);
    if (transferred <= 0 || size_t(transferred) != body.length) return false;
    body.data[body.length] = '\0';
    return TimetableHtml(body.data.get()).parse(result);
}

class ScheduleUpdates {
public:
    void begin() {
        ready = storage.begin("rail", false);
        if (ready && storage.getBytesLength("schedule1") == sizeof(state)) {
            Saved candidate{};
            if (storage.getBytes("schedule1", &candidate, sizeof(candidate)) == sizeof(candidate) &&
                validSchedule(candidate.schedule)) {
                state = candidate;
                return;
            }
        }
        state.schedule.count = sizeof(kamakuraTimes) / sizeof(*kamakuraTimes);
        std::copy_n(kamakuraTimes, state.schedule.count, state.schedule.minutes);
    }

    bool check(time_t now) {
        tm local{};
        localtime_r(&now, &local);
        const auto month = dueMonth(local);
        constexpr uint32_t retryInterval = 60 * 60 * 1000;
        if (!ready || !month || month <= state.checkedMonth ||
            (attemptedMonth == month && millis() - lastAttempt < retryInterval)) {
            return false;
        }
        attemptedMonth = month;
        lastAttempt = millis();

        Saved next{};
        if (!fetchOfficialSchedule(next.schedule)) {
            Serial.println("Rail timetable: download or validation failed");
            return false;
        }
        next.checkedMonth = month;
        const bool changed = next.schedule.count != state.schedule.count ||
            !std::equal(next.schedule.minutes, next.schedule.minutes + next.schedule.count,
                        state.schedule.minutes);
        next.noticeUntil = changed ? now + 10 * 60 : state.noticeUntil;
        // Save the month and times together before publishing the new schedule.
        if (storage.putBytes("schedule1", &next, sizeof(next)) != sizeof(next)) {
            Serial.println("Rail timetable: unable to save schedule");
            return false;
        }
        state = next;
        return changed;
    }

    const Schedule& schedule() const { return state.schedule; }
    bool showNotice(time_t now) const { return now > 0 && now < state.noticeUntil; }

private:
    struct Saved {
        Schedule schedule;
        uint32_t checkedMonth = 0;
        int64_t noticeUntil = 0;
    };
    Preferences storage;
    Saved state{};
    bool ready = false;
    uint32_t attemptedMonth = 0;
    uint32_t lastAttempt = 0;
};

}  // namespace rail
