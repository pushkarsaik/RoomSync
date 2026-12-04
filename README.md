# RoomSync

RoomSync is a local C++14 web app that generates weekly classroom and lab timetables from an Excel workbook. Every row in the teaching plan expands into the requested number of meetings for the selected sections. The C++ backend assigns rooms and times, checks conflicts, and reports sessions it could not place.

## Run the web app on Windows

From the project folder in PowerShell, with MinGW `g++` on your path:

```powershell
g++ -std=c++14 -Wall -Wextra -Wpedantic src/server.cpp src/input.cpp src/scheduler.cpp -o roomsync-web.exe -lws2_32
.\roomsync-web.exe
```

Open [RoomSync on localhost](http://127.0.0.1:8080) in an up-to-date browser with `DecompressionStream` support, such as Edge or Chrome. Select **Try sample data** to generate eight Data Structures meetings across sections 3A and 3B. For your own data, select an Excel `.xlsx` file and click **Generate timetable**. Filter by section or room and use **Download current view** to save the displayed timetable as CSV. Press Ctrl+C in PowerShell to stop the server.

### Workbook format

Use the following sheet names and put the headers in row 1. Column order is flexible.

| Sheet | Headers | Example data row |
| --- | --- | --- |
| Rooms | `id`, `name`, `type`, `capacity`, `equipment` | `L201`, `Computer Lab 201`, `lab`, `40`, `computers` |
| Sections | `id`, `semester`, `enrollment` | `3A`, `3`, `38` |
| Teaching Plan | `section`, `course`, `faculty`, `meetings_per_week`, `duration_minutes`, `room_type`, `equipment` | `semester:3`, `Data Structures`, `F03`, `1`, `120`, `lab`, `computers` |
| Slots | `day`, `start` | `Thu`, `09:00` |
| Faculty | `faculty`, `day`, `start`, `end` | `F03`, `Thu`, `09:00`, `11:00` |
| Room Availability *(optional)* | `room`, `day`, `start`, `end` | `L201`, `Thu`, `09:00`, `12:00` |

- Enter one teaching-plan row for each lecture or lab requirement. Use a section ID such as `3A` for one section or `semester:3` for all sections whose semester is `3`. Every section needs a teaching plan. Use a consistent course name across its rows.
- The section enrollment is the capacity required for each meeting, including labs. Enter equipment as pipe-separated names, such as `computers|projector`. Leave equipment blank when none is required. The room types are `classroom` and `lab`.
- Use `Mon` through `Fri` and Excel time cells or `HH:MM` text. `Slots` lists allowed starts. Each session must fit entirely inside the faculty availability and the room availability where supplied. Faculty without entries are unavailable. A room with entries in **Room Availability** is only open during the listed windows. Rooms without entries are available throughout the listed schedule.
- Use plain `.xlsx` files of up to 10 MB. The C++ server accepts up to 1 MB of extracted table data and 3,000 generated sessions. It listens only on your computer.

The greedy scheduler prefers to spread repeat meetings of the same type and course across different days when it can. If a meeting cannot be placed, the app shows it separately with the reason.

## Run the terminal baseline on Windows

From the project folder in PowerShell, with `g++` on your path:

```powershell
g++ -std=c++14 -Wall -Wextra -Wpedantic src/main.cpp src/input.cpp src/scheduler.cpp -o roomsync.exe
.\roomsync.exe
```

The program reads `data/` by default. To use another dataset, run `.\roomsync.exe "path to dataset"`.

## Enter your rooms and classes

| File | What to enter |
| --- | --- |
| `data/rooms.csv` | One row per room. Give it a unique ID, a name, a type (`classroom` or `lab`), its seating capacity, and its equipment. |
| `data/sessions.csv` | One row per class meeting. Supply a unique session ID, course, faculty ID, student group ID, enrollment, duration in minutes, required room type, and required equipment. |
| `data/slots.csv` | Allowed start times, using `Mon` through `Fri` and 24-hour `HH:MM`. A meeting can continue past another start time. |
| `data/faculty.csv` | Available time windows for each faculty member. Adjacent and overlapping windows on the same day are combined. A missing faculty entry gives that person no available time. |

Keep the headers from the sample files. Separate equipment items with `|`, as in `projector|whiteboard`. Leave the last field empty for a room or session without equipment. The baseline uses unquoted CSV fields, so names cannot contain commas or double quotes. Rooms are available at any listed start that can accommodate the full session within the same day.

## How the baseline schedules

The scheduler builds a conflict graph connecting sessions that share a faculty member or student group. It computes the compatible rooms and faculty-compatible time intervals for each session. A priority queue processes sessions with the fewest initial room-and-time combinations first. The scheduler then chooses the earliest conflict-free start and the smallest available suitable room at that time. A meeting ending at 10:00 can share a room, faculty member, or group with one starting at 10:00.

The sample schedules five of six sessions. The Databases Lab request needs 35 seats, and the only lab seats 30. Backtracking, room-closure rescheduling, and strategy comparison are later project milestones.
