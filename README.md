# RoomSync

RoomSync schedules classrooms and laboratories for a teaching week using capacity, equipment, faculty availability, and published periods. It runs locally with a C++14 scheduler and a vanilla HTML, CSS, and JavaScript interface.

RVCE CSE Experiential Learning project by K Pushkar Sai, K Krishna Kaushal, and K Sreyas Nag.

## Build and run

On Windows, put MinGW `g++` on PATH and run this command from the repository root.

```powershell
.\run.cmd -Test
```

Open [RoomSync on localhost](http://127.0.0.1:8080) and select **Load sample**. Stop the server with Ctrl+C. If MinGW sits outside PATH, pass `-Compiler C:\path\to\g++.exe` to the script. The browser needs `DecompressionStream` support for compressed Excel workbooks.

For a CMake build with MinGW on Windows:

```powershell
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
.\build\roomsync-web.exe
```

Run the web executable from the repository root so it can find the assets and sample workbook. CMake also builds the CLI and core tests on platforms with a C++14 compiler. The HTTP server uses Windows Winsock.

## Demo workflow

1. Load a sample or upload an Excel workbook. Filter the weekly timetable by section, room, or faculty. Use **Export CSV** or **Print timetable** to share the current view.
2. Use **Room administration** to add or edit a room and regenerate the timetable. Close a room for a period, time range, or day and review the resulting changes and comparison with a full rerun.
3. Use **Algorithm lab** to replay DSATUR and MRV search events. The room-scarcity sample demonstrates backtracking. The graph shows up to 100 classes, and the trace records up to 20,000 events.
4. Use **Strategy comparison** to compare placement counts, runtime, utilization, and calendar conflicts. **Run benchmark** reports mean runtime over five runs per strategy.

## Input formats

For Excel, put these worksheet headers in row 1. Column order is flexible. A [sample workbook](outputs/roomsync-sample/RoomSync-Sample.xlsx) is included and can also be downloaded from the app.

| Worksheet | Headers |
| --- | --- |
| Rooms | `id, name, type, capacity, equipment` |
| Sections | `id, semester, enrollment` |
| Teaching Plan | `section, course, faculty, meetings_per_week, duration_minutes, room_type, equipment` |
| Slots | `day, start` |
| Faculty | `faculty, day, start, end` |
| Room Availability (optional) | `room, day, start, end` |

Use `Mon` through `Sat`, 24-hour `HH:MM` text or Excel time cells, room types `classroom` and `lab`, and equipment separated by `|`. Each published slot contributes 60 minutes, clipped at midnight. Longer classes require continuous offered periods and must fit faculty and room availability. Faculty need an explicit availability entry. A room without availability rows is open throughout its advertised periods.

A Teaching Plan row targets a specific section such as `3A` or all sections in a semester such as `semester:3`. Use distinct rows for lectures and labs. Every section in the workbook needs a teaching-plan row. Excel uploads support files up to 10 MB. The scheduler accepts up to 1 MB of normalized input, 3,000 sessions, and three million feasible room-period pairs.

## Architecture and DSA

```mermaid
flowchart LR
    Sources["Excel workbooks and presets"] --> UI["Browser data and timetable controls"]
    UI -->|"Local HTTP"| Server["C++ HTTP server"]
    CLI["C++ CLI"] --> Engine
    Server --> Engine["Scheduling engine"]
    Engine --> Domains["Compatible room / period domains"]
    Domains --> Search["Conflict graph · coloring · heap · backtracking"]
    Search --> Audit["Interval audit and utilization"]
    Search --> Trace["Algorithm event trace"]
    Server --> Repair["FIFO outage queue and bounded repair"]
    Repair --> Audit
    Audit --> UI
    Trace --> UI
```

| Data structure or algorithm | Where it is used | Time cost |
| --- | --- | --- |
| Chained hash table | Room IDs, course meetings, faculty availability, resource calendars | Expected O(1) lookup and insertion for bounded ID lengths, O(n) worst case |
| Arrays and matrices | Static room/period choices, live placements, minute occupancy and heatmap | O(R × weekly minutes + N × maximum duration) for utilization with interval indexing |
| Domain filtering | Static room type, capacity, equipment, and availability checks | O(N(RE + T(W + RA))) plus availability sorting |
| Conflict graph | Adjacency between classes sharing faculty or a student group | O(N²) time, O(N + G) space |
| DSATUR | Time assignment by saturation, degree, and compatible periods | O(N² + TG + NT) |
| First-fit and heap greedy | Scan eligible room choices. Heap greedy visits classes with the fewest eligible rooms at their assigned period first. | O(PB) for first-fit, plus O(N log N) for heap ordering |
| MRV backtracking | Recomputes live room choices, undoes placements, and prunes branches that cannot improve the incumbent | Exponential worst case, O(N log N + NRB) per node, capped at 6,000 search nodes |
| Half-open intervals | Checks scheduled room, faculty, and group overlap. Adjacent meetings may share a resource. | O(1) per pair, O(N log N + K) for the independent calendar audit |
| FIFO reallocation queue | Starts with classes displaced by outage intervals and tries bounded collateral moves | Exponential worst case, capped at 5,000 nodes per collateral tier and two collateral moves |

`N` is meetings, `R` rooms, `T` offered starts, `E` equipment checks, `W` faculty and offered-window checks, `A` room-window checks, `G` graph edges, `P` eligible room/start pairs, `B` booking checks per candidate, and `K` reported overlaps.

## CLI and benchmarks

```powershell
.\roomsync.exe
.\roomsync.exe data/rvce
New-Item -ItemType Directory -Force data/my-medium | Out-Null
.\roomsync.exe --generate medium data/my-medium
.\roomsync.exe --benchmark outputs/benchmarks.csv
```

The legacy CLI reads the bundled simple CSV files and preserves its original start-slot behavior. It can generate the deterministic profiles `small` (10), `medium` (50), `large` (200), `rvce` (36), `scarce` (4), and `stress` (5). The RVCE-style dataset is synthetic. [Benchmark CSV](outputs/benchmarks.csv) records measured results with five runs per strategy. Strategy utilization is occupied room minutes divided by room minutes available during offered periods. The calendar audit counts overlaps separately for each shared resource.

The core tests cover hash growth, heap order, interval boundaries, capacity, equipment, DSATUR conflicts, MRV backtracking and trace events, outage repair, dataset import, hourly utilization, and invalid manual moves.

## Operating limits

- One timetable lives in memory on the local server. Reloading the page restores it while the process runs. Loading a new dataset replaces the active timetable.
- The backtracking strategy searches room assignments after coloring. Because the coloring is heuristic and the searches are bounded, some inputs yield a partial timetable. Repair retains previously unassigned classes as unassigned. The full re-solve is shown separately for comparison.
- Each class uses its entire section enrollment. Model lab batches as separate groups only when their independent clash constraints are appropriate.
