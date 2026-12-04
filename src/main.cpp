#include "roomsync.hpp"

#include <exception>
#include <iostream>

int main(int argc, char* argv[]) {
    if (argc > 2) {
        std::cerr << "Usage: roomsync [dataset-directory]\n";
        return 2;
    }

    try {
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
