#include "roomsync.hpp"
#include "structures.hpp"

#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace roomsync;

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

Dataset onePeriod() {
    Dataset data;
    data.rooms = {{"A", "Projector room", "classroom", 40, {"projector"}},
                  {"B", "Regular room", "classroom", 50, {}}};
    data.starts = {{5, 540}};
    data.facultyWindows = {{"F1", {{5, 540}, 720}}, {"F2", {{5, 540}, 720}}};
    data.sessions = {{"a", "Math", "F1", "G1", 20, 60, "classroom", {}},
                     {"b", "DSA", "F2", "G2", 20, 60, "classroom", {"projector"}}};
    return data;
}

int main() {
    try {
        ChainedTable<int> table(2);
        for (int i = 0; i < 100; ++i) table["key" + std::to_string(i)] = i;
        for (int i = 0; i < 100; ++i) check(*table.find("key" + std::to_string(i)) == i, "Chaining or growth lost a key");
        table["key5"] = 99;
        check(*table.find("key5") == 99 && !table.find("missing"), "Hash lookup/upsert failed");
        const auto less = [](int a, int b) { return a < b; };
        BinaryHeap<int, decltype(less)> heap(less);
        for (int i : {8, 2, 6, 2, 1}) heap.push(i);
        for (int i : {1, 2, 2, 6, 8}) check(heap.pop() == i, "Heap order failed");
        check(heap.empty(), "Heap failed to drain");

        check(intervalsOverlap({{0, 540}, 600}, {{0, 570}, 630}), "Overlap missed");
        check(!intervalsOverlap({{0, 540}, 600}, {{0, 600}, 660}), "Adjacent periods overlap");
        check(!intervalsOverlap({{0, 540}, 600}, {{1, 540}, 600}), "Different days overlap");
        std::istringstream portable(
            "rooms\nid,name,type,capacity,equipment\nL1\tLab, East\tlab\t35\tpc\f"
            "sessions\nid,course,faculty,group,enrollment,duration_minutes,room_type,equipment,spread_across_week\n"
            "S1\tProgramming\tF1\t3A\t32\t60\tlab\tpc\t1\f"
            "slots\nday,start\nMon\t09:00\nMon\t10:00\f"
            "faculty\nfaculty,day,start,end\nF1\tMon\t09:00\t11:00\f"
            "closures\nroom,day,start,end\nL1\tMon\t09:00\t10:00");
        const auto imported = loadPortableTables(portable);
        const auto importedSchedule = plan(imported, Strategy::FirstFit);
        check(imported.rooms[0].name == "Lab, East" && imported.sessions[0].spreadAcrossWeek &&
              importedSchedule.assignments.size() == 1 && importedSchedule.assignments[0].interval.start.minute == 600,
              "Dataset import lost a quoted value, spread preference or closure");
        auto data = onePeriod();
        check(plan(data, Strategy::FirstFit).assignments.size() == 1, "First-fit fixture failed");
        check(plan(data, Strategy::ColoringGreedy).assignments.size() == 2, "Heap greedy did not place the constrained class first");
        const auto backtracking = plan(data, Strategy::ColoringBacktracking);
        check(backtracking.assignments.size() == 2 && auditConflicts(data, backtracking).empty(), "MRV did not protect the scarce projector room");
        check(validateMove(data, backtracking, "b", "A", {5, 540}).room == 0, "Current placement should validate");
        try {
            validateMove(data, backtracking, "b", "B", {5, 540});
            check(false, "Missing equipment was accepted for a move");
        } catch (const std::runtime_error& error) {
            check(std::string(error.what()).find("projector") != std::string::npos, "Move error did not identify the equipment");
        }
        try {
            validateMove(data, backtracking, "a", "A", {5, 540});
            check(false, "Double booking was accepted for a move");
        } catch (const std::runtime_error& error) {
            check(std::string(error.what()).find("DSA (b)") != std::string::npos, "Move error did not identify the blocking class");
        }

        data.starts.push_back({5, 600});
        data.starts.push_back({5, 660});
        data.sessions[0].faculty = "F2";
        data.sessions[0].duration = 120;
        const auto colored = plan(data, Strategy::ColoringBacktracking);
        check(colored.assignments.size() == 2 && auditConflicts(data, colored).empty(), "Coloring allowed an overlapping faculty interval");
        data.sessions[0].group = data.sessions[1].group;
        const Schedule bad{{{0, 0, {{5, 540}, 660}}, {1, 0, {{5, 600}, 660}}}, {}};
        check(auditConflicts(data, bad).size() == 3, "Audit did not report room, faculty and group");
        data.sessions[0].enrollment = 70;
        data.sessions[1].roomType = "lab";
        const auto rejected = plan(data, Strategy::FirstFit);
        check(rejected.unassigned.size() == 2 && rejected.unassigned[0].reason.find("capacity") != std::string::npos &&
              rejected.unassigned[1].reason.find("No lab room exists") != std::string::npos, "Ineligible requests lack matching reasons");

        auto repairData = onePeriod();
        repairData.rooms[1].equipment.insert("projector");
        repairData.rooms.push_back({"C", "Overflow", "classroom", 55, {}});
        const Schedule original{{{1, 0, {{5, 540}, 600}}, {0, 1, {{5, 540}, 600}}}, {}};
        const auto closure = parseClosure(repairData, "A", "Sat", "09:00", "10:00");
        const auto repaired = repairSchedule(repairData, original, closure);
        check(repaired.schedule.assignments.size() == 2 && repaired.changes.size() == 2 && repaired.collateral == 1 &&
              auditConflicts(repairData, repaired.schedule).empty(), "Repair did not relocate the single blocker");
        const auto score = disruption(original, repaired.schedule, repairData.sessions.size());
        check(score.moved == 2 && score.lost == 0 && score.added == 0, "Disruption score is incorrect");
        repairData.starts.push_back({5, 600});
        const auto timeMove = repairSchedule(repairData, original, closure);
        check(timeMove.changes.size() == 1 && timeMove.collateral == 0 && timeMove.changes[0].after.interval.start.minute == 600,
              "Repair moved an unaffected class when a free period existed");
        repairData.closures.push_back(closure);
        const auto usage = roomUsage(repairData, timeMove.schedule);
        check(usage[0].available == 60 && usage[0].occupied == 60, "Utilization did not exclude the closure");
        const auto hourly = hourlyUsage(repairData, timeMove.schedule);
        check(hourly[0][9].available == 0 && hourly[0][10].occupied == 60 &&
              hourly[0][10].available == 60, "Hourly utilization did not account for the outage");

        auto impossible = onePeriod();
        const Schedule projector{{{1, 0, {{5, 540}, 600}}}, {{0, "Already unassigned"}}};
        const auto failedRepair = repairSchedule(impossible, projector, closure);
        check(failedRepair.schedule.assignments.empty() && failedRepair.changes.size() == 1 &&
              !failedRepair.changes.front().placed && failedRepair.schedule.unassigned.front().reason == "Already unassigned",
              "Infeasible repair did not report the lost placement");
        check(makeDataset("small").sessions.size() == 10 && makeDataset("medium").sessions.size() == 50 &&
              makeDataset("large").sessions.size() == 200, "Generator profile sizes are wrong");
        for (const auto& row : compareStrategies(makeDataset("stress"))) {
            check(row.placed == 1 && row.requested == 5 && row.conflicts == 0, "Stress case must remain partially infeasible");
        }
        const auto stress = plan(makeDataset("stress"), Strategy::ColoringBacktracking);
        const auto& explanation = stress.unassigned.front().reason;
        check(explanation.find("computers") != std::string::npos && explanation.find("L101") != std::string::npos &&
              explanation.find("Programming Lab (S1)") != std::string::npos, "Conflict explainer omitted the blocker");
        const auto scarce = makeDataset("scarce");
        const auto seeded = generateDataset("hard", 42);
        const auto repeat = generateDataset("hard", 42);
        check(seeded.rooms.size() == 2 && seeded.sessions.size() == 50 &&
              seeded.sessions[0].enrollment == repeat.sessions[0].enrollment &&
              seeded.sessions[0].faculty == repeat.sessions[0].faculty, "Seeded generator is not reproducible");
        check(plan(scarce, Strategy::ColoringGreedy).assignments.size() == 3, "Scarce fixture should defeat greedy placement");
        Trace trace;
        const auto solved = plan(scarce, Strategy::ColoringBacktracking, &trace);
        check(solved.assignments.size() == 4 && auditConflicts(scarce, solved).empty(),
              "Backtracking failed to undo the first MRV decision");
        std::unordered_set<std::string> events;
        for (const auto& event : trace.events) events.insert(event.kind);
        for (const auto kind : {"color", "heap pop", "conflict", "assign", "backtrack", "prune", "explore"}) {
            check(events.count(kind) == 1, kind);
        }
        std::cout << "RoomSync unit tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
