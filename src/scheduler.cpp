#include "roomsync.hpp"
#include "structures.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <unordered_map>

namespace roomsync {

// Half-open intervals allow consecutive bookings. Comparing two intervals is O(1).
bool intervalsOverlap(const Interval& first, const Interval& second) {
    return first.start.day == second.start.day && first.start.minute < second.endMinute &&
           second.start.minute < first.endMinute;
}

namespace {

using ConflictGraph = std::vector<std::vector<std::size_t>>;
using FacultyCalendar = std::unordered_map<std::string, std::vector<Interval>>;

bool earlier(const Time& left, const Time& right) {
    return std::tie(left.day, left.minute) < std::tie(right.day, right.minute);
}

ConflictGraph buildConflicts(const std::vector<Session>& sessions) {
    // Pairwise graph construction is O(N²) time and O(N + E) storage.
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
    auto higherPriority = [&](std::size_t left, std::size_t right) {
        return std::tie(options[left].count, data.sessions[left].id) <
               std::tie(options[right].count, data.sessions[right].id);
    };
    BinaryHeap<std::size_t, decltype(higherPriority)> pending(higherPriority);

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
        const auto session = pending.pop();
        const auto& choices = options[session];
        const auto& meeting = data.sessions[session];
        auto intervals = choices.intervals;
        if (meeting.spreadAcrossWeek) {
            std::array<bool, weekDays> usedDays{};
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
                       intervalsOverlap(result.assignments[assigned].interval, interval);
            });
            if (sharedResourceBooked) {
                continue;
            }

            const auto freeRoom = std::find_if(choices.rooms.begin(), choices.rooms.end(),
                                                [&](std::size_t room) {
                const auto& bookings = roomBookings[room];
                return roomIsOpen(room, interval) &&
                       std::none_of(bookings.begin(), bookings.end(), [&](const Interval& booking) {
                    return intervalsOverlap(booking, interval);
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

namespace {

using Index = std::size_t;
constexpr Index none = static_cast<Index>(-1);

void record(Trace* trace, const char* kind, Index depth, Index session = none, Index slot = none, Index room = none) {
    if (!trace) return;
    if (trace->events.size() == 20000) {
        trace->truncated = true;
        return;
    }
    trace->events.push_back({kind, depth, session, slot, room});
}

struct Choice {
    Index slot;
    std::vector<Index> rooms;
};

struct Placement {
    Index slot = none;
    Index room = none;
};

// Precompute static domains, O(N(TW + TR + RE)) plus availability-window scans.
// Domains retain only starts that can fit the entire meeting and a suitable room.
struct Domains {
    const Dataset& data;
    std::vector<Time> starts;
    std::vector<std::vector<Choice>> choices;
    std::vector<std::string> rejected;
    ConflictGraph graph;
    ChainedTable<std::vector<Index>> courses;

    explicit Domains(const Dataset& input)
        : data(input), starts(data.starts), choices(data.sessions.size()),
          rejected(data.sessions.size()), graph(buildConflicts(data.sessions)) {
        std::sort(starts.begin(), starts.end(), earlier);
        ChainedTable<std::vector<Interval>> faculty;
        std::vector<std::string> facultyIds;
        for (const auto& window : data.facultyWindows) {
            if (!faculty.find(window.faculty)) facultyIds.push_back(window.faculty);
            faculty[window.faculty].push_back(window.interval);
        }
        for (const auto& id : facultyIds) mergeAvailability(faculty[id]);
        std::vector<std::vector<Interval>> rooms(data.rooms.size()), closures(data.rooms.size());
        for (const auto& window : data.roomWindows) rooms.at(window.room).push_back(window.interval);
        for (const auto& closure : data.closures) closures.at(closure.room).push_back(closure.interval);
        for (auto& windows : rooms) mergeAvailability(windows);
        std::vector<Interval> periods;
        for (const auto start : starts) periods.push_back({start, std::min(1440, start.minute + periodMinutes)});
        mergeAvailability(periods);
        std::vector<Index> sortedRooms(data.rooms.size());
        std::iota(sortedRooms.begin(), sortedRooms.end(), 0);
        std::stable_sort(sortedRooms.begin(), sortedRooms.end(), [&](Index a, Index b) {
            return data.rooms[a].capacity < data.rooms[b].capacity;
        });
        Index pairs = 0;
        for (Index i = 0; i < data.sessions.size(); ++i) {
            const auto& session = data.sessions[i];
            courses[session.course].push_back(i);
            std::vector<Index> compatible;
            bool typeExists = false;
            int maxCapacity = 0;
            for (Index room : sortedRooms) {
                const auto& candidate = data.rooms[room];
                if (candidate.type != session.roomType) continue;
                typeExists = true;
                maxCapacity = std::max(maxCapacity, candidate.capacity);
                if (fitsRoom(candidate, session)) compatible.push_back(room);
            }
            if (compatible.empty()) {
                rejected[i] = !typeExists ? "No " + session.roomType + " room exists" :
                    session.enrollment > maxCapacity ? "Enrollment exceeds the largest " + session.roomType + " capacity" :
                    "No room of the required type and capacity has all required equipment";
                continue;
            }
            const auto* windows = faculty.find(session.faculty);
            bool timeExists = false;
            for (Index slot = 0; windows && slot < starts.size(); ++slot) {
                const auto interval = at(i, slot);
                if (!contains(periods, interval) || !contains(*windows, interval)) continue;
                timeExists = true;
                Choice choice{slot, {}};
                for (Index room : compatible) {
                    if (!rooms[room].empty() && !contains(rooms[room], interval)) continue;
                    if (std::any_of(closures[room].begin(), closures[room].end(), [&](const Interval& closure) {
                        return intervalsOverlap(closure, interval);
                    })) continue;
                    if (++pairs > 3000000) throw std::runtime_error("Too many feasible room and period combinations");
                    choice.rooms.push_back(room);
                }
                if (!choice.rooms.empty()) choices[i].push_back(std::move(choice));
            }
            if (choices[i].empty()) rejected[i] = timeExists ? "No suitable room is open for an eligible period" :
                "No continuous period fits the session duration and faculty availability";
        }
    }

    Interval at(Index session, Index slot) const {
        const auto start = starts[slot];
        return {start, start.minute + data.sessions[session].duration};
    }

    std::vector<Index> order(Index session, const std::vector<Index>& colors) const {
        std::array<bool, weekDays> used{};
        const auto& meeting = data.sessions[session];
        if (meeting.spreadAcrossWeek) {
            for (Index other : *courses.find(meeting.course)) {
                const auto& peer = data.sessions[other];
                if (colors[other] != none && peer.group == meeting.group && peer.roomType == meeting.roomType) {
                    used[starts[colors[other]].day] = true;
                }
            }
        }
        std::vector<Index> order;
        for (bool alreadyUsed : {false, true}) {
            for (Index i = 0; i < choices[session].size(); ++i) {
                if (used[starts[choices[session][i].slot].day] == alreadyUsed) order.push_back(i);
            }
        }
        return order;
    }
};

// Hash-indexed calendars look only at bookings for the requested room, faculty
// and group. Lookup is expected O(1), interval checks are O(resource bookings).
class Bookings {
    const Domains& domains_;
    ChainedTable<std::vector<Index>> room_, faculty_, group_;

public:
    std::vector<Placement> entries;

    explicit Bookings(const Domains& domains) : domains_(domains), entries(domains.data.sessions.size()) {}

    std::vector<Index> blockers(Index session, Placement choice) const {
        const auto& meeting = domains_.data.sessions[session];
        const auto interval = domains_.at(session, choice.slot);
        std::vector<Index> result;
        std::unordered_set<Index> seen;
        for (const auto* calendar : {room_.find(domains_.data.rooms[choice.room].id),
                                    faculty_.find(meeting.faculty), group_.find(meeting.group)}) {
            if (!calendar) continue;
            for (Index booked : *calendar) {
                if (intervalsOverlap(interval, domains_.at(booked, entries[booked].slot)) &&
                    seen.insert(booked).second) result.push_back(booked);
            }
        }
        return result;
    }

    void add(Index session, Placement choice) {
        const auto& meeting = domains_.data.sessions[session];
        entries[session] = choice;
        room_[domains_.data.rooms[choice.room].id].push_back(session);
        faculty_[meeting.faculty].push_back(session);
        group_[meeting.group].push_back(session);
    }

    void remove(Index session) {
        const auto& meeting = domains_.data.sessions[session];
        for (auto* calendar : {&room_[domains_.data.rooms[entries[session].room].id],
                               &faculty_[meeting.faculty], &group_[meeting.group]}) {
            const auto found = std::find(calendar->begin(), calendar->end(), session);
            *found = calendar->back();
            calendar->pop_back();
        }
        entries[session] = {};
    }
};

// DSATUR colors the most saturated vertex next, breaking ties by degree and
// domain size. Distinct neighbor colors are updated in O(E) expected total.
// Vertex selection costs O(N²); checking candidate intervals costs O(TE).
std::vector<Index> color(const Domains& domains, Trace* trace) {
    const auto n = domains.choices.size();
    std::vector<Index> colors(n, none), pressure(domains.starts.size());
    std::vector<bool> visited(n, false);
    std::vector<std::unordered_set<Index>> saturation(n);
    for (;;) {
        Index next = none;
        for (Index i = 0; i < n; ++i) {
            if (visited[i] || domains.choices[i].empty()) continue;
            const auto rank = [&](Index vertex) {
                return std::make_tuple(saturation[vertex].size(), domains.graph[vertex].size(),
                                       domains.starts.size() - domains.choices[vertex].size());
            };
            if (next == none || rank(i) > rank(next)) next = i;
        }
        if (next == none) break;
        visited[next] = true;
        Index best = none;
        double bestPressure = 1.0;
        for (Index index : domains.order(next, colors)) {
            const auto& choice = domains.choices[next][index];
            const auto interval = domains.at(next, choice.slot);
            const auto& neighbors = domains.graph[next];
            if (std::any_of(neighbors.begin(), neighbors.end(), [&](Index other) {
                return colors[other] != none && intervalsOverlap(interval, domains.at(other, colors[other]));
            })) {
                record(trace, "conflict", 0, next, choice.slot);
                continue;
            }
            const auto ratio = static_cast<double>(pressure[choice.slot]) / choice.rooms.size();
            if (best == none || (bestPressure >= 1.0 && ratio < bestPressure)) {
                best = choice.slot;
                bestPressure = ratio;
            }
            if (bestPressure == 0.0) break;
        }
        if (best != none) {
            record(trace, "color", 0, next, best);
            colors[next] = best;
            ++pressure[best];
            for (Index neighbor : domains.graph[next]) saturation[neighbor].insert(best);
        }
    }
    return colors;
}

const Choice* fixedChoice(const std::vector<Choice>& choices, Index slot) {
    const auto found = std::lower_bound(choices.begin(), choices.end(), slot,
                                       [](const Choice& choice, Index key) { return choice.slot < key; });
    return (found == choices.end() || found->slot != slot) ? nullptr : &*found;
}

// First-fit scans static pairs once, with one indexed booking check per pair.
std::vector<Placement> firstFit(const Domains& domains, const std::vector<Index>* colors, bool heapOrder = false) {
    Bookings bookings(domains);
    auto place = [&](Index session, const Choice& choice) {
        const auto found = std::find_if(choice.rooms.begin(), choice.rooms.end(), [&](Index room) {
            return bookings.blockers(session, {choice.slot, room}).empty();
        });
        if (found == choice.rooms.end()) return false;
        bookings.add(session, {choice.slot, *found});
        return true;
    };
    if (heapOrder) {
        using Rank = std::pair<Index, Index>;
        const auto higher = [](const Rank& a, const Rank& b) { return a < b; };
        BinaryHeap<Rank, decltype(higher)> heap(higher);
        for (Index i = 0; i < domains.choices.size(); ++i) {
            if (const auto* choice = fixedChoice(domains.choices[i], (*colors)[i])) heap.push({choice->rooms.size(), i});
        }
        while (!heap.empty()) {
            const auto session = heap.pop().second;
            place(session, *fixedChoice(domains.choices[session], (*colors)[session]));
        }
    } else {
        for (Index i = 0; i < domains.choices.size(); ++i) {
            if (colors) {
                if (const auto* choice = fixedChoice(domains.choices[i], (*colors)[i])) place(i, *choice);
                continue;
            }
            for (const auto& choice : domains.choices[i]) if (place(i, choice)) break;
        }
    }
    return bookings.entries;
}

// Fix the coloring and use MRV to choose the next meeting. Every node recomputes
// live room domains and ranks them with a binary heap in O(N log N + NRB),
// where B is calendar scan cost. Search is exponential, bounded by a node budget.
class RoomSearch {
    Bookings bookings_;
    std::vector<const Choice*> pending_;
    Index nodes_ = 0;
    static constexpr Index budget = 6000;
    Index bestCount_ = 0;
    Trace* trace_;

    void visit(Index placed, Index remaining, Index depth) {
        if (placed + remaining <= bestCount_) {
            record(trace_, "prune", depth);
            return;
        }
        if (nodes_ >= budget) {
            limited = true;
            record(trace_, "prune", depth);
            return;
        }
        ++nodes_;
        record(trace_, "explore", depth);
        if (placed > bestCount_) { bestCount_ = placed; best = bookings_.entries; }
        if (remaining == 0) return;
        using Rank = std::pair<Index, Index>;
        const auto higher = [](const Rank& left, const Rank& right) { return left < right; };
        BinaryHeap<Rank, decltype(higher)> heap(higher);
        std::vector<std::vector<Index>> free(pending_.size());
        for (Index i = 0; i < pending_.size(); ++i) {
            if (!pending_[i]) continue;
            for (Index room : pending_[i]->rooms) {
                if (bookings_.blockers(i, {pending_[i]->slot, room}).empty()) free[i].push_back(room);
                else record(trace_, "conflict", depth, i, pending_[i]->slot, room);
            }
            heap.push({free[i].size(), i});
        }
        const auto session = heap.pop().second;
        const auto* choice = pending_[session];
        record(trace_, "heap pop", depth, session, choice->slot);
        pending_[session] = nullptr;
        for (Index room : free[session]) {
            bookings_.add(session, {choice->slot, room});
            record(trace_, "assign", depth, session, choice->slot, room);
            visit(placed + 1, remaining - 1, depth + 1);
            bookings_.remove(session);
            record(trace_, "backtrack", depth, session, choice->slot, room);
            if (limited || bestCount_ >= placed + remaining) break;
        }
        if (!limited) visit(placed, remaining - 1, depth + 1);
        pending_[session] = choice;
    }

public:
    std::vector<Placement> best;
    bool limited = false;

    RoomSearch(const Domains& domains, const std::vector<Index>& colors, Trace* trace)
        : bookings_(domains), pending_(colors.size()), trace_(trace), best(firstFit(domains, &colors)) {
        Index eligible = 0;
        for (Index i = 0; i < colors.size(); ++i) {
            pending_[i] = fixedChoice(domains.choices[i], colors[i]);
            eligible += pending_[i] != nullptr;
            bestCount_ += best[i].room != none;
        }
        visit(0, eligible, 0);
    }
};

std::string explain(const Domains& domains, const Bookings& bookings, Index index) {
    const auto& data = domains.data;
    const auto& session = data.sessions[index];
    std::vector<std::string> equipment(session.equipment.begin(), session.equipment.end());
    std::sort(equipment.begin(), equipment.end());
    std::ostringstream reason;
    reason << "Needs a " << session.roomType << " with " << session.enrollment << " seats";
    for (const auto& item : equipment) reason << " + " << item;
    reason << ". ";
    if (!domains.rejected[index].empty()) return reason.str() + domains.rejected[index] + ".";
    std::vector<std::string> examples;
    std::vector<Index> rooms;
    std::unordered_set<Index> seen;
    for (const auto& choice : domains.choices[index]) {
        for (Index room : choice.rooms) {
            if (seen.insert(room).second) rooms.push_back(room);
            const auto blockers = bookings.blockers(index, {choice.slot, room});
            const auto interval = formatInterval(domains.at(index, choice.slot));
            if (blockers.empty()) {
                return reason.str() + data.rooms[room].id + " is free at " + interval +
                       ", but the scheduling search did not select that room and period.";
            }
            if (examples.size() >= 3) continue;
            const auto blocker = blockers.front();
            const auto& other = data.sessions[blocker];
            const std::string resource = bookings.entries[blocker].room == room ? data.rooms[room].id :
                other.faculty == session.faculty ? session.faculty : session.group;
            examples.push_back(data.rooms[room].id + " at " + interval + " conflicts with " +
                               other.course + " (" + other.id + ") on " + resource);
        }
    }
    reason << rooms.size() << (rooms.size() == 1 ? " room has" : " rooms have") << " eligible periods";
    for (Index i = 0; i < std::min<Index>(4, rooms.size()); ++i) {
        reason << (i == 0 ? " (" : ", ") << data.rooms[rooms[i]].id;
    }
    if (rooms.size() > 4) reason << ", …";
    if (!rooms.empty()) reason << ')';
    reason << ". Every eligible placement has an existing booking conflict.";
    for (const auto& example : examples) reason << ' ' << example << '.';
    return reason.str();
}

Schedule collect(const Domains& domains, const std::vector<Placement>& entries) {
    Schedule result;
    Bookings bookings(domains);
    if (std::any_of(entries.begin(), entries.end(), [](Placement entry) { return entry.room == none; })) {
        for (Index i = 0; i < entries.size(); ++i) {
            if (entries[i].room != none) bookings.add(i, entries[i]);
        }
    }
    for (Index i = 0; i < entries.size(); ++i) {
        const auto entry = entries[i];
        if (entry.room != none) {
            result.assignments.push_back({i, entry.room, domains.at(i, entry.slot)});
        } else {
            result.unassigned.push_back({i, explain(domains, bookings, i)});
        }
    }
    std::sort(result.assignments.begin(), result.assignments.end(), [](const Assignment& a, const Assignment& b) {
        return std::tie(a.interval.start.day, a.interval.start.minute, a.room, a.session) <
               std::tie(b.interval.start.day, b.interval.start.minute, b.room, b.session);
    });
    return result;
}

// Repair a FIFO of displaced meetings. Try zero, one, then two collateral moves.
// Each node scans indexed candidate pairs for its queue head. Search is exponential
// in the affected meetings and is bounded to 5,000 nodes per collateral tier.
class RepairSearch {
    const Domains& domains_;
    Bookings bookings_;
    std::deque<Index> pending_;
    std::vector<bool> queued_;
    const std::vector<bool>& affected_;
    const std::vector<Placement>& original_;
    Index affectedCount_ = 0;
    Index nodes_ = 0;
    Index limit_ = 0;
    bool cutoff_ = false;
    std::tuple<Index, Index, Index> bestCost_;

    void visit(Index dropped, Index collateral, Index timeChanges) {
        const auto cost = std::make_tuple(dropped, collateral, timeChanges);
        if (cost >= bestCost_) return;
        if (nodes_ >= 5000) { cutoff_ = true; return; }
        ++nodes_;
        if (pending_.empty()) {
            bestCost_ = cost;
            best = bookings_.entries;
            return;
        }
        const Index session = pending_.front();
        pending_.pop_front();
        for (bool differentTime : {false, true}) {
            for (const auto& choice : domains_.choices[session]) {
                if ((choice.slot != original_[session].slot) != differentTime) continue;
                if (cutoff_ || std::make_tuple(dropped, collateral, timeChanges + differentTime) >= bestCost_) break;
                for (Index room : choice.rooms) {
                    const Placement target{choice.slot, room};
                    const auto blockers = bookings_.blockers(session, target);
                    if (collateral + blockers.size() > limit_ ||
                        std::any_of(blockers.begin(), blockers.end(), [&](Index other) { return queued_[other]; })) continue;
                    std::vector<Placement> previous;
                    for (Index other : blockers) {
                        previous.push_back(bookings_.entries[other]);
                        bookings_.remove(other);
                        pending_.push_back(other);
                        queued_[other] = true;
                    }
                    bookings_.add(session, target);
                    visit(dropped, collateral + blockers.size(), timeChanges + differentTime);
                    bookings_.remove(session);
                    for (Index i = blockers.size(); i > 0; --i) {
                        const auto other = blockers[i - 1];
                        pending_.pop_back();
                        queued_[other] = false;
                        bookings_.add(other, previous[i - 1]);
                    }
                    if (cutoff_ || cost >= bestCost_) break;
                }
            }
        }
        if (affected_[session] && !cutoff_) visit(dropped + 1, collateral, timeChanges);
        pending_.push_front(session);
    }

public:
    std::vector<Placement> best;
    bool limited = false;

    RepairSearch(const Domains& domains, const std::vector<Placement>& original, const std::vector<bool>& affected)
        : domains_(domains), bookings_(domains), queued_(affected), affected_(affected), original_(original) {
        for (Index i = 0; i < original.size(); ++i) {
            if (affected[i]) {
                pending_.push_back(i);
                ++affectedCount_;
            } else if (original[i].room != none) {
                bookings_.add(i, original[i]);
            }
        }
        best = bookings_.entries;
        bestCost_ = std::make_tuple(affectedCount_, 0, 0);
        for (limit_ = 0; limit_ <= 2 && std::get<0>(bestCost_) != 0; ++limit_) {
            nodes_ = 0;
            cutoff_ = false;
            visit(0, 0, 0);
            limited = limited || cutoff_;
        }
    }
};

} // namespace

Schedule plan(const Dataset& data, Strategy strategy, Trace* trace) {
    const Domains domains(data);
    if (trace) {
        *trace = {};
        trace->slots = domains.starts;
        const auto visible = std::min<std::size_t>(100, domains.graph.size());
        for (Index session = 0; session < visible; ++session) {
            for (Index other : domains.graph[session]) {
                if (session < other && other < visible) trace->edges.emplace_back(session, other);
            }
        }
    }
    if (strategy == Strategy::FirstFit) return collect(domains, firstFit(domains, nullptr));
    const auto colors = color(domains, trace);
    if (strategy == Strategy::ColoringGreedy) return collect(domains, firstFit(domains, &colors, true));
    const RoomSearch search(domains, colors, trace);
    auto result = collect(domains, search.best);
    result.searchLimited = search.limited;
    return result;
}

Repair repairSchedule(const Dataset& data, const Schedule& before, RoomWindow closure) {
    auto closed = data;
    closed.closures.push_back(closure);
    const Domains domains(closed);
    std::vector<Placement> original(data.sessions.size());
    std::vector<bool> affected(data.sessions.size());
    ChainedTable<std::vector<const Assignment*>> roomBookings;
    for (const auto& entry : before.assignments) {
        const auto start = entry.interval.start;
        const auto found = std::lower_bound(domains.starts.begin(), domains.starts.end(), start, earlier);
        if (found == domains.starts.end() || earlier(start, *found)) throw std::runtime_error("Existing booking starts outside the dataset");
        original[entry.session] = {static_cast<Index>(found - domains.starts.begin()), entry.room};
        roomBookings[data.rooms[entry.room].id].push_back(&entry);
    }
    if (const auto* calendar = roomBookings.find(data.rooms.at(closure.room).id)) {
        for (const auto* entry : *calendar) {
            affected[entry->session] = intervalsOverlap(entry->interval, closure.interval);
        }
    }
    const RepairSearch search(domains, original, affected);
    Repair result;
    result.schedule = collect(domains, search.best);
    result.schedule.searchLimited = search.limited;
    for (auto& entry : result.schedule.unassigned) {
        const auto old = std::find_if(before.unassigned.begin(), before.unassigned.end(), [&](const Unassigned& missing) {
            return missing.session == entry.session;
        });
        if (old != before.unassigned.end()) entry.reason = old->reason;
        else if (affected[entry.session]) entry.reason = "Room outage displaced this class. " + entry.reason;
    }
    for (const auto& entry : before.assignments) {
        const auto after = search.best[entry.session];
        if (after.room == entry.room && after.slot == original[entry.session].slot) continue;
        Change change{};
        change.before = entry;
        change.affected = affected[entry.session];
        change.placed = after.room != none;
        if (change.placed) change.after = {entry.session, after.room, domains.at(entry.session, after.slot)};
        result.changes.push_back(change);
        result.collateral += !change.affected;
    }
    return result;
}

Disruption disruption(const Schedule& before, const Schedule& after, std::size_t sessions) {
    std::vector<const Assignment*> previous(sessions), next(sessions);
    for (const auto& entry : before.assignments) previous[entry.session] = &entry;
    for (const auto& entry : after.assignments) next[entry.session] = &entry;
    Disruption result;
    for (Index i = 0; i < sessions; ++i) {
        if (!previous[i]) {
            result.added += next[i] != nullptr;
        } else if (!next[i]) {
            ++result.lost;
        } else if (previous[i]->room != next[i]->room || earlier(previous[i]->interval.start, next[i]->interval.start) ||
                   earlier(next[i]->interval.start, previous[i]->interval.start)) {
            ++result.moved;
        }
    }
    return result;
}

Assignment validateMove(const Dataset& data, const Schedule& schedule, const std::string& id,
                        const std::string& roomId, Time start) {
    const auto current = std::find_if(schedule.assignments.begin(), schedule.assignments.end(), [&](const Assignment& entry) {
        return data.sessions[entry.session].id == id;
    });
    if (current == schedule.assignments.end()) throw std::runtime_error("That class is no longer scheduled");
    const auto room = std::find_if(data.rooms.begin(), data.rooms.end(), [&](const Room& entry) { return entry.id == roomId; });
    if (room == data.rooms.end()) throw std::runtime_error("Unknown room '" + roomId + "'");
    const auto& session = data.sessions[current->session];
    if (room->type != session.roomType) throw std::runtime_error(id + " needs a " + session.roomType);
    if (room->capacity < session.enrollment) {
        throw std::runtime_error(id + " needs " + std::to_string(session.enrollment) + " seats. " +
                                 roomId + " has " + std::to_string(room->capacity) + ".");
    }
    std::vector<std::string> equipment(session.equipment.begin(), session.equipment.end());
    std::sort(equipment.begin(), equipment.end());
    for (const auto& item : equipment) {
        if (!room->equipment.count(item)) throw std::runtime_error(roomId + " lacks required equipment: " + item);
    }
    const auto roomIndex = static_cast<Index>(room - data.rooms.begin());
    const Interval interval{start, start.minute + session.duration};
    const auto startMatches = [&](Time time) { return !earlier(time, start) && !earlier(start, time); };
    if (std::none_of(data.starts.begin(), data.starts.end(), startMatches)) {
        throw std::runtime_error("Choose a published start period");
    }
    std::vector<Interval> offered, faculty, roomWindows;
    for (const auto time : data.starts) offered.push_back({time, std::min(1440, time.minute + periodMinutes)});
    for (const auto& window : data.facultyWindows) {
        if (window.faculty == session.faculty) faculty.push_back(window.interval);
    }
    for (const auto& window : data.roomWindows) if (window.room == roomIndex) roomWindows.push_back(window.interval);
    mergeAvailability(offered);
    mergeAvailability(faculty);
    mergeAvailability(roomWindows);
    if (!contains(offered, interval)) throw std::runtime_error("The class does not fit in continuous periods at " + formatInterval(interval));
    if (!contains(faculty, interval)) throw std::runtime_error(session.faculty + " is unavailable at " + formatInterval(interval));
    if (!roomWindows.empty() && !contains(roomWindows, interval)) {
        throw std::runtime_error(roomId + " is outside its availability at " + formatInterval(interval));
    }
    for (const auto& closure : data.closures) {
        if (closure.room == roomIndex && intervalsOverlap(interval, closure.interval)) {
            throw std::runtime_error(roomId + " has an outage at " + formatInterval(closure.interval));
        }
    }
    for (const auto& entry : schedule.assignments) {
        if (entry.session == current->session || !intervalsOverlap(interval, entry.interval)) continue;
        const auto& other = data.sessions[entry.session];
        const auto resource = entry.room == roomIndex ? roomId :
            other.faculty == session.faculty ? session.faculty :
            other.group == session.group ? session.group : "";
        if (!resource.empty()) {
            throw std::runtime_error(resource + " is booked by " + other.course + " (" + other.id +
                                     ") at " + formatInterval(entry.interval));
        }
    }
    return {current->session, roomIndex, interval};
}

// Group by resource and sweep sorted half-open intervals. O(N log N + K),
// where K counts overlaps reported per resource; a pair can share several resources.
std::vector<Conflict> auditConflicts(const Dataset& data, const Schedule& schedule) {
    std::vector<Conflict> conflicts;
    for (const std::string resource : {"Room", "Faculty", "Group"}) {
        ChainedTable<std::vector<const Assignment*>> calendars;
        std::vector<std::string> keys;
        for (const auto& entry : schedule.assignments) {
            const auto& session = data.sessions[entry.session];
            const auto& key = resource == "Room" ? data.rooms[entry.room].id :
                              resource == "Faculty" ? session.faculty : session.group;
            if (!calendars.find(key)) keys.push_back(key);
            calendars[key].push_back(&entry);
        }
        for (const auto& key : keys) {
            auto& calendar = calendars[key];
            std::sort(calendar.begin(), calendar.end(), [](const Assignment* a, const Assignment* b) {
                return earlier(a->interval.start, b->interval.start);
            });
            for (Index i = 0; i < calendar.size(); ++i) {
                for (Index j = i + 1; j < calendar.size() && intervalsOverlap(calendar[i]->interval, calendar[j]->interval); ++j) {
                    conflicts.push_back({calendar[i]->session, calendar[j]->session, resource + " " + key});
                }
            }
        }
    }
    return conflicts;
}

} // namespace roomsync
