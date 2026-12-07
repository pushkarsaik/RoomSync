#include "roomsync.hpp"
#include "structures.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace roomsync {
namespace {

constexpr std::array<const char*, weekDays> days{{"Mon", "Tue", "Wed", "Thu", "Fri", "Sat"}};

std::string trim(const std::string& value) {
    const auto start = value.find_first_not_of(" \t\r");
    if (start == std::string::npos) {
        return {};
    }
    return value.substr(start, value.find_last_not_of(" \t\r") - start + 1);
}

std::vector<std::string> split(const std::string& line, char delimiter) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    auto end = line.find(delimiter);
    while (end != std::string::npos) {
        fields.push_back(trim(line.substr(start, end - start)));
        start = end + 1;
        end = line.find(delimiter, start);
    }
    fields.push_back(trim(line.substr(start)));
    return fields;
}

template <typename ReadRow>
void readTable(std::istream& input, const std::string& file, const std::string& header,
               ReadRow readRow, bool workbook = false) {
    std::string line;
    std::getline(input, line);
    if (line.compare(0, 3, "\xEF\xBB\xBF") == 0) {
        line.erase(0, 3);
    }
    const auto expected = split(header, ',');
    if (split(line, ',') != expected) {
        throw std::runtime_error(file + ":1: Expected header " + header);
    }

    for (int lineNumber = 2; std::getline(input, line); ++lineNumber) {
        if (trim(line).empty()) {
            continue;
        }
        try {
            const auto fields = split(line, workbook ? '\t' : ',');
            if ((!workbook && line.find('"') != std::string::npos) || fields.size() != expected.size()) {
                throw std::runtime_error("Expected " + std::to_string(expected.size()) + " fields");
            }
            readRow(fields);
        } catch (const std::runtime_error& error) {
            throw std::runtime_error(file + ":" + std::to_string(lineNumber) +
                                     ": " + error.what());
        }
    }
    if (input.bad()) {
        throw std::runtime_error("Error reading " + file);
    }
}

template <typename ReadRow>
void readTable(const std::string& file, const std::string& header, ReadRow readRow) {
    std::ifstream input(file);
    if (!input) {
        throw std::runtime_error("Cannot open " + file);
    }
    readTable(input, file, header, readRow);
}

std::string required(const std::string& value, const std::string& field) {
    if (value.empty()) {
        throw std::runtime_error(field + " is required");
    }
    return value;
}

int number(const std::string& value, const std::string& field, int min, int max) {
    const auto invalid = std::runtime_error("Invalid " + field + " '" + value + "'");
    if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos) {
        throw invalid;
    }
    int parsed = 0;
    for (const char character : value) {
        const int digit = character - '0';
        if (parsed > max / 10 || (parsed == max / 10 && digit > max % 10)) {
            throw invalid;
        }
        parsed = parsed * 10 + digit;
    }
    if (parsed < min) {
        throw invalid;
    }
    return parsed;
}

int minutes(const std::string& value) {
    if (value.size() != 5 || value[2] != ':') {
        throw std::runtime_error("Expected HH:MM time, got '" + value + "'");
    }
    if (value == "24:00") {
        return 24 * 60;
    }
    return number(value.substr(0, 2), "hour", 0, 23) * 60 +
           number(value.substr(3), "minute", 0, 59);
}

Time startTime(const std::string& day, const std::string& value) {
    const auto found = std::find(days.begin(), days.end(), day);
    if (found == days.end() || value == "24:00") {
        throw std::runtime_error("Invalid start '" + day + " " + value + "'");
    }
    return {static_cast<int>(found - days.begin()), minutes(value)};
}

std::string roomType(const std::string& value) {
    if (value != "classroom" && value != "lab") {
        throw std::runtime_error("Room type must be classroom or lab");
    }
    return value;
}

std::unordered_set<std::string> equipment(const std::string& value) {
    std::unordered_set<std::string> items;
    if (!value.empty()) {
        for (const auto& item : split(value, '|')) {
            items.insert(required(item, "Equipment name"));
        }
    }
    return items;
}

void requireUnique(std::unordered_set<std::string>& ids, const std::string& id) {
    if (!ids.insert(id).second) {
        throw std::runtime_error("Duplicate ID '" + id + "'");
    }
}

constexpr int largestCount = std::numeric_limits<int>::max();
constexpr const char* roomsHeader = "id,name,type,capacity,equipment";
constexpr const char* slotsHeader = "day,start";
constexpr const char* facultyHeader = "faculty,day,start,end";
constexpr const char* sessionsHeader = "id,course,faculty,group,enrollment,duration_minutes,room_type,equipment";
constexpr const char* roomWindowsHeader = "room,day,start,end";

Room readRoom(const std::vector<std::string>& row) {
    return {required(row[0], "Room ID"), required(row[1], "Room name"), roomType(row[2]),
            number(row[3], "capacity", 1, largestCount), equipment(row[4])};
}

Session readSession(const std::vector<std::string>& row) {
    return {required(row[0], "Session ID"), required(row[1], "Course"),
            required(row[2], "Faculty ID"), required(row[3], "Group ID"),
            number(row[4], "enrollment", 1, largestCount), number(row[5], "duration", 1, 1440),
            roomType(row[6]), equipment(row[7])};
}

void addStart(Dataset& data, std::unordered_set<int>& starts, const std::vector<std::string>& row) {
    const auto start = startTime(row[0], row[1]);
    if (!starts.insert(start.day * 1440 + start.minute).second) {
        throw std::runtime_error("Duplicate start slot");
    }
    data.starts.push_back(start);
}

Interval availability(const std::vector<std::string>& row) {
    const auto start = startTime(row[1], row[2]);
    const auto end = minutes(row[3]);
    if (end <= start.minute) {
        throw std::runtime_error("Availability must end after it starts");
    }
    return {start, end};
}

class InputTables {
    std::unordered_map<std::string, std::string> tables_;

public:
    explicit InputTables(std::istream& input) {
        std::string table;
        while (std::getline(input, table, '\f')) {
            const auto divider = table.find('\n');
            if (divider == std::string::npos ||
                !tables_.emplace(table.substr(0, divider), table.substr(divider + 1)).second) {
                throw std::runtime_error("Invalid or duplicate dataset table");
            }
        }
    }

    template<class ReadRow>
    void read(const std::string& name, const std::string& header, ReadRow row, bool optional = false) const {
        const auto found = tables_.find(name);
        if (found == tables_.end()) {
            if (optional) return;
            throw std::runtime_error("Missing table: " + name);
        }
        std::istringstream stream(found->second);
        readTable(stream, name, header, row, true);
    }
};

} // namespace

Dataset loadDataset(const std::string& directory) {
    Dataset data;
    std::unordered_set<std::string> roomIds;
    std::unordered_set<std::string> sessionIds;
    std::unordered_set<int> starts;

    readTable(directory + "/rooms.csv", roomsHeader, [&](const auto& row) {
        const auto room = readRoom(row);
        requireUnique(roomIds, room.id);
        data.rooms.push_back(room);
    });
    readTable(directory + "/sessions.csv", sessionsHeader, [&](const auto& row) {
        auto session = readSession(row);
        requireUnique(sessionIds, session.id);
        data.sessions.push_back(std::move(session));
    });
    readTable(directory + "/slots.csv", slotsHeader, [&](const auto& row) {
        addStart(data, starts, row);
    });
    readTable(directory + "/faculty.csv", facultyHeader, [&](const auto& row) {
        data.facultyWindows.push_back({required(row[0], "Faculty ID"), availability(row)});
    });
    if (data.starts.empty()) {
        throw std::runtime_error("slots.csv must contain at least one start slot");
    }
    return data;
}

Dataset loadWorkbookTables(std::istream& input) {
    const InputTables tables(input);

    Dataset data;
    ChainedTable<std::size_t> rooms;
    struct Section {
        std::string id;
        std::string semester;
        int enrollment;
    };
    std::vector<Section> sections;
    std::unordered_set<std::string> sectionIds;
    std::unordered_set<int> starts;
    std::unordered_set<std::string> coveredSections;
    tables.read("Rooms", roomsHeader, [&](const auto& row) {
        const auto room = readRoom(row);
        if (rooms.find(room.id)) {
            throw std::runtime_error("Duplicate room ID '" + room.id + "'");
        }
        rooms[room.id] = data.rooms.size();
        data.rooms.push_back(room);
    });
    tables.read("Sections", "id,semester,enrollment", [&](const auto& row) {
        requireUnique(sectionIds, required(row[0], "Section ID"));
        sections.push_back({row[0], required(row[1], "Semester"),
                            number(row[2], "enrollment", 1, largestCount)});
    });
    tables.read("Teaching Plan", "section,course,faculty,meetings_per_week,duration_minutes,room_type,equipment",
         [&](const auto& row) {
        const auto selector = required(row[0], "Section or semester");
        const auto course = required(row[1], "Course");
        const auto faculty = required(row[2], "Faculty ID");
        const auto count = number(row[3], "meetings_per_week", 1, largestCount);
        const auto duration = number(row[4], "duration_minutes", 1, 1440);
        const auto type = roomType(row[5]);
        const auto items = equipment(row[6]);
        bool found = false;
        for (const auto& section : sections) {
            if (selector != section.id && selector != "semester:" + section.semester) {
                continue;
            }
            found = true;
            coveredSections.insert(section.id);
            constexpr std::size_t maxSessions = 3000;
            if (static_cast<std::size_t>(count) > maxSessions - data.sessions.size()) {
                throw std::runtime_error("This workbook expands to more than 3000 sessions");
            }
            for (int i = 0; i < count; ++i) {
                const auto sequence = std::to_string(data.sessions.size() + 1);
                data.sessions.push_back({"W" + std::string(4 - sequence.size(), '0') + sequence,
                                         course, faculty, section.id, section.enrollment, duration,
                                         type, items, true});
            }
        }
        if (!found) {
            throw std::runtime_error("Unknown section or semester '" + selector + "'");
        }
    });
    tables.read("Slots", slotsHeader, [&](const auto& row) { addStart(data, starts, row); });
    tables.read("Faculty", facultyHeader, [&](const auto& row) {
        data.facultyWindows.push_back({required(row[0], "Faculty ID"), availability(row)});
    });
    tables.read("Room Availability", roomWindowsHeader, [&](const auto& row) {
        const auto* room = rooms.find(row[0]);
        if (!room) throw std::runtime_error("Unknown room '" + row[0] + "'");
        data.roomWindows.push_back({*room, availability(row)});
    }, true);
    if (data.rooms.empty() || sections.empty() || data.starts.empty()) {
        throw std::runtime_error("Rooms, Sections and Slots must each contain at least one row of data");
    }
    for (const auto& section : sections) {
        if (coveredSections.count(section.id) == 0) {
            throw std::runtime_error("No teaching plan has been entered for section '" + section.id + "'");
        }
    }
    return data;
}

Dataset loadPortableTables(std::istream& input) {
    const InputTables tables(input);
    Dataset data;
    ChainedTable<std::size_t> rooms;
    std::unordered_set<std::string> sessions;
    std::unordered_set<int> starts;
    tables.read("rooms", roomsHeader, [&](const auto& row) {
        auto room = readRoom(row);
        if (rooms.find(room.id)) throw std::runtime_error("Duplicate room ID '" + room.id + "'");
        rooms[room.id] = data.rooms.size();
        data.rooms.push_back(std::move(room));
    });
    tables.read("sessions", std::string(sessionsHeader) + ",spread_across_week", [&](const auto& row) {
        if (data.sessions.size() == 3000) throw std::runtime_error("A dataset may contain at most 3000 sessions");
        auto session = readSession(row);
        requireUnique(sessions, session.id);
        session.spreadAcrossWeek = number(row[8], "spread_across_week", 0, 1) == 1;
        data.sessions.push_back(std::move(session));
    });
    tables.read("slots", slotsHeader, [&](const auto& row) { addStart(data, starts, row); });
    tables.read("faculty", facultyHeader, [&](const auto& row) {
        data.facultyWindows.push_back({required(row[0], "Faculty ID"), availability(row)});
    });
    const auto roomWindow = [&](const auto& row) {
        const auto* room = rooms.find(row[0]);
        if (!room) throw std::runtime_error("Unknown room '" + row[0] + "'");
        return RoomWindow{*room, availability(row)};
    };
    tables.read("room-availability", roomWindowsHeader,
                [&](const auto& row) { data.roomWindows.push_back(roomWindow(row)); }, true);
    tables.read("closures", roomWindowsHeader, [&](const auto& row) { data.closures.push_back(roomWindow(row)); }, true);
    if (data.rooms.empty() || data.sessions.empty() || data.starts.empty()) {
        throw std::runtime_error("Rooms, sessions and slots must each contain a data row");
    }
    return data;
}

const char* dayName(int day) {
    return days.at(day);
}

Time parseStart(const std::string& day, const std::string& start) {
    return startTime(day, start);
}

RoomWindow parseClosure(const Dataset& data, const std::string& room, const std::string& day,
                        const std::string& start, const std::string& end) {
    const auto found = std::find_if(data.rooms.begin(), data.rooms.end(), [&](const Room& entry) {
        return entry.id == room;
    });
    if (found == data.rooms.end()) throw std::runtime_error("Unknown room '" + room + "'");
    return {static_cast<std::size_t>(found - data.rooms.begin()), availability({room, day, start, end})};
}

void updateRoom(Dataset& data, const std::string& fields) {
    if (fields.find_first_of("\r\n\f") != std::string::npos) throw std::runtime_error("Room fields must be on one line");
    const auto row = split(fields, '\t');
    if (row.size() != 6 || (row[0] != "add" && row[0] != "edit")) throw std::runtime_error("Invalid room fields");
    auto room = readRoom({row.begin() + 1, row.end()});
    const auto existing = std::find_if(data.rooms.begin(), data.rooms.end(), [&](const Room& current) {
        return current.id == room.id;
    });
    if (row[0] == "edit") {
        if (existing == data.rooms.end()) throw std::runtime_error("Unknown room '" + room.id + "'");
        *existing = std::move(room);
    } else {
        if (existing != data.rooms.end()) throw std::runtime_error("Room ID already exists: " + room.id);
        data.rooms.push_back(std::move(room));
    }
}

std::string formatTime(int minute) {
    std::ostringstream output;
    output << std::setfill('0') << std::setw(2) << minute / 60 << ':'
           << std::setw(2) << minute % 60;
    return output.str();
}

std::string formatInterval(const Interval& interval) {
    return std::string(dayName(interval.start.day)) + " " + formatTime(interval.start.minute) +
           "-" + formatTime(interval.endMinute);
}

} // namespace roomsync
