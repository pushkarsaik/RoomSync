export const schema = {
  Rooms: ["id", "name", "type", "capacity", "equipment"],
  Sections: ["id", "semester", "enrollment"],
  "Teaching Plan": ["section", "course", "faculty", "meetings_per_week", "duration_minutes", "room_type", "equipment"],
  Slots: ["day", "start"],
  Faculty: ["faculty", "day", "start", "end"],
  "Room Availability": ["room", "day", "start", "end"],
};

const memberLimit = 8 * 1024 * 1024;
const tableLimit = 1024 * 1024;
const decoder = new TextDecoder();
const encoder = new TextEncoder();

function archive(buffer) {
  const bytes = new Uint8Array(buffer);
  const view = new DataView(buffer);
  const u16 = (offset) => view.getUint16(offset, true);
  const u32 = (offset) => view.getUint32(offset, true);
  let end = bytes.length - 22;
  const minimum = Math.max(0, end - 65535);
  while (end >= minimum && (u32(end) !== 0x06054b50 || end + 22 + u16(end + 20) !== bytes.length)) end--;
  if (end < minimum || u16(end + 4) !== 0 || u16(end + 6) !== 0 || u16(end + 10) === 0xffff) {
    throw new Error("Choose a standard .xlsx workbook saved by Excel or Google Sheets.");
  }

  const directoryEnd = u32(end + 16) + u32(end + 12);
  const entries = new Map();
  let offset = u32(end + 16);
  if (directoryEnd > end) throw new Error("The workbook archive is incomplete.");
  for (let i = 0; i < u16(end + 10); i++) {
    if (offset + 46 > directoryEnd || u32(offset) !== 0x02014b50) throw new Error("The workbook archive is damaged.");
    const nameLength = u16(offset + 28);
    const next = offset + 46 + nameLength + u16(offset + 30) + u16(offset + 32);
    if (next > directoryEnd) throw new Error("The workbook archive is damaged.");
    const name = decoder.decode(bytes.subarray(offset + 46, offset + 46 + nameLength));
    entries.set(name, {
      method: u16(offset + 10), flags: u16(offset + 8),
      size: u32(offset + 24), compressed: u32(offset + 20), local: u32(offset + 42),
    });
    offset = next;
  }

  return async (name, optional = false) => {
    const entry = entries.get(name);
    if (!entry && optional) return null;
    if (!entry || entry.local + 30 > bytes.length || u32(entry.local) !== 0x04034b50) {
      throw new Error(`Missing workbook part: ${name}`);
    }
    if ((entry.flags & 1) || entry.size > memberLimit) throw new Error("A workbook sheet is encrypted or too large.");
    const start = entry.local + 30 + u16(entry.local + 26) + u16(entry.local + 28);
    const finish = start + entry.compressed;
    if (finish > bytes.length) throw new Error("The workbook archive is incomplete.");
    if (entry.method === 0 && entry.size === entry.compressed) return decoder.decode(bytes.subarray(start, finish));
    if (entry.method !== 8) throw new Error("This workbook uses an unsupported type of compression.");

    const reader = new Blob([bytes.subarray(start, finish)]).stream()
      .pipeThrough(new DecompressionStream("deflate-raw")).getReader();
    const output = new Uint8Array(entry.size);
    let written = 0;
    while (true) {
      const { done, value } = await reader.read();
      if (done) break;
      if (written + value.length > output.length) {
        await reader.cancel();
        throw new Error("A workbook part exceeds its expected size.");
      }
      output.set(value, written);
      written += value.length;
    }
    if (written !== output.length) throw new Error("The workbook archive is incomplete.");
    return decoder.decode(output);
  };
}

function xml(text) {
  const document = new DOMParser().parseFromString(text, "application/xml");
  if (document.getElementsByTagName("parsererror").length) throw new Error("A workbook sheet contains invalid XML.");
  return document;
}

const elements = (parent, name) => [...parent.getElementsByTagNameNS("*", name)];
const children = (parent, name) => [...parent.children].filter((element) => element.localName === name);

function cellText(parent) {
  return children(parent, "t").concat(children(parent, "r").flatMap((run) => children(run, "t")))
    .map((element) => element.textContent).join("");
}

function excelTime(value) {
  if (!/^\d*\.?\d+(e[-+]?\d+)?$/i.test(value)) return value;
  const fraction = Number(value);
  if (fraction < 0 || fraction > 1) return value;
  const minutes = Math.round(fraction * 1440);
  return `${String(Math.floor(minutes / 60)).padStart(2, "0")}:${String(minutes % 60).padStart(2, "0")}`;
}

function isoTime(value) {
  // Some workbook writers store time cells as ISO 8601 instead of day fractions.
  return /^(?:\d{4}-\d{2}-\d{2}T)?(\d{2}:\d{2})(?::00(?:\.0+)?)?$/.exec(value)?.[1] ?? value;
}

function sheetRows(document, sharedStrings, name) {
  const rows = new Map();
  for (const row of elements(document, "row")) {
    const cells = new Map();
    let nextColumn = 0;
    for (const cell of children(row, "c")) {
      const address = cell.getAttribute("r");
      const letters = address?.match(/^[A-Z]+/)?.[0];
      const index = letters ? [...letters].reduce((n, letter) => n * 26 + letter.charCodeAt(0) - 64, 0) - 1 : nextColumn;
      nextColumn = index + 1;
      const kind = cell.getAttribute("t");
      let value = children(cell, "v")[0]?.textContent ?? "";
      if (kind === "s") {
        if (sharedStrings[Number(value)] === undefined || !/^\d+$/.test(value)) {
          throw new Error(`${name} contains an invalid shared cell value.`);
        }
        value = sharedStrings[Number(value)];
      }
      if (kind === "inlineStr") {
        const inline = children(cell, "is")[0];
        value = inline ? cellText(inline) : "";
      }
      cells.set(index, { value: value.trim(), kind });
    }
    const number = Number(row.getAttribute("r") || rows.size + 1);
    if (!Number.isInteger(number) || number < 1 || number > 10000) throw new Error(`${name} exceeds the 10,000-row worksheet limit.`);
    rows.set(number, cells);
  }

  const header = rows.get(1) ?? new Map();
  const columns = schema[name].map((label) => {
    const matches = [...header].filter(([, cell]) => cell.value.toLowerCase() === label);
    if (matches.length !== 1) throw new Error(`${name} needs one “${label}” header in row 1.`);
    return matches[0][0];
  });
  const output = [];
  const lastRow = Math.max(...rows.keys());
  for (let index = 2; index <= lastRow; index++) {
    const row = rows.get(index);
    output.push(columns.map((column, position) => {
      const cell = row?.get(column);
      if (!cell) return "";
      if (cell.kind === "e") throw new Error(`${name}, row ${index} contains an Excel cell error.`);
      if (["start", "end"].includes(schema[name][position])) {
        if (cell.kind === null || cell.kind === "n") return excelTime(cell.value);
        if (cell.kind === "d") return isoTime(cell.value);
      }
      return cell.value;
    }));
  }
  return output;
}

export async function readWorkbook(file) {
  if (!/\.xlsx$/i.test(file.name) || file.size > 10 * 1024 * 1024) {
    throw new Error("Choose an .xlsx workbook of 10 MB or less.");
  }
  const read = archive(await file.arrayBuffer());
  const workbook = xml(await read("xl/workbook.xml"));
  const relations = xml(await read("xl/_rels/workbook.xml.rels"));
  const targets = new Map(elements(relations, "Relationship").map((entry) => [entry.getAttribute("Id"), entry.getAttribute("Target")]));
  const shared = await read("xl/sharedStrings.xml", true);
  const sharedStrings = shared ? elements(xml(shared), "si").map(cellText) : [];
  const sheets = new Map(elements(workbook, "sheet").map((sheet) => [sheet.getAttribute("name"), sheet]));
  const result = {};
  for (const name of Object.keys(schema)) {
    const sheet = sheets.get(name);
    if (!sheet && name === "Room Availability") continue;
    if (!sheet) throw new Error(`The workbook is missing the “${name}” sheet.`);
    const id = [...sheet.attributes].find((attribute) => attribute.localName === "id" && attribute.namespaceURI)?.value;
    const target = targets.get(id);
    if (!target) throw new Error(`The workbook is missing the contents of “${name}”.`);
    const path = new URL(target, "https://workbook.invalid/xl/workbook.xml");
    result[name] = sheetRows(xml(await read(decodeURIComponent(path.pathname.slice(1)))), sharedStrings, name);
  }
  return result;
}

export function encodeTables(tables, headers = schema) {
  const body = Object.entries(tables).map(([name, rows]) => {
    const data = rows.map((row) => row.map((value) => {
      const text = String(value);
      if (/[\x00-\x1f\x7f]/u.test(text)) throw new Error(`${name} contains a line break, tab, or other unsupported character.`);
      return text;
    }).join("\t")).join("\n");
    return `${name}\n${headers[name].join(",")}\n${data}`;
  }).join("\f");
  if (encoder.encode(body).length > tableLimit) {
    throw new Error("Workbook tables exceed the 1 MB upload limit.");
  }
  return body;
}
