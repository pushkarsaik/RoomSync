#include "roomsync.hpp"

#include <algorithm>
#include <array>
#include <numeric>
#include <queue>
#include <tuple>
#include <unordered_map>

namespace roomsync {
namespace {

using ConflictGraph = std::vector<std::vector<std::size_t>>;
using FacultyCalendar = std::unordered_map<std::string, std::vector<Interval>>;

bool earlier(const Time& left, const Time& right) {
    return std::tie(left.day, left.minute) < std::tie(right.day, right.minute);
}

bool overlaps(const Interval& first, const Interval& second) {
    return first.start.day == second.start.day && first.start.minute < second.endMinute &&
           second.start.minute < first.endMinute;
}

ConflictGraph buildConflicts(const std::vector<Session>& sessions) {
    ConflictGraph graph(sessions.size());
    for (std::size_t first = 0; first < sessions.size(); ++first) {
        for (std::size_t second = first + 1; second < sessions.size(); ++second) {
            if (sessions[first].faculty == sessions[second].faculty ||
                sessions[first].group == sessions[second].group) {
                graph[first].push_back(second);
                graph[second].push_back(first);
            }
        }
    }
    return graph;
}

void mergeAvailability(std::vector<Interval>& intervals) {
    std::sort(intervals.begin(), intervals.end(), [](const auto& left, const auto& right) {
        return earlier(left.start, right.start);
    });
    std::vector<Interval> merged;
    for (const auto& interval : intervals) {
        if (!merged.empty() && merged.back().start.day == interval.start.day &&
            merged.back().endMinute >= interval.start.minute) {
            merged.back().endMinute = std::max(merged.back().endMinute, interval.endMinute);
        } else {
            merged.push_back(interval);
        }
    }
    intervals.swap(merged);
}

bool fitsRoom(const Room& room, const Session& session) {
    return room.type == session.roomType && room.capacity >= session.enrollment &&
           std::all_of(session.equipment.begin(), session.equipment.end(), [&](const auto& item) {
               return room.equipment.count(item) != 0;
           });
}

bool contains(const std::vector<Interval>& windows, const Interval& session) {
    return std::any_of(windows.begin(), windows.end(), [&](const Interval& window) {
        return window.start.day == session.start.day && window.start.minute <= session.start.minute &&
               window.endMinute >= session.endMinute;
    });
}

} // namespace

Schedule scheduleGreedy(const Dataset& data) {
    const auto conflicts = buildConflicts(data.sessions);
    FacultyCalendar facultyCalendar;
    for (const auto& window : data.facultyWindows) {
        facultyCalendar[window.faculty].push_back(window.interval);
    }
    for (auto& entry : facultyCalendar) {
        mergeAvailability(entry.second);
    }
    std::vector<std::vector<Interval>> roomCalendar(data.rooms.size());
    for (const auto& window : data.roomWindows) {
        roomCalendar[window.room].push_back(window.interval);
    }
    for (auto& windows : roomCalendar) {
        mergeAvailability(windows);
    }
    const auto roomIsOpen = [&](std::size_t room, const Interval& interval) {
        const auto& windows = roomCalendar[room];
        return windows.empty() || contains(windows, interval);
    };
    auto starts = data.starts;
    std::sort(starts.begin(), starts.end(), earlier);

    std::vector<std::size_t> roomOrder(data.rooms.size());
    std::iota(roomOrder.begin(), roomOrder.end(), 0);
    std::sort(roomOrder.begin(), roomOrder.end(), [&](std::size_t left, std::size_t right) {
        const auto& first = data.rooms[left];
        const auto& second = data.rooms[right];
        return std::tie(first.capacity, first.id) < std::tie(second.capacity, second.id);
    });

    struct Options {
        std::vector<std::size_t> rooms;
        std::vector<Interval> intervals;
        std::size_t count = 0;
    };
    std::vector<Options> options(data.sessions.size());
    auto lowerPriority = [&](std::size_t left, std::size_t right) {
        return std::tie(options[left].count, data.sessions[left].id) >
               std::tie(options[right].count, data.sessions[right].id);
    };
    std::priority_queue<std::size_t, std::vector<std::size_t>, decltype(lowerPriority)> pending(
        lowerPriority);

    Schedule result;
    for (std::size_t index = 0; index < data.sessions.size(); ++index) {
        const auto& session = data.sessions[index];
        auto& choices = options[index];
        for (const auto room : roomOrder) {
            if (fitsRoom(data.rooms[room], session)) {
                choices.rooms.push_back(room);
            }
        }
        if (choices.rooms.empty()) {
            result.unassigned.push_back({index, "No room meets the type, capacity, and equipment requirements"});
            continue;
        }

        const auto faculty = facultyCalendar.find(session.faculty);
        if (faculty != facultyCalendar.end()) {
            for (const auto start : starts) {
                const Interval interval{start, start.minute + session.duration};
                if (contains(faculty->second, interval)) {
                    choices.intervals.push_back(interval);
                    choices.count += std::count_if(choices.rooms.begin(), choices.rooms.end(),
                                                   [&](std::size_t room) { return roomIsOpen(room, interval); });
                }
            }
        }
        if (choices.intervals.empty()) {
            result.unassigned.push_back({index, "No start slot fits the faculty availability and session duration"});
            continue;
        }
        if (choices.count == 0) {
            result.unassigned.push_back({index, "No eligible room is available during the faculty time windows"});
            continue;
        }
        pending.push(index);
    }

    std::vector<std::vector<Interval>> roomBookings(data.rooms.size());
    // A value equal to the session count represents a session without an assignment.
    std::vector<std::size_t> assignmentIndex(data.sessions.size(), data.sessions.size());
    while (!pending.empty()) {
        const auto session = pending.top();
        pending.pop();
        const auto& choices = options[session];
        const auto& meeting = data.sessions[session];
        auto intervals = choices.intervals;
        if (meeting.spreadAcrossWeek) {
            std::array<bool, 5> usedDays{};
            for (const auto neighbor : conflicts[session]) {
                const auto& other = data.sessions[neighbor];
                const auto assigned = assignmentIndex[neighbor];
                if (assigned != data.sessions.size() && meeting.group == other.group &&
                    meeting.course == other.course && meeting.roomType == other.roomType) {
                    usedDays[result.assignments[assigned].interval.start.day] = true;
                }
            }
            std::stable_partition(intervals.begin(), intervals.end(), [&](const Interval& interval) {
                return !usedDays[interval.start.day];
            });
        }
        for (const auto& interval : intervals) {
            const auto& neighbors = conflicts[session];
            const bool sharedResourceBooked = std::any_of(neighbors.begin(), neighbors.end(),
                                                           [&](std::size_t neighbor) {
                const auto assigned = assignmentIndex[neighbor];
                return assigned != data.sessions.size() &&
                       overlaps(result.assignments[assigned].interval, interval);
            });
            if (sharedResourceBooked) {
                continue;
            }

            const auto freeRoom = std::find_if(choices.rooms.begin(), choices.rooms.end(),
                                                [&](std::size_t room) {
                const auto& bookings = roomBookings[room];
                return roomIsOpen(room, interval) &&
                       std::none_of(bookings.begin(), bookings.end(), [&](const Interval& booking) {
                    return overlaps(booking, interval);
                });
            });
            if (freeRoom != choices.rooms.end()) {
                assignmentIndex[session] = result.assignments.size();
                result.assignments.push_back({session, *freeRoom, interval});
                roomBookings[*freeRoom].push_back(interval);
                break;
            }
        }
        if (assignmentIndex[session] == data.sessions.size()) {
            result.unassigned.push_back({session, "All eligible assignments conflict with existing bookings"});
        }
    }

    std::sort(result.assignments.begin(), result.assignments.end(), [&](const auto& left, const auto& right) {
        return std::tie(left.interval.start.day, left.interval.start.minute, data.rooms[left.room].id) <
               std::tie(right.interval.start.day, right.interval.start.minute, data.rooms[right.room].id);
    });
    std::sort(result.unassigned.begin(), result.unassigned.end(), [&](const auto& left, const auto& right) {
        return data.sessions[left.session].id < data.sessions[right.session].id;
    });
    return result;
}

} // namespace roomsync
