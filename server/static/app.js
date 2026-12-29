const $ = (id) => document.getElementById(id);

// Same limits as the engine (server/api.hpp), in the units shown on the page.
const FIELDS = [
  { id: "spot", name: "Price today", min: 0.01, max: 1e6 },
  { id: "strike", name: "Strike", min: 0.01, max: 1e6 },
  { id: "maturity", name: "Years", min: 0.001, max: 100 },
  { id: "vol", name: "Volatility", min: 1, max: 500, unit: "%" },
  { id: "rate", name: "Interest rate", min: -20, max: 100, unit: "%" },
  { id: "dividend", name: "Dividend yield", min: -20, max: 100, unit: "%" },
];
const CHOICES = ["type", "exercise"];

let busy = false;
let shownInputs = null;
let curve = null;

function fmt(x, digits = 4) {
  if (x === null || x === undefined) return "—";
  const text = Number(x).toFixed(digits);
  return /^-0\.?0*$/.test(text) ? text.slice(1) : text;
}

function row(label, value, gap = "") {
  return `<div class="row"><span>${label}</span><span>${value}</span><span class="gap">${gap}</span></div>`;
}

function gapTo(value, base) {
  if (value === null) return "";
  const text = fmt(value - base);
  return text.startsWith("-") ? text.replace("-", "−") : /[1-9]/.test(text) ? `+${text}` : text;
}

function head(title) {
  return `<div class="row head"><h2>${title}</h2><span>price</span><span class="gap">gap</span></div>`;
}

function readInputs() {
  const values = Object.fromEntries(FIELDS.map((f) => [f.id, $(f.id).value.trim()]));
  return { ...values, type: $("type").value, exercise: $("exercise").value };
}

function accepts(field, text) {
  return text !== "" && Number(text) >= field.min && Number(text) <= field.max;
}

function validate(inputs) {
  const bad = FIELDS.find((f) => !accepts(f, inputs[f.id]));
  FIELDS.forEach((f) => $(f.id).setAttribute("aria-invalid", String(bad?.id === f.id)));
  if (!bad) return "";
  const limit = (n) => `${n.toLocaleString("en-US")}${bad.unit ?? ""}`;
  return `${bad.name} must be a number from ${limit(bad.min)} to ${limit(bad.max)}.`;
}

function unusual(inputs) {
  const notes = [];
  const vol = Number(inputs.vol);
  if (vol > 150) notes.push(`A volatility of ${vol}% is far outside normal markets (20 means 20%). The methods can disagree badly here.`);
  if (Math.abs(Number(inputs.rate)) > 25) notes.push("An interest rate beyond 25% is very unusual.");
  if (Number(inputs.maturity) > 30) notes.push("More than 30 years is very unusual for an option.");
  return notes;
}

// The numbers live in the address, so a reload keeps them and a link shares them.
function readAddress() {
  const params = new URLSearchParams(location.search);
  FIELDS.forEach((f) => { if (params.get(f.id) && accepts(f, params.get(f.id))) $(f.id).value = params.get(f.id); });
  CHOICES.forEach((id) => {
    const known = [...$(id).options].some((o) => o.value === params.get(id));
    if (known) $(id).value = params.get(id);
  });
}

function writeAddress(inputs) {
  history.replaceState(null, "", `?${new URLSearchParams(inputs)}`);
}

function toRequest(inputs) {
  return {
    spot: Number(inputs.spot),
    strike: Number(inputs.strike),
    maturity: Number(inputs.maturity),
    vol: Number(inputs.vol) / 100,
    rate: Number(inputs.rate) / 100,
    dividend: Number(inputs.dividend) / 100,
    type: inputs.type,
    exercise: inputs.exercise,
  };
}

async function requestPrice(body) {
  let res;
  let data;
  try {
    res = await fetch("/price", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) });
    data = await res.json();
  } catch (e) {
    console.error(e);
    throw new Error("The pricing server is not answering. Try again in a minute.");
  }
  if (!res.ok) {
    console.error(data.error);
    throw new Error(data.error ?? "The engine could not price these numbers.");
  }
  return data;
}

function markStale() {
  const stale = shownInputs !== null && JSON.stringify(readInputs()) !== shownInputs;
  $("output").classList.toggle("stale", stale);
  $("note").textContent = stale ? "These results are for your previous numbers. Press Price to update." : "";
}

async function price({ reveal }) {
  if (busy) return;
  const inputs = readInputs();
  const problem = validate(inputs);
  $("err").textContent = problem;
  $("warn").textContent = "";
  if (problem) return markStale();

  busy = true;
  $("priceBtn").disabled = true;
  $("priceBtn").textContent = "Pricing…";
  try {
    const data = await requestPrice(toRequest(inputs));
    render(data, inputs);
    $("warn").textContent = [...unusual(inputs), ...data.notes].join(" ");
    shownInputs = JSON.stringify(inputs);
    curve = { rows: data.curve, inputs };
    drawChart();
    if (reveal) writeAddress(inputs);
    if (reveal) revealResults();
  } catch (e) {
    $("err").textContent = e.message;
    if (shownInputs === null) $("output").innerHTML = `<p class="muted">No price yet.</p>`;
  } finally {
    busy = false;
    $("priceBtn").disabled = false;
    $("priceBtn").textContent = "Price";
    markStale();
  }
}

function revealResults() {
  const calm = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
  $("results").scrollIntoView({ behavior: calm ? "auto" : "smooth", block: "start" });
}

function render(d, inputs) {
  const bs = d.black_scholes;
  const trees = d.trees;
  const mc = d.monte_carlo;
  const model = d.model_risk;
  const iv = d.implied_vol_check;
  const american = inputs.exercise === "american";
  const main = american ? trees.american_bbs_richardson : bs.price;
  const kind = `${american ? "American " : ""}${inputs.type}`;
  const years = Number(inputs.maturity) === 1 ? "year" : "years";
  const paths = mc.paths.toLocaleString("en-US");
  const against = (label, value) => row(label, value === null ? "not reliable" : fmt(value), gapTo(value, bs.price));
  const wasOpen = $("output").querySelector("details")?.open;

  $("output").innerHTML = `
    <div class="price"><strong>${main === null ? "No reliable price" : fmt(main)}</strong><span>${kind[0].toUpperCase()}${kind.slice(1)}, strike ${Number(inputs.strike)}, ${Number(inputs.maturity)} ${years}, volatility ${Number(inputs.vol)}%, rate ${Number(inputs.rate)}%</span></div>
    ${head(american ? "If usable only at the end" : "Same model, other methods")}
    ${row("Black-Scholes formula", fmt(bs.price))}
    ${against(`Binomial tree (Leisen-Reimer, ${trees.leisen_reimer.steps.toLocaleString("en-US")} steps)`, trees.leisen_reimer.price)}
    ${against(`Binomial tree (CRR, ${trees.crr.steps.toLocaleString("en-US")} steps)`, trees.crr.price)}
    ${against(`Monte Carlo (${paths} paths, ±${fmt(mc.std_error)})`, mc.reliable ? mc.price : null)}
    ${head(american ? "Other models, usable at the end" : "Other models")}
    ${against("Heston: volatility moves", model.heston_cf)}
    ${against("Merton: prices jump", model.merton_series)}
    <p class="small">Heston and Merton use your volatility; their other settings are fixed examples, not fitted.</p>

    <details${wasOpen ? " open" : ""}>
      <summary>Sensitivities and checks</summary>
      ${row(`Delta: per 1 move in price today`, fmt(bs.delta))}
      ${row("Gamma: how fast delta changes", fmt(bs.gamma))}
      ${row("Vega: per 1 point of volatility", fmt(bs.vega_per_vol_point))}
      ${row("Theta: per day", fmt(bs.theta_per_day))}
      ${row("Rho: per 1.00 change in rate", fmt(bs.rho))}
      ${row("Leisen-Reimer error against formula", trees.leisen_reimer.error_vs_bs === null ? "—" : trees.leisen_reimer.error_vs_bs.toExponential(1))}
      ${row("Monte Carlo distance from formula, in standard errors", fmt(mc.standard_errors_from_bs, 2))}
      ${mc.pathwise_delta ? row("Delta from simulation (pathwise)", `${fmt(mc.pathwise_delta.value)} ± ${fmt(mc.pathwise_delta.std_error)}`) : ""}
      ${row("Volatility recovered from the price", iv.status === "ok" ? `${fmt(iv.recovered_vol * 100, 2)}%` : "cannot be recovered here")}
      ${american ? `<p class="small">Sensitivities and checks are for the European option.</p>` : ""}
    </details>
  `;
}

// Round steps (1, 2 or 5 times a power of ten) that put about `n` marks between lo and hi.
function ticks(lo, hi, n) {
  const rough = (hi - lo) / n;
  const power = 10 ** Math.floor(Math.log10(rough));
  const step = [1, 2, 5, 10].map((m) => m * power).find((v) => v >= rough);
  const first = Math.ceil(lo / step - 1e-9);
  return Array.from({ length: Math.floor(hi / step + 1e-9) - first + 1 }, (_, i) => Number(((first + i) * step).toPrecision(6)));
}

function short(n) {
  return n >= 1000 ? new Intl.NumberFormat("en-US", { notation: "compact", maximumFractionDigits: 1 }).format(n) : String(n);
}

function caption({ type, strike, maturity, spot }) {
  return `${type === "call" ? "Call" : "Put"} on ${Number(spot)}, strike ${Number(strike)}, usable at the end of ${Number(maturity)} ${Number(maturity) === 1 ? "year" : "years"}, by volatility`;
}

// The three models across volatilities, for the numbers just priced.
// Rows: [volatility, Black-Scholes, Heston, Merton]; a model's value is null where it failed.
function drawChart() {
  const svg = $("chart");
  const width = svg.clientWidth;
  if (!width || !curve) return;
  $("caption").textContent = caption(curve.inputs);
  const rows = curve.rows.map(([v, ...prices]) => [v * 100, ...prices]);
  const values = rows.flatMap((r) => r.slice(1)).filter((v) => v !== null);
  const [lo, hi] = [Math.min(...values), Math.max(...values)];
  const pad = (hi - lo || Math.max(hi, 0.01)) * 0.06;
  const [yMin, yMax] = [Math.max(0, lo - pad), hi + pad];
  const [xMin, xMax] = [rows[0][0], rows[rows.length - 1][0]];
  const height = width < 345 ? 220 : 250;
  const [left, right, top, bottom] = [40, 52, 8, 22];
  const x = (vol) => left + ((vol - xMin) / (xMax - xMin)) * (width - left - right);
  const y = (price) => top + ((yMax - price) / (yMax - yMin)) * (height - top - bottom);

  const grid = ticks(yMin, yMax, 4).map((p) =>
    `<line class="grid" x1="${left}" x2="${width - right}" y1="${y(p)}" y2="${y(p)}"/><text x="0" y="${y(p) + 4}">${short(p)}</text>`);
  const marks = ticks(xMin, xMax, 4).map((v) =>
    `<text x="${x(v)}" y="${height - 4}" text-anchor="middle">${v}%</text>`);
  const at = x(Number(curve.inputs.vol));
  const marker = `<line class="marker" x1="${at}" x2="${at}" y1="${top}" y2="${height - bottom}"/>`;

  const series = [[3, "var(--green)", "Merton"], [1, "var(--ink)", "B-S"], [2, "var(--red)", "Heston"]]
    .map(([i, color, name]) => ({ color, name, points: rows.filter((r) => r[i] !== null).map((r) => [x(r[0]), y(r[i])]) }))
    .filter((line) => line.points.length > 0);
  const lines = series.map(({ color, points }) =>
    `<polyline fill="none" stroke="${color}" stroke-width="1.75" points="${points.map((p) => p.join(",")).join(" ")}"/>`);

  // Names sit at the end of their line, pushed apart so they never overlap.
  let previous = -Infinity;
  const names = series
    .map(({ color, name, points }) => ({ color, name, end: points[points.length - 1][1] }))
    .sort((a, b) => a.end - b.end)
    .map(({ color, name, end }, i, all) => {
      previous = Math.max(previous + 12, Math.min(end + 4, height - bottom - 12 * (all.length - 1 - i)), 12);
      return `<text x="${width - right + 6}" y="${previous}" style="fill:${color}">${name}</text>`;
    });

  svg.setAttribute("viewBox", `0 0 ${width} ${height}`);
  svg.setAttribute("height", height);
  svg.innerHTML = [...grid, ...marks, marker, ...lines, ...names].join("");
}

new ResizeObserver(drawChart).observe($("chart").parentElement);

$("form").addEventListener("submit", (e) => { e.preventDefault(); price({ reveal: true }); });
$("form").addEventListener("input", markStale);
readAddress();
price({ reveal: false });
