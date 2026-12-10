const get = (id) => document.getElementById(`lab-${id}`);
const graph = get("graph");
const fastDelay = 32;
const fastFrameBudget = 160;
const slotLightness = [42, 52, 62, 34, 69, 47];
let trace, timer, cursor, counters, choices, circles, highlightedNode, requestVersion = 0;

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
  get("status").removeAttribute("data-state");
  get("status").textContent = "Load the trace to replay graph coloring and room search.";
  get("load").disabled = false;
  for (const id of ["play", "step", "reset"]) get(id).disabled = true;
}

function rewind() {
  pause();
  cursor = 0;
  counters = { explore: 0, backtrack: 0, prune: 0 };
  choices = new Map();
  highlightedNode = undefined;
  for (const [index, node] of circles.entries()) {
    node.setAttribute("fill", "#a9b4c8");
    node.setAttribute("stroke", "none");
    node.querySelector("title").textContent = trace.nodes[index].id + " / " + trace.nodes[index].course;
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

function describe([, , index, slot, room]) {
  return [trace.nodes[index]?.id, trace.slots[slot], trace.rooms[room]].filter(Boolean).join(" · ");
}

function advance(count) {
  const end = Math.min(cursor + count, trace.events.length);
  if (cursor >= end) return false;

  let choicesChanged = false;
  while (cursor < end) {
    const event = trace.events[cursor++];
    const [kind, depth, index, slot] = event;
    if (Object.hasOwn(counters, kind)) counters[kind]++;
    if ((kind === "color" || kind === "assign") && circles[index]) {
      const node = circles[index];
      node.setAttribute("fill", "hsl(229 55% " + slotLightness[slot % slotLightness.length] + "%)");
      node.querySelector("title").textContent = trace.nodes[index].id + " / " + trace.slots[slot];
    }
    if (kind === "assign") {
      choices.set(depth, describe(event));
      choicesChanged = true;
    } else if (kind === "backtrack") {
      choicesChanged = choices.delete(depth) || choicesChanged;
    }
  }

  const current = trace.events[cursor - 1];
  const [kind, depth, index] = current;
  highlightedNode?.setAttribute("stroke", "none");
  highlightedNode = kind === "backtrack" || kind === "conflict" ? circles[index] : undefined;
  highlightedNode?.setAttribute("stroke", "#9d2840");
  const description = describe(current);
  const label = cursor + "/" + trace.events.length + " · " + kind;
  get("event").textContent = description ? label + " · " + description : label;
  if (choicesChanged) {
    get("stack").replaceChildren(...Array.from(choices.values(), (choice) => {
      const item = document.createElement("li");
      item.textContent = choice;
      return item;
    }));
  }
  showCounters(depth);
  return cursor < trace.events.length;
}

function play() {
  const speed = get("speed").value;
  const fast = speed === "fast";
  // Long traces advance in batches. Step always advances exactly one event.
  const count = fast ? Math.ceil(trace.events.length / fastFrameBudget) : 1;
  if (!advance(count)) {
    pause();
    return;
  }
  timer = setTimeout(play, fast ? fastDelay : Number(speed));
}

get("load").addEventListener("click", async () => {
  const version = ++requestVersion;
  pause();
  get("load").disabled = true;
  get("status").removeAttribute("data-state");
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
    if (version === requestVersion) {
      get("status").dataset.state = "error";
      get("status").textContent = error.message;
    }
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
get("step").addEventListener("click", () => { pause(); advance(1); });
get("reset").addEventListener("click", rewind);
