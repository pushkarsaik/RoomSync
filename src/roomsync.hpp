#ifndef ROOMSYNC_HPP
#define ROOMSYNC_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <string>
#include <unordered_set>
#include <utility>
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

struct TraceEvent {
    std::string kind;
    std::size_t depth;
    std::size_t session;
    std::size_t slot;
    std::size_t room;
};

struct Trace {
    std::vector<Time> slots;
    std::vector<std::pair<std::size_t, std::size_t>> edges;
    std::vector<TraceEvent> events;
    bool truncated = false;
};

struct Conflict {
    std::size_t first;
    std::size_t second;
    std::string resource;
};

struct Change {
    Assignment before;
    Assignment after;
    bool placed;
    bool affected;
};

struct Repair {
    Schedule schedule;
    std::vector<Change> changes;
    std::size_t collateral = 0;
};

struct Disruption {
    std::size_t moved = 0;
    std::size_t lost = 0;
    std::size_t added = 0;
};

struct RoomUsage {
    int occupied = 0;
    int available = 0;
};

using HourlyUsage = std::array<RoomUsage, 24>;

struct Measurement {
    Strategy strategy;
    double milliseconds;
    std::size_t placed;
    std::size_t requested;
    double utilization;
    std::size_t conflicts;
    bool limited;
};

Dataset loadDataset(const std::string& directory);
Dataset loadWorkbookTables(std::istream& input);
Dataset loadPortableTables(std::istream& input);
Schedule scheduleGreedy(const Dataset& data);
Schedule plan(const Dataset& data, Strategy strategy, Trace* trace = nullptr);
bool intervalsOverlap(const Interval& first, const Interval& second);
std::vector<Conflict> auditConflicts(const Dataset& data, const Schedule& schedule);
RoomWindow parseClosure(const Dataset& data, const std::string& room, const std::string& day,
                        const std::string& start, const std::string& end);
Time parseStart(const std::string& day, const std::string& start);
Assignment validateMove(const Dataset& data, const Schedule& schedule, const std::string& id,
                        const std::string& room, Time start);
void updateRoom(Dataset& data, const std::string& fields);
Repair repairSchedule(const Dataset& data, const Schedule& before, RoomWindow closure);
Disruption disruption(const Schedule& before, const Schedule& after, std::size_t sessions);
std::vector<RoomUsage> roomUsage(const Dataset& data, const Schedule& schedule);
std::vector<HourlyUsage> hourlyUsage(const Dataset& data, const Schedule& schedule);
std::vector<Measurement> compareStrategies(const Dataset& data, int iterations = 1);
const char* strategyName(Strategy strategy);
Dataset makeDataset(const std::string& profile);
Dataset generateDataset(const std::string& difficulty, std::uint32_t seed);
void saveDataset(const Dataset& data, const std::string& directory);
std::string formatInterval(const Interval& interval);
const char* dayName(int day);
std::string formatTime(int minute);

} // namespace roomsync

#endif
