#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include "roomsync.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <unordered_map>

namespace {

using namespace roomsync;

constexpr unsigned short port = 8080;
constexpr std::size_t maxHeader = 16 * 1024;
constexpr std::size_t maxBody = 1024 * 1024;

struct Socket {
    SOCKET handle;
    explicit Socket(SOCKET value) : handle(value) {}
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    ~Socket() {
        if (handle != INVALID_SOCKET) {
            closesocket(handle);
        }
    }
};

struct Winsock {
    Winsock() {
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
            throw std::runtime_error("Cannot initialize Winsock");
        }
    }
    ~Winsock() { WSACleanup(); }
};

std::string jsonString(const std::string& value) {
    static constexpr char hex[] = "0123456789abcdef";
    std::string result = "\"";
    for (const unsigned char character : value) {
        if (character < 32) {
            result += "\\u00";
            result += hex[character >> 4];
            result += hex[character & 15];
            continue;
        }
        if (character == '"' || character == '\\') {
            result += '\\';
        }
        result += static_cast<char>(character);
    }
    return result + '"';
}

std::string equipmentList(const std::unordered_set<std::string>& equipment) {
    std::vector<std::string> items(equipment.begin(), equipment.end());
    std::sort(items.begin(), items.end());
    std::string result;
    for (const auto& item : items) result += (result.empty() ? "" : "|") + item;
    return result;
}

struct State {
    Dataset data;
    Schedule schedule;
    std::string snapshot;
    std::size_t revision = 0;
};

std::string placementJson(const Dataset& data, const Assignment& entry) {
    const auto& room = data.rooms[entry.room];
    const auto& session = data.sessions[entry.session];
    std::ostringstream result;
    result << "{\"id\":" << jsonString(session.id)
           << ",\"course\":" << jsonString(session.course)
           << ",\"section\":" << jsonString(session.group)
           << ",\"faculty\":" << jsonString(session.faculty)
           << ",\"type\":" << jsonString(session.roomType)
           << ",\"room\":" << jsonString(room.id)
           << ",\"roomName\":" << jsonString(room.name)
           << ",\"day\":" << jsonString(dayName(entry.interval.start.day))
           << ",\"start\":" << jsonString(formatTime(entry.interval.start.minute))
           << ",\"end\":" << jsonString(formatTime(entry.interval.endMinute)) << '}';
    return result.str();
}

std::string comparisonJson(const Dataset& data, int runs) {
    std::ostringstream result;
    result << '[';
    const char* comma = "";
    for (const auto& row : compareStrategies(data, runs)) {
        result << comma << "{\"name\":" << jsonString(strategyName(row.strategy)) << ",\"ms\":" << row.milliseconds
               << ",\"placed\":" << row.placed << ",\"requested\":" << row.requested
               << ",\"utilization\":" << row.utilization << ",\"conflicts\":" << row.conflicts
               << ",\"limited\":" << (row.limited ? "true" : "false") << '}';
        comma = ",";
    }
    result << ']';
    return result.str();
}

std::string datasetJson(const Dataset& data) {
    std::ostringstream result;
    result << "{\"format\":\"roomsync-dataset-v1\",\"tables\":{";
    const char* tableComma = "";
    const auto table = [&](const char* name, const auto& entries, auto fields) {
        result << tableComma << jsonString(name) << ":[";
        tableComma = ",";
        const char* rowComma = "";
        for (const auto& entry : entries) {
            result << rowComma << '[';
            rowComma = ",";
            const char* fieldComma = "";
            for (const auto& field : fields(entry)) {
                result << fieldComma << jsonString(field);
                fieldComma = ",";
            }
            result << ']';
        }
        result << ']';
    };
    table("rooms", data.rooms, [](const Room& entry) {
        return std::vector<std::string>{entry.id, entry.name, entry.type, std::to_string(entry.capacity), equipmentList(entry.equipment)};
    });
    table("sessions", data.sessions, [](const Session& entry) {
        return std::vector<std::string>{entry.id, entry.course, entry.faculty, entry.group, std::to_string(entry.enrollment),
            std::to_string(entry.duration), entry.roomType, equipmentList(entry.equipment), entry.spreadAcrossWeek ? "1" : "0"};
    });
    table("slots", data.starts, [](Time entry) {
        return std::vector<std::string>{dayName(entry.day), formatTime(entry.minute)};
    });
    const auto windowFields = [](const std::string& key, const Interval& interval) {
        return std::vector<std::string>{key, dayName(interval.start.day), formatTime(interval.start.minute), formatTime(interval.endMinute)};
    };
    table("faculty", data.facultyWindows, [&](const FacultyWindow& entry) { return windowFields(entry.faculty, entry.interval); });
    const auto roomFields = [&](const RoomWindow& entry) { return windowFields(data.rooms[entry.room].id, entry.interval); };
    table("room-availability", data.roomWindows, roomFields);
    table("closures", data.closures, roomFields);
    result << "}}";
    return result.str();
}

std::string scheduleJson(const State& state, const std::vector<Change>& changes, std::size_t collateral,
                         const Schedule* before) {
    const auto& data = state.data;
    const auto& schedule = state.schedule;
    const auto usage = hourlyUsage(data, schedule);
    std::ostringstream result;
    result << "{\"revision\":" << state.revision << ",\"assignments\":[";
    const char* comma = "";
    for (const auto& entry : schedule.assignments) {
        result << comma << placementJson(data, entry);
        comma = ",";
    }
    result << "],\"unassigned\":[";
    comma = "";
    for (const auto& entry : schedule.unassigned) {
        const auto& session = data.sessions[entry.session];
        result << comma << "{\"id\":" << jsonString(session.id)
               << ",\"course\":" << jsonString(session.course)
               << ",\"section\":" << jsonString(session.group)
               << ",\"faculty\":" << jsonString(session.faculty)
               << ",\"type\":" << jsonString(session.roomType)
               << ",\"reason\":" << jsonString(entry.reason) << '}';
        comma = ",";
    }
    result << "],\"rooms\":[";
    comma = "";
    for (std::size_t i = 0; i < data.rooms.size(); ++i) {
        const auto& room = data.rooms[i];
        result << comma << "{\"id\":" << jsonString(room.id)
               << ",\"name\":" << jsonString(room.name) << ",\"type\":" << jsonString(room.type)
               << ",\"equipment\":" << jsonString(equipmentList(room.equipment)) << ",\"capacity\":" << room.capacity
               << ",\"hours\":[";
        RoomUsage total;
        const char* separator = "";
        for (const auto hour : usage[i]) {
            result << separator << '[' << hour.occupied << ',' << hour.available << ']';
            separator = ",";
            total.occupied += hour.occupied;
            total.available += hour.available;
        }
        result << "],\"occupied\":" << total.occupied << ",\"available\":" << total.available << '}';
        comma = ",";
    }
    result << "],\"conflicts\":[";
    comma = "";
    for (const auto& entry : auditConflicts(data, schedule)) {
        result << comma << "{\"first\":" << jsonString(data.sessions[entry.first].id)
               << ",\"second\":" << jsonString(data.sessions[entry.second].id)
               << ",\"resource\":" << jsonString(entry.resource) << '}';
        comma = ",";
    }
    result << "],\"periods\":[";
    comma = "";
    for (const auto& start : data.starts) {
        result << comma << "{\"day\":" << jsonString(dayName(start.day))
               << ",\"start\":" << jsonString(formatTime(start.minute))
               << ",\"end\":" << jsonString(formatTime(std::min(1440, start.minute + periodMinutes))) << '}';
        comma = ",";
    }
    result << "],\"comparisons\":" << comparisonJson(data, 1) << ",\"changes\":[";
    comma = "";
    for (const auto& change : changes) {
        result << comma << "{\"before\":" << placementJson(data, change.before) << ",\"after\":"
               << (change.placed ? placementJson(data, change.after) : "null")
               << ",\"affected\":" << (change.affected ? "true" : "false") << '}';
        comma = ",";
    }
    result << "],\"collateral\":" << collateral
           << ",\"repaired\":" << (before ? "true" : "false")
           << ",\"limited\":" << (schedule.searchLimited ? "true" : "false");
    if (before) {
        result << ",\"disruption\":[";
        const auto full = plan(data, Strategy::ColoringBacktracking);
        comma = "";
        for (const auto* candidate : {&schedule, &full}) {
            const auto score = disruption(*before, *candidate, data.sessions.size());
            result << comma << "{\"moved\":" << score.moved << ",\"lost\":" << score.lost
                   << ",\"added\":" << score.added << ",\"placed\":" << candidate->assignments.size() << '}';
            comma = ",";
        }
        result << ']';
    }
    result << '}';
    return result.str();
}

void reply(SOCKET socket, const std::string& status, const std::string& type, const std::string& body) {
    const auto message = "HTTP/1.1 " + status + "\r\nContent-Type: " + type +
        "\r\nContent-Length: " + std::to_string(body.size()) +
        "\r\nConnection: close\r\nX-Content-Type-Options: nosniff\r\nCache-Control: no-store\r\n\r\n" + body;
    std::size_t sent = 0;
    while (sent < message.size()) {
        const auto written = send(socket, message.data() + sent, static_cast<int>(message.size() - sent), 0);
        if (written <= 0) {
            return;
        }
        sent += static_cast<std::size_t>(written);
    }
}

void errorReply(SOCKET socket, const std::string& status, const std::string& error) {
    reply(socket, status, "application/json; charset=utf-8", "{\"error\":" + jsonString(error) + '}');
}

bool receive(SOCKET socket, std::string& data) {
    char buffer[4096];
    const auto count = recv(socket, buffer, sizeof(buffer), 0);
    if (count <= 0) {
        return false;
    }
    data.append(buffer, static_cast<std::size_t>(count));
    return true;
}

std::string traceJson(const Dataset& data) {
    Trace trace;
    plan(data, Strategy::ColoringBacktracking, &trace);
    std::ostringstream result;
    result << "{\"nodes\":[";
    const char* comma = "";
    for (const auto& session : data.sessions) {
        result << comma << "{\"id\":" << jsonString(session.id) << ",\"course\":" << jsonString(session.course) << '}';
        comma = ",";
    }
    result << "],\"edges\":[";
    comma = "";
    for (const auto& edge : trace.edges) {
        result << comma << '[' << edge.first << ',' << edge.second << ']';
        comma = ",";
    }
    result << "],\"slots\":[";
    comma = "";
    for (const auto start : trace.slots) {
        result << comma << jsonString(std::string(dayName(start.day)) + ' ' + formatTime(start.minute));
        comma = ",";
    }
    result << "],\"rooms\":[";
    comma = "";
    for (const auto& room : data.rooms) {
        result << comma << jsonString(room.id);
        comma = ",";
    }
    result << "],\"events\":[";
    comma = "";
    for (const auto& event : trace.events) {
        const auto index = [](std::size_t value) {
            return value == static_cast<std::size_t>(-1) ? "null" : std::to_string(value);
        };
        result << comma << '[' << jsonString(event.kind) << ',' << event.depth << ',' << index(event.session)
               << ',' << index(event.slot) << ',' << index(event.room) << ']';
        comma = ",";
    }
    result << "],\"truncated\":" << (trace.truncated ? "true" : "false") << '}';
    return result.str();
}

Assignment requestedMove(const State& state, const std::string& body) {
    std::istringstream input(body);
    std::string revision, session, room, day, start;
    if (!std::getline(input, revision, '\t') || !std::getline(input, session, '\t') ||
        !std::getline(input, room, '\t') || !std::getline(input, day, '\t') ||
        !std::getline(input, start) || input.peek() != EOF) {
        throw std::runtime_error("Choose a class, room and published period");
    }
    if (revision != std::to_string(state.revision)) throw std::runtime_error("The timetable changed. Refresh before moving a class.");
    return validateMove(state.data, state.schedule, session, room, parseStart(day, start));
}

void applyRequest(State& state, const std::string& path, const std::string& body) {
    State next;
    next.revision = state.revision + 1;
    Repair repair;
    if (path == "/api/schedule") {
        std::istringstream input(body);
        next.data = loadWorkbookTables(input);
    } else if (path == "/api/import") {
        std::istringstream input(body);
        next.data = loadPortableTables(input);
    } else if (path == "/api/dataset") {
        next.data = makeDataset(body);
    } else if (path == "/api/generate") {
        const auto split = body.find('\t');
        const auto seed = split == std::string::npos ? "" : body.substr(split + 1);
        if (seed.empty() || seed.size() > 10 || seed.find_first_not_of("0123456789") != std::string::npos ||
            std::stoull(seed) > UINT32_MAX) {
            throw std::runtime_error("Enter a seed from 0 to 4294967295");
        }
        next.data = generateDataset(body.substr(0, split), static_cast<std::uint32_t>(std::stoull(seed)));
    } else {
        if (state.snapshot.empty()) throw std::runtime_error("Load a dataset before changing rooms");
        next.data = state.data;
        if (path == "/api/room") {
            updateRoom(next.data, body);
        } else if (path == "/api/closure") {
            std::istringstream input(body);
            std::string room, day, start, end;
            if (!std::getline(input, room, '\t') || !std::getline(input, day, '\t') ||
                !std::getline(input, start, '\t') || !std::getline(input, end) || input.peek() != EOF) {
                throw std::runtime_error("Enter a room, day, start and end time");
            }
            const auto closure = parseClosure(next.data, room, day, start, end);
            repair = repairSchedule(next.data, state.schedule, closure);
            next.data.closures.push_back(closure);
        }
    }
    const bool repaired = path == "/api/closure";
    if (path == "/api/move") {
        const auto move = requestedMove(state, body);
        next.schedule = state.schedule;
        for (auto& entry : next.schedule.assignments) {
            if (entry.session == move.session) entry = move;
        }
        std::sort(next.schedule.assignments.begin(), next.schedule.assignments.end(), [](const auto& a, const auto& b) {
            return std::tie(a.interval.start.day, a.interval.start.minute, a.room, a.session) <
                   std::tie(b.interval.start.day, b.interval.start.minute, b.room, b.session);
        });
    } else {
        next.schedule = repaired ? std::move(repair.schedule) : plan(next.data, Strategy::ColoringBacktracking);
    }
    next.snapshot = scheduleJson(next, repair.changes, repair.collateral, repaired ? &state.schedule : nullptr);
    state = std::move(next);
}

void serve(SOCKET socket, State& state) {
    const DWORD timeout = 5000;
    setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));

    std::string data;
    auto divider = data.find("\r\n\r\n");
    while (divider == std::string::npos && data.size() <= maxHeader && receive(socket, data)) {
        divider = data.find("\r\n\r\n");
    }
    if (divider == std::string::npos || divider > maxHeader) {
        errorReply(socket, "400 Bad Request", "Invalid request headers");
        return;
    }

    std::istringstream request(data.substr(0, divider));
    std::string line;
    std::getline(request, line);
    std::istringstream requestLine(line);
    std::string method, path, version;
    requestLine >> method >> path >> version;
    std::unordered_map<std::string, std::string> headers;
    while (std::getline(request, line)) {
        const auto colon = line.find(':');
        if (colon == std::string::npos) {
            errorReply(socket, "400 Bad Request", "Malformed header");
            return;
        }
        auto name = line.substr(0, colon);
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char value) {
            return static_cast<char>(std::tolower(value));
        });
        const auto first = line.find_first_not_of(" \t\r", colon + 1);
        const auto last = line.find_last_not_of(" \t\r");
        if (!headers.emplace(name, first == std::string::npos ? "" : line.substr(first, last - first + 1)).second) {
            errorReply(socket, "400 Bad Request", "Repeated header");
            return;
        }
    }
    const auto& host = headers["host"];
    if (version != "HTTP/1.1" || (host != "127.0.0.1:8080" && host != "localhost:8080")) {
        errorReply(socket, "400 Bad Request", "Open RoomSync at http://127.0.0.1:8080");
        return;
    }
    if (method == "POST" && (path == "/api/schedule" || path == "/api/dataset" ||
                            path == "/api/room" || path == "/api/closure" || path == "/api/generate" ||
                            path == "/api/move" || path == "/api/check-move" || path == "/api/import")) {
        const auto origin = headers.find("origin");
        if (origin != headers.end() && origin->second != "http://" + host) {
            errorReply(socket, "403 Forbidden", "Use the local RoomSync page to generate the timetable");
            return;
        }
        if (headers["content-type"] != "application/x-roomsync" || headers.count("transfer-encoding") != 0) {
            errorReply(socket, "415 Unsupported Media Type", "Expected RoomSync workbook data");
            return;
        }
        const auto& length = headers["content-length"];
        if (length.empty() || length.size() > 7 || length.find_first_not_of("0123456789") != std::string::npos ||
            std::stoul(length) > maxBody) {
            errorReply(socket, "413 Content Too Large", "Workbook tables exceed the 1 MB upload limit");
            return;
        }
        const auto size = std::stoul(length);
        const auto bodyStart = divider + 4;
        while (data.size() - bodyStart < size && receive(socket, data)) {
        }
        if (data.size() - bodyStart < size) {
            errorReply(socket, "400 Bad Request", "Incomplete workbook data");
            return;
        }
        try {
            if (path == "/api/check-move") {
                requestedMove(state, data.substr(bodyStart, size));
                reply(socket, "200 OK", "application/json; charset=utf-8", "{\"valid\":true}");
                return;
            }
            applyRequest(state, path, data.substr(bodyStart, size));
            reply(socket, "200 OK", "application/json; charset=utf-8", state.snapshot);
        } catch (const std::runtime_error& error) {
            errorReply(socket, "422 Unprocessable Content", error.what());
        }
        return;
    }

    if (method == "GET" && path == "/api/timetable") {
        reply(socket, "200 OK", "application/json; charset=utf-8",
              state.snapshot.empty() ? "null" : state.snapshot);
        return;
    }
    if (method == "GET" && (path == "/api/trace" || path == "/api/compare")) {
        if (state.snapshot.empty()) {
            errorReply(socket, "409 Conflict", "Load a dataset first");
        } else {
            reply(socket, "200 OK", "application/json; charset=utf-8",
                  path == "/api/trace" ? traceJson(state.data) : comparisonJson(state.data, 5));
        }
        return;
    }
    if (method == "GET" && path == "/api/data") {
        if (state.snapshot.empty()) errorReply(socket, "409 Conflict", "Load a dataset first");
        else reply(socket, "200 OK", "application/json; charset=utf-8", datasetJson(state.data));
        return;
    }

    static const std::unordered_map<std::string, std::pair<std::string, std::string>> assets{
        {"/", {"web/index.html", "text/html; charset=utf-8"}},
        {"/style.css", {"web/style.css", "text/css; charset=utf-8"}},
        {"/app.js", {"web/app.js", "text/javascript; charset=utf-8"}},
        {"/lab.js", {"web/lab.js", "text/javascript; charset=utf-8"}},
        {"/data.js", {"web/data.js", "text/javascript; charset=utf-8"}},
        {"/workbook.js", {"web/workbook.js", "text/javascript; charset=utf-8"}},
        {"/RoomSync-Sample.xlsx", {"outputs/roomsync-sample/RoomSync-Sample.xlsx",
                                  "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"}}
    };
    const auto asset = assets.find(path);
    if (method != "GET" || asset == assets.end()) {
        errorReply(socket, "404 Not Found", "Page not found");
        return;
    }
    std::ifstream file(asset->second.first, std::ios::binary);
    if (!file) {
        errorReply(socket, "500 Internal Server Error", "Start roomsync-web from the project folder");
        return;
    }
    const std::string body((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    reply(socket, "200 OK", asset->second.second, body);
}

} // namespace

int main() {
    try {
        const Winsock winsock;
        const Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(port);
        if (listener.handle == INVALID_SOCKET ||
            bind(listener.handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR ||
            listen(listener.handle, SOMAXCONN) == SOCKET_ERROR) {
            throw std::runtime_error("Cannot listen on port 8080 (Winsock error " +
                                     std::to_string(WSAGetLastError()) + ')');
        }
        std::cout << "RoomSync is running at http://127.0.0.1:8080\n" << std::flush;
        State state;
        for (;;) {
            const Socket client(accept(listener.handle, nullptr, nullptr));
            if (client.handle == INVALID_SOCKET) {
                throw std::runtime_error("Could not accept a local connection");
            }
            try {
                serve(client.handle, state);
            } catch (const std::exception& error) {
                std::cerr << "RoomSync request failed: " << error.what() << '\n';
                errorReply(client.handle, "500 Internal Server Error", "The timetable could not be generated");
            }
        }
    } catch (const std::exception& error) {
        std::cerr << "RoomSync: " << error.what() << '\n';
        return 1;
    }
}
