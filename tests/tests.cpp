#include "roomsync.hpp"
#include "structures.hpp"

#include <iostream>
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
        auto data = onePeriod();
        check(plan(data, Strategy::FirstFit).assignments.size() == 1, "First-fit fixture failed");
        check(plan(data, Strategy::ColoringGreedy).assignments.size() == 1, "Greedy room fixture failed");
        const auto backtracking = plan(data, Strategy::ColoringBacktracking);
        check(backtracking.assignments.size() == 2 && auditConflicts(data, backtracking).empty(), "MRV did not protect the scarce projector room");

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
              rejected.unassigned[1].reason == "No lab room exists", "Ineligible requests lack matching reasons");
        std::cout << "RoomSync unit tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
