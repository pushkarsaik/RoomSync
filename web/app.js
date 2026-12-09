import { encodeTables, readWorkbook, schema } from "./workbook.js";
import { resetLab } from "./lab.js";
import { exportDataset, readDataset, saveFile } from "./data.js";

const get = (id) => document.getElementById(id);
const form = get("upload");
const status = get("status");
const view = get("view");
const filter = get("filter");
const days = ["Mon", "Tue", "Wed", "Thu", "Fri", "Sat"];
const labels = { section: "Group / section", room: "Room", faculty: "Faculty" };
let timetable;
let dragged;
let previewCell;
let previewVersion = 0;
let busy = false;

const sample = {
  Rooms: [
    ["C101", "Classroom 101", "classroom", 60, "projector|whiteboard"],
    ["C102", "Classroom 102", "classroom", 40, "whiteboard"],
    ["L201", "Computer Lab 201", "lab", 40, "computers"],
  ],
  Sections: [["3A", 3, 38], ["3B", 3, 36]],
  "Teaching Plan": [
    ["3A", "Data Structures", "F01", 3, 60, "classroom", "projector"],
    ["3B", "Data Structures", "F02", 3, 60, "classroom", "projector"],
    ["semester:3", "Data Structures", "F03", 1, 120, "lab", "computers"],
  ],
  Slots: ["Mon", "Tue", "Wed", "Thu", "Fri"].flatMap((day) => ["09:00", "10:00", "11:00"].map((time) => [day, time])),
  Faculty: [
    ["F01", "Mon", "09:00", "10:00"], ["F01", "Tue", "09:00", "10:00"], ["F01", "Wed", "09:00", "10:00"],
    ["F02", "Mon", "10:00", "11:00"], ["F02", "Tue", "10:00", "11:00"], ["F02", "Wed", "10:00", "11:00"],
    ["F03", "Thu", "09:00", "11:00"], ["F03", "Fri", "09:00", "11:00"],
  ],
};

for (const [name, headers] of Object.entries(schema)) {
  const label = document.createElement("dt");
  label.textContent = name === "Room Availability" ? `${name} (optional)` : name;
  const values = document.createElement("dd");
  const code = document.createElement("code");
  code.textContent = headers.join(", ");
  values.append(code);
  get("schema").append(label, values);
}

async function request(path, payload, message, fresh = false) {
  if (busy) return;
  busy = true;
  const activeForm = document.activeElement?.form || form;
  const buttons = [...document.querySelectorAll("form button"), get("sample")];
  buttons.forEach((button) => { button.disabled = true; });
  activeForm.setAttribute("aria-busy", "true");
  status.removeAttribute("data-error");
  status.textContent = message;
  try {
    const response = await fetch(path, payload ? {
      method: "POST",
      headers: { "Content-Type": "application/x-roomsync" },
      body: await payload(),
    } : undefined);
    const result = await response.json();
    if (!response.ok) throw new Error(result?.error || "The timetable could not be loaded.");
    if (!result) {
      status.textContent = "";
      return;
    }
    timetable = result;
    resetLab();
    if (fresh) view.value = "section";
    setFilters(!fresh);
    setRooms(!fresh);
    setRoomGrid(fresh);
    showDashboard();
    showRepair(timetable.repaired);
    const count = timetable.assignments.length;
    const missing = timetable.unassigned.length;
    get("totals").textContent = `${count} of ${count + missing} sessions scheduled · ${missing} unassigned · ${timetable.conflicts.length} conflicts`;
    get("results").hidden = false;
    get("data-export").hidden = false;
    for (const link of document.querySelectorAll("[data-live-nav]")) link.hidden = false;
    status.textContent = !payload ? "Current timetable loaded."
      : path === "/api/move" ? "Class moved."
      : path === "/api/closure" ? "Room closure applied." : "Timetable generated.";
    if (timetable.limited) status.textContent += " The search limit was reached. The best schedule found is shown.";
  } catch (error) {
    status.dataset.error = "";
    status.textContent = error.message;
  } finally {
    busy = false;
    activeForm.removeAttribute("aria-busy");
    buttons.forEach((button) => { button.disabled = false; });
  }
}

function setFilters(keep = false) {
  const selection = keep ? filter.value : "";
  const dimension = view.value;
  get("filter-label").textContent = labels[dimension];
  const values = [...new Set([...timetable.assignments, ...timetable.unassigned].map((row) => row[dimension]))].sort();
  const options = dimension === "room"
    ? timetable.rooms.map(({ id, name }) => new Option(`${id} · ${name}`, id))
    : values.map((value) => new Option(value, value));
  const all = { section: "All sections", room: "All rooms", faculty: "All faculty" };
  filter.replaceChildren(new Option(all[dimension], ""), ...options);
  if (options.some((option) => option.value === selection)) filter.value = selection;
  showTimetable();
}

function visibleAssignments() {
  return timetable.assignments.filter((row) => !filter.value || row[view.value] === filter.value);
}

const typeName = (type) => type === "lab" ? "Lab" : "Classroom";

function showTimetable() {
  const assignments = visibleAssignments();
  const conflicts = new Set(timetable.conflicts.flatMap(({ first, second }) => [first, second]));
  const periods = [...new Set(timetable.periods.map(({ start }) => start))].sort();
  const cells = new Map();
  for (const row of assignments) {
    const key = `${row.day} ${row.start}`;
    if (!cells.has(key)) cells.set(key, []);
    cells.get(key).push(row);
  }
  get("schedule").tBodies[0].replaceChildren(...periods.map((time) => {
    const tr = document.createElement("tr");
    const hour = document.createElement("th");
    hour.scope = "row";
    hour.textContent = time;
    tr.append(hour);
    for (const day of days) {
      const cell = tr.insertCell();
      for (const row of cells.get(`${day} ${time}`) || []) {
        const card = document.createElement("article");
        card.className = `meeting ${row.type === "lab" ? "lab" : "lecture"}`;
        card.dataset.session = row.id;
        makeDraggable(card, row.id);
        if (conflicts.has(row.id)) card.classList.add("conflicted");
        const title = document.createElement("strong");
        title.textContent = row.course;
        const details = document.createElement("span");
        details.textContent = `${typeName(row.type)} · ${row.start}–${row.end}`;
        const resources = document.createElement("span");
        resources.textContent = `${row.section} · ${row.room} · ${row.faculty}`;
        card.append(title, details, resources);
        if (conflicts.has(row.id)) {
          const warning = document.createElement("span");
          warning.textContent = "Booking conflict";
          card.append(warning);
        }
        cell.append(card);
      }
    }
    return tr;
  }));
  get("empty").hidden = assignments.length > 0;
  get("export").disabled = assignments.length === 0;
  const problems = timetable.unassigned.filter((row) => view.value === "room" || !filter.value || row[view.value] === filter.value);
  const unassigned = get("unassigned");
  unassigned.hidden = problems.length === 0;
  unassigned.querySelector("ul").replaceChildren(...problems.map((row) => {
    const issue = document.createElement("li");
    issue.textContent = `${row.id} · ${row.section} · ${row.course} (${typeName(row.type)}): ${row.reason}`;
    return issue;
  }));
  const conflictPanel = get("conflict-panel");
  conflictPanel.hidden = timetable.conflicts.length === 0;
  conflictPanel.querySelector("ul").replaceChildren(...timetable.conflicts.map(({ first, second, resource }) => {
    const item = document.createElement("li");
    item.textContent = `${resource} overlaps in ${first} and ${second}.`;
    return item;
  }));
}

function setRooms(keep) {
  const edit = get("room-edit");
  const close = get("close-room");
  for (const select of [edit, close]) {
    const selection = keep ? select.value : "";
    select.replaceChildren(...timetable.rooms.map(({ id, name }) => new Option(`${id} · ${name}`, id)));
    if (select === edit) select.prepend(new Option("Add a new room", ""));
    if ([...select.options].some((option) => option.value === selection)) select.value = selection;
  }
  fillRoomForm();
  setClosurePeriods();
}

function fillRoomForm() {
  const room = timetable.rooms.find(({ id }) => id === get("room-edit").value);
  for (const field of ["id", "name", "type", "capacity", "equipment"]) {
    get(`room-${field}`).value = room?.[field] ?? (field === "type" ? "classroom" : "");
  }
  get("room-id").readOnly = Boolean(room);
}

function setClosurePeriods() {
  const period = get("close-period");
  const options = timetable.periods.filter(({ day }) => day === get("close-day").value).map(({ start }) => start).sort();
  const mode = get("close-mode").value;
  const previous = period.value;
  period.replaceChildren(...(options.length ? options.map((start) => new Option(start, start)) : [new Option("No periods on this day", "")]));
  if (options.includes(previous)) period.value = previous;
  get("close-period-field").hidden = mode !== "period";
  period.disabled = mode !== "period";
  period.required = mode === "period";
  for (const field of ["start", "end"]) {
    get(`close-${field}-field`).hidden = mode !== "range";
    get(`close-${field}`).disabled = mode !== "range";
    get(`close-${field}`).required = mode === "range";
  }
}

const percentage = (n, d) => d ? 100 * n / d : 0;
const percent = (value) => `${value.toFixed(1)}%`;

function textRow(values) {
  const tr = document.createElement("tr");
  for (const value of values) tr.insertCell().textContent = value;
  return tr;
}

function matrixHeader(table, columns) {
  const row = document.createElement("tr");
  for (const column of columns) {
    const heading = document.createElement("th");
    heading.scope = "col";
    heading.textContent = column;
    row.append(heading);
  }
  table.tHead.replaceChildren(row);
}

function roomRow(room) {
  const row = document.createElement("tr");
  const heading = document.createElement("th");
  heading.scope = "row";
  heading.textContent = room.id;
  heading.title = room.name;
  row.append(heading);
  return row;
}

function setRoomGrid(fresh) {
  const pages = get("grid-rooms");
  const previous = fresh ? 0 : Number(pages.value);
  const options = [];
  for (let i = 0; i < timetable.rooms.length; i += 25) {
    const first = timetable.rooms[i].id;
    const last = timetable.rooms[Math.min(i + 24, timetable.rooms.length - 1)].id;
    options.push(new Option(first === last ? first : `${first} – ${last}`, i));
  }
  pages.replaceChildren(...options);
  pages.value = String(Math.min(previous, Math.max(0, (options.length - 1) * 25)));
  if (fresh) get("grid-day").value = timetable.periods[0]?.day || "Mon";
  renderRoomGrid();
}

function visibleRooms() {
  const start = Number(get("grid-rooms").value);
  return timetable.rooms.slice(start, start + 25);
}

function clearPreview() {
  ++previewVersion;
  previewCell?.classList.remove("checking", "valid-drop", "invalid-drop");
  previewCell = undefined;
}

function makeDraggable(card, id) {
  card.draggable = true;
  card.addEventListener("dragstart", (event) => {
    if (busy) { event.preventDefault(); return; }
    dragged = id;
    event.dataTransfer.effectAllowed = "move";
    event.dataTransfer.setData("text/plain", id);
  });
  card.addEventListener("dragend", () => { dragged = undefined; clearPreview(); });
}

function moveBody(id, cell) {
  return [timetable.revision, id, cell.dataset.room, cell.dataset.day, cell.dataset.start].join("\t");
}

async function previewMove(cell) {
  clearPreview();
  const version = previewVersion;
  previewCell = cell;
  cell.classList.add("checking");
  get("move-status").textContent = "Checking room, time and existing bookings…";
  try {
    const response = await fetch("/api/check-move", {
      method: "POST", headers: { "Content-Type": "application/x-roomsync" }, body: moveBody(dragged, cell),
    });
    const result = await response.json();
    if (version !== previewVersion) return;
    cell.classList.remove("checking");
    cell.classList.add(result.valid ? "valid-drop" : "invalid-drop");
    get("move-status").textContent = result.valid ? "Valid move. Drop to save." : result.error;
  } catch (error) {
    if (version !== previewVersion) return;
    cell.classList.remove("checking");
    cell.classList.add("invalid-drop");
    get("move-status").textContent = error.message;
  }
}

function renderRoomGrid() {
  clearPreview();
  const day = get("grid-day").value;
  const periods = timetable.periods.filter((period) => period.day === day).map(({ start }) => start).sort();
  const table = get("room-grid");
  matrixHeader(table, ["Room", ...periods]);
  const assigned = new Map();
  for (const entry of timetable.assignments) {
    if (entry.day !== day) continue;
    if (!assigned.has(entry.room)) assigned.set(entry.room, []);
    assigned.get(entry.room).push(entry);
  }
  get("move-status").textContent = periods.length ? "" : "No periods are offered on this day.";
  table.tBodies[0].replaceChildren(...visibleRooms().map((room) => {
    const row = roomRow(room);
    for (const start of periods) {
      const cell = row.insertCell();
      Object.assign(cell.dataset, { room: room.id, day, start });
      for (const entry of assigned.get(room.id) ?? []) {
        if (start < entry.start || start >= entry.end) continue;
        const card = document.createElement("div");
        card.className = `meeting ${entry.type}`;
        card.textContent = start === entry.start ? `${entry.course} · ${entry.section}` : `↳ ${entry.id}`;
        if (start === entry.start) makeDraggable(card, entry.id);
        cell.append(card);
      }
    }
    return row;
  }));
}

function showHeatmap() {
  const table = get("heatmap");
  const hours = Array.from({ length: 24 }, (_, hour) => hour)
    .filter((hour) => timetable.rooms.some((room) => room.hours[hour][1]));
  matrixHeader(table, ["Room", ...hours.map((hour) => `${String(hour).padStart(2, "0")}:00`)]);
  table.tBodies[0].replaceChildren(...visibleRooms().map((room) => {
    const row = roomRow(room);
    for (const hour of hours) {
      const [used, available] = room.hours[hour];
      const cell = row.insertCell();
      const value = percentage(used, available);
      cell.textContent = available ? `${Math.round(value)}%` : "—";
      cell.title = `${used} occupied / ${available} available minutes`;
      if (available) cell.style.setProperty("--intensity", `${Math.round(value * .65 + 10)}%`);
    }
    return row;
  }));
}

function showDashboard() {
  showHeatmap();
  get("usage").replaceChildren(...timetable.rooms.map((room) => {
    const line = document.createElement("div");
    line.className = "usage-row";
    const title = document.createElement("span");
    const value = percentage(room.occupied, room.available);
    title.textContent = `${room.id} · ${percent(value)}`;
    const meter = document.createElement("meter");
    meter.min = 0;
    meter.max = 100;
    meter.value = value;
    meter.setAttribute("aria-label", `${room.name} utilization`);
    line.append(title, meter);
    return line;
  }));
  showComparison(timetable.comparisons, "Initial run per strategy.");
}

function showComparison(rows, caption) {
  get("arena-status").textContent = caption;
  get("strategies").replaceChildren(...rows.map((row) => textRow([
    row.name + (row.limited ? " (search limit)" : ""), row.ms.toFixed(3), `${row.placed}/${row.requested}`,
    percent(percentage(row.placed, row.requested)), percent(row.utilization), row.conflicts,
  ])));
  const metrics = [
    ["Execution time", "ms", (row) => row.ms, 3],
    ["Classes placed", "", (row) => row.placed, 0],
    ["Room utilization", "%", (row) => row.utilization, 1, 100],
    ["Conflicts", "", (row) => row.conflicts, 0],
  ];
  get("arena-charts").replaceChildren(...metrics.map(([title, unit, value, decimals, scale]) => {
    const panel = document.createElement("section");
    const heading = document.createElement("h4");
    heading.textContent = title;
    panel.append(heading);
    const max = scale || Math.max(1e-9, ...rows.map(value));
    for (const row of rows) {
      const label = document.createElement("label");
      label.textContent = `${row.name} · ${value(row).toFixed(decimals)}${unit}`;
      const meter = document.createElement("meter");
      meter.max = max;
      meter.value = value(row);
      label.append(meter);
      panel.append(label);
    }
    return panel;
  }));
}

function showRepair(show) {
  get("repair").hidden = !show;
  if (!show) return;
  const { changes, collateral, disruption } = timetable;
  get("repair-summary").textContent = `${changes.length} ${changes.length === 1 ? "change" : "changes"} · ${collateral} other ${collateral === 1 ? "class" : "classes"} moved.`;
  const placement = (entry) => entry ? `${entry.day} ${entry.start}–${entry.end} · ${entry.room}` : "Unassigned";
  get("disruption-scores").replaceChildren(...disruption.map((score, index) => textRow([
    index === 0 ? "Minimal-change repair" : "Full re-solve", score.moved, score.lost, score.added, score.placed,
  ])));
  const changed = new Set(changes.map(({ before }) => before.id));
  const rows = changes.map(({ before, after }) => {
    const row = textRow([`${before.course} · ${before.section} · ${before.id}`, placement(before), placement(after)]);
    row.className = after ? "diff-moved" : "diff-lost";
    return row;
  });
  for (const entry of timetable.assignments) {
    if (changed.has(entry.id)) continue;
    const row = textRow([`${entry.course} · ${entry.section} · ${entry.id}`, placement(entry), placement(entry)]);
    row.className = "diff-unchanged";
    rows.push(row);
  }
  get("repair-body").replaceChildren(...rows);
}

function csvCell(value) {
  const text = /^[=+@\-]/.test(value) ? `'${value}` : value;
  return `"${text.replaceAll('"', '""')}"`;
}

function download() {
  const rows = visibleAssignments().map((row) => [row.day, row.start, row.end, row.course, typeName(row.type), row.section, row.room, row.roomName, row.faculty]);
  rows.unshift(["Day", "Start", "End", "Course", "Type", "Section", "Room ID", "Room", "Faculty"]);
  const contents = rows.map((row) => row.map(csvCell).join(",")).join("\r\n");
  const selection = (filter.value || "all").replace(/[^\w.-]/g, "-");
  saveFile(`roomsync-${view.value}-${selection}.csv`, "\ufeff" + contents, "text/csv;charset=utf-8");
}

form.addEventListener("submit", (event) => {
  event.preventDefault();
  const file = get("workbook").files[0];
  if (file) request("/api/schedule", async () => encodeTables(await readWorkbook(file)), "Generating the timetable…", true);
});
get("sample").addEventListener("click", () => request("/api/schedule", () => encodeTables(sample), "Generating the sample timetable…", true));
get("load-dataset").addEventListener("submit", (event) => {
  event.preventDefault();
  request("/api/dataset", () => get("profile").value, "Loading the dataset…", true);
});
get("generator").addEventListener("submit", (event) => {
  event.preventDefault();
  request("/api/generate", () => `${get("difficulty").value}\t${get("seed").value}`, "Generating seeded data…", true);
});
get("data-import").addEventListener("submit", (event) => {
  event.preventDefault();
  const files = [...get("dataset-files").files];
  if (files.length) request("/api/import", () => readDataset(files), "Importing the dataset…", true);
});
get("data-export").addEventListener("submit", async (event) => {
  event.preventDefault();
  try {
    await exportDataset(get("dataset-export-type").value);
    status.removeAttribute("data-error");
    status.textContent = "Dataset export ready.";
  } catch (error) {
    status.dataset.error = "";
    status.textContent = error.message;
  }
});
get("run-all").addEventListener("click", async (event) => {
  const button = event.currentTarget;
  const current = timetable;
  button.disabled = true;
  get("arena-status").textContent = "Benchmarking all three strategies…";
  try {
    const response = await fetch("/api/compare");
    const rows = await response.json();
    if (!response.ok) throw new Error(rows.error);
    if (current === timetable) showComparison(rows, "Mean runtime across five runs per strategy.");
  } catch (error) {
    if (current === timetable) get("arena-status").textContent = error.message;
  } finally {
    button.disabled = false;
  }
});
get("room-edit").addEventListener("change", fillRoomForm);
get("close-mode").addEventListener("change", setClosurePeriods);
get("close-day").addEventListener("change", setClosurePeriods);
get("room-form").addEventListener("submit", (event) => {
  event.preventDefault();
  request("/api/room", () => [get("room-edit").value ? "edit" : "add",
    ...["id", "name", "type", "capacity", "equipment"].map((field) => get(`room-${field}`).value),
  ].join("\t"), "Saving the room and regenerating…");
});
get("closure-form").addEventListener("submit", (event) => {
  event.preventDefault();
  const mode = get("close-mode").value;
  const start = mode === "day" ? "00:00" : get(mode === "range" ? "close-start" : "close-period").value;
  const day = get("close-day").value;
  const end = mode === "day" ? "24:00" : mode === "range" ? get("close-end").value
    : timetable.periods.find((period) => period.day === day && period.start === start)?.end;
  if (!end) return;
  request("/api/closure", () => [get("close-room").value, day, start, end].join("\t"), "Repairing the timetable…");
});
view.addEventListener("change", () => setFilters());
filter.addEventListener("change", showTimetable);
get("export").addEventListener("click", download);
get("print").addEventListener("click", () => window.print());
get("grid-day").addEventListener("change", renderRoomGrid);
get("grid-rooms").addEventListener("change", () => { renderRoomGrid(); showHeatmap(); });
get("room-grid").addEventListener("dragover", (event) => {
  const cell = event.target.closest("td[data-room]");
  if (!dragged || !cell) return;
  event.preventDefault();
  event.dataTransfer.dropEffect = "move";
  if (cell !== previewCell) previewMove(cell);
});
get("room-grid").addEventListener("drop", async (event) => {
  const cell = event.target.closest("td[data-room]");
  if (!dragged || !cell) return;
  event.preventDefault();
  const body = moveBody(dragged, cell);
  dragged = undefined;
  clearPreview();
  await request("/api/move", () => body, "Validating the class move…");
  get("move-status").textContent = status.textContent;
});
request("/api/timetable", null, "Checking for a current timetable…", true);
