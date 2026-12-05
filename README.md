# RoomSync

RoomSync is an RVCE CSE Data Structures and Algorithms project for weekly classroom and laboratory scheduling. The backend is C++14. It implements its own graph coloring, room search, chained hash table, and binary heap. The browser uses HTML, CSS and JavaScript for Excel upload, administration and presenting results.

## Build and run on Windows

Install MinGW with `g++` on your path. From the project folder in PowerShell:

```powershell
.\build.ps1 -Test
.\roomsync-web.exe
```

Open [RoomSync on localhost](http://127.0.0.1:8080) in a browser with `DecompressionStream` support. Try the eight-meeting workbook demo, load the 36-meeting **RVCE-style CSE** dataset, or upload the [sample Excel workbook](outputs/roomsync-sample/RoomSync-Sample.xlsx). Filter the grid by group, room or faculty. Use **Download current view** to get a CSV. Stop the server with Ctrl+C.

**Room administration** adds or edits room attributes and regenerates the timetable. **Mark a room unavailable** closes one period or a whole day. Repair updates the existing timetable and shows its before/after differences, including classes still without a placement. Loading a dataset starts a fresh session. Edits and closures live in memory while the server runs.

## Input data

Use these worksheet names with headers in row 1. Column order is flexible.

| Sheet | Headers | Example data row |
| --- | --- | --- |
| Rooms | `id`, `name`, `type`, `capacity`, `equipment` | `L201`, `Computer Lab 201`, `lab`, `40`, `computers` |
| Sections | `id`, `semester`, `enrollment` | `3A`, `3`, `38` |
| Teaching Plan | `section`, `course`, `faculty`, `meetings_per_week`, `duration_minutes`, `room_type`, `equipment` | `semester:3`, `Data Structures`, `F03`, `1`, `120`, `lab`, `computers` |
| Slots | `day`, `start` | `Thu`, `09:00` |
| Faculty | `faculty`, `day`, `start`, `end` | `F03`, `Thu`, `09:00`, `11:00` |
| Room Availability (optional) | `room`, `day`, `start`, `end` | `L201`, `Thu`, `09:00`, `12:00` |

- A teaching-plan row applies to one `section` such as `3A` or to all sections in a semester via `semester:3`. Use separate rows for lectures and labs. The plan expands into weekly class meetings, each with a stable session ID, course, faculty, student group, duration, type, equipment and section enrollment.
- Use `Mon` through `Sat` and Excel time cells or `HH:MM` text. Each listed start supplies a 60-minute period. Longer classes need continuous supplied periods and must fit inside faculty and room availability. Sessions can end on a period boundary or earlier. A missing faculty entry means unavailable. A room without availability entries is open throughout the advertised periods.
- Use `classroom` and `lab` as room types. Separate equipment tags with `|`. Room type, capacity and equipment are checked before search. An incompatible request appears in the unassigned list with a reason. Workbook format errors return sheet and row information where available.
- Upload limits are 10 MB for the `.xlsx`, 1 MB of extracted table data, 3,000 generated sessions, and three million feasible room-and-period pairs.

The legacy CLI reads the baseline `rooms.csv`, `sessions.csv`, `slots.csv` and `faculty.csv` in `data/` by default. It preserves the original greedy scheduler, including its allowed-start behavior. Pass a different CSV dataset directory as an argument:

```powershell
.\roomsync.exe
.\roomsync.exe data/rvce
```

## Architecture

```text
Excel workbook ──► browser XLSX reader ──► small C++ HTTP server
                     HTML / CSS / JS                │
          timetable, audit, dashboard ◄── JSON ◄─────┤
                                                     ▼
 CSV loader / dataset generator ───────────────► C++ scheduling engine
                                               domains → graph → rooms
                                               bookings → audit / repair
 CLI ─────────────────────────────────────────► dataset benchmarks
```

The workbook loader expands recurring requests into individual meetings. The scheduler validates eligible room/period domains, builds an adjacency list for classes that share faculty or groups, then runs the selected strategy. All placements use half-open interval checks, so a class ending at 10:00 can share its resources with one starting at 10:00. The independent audit checks room, faculty and group calendars. A pair that shares several resources counts once per conflicting resource.

### Algorithms for the viva

| Component | What it does | Time complexity |
| --- | --- | --- |
| Chained hash table | Index room IDs, faculty availability, course meetings and bookings. Separate chains handle collisions and grow at 75% load. | Expected O(1) lookup/insert for bounded IDs, worst-case O(n) |
| Binary heap | Rank meetings by remaining feasible rooms in MRV. The original CLI also uses it for initial domain-size priority. | O(log n) push/pop |
| Domain construction | Remove statically impossible rooms and periods before search. | O(N(RE + T(W + RA))) plus availability sorting |
| Conflict graph | Connect pairs sharing faculty or a student group. | O(N²) time, O(N + G) space |
| DSATUR | Pick the uncolored class with the most distinct neighboring colors. Break ties by degree and available periods. Check full intervals and use room pressure to break overloaded choices. | O(N² + TG + NT) with bounded ID costs |
| Greedy first-fit | Try room and period choices in order. The coloring variant fixes colors first. | O(PB) once domains are built |
| MRV room backtracking | Fix colors, recompute live room counts, try the fewest options first, then undo failed decisions. Keep the best partial answer found. | Exponential worst case. Each node costs O(N log N + NRB), with a 6,000-node limit |
| Interval audit | Sort each resource calendar and emit overlaps. | O(N log N + K) |
| Closure repair | Queue displaced classes and try same-time replacements first. Compare solutions by affected classes restored, collateral moves, then time changes. | Exponential worst case, capped at 5,000 nodes per tier and two collateral moves |

`N` is sessions, `R` rooms, `T` candidate starts, `E` required equipment per request, `W` faculty and offered-period window checks per start, `A` room-window checks, `G` graph edges, `P` feasible room/period pairs, `B` booking checks per candidate, and `K` reported overlaps.

## Datasets, benchmarks and tests

```powershell
.\build.ps1 -Test
New-Item -ItemType Directory -Force data/my-medium | Out-Null
.\roomsync.exe --generate medium data/my-medium
.\roomsync.exe --benchmark outputs/benchmarks.csv
```

The generator provides `small` (10), `medium` (50), `large` (200), `rvce` (36 realistic-style synthetic meetings), `scarce` (four meetings competing for equipment), and `stress` (five meetings competing for one two-period lab and lecturer). The RVCE-style sample does not use an official college timetable. The `data/rvce` and `data/stress` folders contain generated CSV examples.

[Benchmark results](outputs/benchmarks.csv) are from five runs per strategy on the same in-memory profiles. The mean runtime includes validation and search, with dataset generation and result auditing outside the timed section. Success is placed meetings divided by requested meetings. Utilization is occupied room minutes divided by minutes in the advertised periods when rooms are open. Time and utilization may change with hardware, inputs or closures.

The unit tests cover hash collisions and growth, heap order, interval boundaries, DSATUR conflicts, room backtracking, early rejection, room closure with and without collateral moves, utilization and the infeasible stress fixture.

## Limits

- Graph coloring is heuristic. Once it picks times, room backtracking keeps them fixed. A partial timetable or a budget cutoff can occur even when a full schedule exists with different colors. Repair uses its own bounded search over times and rooms and preserves previously unassigned classes as unassigned.
- The server is a Windows Winsock process listening only on loopback, with one in-memory dataset. It is designed for a local demo.
- Each meeting uses the whole group’s enrollment. Lab batch splitting can be modeled as separate groups in input when their clash constraints permit it.
