#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ctime>

namespace rail {

constexpr size_t maxDepartures = 180;
constexpr size_t maxVisibleDepartures = 8;

struct Schedule {
    uint16_t count = 0;
    uint16_t minutes[maxDepartures] = {};
};

inline bool validSchedule(const Schedule& schedule) {
    if (!schedule.count || schedule.count > maxDepartures) {
        return false;
    }
    for (size_t i = 0; i < schedule.count; ++i) {
        const int minute = schedule.minutes[i];
        if (minute >= 1440 || (i && minute <= schedule.minutes[i - 1])) {
            return false;
        }
        const size_t later = i + maxVisibleDepartures;
        const int laterMinute = schedule.minutes[later % schedule.count] +
                                (later / schedule.count) * 1440;
        if (laterMinute - minute < 60) {
            return false;
        }
    }
    return true;
}

class TimetableHtml {
public:
    explicit TimetableHtml(const char* html) : next(html) {}

    bool parse(Schedule& result) {
        Schedule candidate;
        if (!seek("<div class=\"time-schedule\">") ||
            !seek("<div class=\"time-schedule-th time-schedule-th-downtrain\">鎌倉行き</div>") ||
            !seek(rowTag)) {
            return false;
        }

        // The current official table lists the service day from 05:00
        // through 00:59. Refuse a partial table or an unfamiliar layout.
        for (int row = 0; row < 20; ++row) {
            const int hour = (row + 5) % 24;
            if ((row && !take(rowTag)) ||
                !take("<div class=\"time-schedule-td time-schedule-td-hour\">") ||
                number() != hour || !take("</div>") ||
                !readColumn(hour, nullptr) || !readColumn(hour, &candidate) ||
                !take("</div>")) {
                return false;
            }
        }
        if (!take("</div>") || !take("</div>") ||
            !take("<div class=\"content-box time-schedule-caption\">")) {
            return false;
        }
        std::sort(candidate.minutes, candidate.minutes + candidate.count);
        if (!validSchedule(candidate)) {
            return false;
        }
        result = candidate;
        return true;
    }

private:
    static constexpr const char* rowTag = "<div class=\"time-schedule-row\">";
    const char* next;

    bool seek(const char* marker) {
        const char* found = std::strstr(next, marker);
        if (!found) return false;
        next = found + std::strlen(marker);
        return true;
    }

    bool take(const char* marker) {
        while (std::isspace(static_cast<unsigned char>(*next))) ++next;
        const size_t length = std::strlen(marker);
        if (std::strncmp(next, marker, length) != 0) return false;
        next += length;
        return true;
    }

    int number() {
        int value = 0;
        for (int digits = 0; digits < 2; ++digits) {
            if (*next < '0' || *next > '9') return digits ? value : -1;
            value = 10 * value + (*next++ - '0');
        }
        return value;
    }

    bool readColumn(int hour, Schedule* schedule) {
        if (!take("<div class=\"time-schedule-td\">")) return false;
        int previous = -1;
        while (take("<div class=\"time-schedule-minute\">")) {
            if (take("<p class=\"num cap\">")) {
                // Kamakura-bound trains must have no alternate destination.
                if (schedule || !(take("江</p>") || take("極</p>") || take("稲</p>"))) {
                    return false;
                }
            }
            if (!take("<p class=\"num\">")) return false;
            const int minute = number();
            if (minute <= previous || minute >= 60 ||
                !take("</p>") || !take("</div>")) {
                return false;
            }
            previous = minute;
            if (schedule) {
                if (schedule->count == maxDepartures) return false;
                schedule->minutes[schedule->count++] = hour * 60 + minute;
            }
        }
        return take("</div>");
    }
};

inline uint32_t dueMonth(const std::tm& local) {
    if (local.tm_mday == 1 && local.tm_hour < 5) return 0;
    return (local.tm_year + 1900) * 100 + local.tm_mon + 1;
}

}  // namespace rail
