#ifndef ROOMSYNC_HPP
#define ROOMSYNC_HPP

#include <cstddef>
#include <iosfwd>
#include <string>
#include <unordered_set>
#include <vector>

namespace roomsync {

constexpr int weekDays = 6;
constexpr int periodMinutes = 60;

struct Time {
    int day;
    int minute;
};

struct Interval {
    Time start;
    int endMinute;
};

struct Room {
    std::string id;
    std::string name;
    std::string type;
    int capacity;
    std::unordered_set<std::string> equipment;
};

struct Session {
    std::string id;
    std::string course;
    std::string faculty;
    std::string group;
    int enrollment;
    int duration;
    std::string roomType;
    std::unordered_set<std::string> equipment;
    bool spreadAcrossWeek = false;
};

struct FacultyWindow {
    std::string faculty;
    Interval interval;
};

struct RoomWindow {
    std::size_t room;
    Interval interval;
};

struct Dataset {
    std::vector<Room> rooms;
    std::vector<Session> sessions;
    std::vector<Time> starts;
    std::vector<FacultyWindow> facultyWindows;
    std::vector<RoomWindow> roomWindows;
    std::vector<RoomWindow> closures;
};

struct Assignment {
    std::size_t session;
    std::size_t room;
    Interval interval;
};

struct Unassigned {
    std::size_t session;
    std::string reason;
};

struct Schedule {
    std::vector<Assignment> assignments;
    std::vector<Unassigned> unassigned;
    bool searchLimited = false;
};

enum class Strategy { FirstFit, ColoringGreedy, ColoringBacktracking };

struct Conflict {
    std::size_t first;
    std::size_t second;
    std::string resource;
};

Dataset loadDataset(const std::string& directory);
Dataset loadWorkbookTables(std::istream& input);
Schedule scheduleGreedy(const Dataset& data);
Schedule plan(const Dataset& data, Strategy strategy);
bool intervalsOverlap(const Interval& first, const Interval& second);
std::vector<Conflict> auditConflicts(const Dataset& data, const Schedule& schedule);
RoomWindow parseClosure(const Dataset& data, const std::string& room, const std::string& day,
                        const std::string& start, const std::string& end);
std::string formatInterval(const Interval& interval);
const char* dayName(int day);
std::string formatTime(int minute);

} // namespace roomsync

#endif
