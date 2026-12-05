#include "roomsync.hpp"

#include <exception>
#include <fstream>
#include <iomanip>
#include <iostream>

int main(int argc, char* argv[]) {

    try {
        const std::string command = argc > 1 ? argv[1] : "";
        if (command == "--benchmark" && argc == 3) {
            std::ofstream output(argv[2]);
            if (!output) throw std::runtime_error("Cannot write benchmark CSV");
            output.exceptions(std::ios::badbit | std::ios::failbit);
            constexpr int iterations = 5;
            output << "dataset,strategy,runs,mean_ms,placed,requested,success_pct,room_utilization_pct,conflicts,search_limited\n";
            output << std::fixed << std::setprecision(4);
            for (const std::string profile : {"small", "medium", "large", "rvce", "scarce", "stress"}) {
                for (const auto& row : roomsync::compareStrategies(roomsync::makeDataset(profile), iterations)) {
                    output << profile << ',' << roomsync::strategyName(row.strategy) << ',' << iterations << ','
                           << row.milliseconds << ',' << row.placed << ',' << row.requested << ','
                           << (row.requested ? 100.0 * row.placed / row.requested : 0.0) << ','
                           << row.utilization << ',' << row.conflicts << ',' << row.limited << '\n';
                }
            }
            output.close();
            std::cout << "Benchmark CSV written to " << argv[2] << '\n';
            return 0;
        }
        if (command == "--generate" && argc == 4) {
            roomsync::saveDataset(roomsync::makeDataset(argv[2]), argv[3]);
            return 0;
        }
        if (argc > 2 || command.find("--") == 0) {
            std::cerr << "Usage: roomsync [dataset-directory]\n"
                      << "       roomsync --generate PROFILE EXISTING_DIRECTORY\n"
                      << "       roomsync --benchmark OUTPUT.csv\n";
            return 2;
        }
        const auto data = roomsync::loadDataset(argc == 2 ? argv[1] : "data");
        const auto schedule = roomsync::scheduleGreedy(data);
        std::cout << "RoomSync | Greedy timetable\n\n";
        for (const auto& assignment : schedule.assignments) {
            const auto& session = data.sessions[assignment.session];
            const auto& room = data.rooms[assignment.room];
            std::cout << roomsync::formatInterval(assignment.interval) << " | " << room.id << ' '
                      << room.name << " | " << session.id << ' ' << session.course
                      << " (" << session.enrollment << '/' << room.capacity << " seats)\n";
        }

        std::cout << "\nAssigned " << schedule.assignments.size() << " of " << data.sessions.size()
                  << " sessions.\n";
        for (const auto& entry : schedule.unassigned) {
            const auto& session = data.sessions[entry.session];
            std::cout << "Unassigned " << session.id << ' ' << session.course << " | "
                      << entry.reason << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << "RoomSync: " << error.what() << '\n';
        return 1;
    }
}
