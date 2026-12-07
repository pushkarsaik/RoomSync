#include "roomsync.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <numeric>
#include <random>
#include <stdexcept>

namespace roomsync {

// Count offered and occupied room minutes using bounded weekly bitmaps.
// O(R * week_minutes + N * maximum_duration), with three reusable weekly grids.
std::vector<HourlyUsage> hourlyUsage(const Dataset& data, const Schedule& schedule) {
    constexpr int dayMinutes = 1440;
    using Week = std::array<bool, weekDays * dayMinutes>;
    Week offered{};
    const auto mark = [](Week& week, const Interval& time, bool value) {
        const int day = time.start.day * dayMinutes;
        std::fill(week.begin() + day + time.start.minute, week.begin() + day + time.endMinute, value);
    };
    for (const auto start : data.starts) mark(offered, {start, std::min(dayMinutes, start.minute + periodMinutes)}, true);
    std::vector<std::vector<Interval>> available(data.rooms.size()), closures(data.rooms.size()), booked(data.rooms.size());
    for (const auto& window : data.roomWindows) available.at(window.room).push_back(window.interval);
    for (const auto& closure : data.closures) closures.at(closure.room).push_back(closure.interval);
    for (const auto& entry : schedule.assignments) booked.at(entry.room).push_back(entry.interval);
    std::vector<HourlyUsage> result(data.rooms.size());
    Week open{}, occupied{};
    for (std::size_t room = 0; room < result.size(); ++room) {
        open.fill(available[room].empty());
        occupied.fill(false);
        for (const auto& interval : available[room]) mark(open, interval, true);
        for (const auto& interval : closures[room]) mark(open, interval, false);
        for (const auto& interval : booked[room]) mark(occupied, interval, true);
        for (std::size_t minute = 0; minute < offered.size(); ++minute) {
            if (!offered[minute] || !open[minute]) continue;
            auto& usage = result[room][minute % dayMinutes / 60];
            ++usage.available;
            usage.occupied += occupied[minute];
        }
    }
    return result;
}

std::vector<RoomUsage> roomUsage(const Dataset& data, const Schedule& schedule) {
    const auto hours = hourlyUsage(data, schedule);
    std::vector<RoomUsage> result(hours.size());
    for (std::size_t room = 0; room < hours.size(); ++room) {
        for (const auto hour : hours[room]) {
            result[room].occupied += hour.occupied;
            result[room].available += hour.available;
        }
    }
    return result;
}

const char* strategyName(Strategy strategy) {
    switch (strategy) {
        case Strategy::FirstFit: return "First-fit";
        case Strategy::ColoringGreedy: return "DSATUR + heap greedy";
        case Strategy::ColoringBacktracking: return "DSATUR + MRV backtracking";
    }
    throw std::runtime_error("Unknown strategy");
}

namespace {
double monotonicMilliseconds() {
#ifdef _WIN32
    // Older MinGW's steady_clock has millisecond resolution. QPC can time
    // the sub-millisecond fixtures without rounding whole runs to zero.
    static const double countsPerMillisecond = [] {
        LARGE_INTEGER counts{};
        QueryPerformanceFrequency(&counts);
        return counts.QuadPart / 1000.0;
    }();
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return now.QuadPart / countsPerMillisecond;
#else
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}
} // namespace

std::vector<Measurement> compareStrategies(const Dataset& data, int iterations) {
    if (iterations < 1) throw std::runtime_error("At least one benchmark iteration is required");
    std::vector<Measurement> result;
    for (auto strategy : {Strategy::FirstFit, Strategy::ColoringGreedy, Strategy::ColoringBacktracking}) {
        double elapsed = 0;
        Schedule schedule;
        for (int i = 0; i < iterations; ++i) {
            const auto start = monotonicMilliseconds();
            schedule = plan(data, strategy);
            elapsed += monotonicMilliseconds() - start;
        }
        int occupied = 0, available = 0;
        for (const auto usage : roomUsage(data, schedule)) {
            occupied += usage.occupied;
            available += usage.available;
        }
        result.push_back({strategy, elapsed / iterations, schedule.assignments.size(), data.sessions.size(),
                          available ? 100.0 * occupied / available : 0.0,
                          auditConflicts(data, schedule).size(), schedule.searchLimited});
    }
    return result;
}

// Deterministic synthetic profiles grow the number of groups and meetings.
// O(N + R + F * weekdays). The stress fixture has a one-color faculty clique.
Dataset generateDataset(const std::string& difficulty, std::uint32_t seed) {
    if (difficulty != "easy" && difficulty != "medium" && difficulty != "hard") {
        throw std::runtime_error("Choose Easy, Medium or Hard");
    }
    auto data = makeDataset(difficulty == "easy" ? "small" : "medium");
    const bool hard = difficulty == "hard";
    if (hard) {
        data.rooms = {data.rooms.front(), data.rooms.back()};
        data.starts.resize(4);
    }
    std::mt19937 random(seed);
    for (auto& session : data.sessions) {
        session.enrollment = 28 + static_cast<int>(random() % 31);
        session.faculty = "F" + std::to_string(1 + random() % (hard ? 4 : 9));
    }
    return data;
}

Dataset makeDataset(const std::string& profile) {
    Dataset data;
    if (profile == "scarce") {
        data.rooms = {{"R1", "Multi-equipment Room", "classroom", 40, {"projector", "whiteboard", "audio"}},
                      {"R2", "Projection Room", "classroom", 41, {"projector"}},
                      {"R3", "Whiteboard Room", "classroom", 42, {"whiteboard"}},
                      {"R4", "Audio Room", "classroom", 43, {"audio"}}};
        data.starts = {{0, 540}};
        const std::array<const char*, 4> needs{{"projector", "whiteboard", "whiteboard", "audio"}};
        for (int i = 0; i < 4; ++i) {
            const auto suffix = std::to_string(i + 1);
            data.facultyWindows.push_back({"F" + suffix, {{0, 540}, 600}});
            data.sessions.push_back({"S" + suffix, "Course " + suffix, "F" + suffix, "G" + suffix,
                                     30, 60, "classroom", {needs[i]}});
        }
        return data;
    }
    if (profile == "stress") {
        data.rooms = {{"L101", "Computing Lab", "lab", 70, {"computers"}}};
        data.starts = {{0, 540}, {0, 600}};
        data.facultyWindows = {{"F01", {{0, 540}, 660}}};
        for (int i = 0; i < 5; ++i) {
            const auto suffix = std::to_string(i + 1);
            data.sessions.push_back({"S" + suffix, "Programming Lab", "F01", "G" + suffix, 30, 120, "lab", {"computers"}});
        }
        return data;
    }
    const bool rvce = profile == "rvce";
    const int count = profile == "small" ? 10 : profile == "medium" ? 50 : profile == "large" ? 200 : rvce ? 36 : 0;
    if (count == 0) throw std::runtime_error("Use dataset small, medium, large, rvce, scarce or stress");
    const int roomCount = count >= 100 ? 12 : 6;
    for (int i = 0; i < roomCount; ++i) {
        const bool lab = i >= roomCount / 2;
        const auto suffix = std::to_string(101 + i);
        data.rooms.push_back({(lab ? "L" : "C") + suffix, (lab ? "CSE Lab " : "CSE Classroom ") + suffix,
                              lab ? "lab" : "classroom", lab ? 66 : 72 + i * 4,
                              lab ? std::unordered_set<std::string>{"computers"} : std::unordered_set<std::string>{"projector"}});
    }
    for (int day = 0; day < weekDays; ++day) {
        for (int start : {540, 600, 660, 720, 840, 900, 960}) data.starts.push_back({day, start});
    }
    const int instructors = count >= 100 ? 24 : 9;
    for (int i = 0; i < instructors; ++i) {
        for (int day = 0; day < weekDays; ++day) {
            const auto id = "F" + std::to_string(i + 1);
            if (rvce && (i + day) % 6 == 0) continue;
            data.facultyWindows.push_back({id, {{day, 540}, 780}});
            data.facultyWindows.push_back({id, {{day, 840}, 1020}});
        }
    }
    const std::array<const char*, 6> subjects{{"Data Structures", "Discrete Mathematics", "Digital Design",
                                               "Computer Organization", "Object-Oriented Programming", "Probability"}};
    for (int i = 0; i < count; ++i) {
        const int sections = rvce ? 3 : std::max(2, count / 9);
        const int group = i % sections;
        const int meeting = i / sections;
        const bool lab = meeting % 4 == 3;
        const int course = (meeting / 2 + group / 3) % static_cast<int>(subjects.size());
        const auto section = rvce ? std::string("3") + static_cast<char>('A' + group) : "G" + std::to_string(group + 1);
        data.sessions.push_back({"S" + std::to_string(i + 1), subjects[course],
                                 "F" + std::to_string(1 + (course * 3 + group % 3) % instructors),
                                 section, 44 + group % 18, lab ? 120 : 60, lab ? "lab" : "classroom",
                                 {lab ? "computers" : "projector"}, true});
    }
    return data;
}

void saveDataset(const Dataset& data, const std::string& directory) {
    const auto open = [&](const char* name) {
        std::ofstream file(directory + '/' + name);
        if (!file) throw std::runtime_error("Cannot write dataset to '" + directory + "'");
        file.exceptions(std::ios::badbit | std::ios::failbit);
        return file;
    };
    const auto equipment = [](const std::unordered_set<std::string>& items) {
        std::vector<std::string> ordered(items.begin(), items.end());
        std::sort(ordered.begin(), ordered.end());
        std::string text;
        for (const auto& item : ordered) text += (text.empty() ? "" : "|") + item;
        return text;
    };
    auto rooms = open("rooms.csv");
    rooms << "id,name,type,capacity,equipment\n";
    for (const auto& entry : data.rooms) rooms << entry.id << ',' << entry.name << ',' << entry.type << ',' << entry.capacity << ',' << equipment(entry.equipment) << '\n';
    auto sessions = open("sessions.csv");
    sessions << "id,course,faculty,group,enrollment,duration_minutes,room_type,equipment\n";
    for (const auto& entry : data.sessions) sessions << entry.id << ',' << entry.course << ',' << entry.faculty << ',' << entry.group << ',' << entry.enrollment << ',' << entry.duration << ',' << entry.roomType << ',' << equipment(entry.equipment) << '\n';
    auto slots = open("slots.csv");
    slots << "day,start\n";
    for (const auto entry : data.starts) slots << dayName(entry.day) << ',' << formatTime(entry.minute) << '\n';
    auto faculty = open("faculty.csv");
    faculty << "faculty,day,start,end\n";
    for (const auto& entry : data.facultyWindows) faculty << entry.faculty << ',' << dayName(entry.interval.start.day) << ',' << formatTime(entry.interval.start.minute) << ',' << formatTime(entry.interval.endMinute) << '\n';
}

} // namespace roomsync
