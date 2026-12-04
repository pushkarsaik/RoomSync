import { encodeTables, readWorkbook, schema } from "./workbook.js";

const get = (id) => document.getElementById(id);
const form = get("upload");
const status = get("status");
const view = get("view");
const filter = get("filter");
let timetable;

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

async function generate(load) {
  const buttons = [...form.querySelectorAll("button")];
  buttons.forEach((button) => { button.disabled = true; });
  form.setAttribute("aria-busy", "true");
  status.removeAttribute("data-error");
  status.textContent = "Generating the timetable…";
  get("results").hidden = true;
  try {
    const response = await fetch("/api/schedule", {
      method: "POST",
      headers: { "Content-Type": "application/x-roomsync" },
      body: encodeTables(await load()),
    });
    const result = await response.json();
    if (!response.ok) throw new Error(result.error || "The timetable could not be generated.");
    timetable = result;
    view.value = "section";
    setFilters();
    const count = timetable.assignments.length;
    const missing = timetable.unassigned.length;
    get("totals").textContent = `${count} of ${count + missing} sessions scheduled · ${missing} unassigned`;
    get("results").hidden = false;
    status.textContent = "Timetable generated.";
  } catch (error) {
    status.dataset.error = "";
    status.textContent = error.message;
  } finally {
    form.removeAttribute("aria-busy");
    buttons.forEach((button) => { button.disabled = false; });
  }
}

function setFilters() {
  const byRoom = view.value === "room";
  get("filter-label").textContent = byRoom ? "Room" : "Section";
  const groups = [...new Set([...timetable.assignments, ...timetable.unassigned].map((row) => row.section))].sort();
  const options = byRoom
    ? timetable.rooms.map(({ id, name }) => new Option(`${id} · ${name}`, id))
    : groups.map((section) => new Option(section, section));
  filter.replaceChildren(new Option(byRoom ? "All rooms" : "All sections", ""), ...options);
  showTimetable();
}

function visibleAssignments() {
  return timetable.assignments.filter((row) => !filter.value || row[view.value] === filter.value);
}

const typeName = (type) => type === "lab" ? "Lab" : "Classroom";

function showTimetable() {
  const assignments = visibleAssignments();
  get("schedule").tBodies[0].replaceChildren(...assignments.map((row) => {
    const tr = document.createElement("tr");
    const values = [row.day, `${row.start}–${row.end}`, row.course, typeName(row.type), row.section, row.room, row.faculty];
    for (const [index, value] of values.entries()) {
      const cell = tr.insertCell();
      if (index === 3) {
        const tag = document.createElement("span");
        tag.className = row.type === "lab" ? "tag lab" : "tag";
        tag.textContent = value;
        cell.append(tag);
      } else {
        cell.textContent = value;
      }
    }
    return tr;
  }));
  get("empty").hidden = assignments.length > 0;
  get("export").disabled = assignments.length === 0;
  const problems = timetable.unassigned.filter((row) => view.value !== "section" || !filter.value || row.section === filter.value);
  const unassigned = get("unassigned");
  unassigned.hidden = problems.length === 0;
  unassigned.querySelector("ul").replaceChildren(...problems.map((row) => {
    const issue = document.createElement("li");
    issue.textContent = `${row.id} · ${row.section} · ${row.course} (${typeName(row.type)}): ${row.reason}`;
    return issue;
  }));
}

function csvCell(value) {
  const text = /^[=+@\-]/.test(value) ? `'${value}` : value;
  return `"${text.replaceAll('"', '""')}"`;
}

function download() {
  const rows = visibleAssignments().map((row) => [row.day, row.start, row.end, row.course, typeName(row.type), row.section, row.room, row.roomName, row.faculty]);
  rows.unshift(["Day", "Start", "End", "Course", "Type", "Section", "Room ID", "Room", "Faculty"]);
  const contents = rows.map((row) => row.map(csvCell).join(",")).join("\r\n");
  const url = URL.createObjectURL(new Blob(["\ufeff", contents], { type: "text/csv;charset=utf-8" }));
  const link = document.createElement("a");
  const selection = (filter.value || "all").replace(/[^\w.-]/g, "-");
  link.href = url;
  link.download = `roomsync-${view.value}-${selection}.csv`;
  link.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

form.addEventListener("submit", (event) => {
  event.preventDefault();
  const file = get("workbook").files[0];
  if (file) generate(() => readWorkbook(file));
});
get("sample").addEventListener("click", () => generate(() => sample));
view.addEventListener("change", setFilters);
filter.addEventListener("change", showTimetable);
get("export").addEventListener("click", download);
