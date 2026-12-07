const get = (id) => document.getElementById(`lab-${id}`);
const graph = get("graph");
let trace, timer, cursor, counters, choices, circles, requestVersion = 0;

function svg(tag, attributes) {
  const element = document.createElementNS("http://www.w3.org/2000/svg", tag);
  for (const [name, value] of Object.entries(attributes)) element.setAttribute(name, value);
  return element;
}

function pause() {
  clearTimeout(timer);
  timer = undefined;
  get("play").textContent = "Play";
}

export function resetLab() {
  requestVersion++;
  pause();
  trace = undefined;
  get("grid").hidden = true;
  get("status").textContent = "Load the trace to replay graph coloring and room search.";
  get("load").disabled = false;
  for (const id of ["play", "step", "reset"]) get(id).disabled = true;
}

function rewind() {
  pause();
  cursor = 0;
  counters = { explore: 0, backtrack: 0, prune: 0 };
  choices = new Map();
  for (const node of circles) {
    node.setAttribute("fill", "#a6b6ca");
    node.setAttribute("stroke", "none");
  }
  get("event").textContent = "Ready to replay.";
  get("stack").replaceChildren();
  showCounters(0);
}

function showCounters(depth) {
  get("counters").textContent = `Depth ${depth} · ${counters.explore} explored · ${counters.backtrack} backtracks · ${counters.prune} prunes`;
}

function draw() {
  graph.replaceChildren();
  const count = Math.min(trace.nodes.length, 100);
  const points = trace.nodes.slice(0, count).map((_, index) => {
    const angle = index * 2 * Math.PI / count - Math.PI / 2;
    return [325 + 290 * Math.cos(angle), 270 + 230 * Math.sin(angle)];
  });
  for (const [a, b] of trace.edges) {
    const [x1, y1] = points[a];
    const [x2, y2] = points[b];
    graph.append(svg("line", { x1, y1, x2, y2 }));
  }
  circles = points.map(([cx, cy], index) => {
    const node = trace.nodes[index];
    const dot = svg("circle", { cx, cy, r: count > 36 ? 6 : 10, "stroke-width": 4 });
    const title = svg("title", {});
    title.textContent = `${node.id} · ${node.course}`;
    dot.append(title);
    graph.append(dot);
    if (count <= 36) {
      const label = svg("text", { x: cx, y: cy + 24 });
      label.textContent = node.id;
      graph.append(label);
    }
    return dot;
  });
  rewind();
}

function step() {
  if (cursor >= trace.events.length) return false;
  const [kind, depth, index, slot, room] = trace.events[cursor++];
  const node = circles[index];
  for (const circle of circles) circle.setAttribute("stroke", "none");
  if (Object.hasOwn(counters, kind)) counters[kind]++;
  if (kind === "color" || kind === "assign") {
    node?.setAttribute("fill", `hsl(${slot * 137.508 % 360} 76% 52%)`);
  }
  const description = [trace.nodes[index]?.id, trace.slots[slot], trace.rooms[room]].filter(Boolean).join(" · ");
  if (kind === "assign") choices.set(depth, description);
  if (kind === "backtrack") choices.delete(depth);
  if (kind === "backtrack" || kind === "conflict") node?.setAttribute("stroke", "#e04455");
  get("event").textContent = `${cursor}/${trace.events.length} · ${kind}${description ? ` · ${description}` : ""}`;
  get("stack").replaceChildren(...[...choices.values()].map((choice) => {
    const item = document.createElement("li");
    item.textContent = choice;
    return item;
  }));
  showCounters(depth);
  return cursor < trace.events.length;
}

function play() {
  if (!step()) {
    pause();
    return;
  }
  timer = setTimeout(play, Number(get("speed").value));
}

get("load").addEventListener("click", async () => {
  const version = ++requestVersion;
  get("load").disabled = true;
  get("status").textContent = "Recording the search…";
  try {
    const response = await fetch("/api/trace");
    const result = await response.json();
    if (version !== requestVersion) return;
    if (!response.ok) throw new Error(result.error);
    trace = result;
    draw();
    get("grid").hidden = false;
    for (const id of ["play", "step", "reset"]) get(id).disabled = trace.events.length === 0;
    const graphLabel = trace.nodes.length > 100 ? "Graph shows the first 100 classes." : `${trace.nodes.length} class nodes.`;
    get("status").textContent = `${graphLabel} ${trace.events.length} recorded events.${trace.truncated ? " Trace capped at 20,000 events." : ""}`;
  } catch (error) {
    if (version === requestVersion) get("status").textContent = error.message;
  } finally {
    if (version === requestVersion) get("load").disabled = false;
  }
});
get("play").addEventListener("click", () => {
  if (timer !== undefined) { pause(); return; }
  if (cursor === trace.events.length) rewind();
  get("play").textContent = "Pause";
  play();
});
get("step").addEventListener("click", () => { pause(); step(); });
get("reset").addEventListener("click", rewind);
