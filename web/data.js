import { encodeTables } from "./workbook.js";

const format = "roomsync-dataset-v1";
const windowColumns = ["room", "day", "start", "end"];
export const columns = {
  rooms: ["id", "name", "type", "capacity", "equipment"],
  sessions: ["id", "course", "faculty", "group", "enrollment", "duration_minutes", "room_type", "equipment", "spread_across_week"],
  slots: ["day", "start"],
  faculty: ["faculty", "day", "start", "end"],
  "room-availability": windowColumns,
  closures: windowColumns,
};
const required = ["rooms", "sessions", "slots", "faculty"];

function parseCsv(text, name) {
  const rows = [];
  let row = [], value = "", quoted = false, closed = false;
  const field = () => { row.push(value); value = ""; closed = false; };
  const line = () => { field(); if (row.some((cell) => cell.trim())) rows.push(row); row = []; };
  for (let index = 0; index < text.length; index++) {
    const character = text[index];
    if (quoted) {
      if (character !== '"') value += character;
      else if (text[index + 1] === '"') { value += '"'; index++; }
      else { quoted = false; closed = true; }
    } else if (character === ",") field();
    else if (character === "\n" || character === "\r") {
      if (character === "\r" && text[index + 1] === "\n") index++;
      line();
    } else if (character === '"' && !value && !closed) quoted = true;
    else if (closed || character === '"') throw new Error(`${name} contains an invalid quoted field.`);
    else value += character;
  }
  if (quoted) throw new Error(`${name} contains an unclosed quoted field.`);
  line();
  const header = rows.shift()?.map((cell) => cell.trim().toLowerCase()) ?? [];
  if (new Set(header).size !== header.length) throw new Error(`${name} contains a duplicate header.`);
  const fields = columns[name].map((column) => {
    const index = header.indexOf(column);
    if (index === -1 && column !== "spread_across_week") throw new Error(`${name} needs a "${column}" column.`);
    return index;
  });
  return rows.map((cells, index) => {
    if (cells.length !== header.length) throw new Error(`${name}, row ${index + 2} has the wrong number of columns.`);
    return fields.map((fieldIndex) => fieldIndex === -1 ? "0" : cells[fieldIndex]);
  });
}

export async function readDataset(files) {
  if (files.reduce((total, file) => total + file.size, 0) > 4 * 1024 * 1024) {
    throw new Error("Dataset files may total up to 4 MB.");
  }
  let tables;
  if (files.length === 1 && /\.json$/i.test(files[0].name)) {
    const data = JSON.parse(await files[0].text());
    if (data?.format !== format || !data.tables || Array.isArray(data.tables) || typeof data.tables !== "object") {
      throw new Error("Choose a RoomSync dataset JSON export.");
    }
    tables = data.tables;
  } else {
    tables = {};
    for (const file of files) {
      const name = file.name.toLowerCase().replace(/\.csv$/, "");
      if (!Object.hasOwn(columns, name) || !/\.csv$/i.test(file.name) || Object.hasOwn(tables, name)) {
        throw new Error(`Unexpected or duplicate dataset file "${file.name}".`);
      }
      tables[name] = parseCsv(await file.text(), name);
    }
  }
  for (const name of required) {
    if (!Object.hasOwn(tables, name)) throw new Error(`The dataset is missing "${name}".`);
  }
  for (const [name, rows] of Object.entries(tables)) {
    if (!Object.hasOwn(columns, name) || !Array.isArray(rows) || rows.some((row) =>
      !Array.isArray(row) || row.length !== columns[name].length ||
      row.some((cell) => typeof cell !== "string" && typeof cell !== "number"))) {
      throw new Error(`Invalid data in table "${name}".`);
    }
  }
  return encodeTables(tables, columns);
}

export function saveFile(name, contents, type) {
  const url = URL.createObjectURL(new Blob([contents], { type }));
  const link = document.createElement("a");
  link.href = url;
  link.download = name;
  link.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

export async function exportDataset(table) {
  const response = await fetch("/api/data");
  const data = await response.json();
  if (!response.ok) throw new Error(data.error);
  if (table === "json") {
    saveFile("roomsync-dataset.json", JSON.stringify(data), "application/json");
  } else {
    const rows = [columns[table], ...data.tables[table]];
    const csv = rows.map((row) => row.map((cell) => `"${cell.replaceAll('"', '""')}"`).join(",")).join("\r\n");
    saveFile(`${table}.csv`, "\ufeff" + csv, "text/csv;charset=utf-8");
  }
}
