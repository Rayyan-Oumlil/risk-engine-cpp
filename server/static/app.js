const $ = (id) => document.getElementById(id);

const FIELDS = [
  { id: "spot", name: "Price today", positive: true },
  { id: "strike", name: "Fixed price", positive: true },
  { id: "maturity", name: "Years", positive: true },
  { id: "vol", name: "Volatility", positive: true },
  { id: "rate", name: "Interest rate" },
  { id: "dividend", name: "Dividend yield" },
];

let busy = false;
let shownInputs = null;

function fmt(x, digits = 4) {
  if (x === null || x === undefined) return "—";
  const text = Number(x).toFixed(digits);
  return /^-0\.?0*$/.test(text) ? text.slice(1) : text;
}

function row(label, value) {
  return `<div class="row"><span>${label}</span><span>${value}</span></div>`;
}

function readInputs() {
  const values = Object.fromEntries(FIELDS.map((f) => [f.id, $(f.id).value.trim()]));
  return { ...values, type: $("type").value, exercise: $("exercise").value };
}

function validate(inputs) {
  const bad = FIELDS.find((f) => {
    const n = Number(inputs[f.id]);
    return inputs[f.id] === "" || !Number.isFinite(n) || (f.positive && n <= 0);
  });
  FIELDS.forEach((f) => $(f.id).setAttribute("aria-invalid", String(bad?.id === f.id)));
  if (!bad) return "";
  return bad.positive ? `${bad.name} must be a number above 0.` : `${bad.name} must be a number (0 is fine).`;
}

function unusual(inputs) {
  const notes = [];
  const vol = Number(inputs.vol);
  if (vol > 150 || vol < 1) notes.push(`A volatility of ${vol}% is far outside normal markets (20 means 20%). The methods can disagree badly here.`);
  if (Math.abs(Number(inputs.rate)) > 25) notes.push("An interest rate beyond 25% is very unusual.");
  if (Number(inputs.maturity) > 30) notes.push("More than 30 years is very unusual for an option.");
  return notes.join(" ");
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
    throw new Error("The engine could not price these numbers. Try values closer to the example.");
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
  if (problem) return markStale();

  busy = true;
  $("priceBtn").disabled = true;
  $("priceBtn").textContent = "Pricing…";
  try {
    const data = await requestPrice(toRequest(inputs));
    render(data, inputs);
    $("warn").textContent = unusual(inputs);
    shownInputs = JSON.stringify(inputs);
    if (reveal) revealResults();
  } catch (e) {
    $("err").textContent = e.message;
    if (shownInputs === null) $("output").innerHTML = `<p class="what">No price yet.</p>`;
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
  const right = inputs.type === "call" ? "buy" : "sell";
  const when = american ? "at any time within" : "after";
  const years = Number(inputs.maturity) === 1 ? "year" : "years";
  const sensitivities = american ? "European sensitivities" : "Sensitivities";
  const paths = mc.paths.toLocaleString("en-US");
  const wasOpen = $("output").querySelector("details")?.open;

  $("output").innerHTML = `
    <div class="headline">${fmt(main, 2)}</div>
    <p class="what">Fair price today for the right to ${right} at ${Number(inputs.strike)}, ${when} ${Number(inputs.maturity)} ${years}${american ? " (American option, priced on a tree)" : ""}.</p>

    <h2>${american ? "The same option if usable only at the end (European)" : "Checked by other methods"}</h2>
    ${row("Exact formula (Black-Scholes)", fmt(bs.price))}
    ${row("Tree of up and down steps", fmt(trees.leisen_reimer.price))}
    ${row(`Simulation, ${paths} random paths`, `${fmt(mc.price)} ± ${fmt(mc.std_error)}`)}

    <h2 style="margin-top:20px">If the market behaves differently${american ? " (European)" : ""}</h2>
    ${row("Volatility moves (Heston)", fmt(model.heston_cf))}
    ${row("Prices can jump (Merton)", fmt(model.merton_series))}
    <p class="small">Heston and Merton use your volatility, but their other settings are fixed examples, not fitted to your option. Read the gap as an illustration of model risk.</p>

    <details${wasOpen ? " open" : ""}>
      <summary>All the numbers</summary>
      <h2>${sensitivities} (Black-Scholes)</h2>
      ${row("Delta: per 1 move in price today", fmt(bs.delta))}
      ${row("Gamma: how fast delta changes", fmt(bs.gamma))}
      ${row("Vega: per 1 point of volatility", fmt(bs.vega_per_vol_point))}
      ${row("Theta: per day", fmt(bs.theta_per_day))}
      ${row("Rho: per 1.00 change in rate", fmt(bs.rho))}
      <h2>Numerical checks</h2>
      ${row(`Black-Scholes price`, fmt(bs.price, 6))}
      ${row(`CRR tree, ${trees.crr.steps} steps`, fmt(trees.crr.price, 6))}
      ${row("CRR error against formula", fmt(trees.crr.error_vs_bs, 6))}
      ${row(`Leisen-Reimer tree, ${trees.leisen_reimer.steps} steps`, fmt(trees.leisen_reimer.price, 6))}
      ${row("Leisen-Reimer error against formula", trees.leisen_reimer.error_vs_bs.toExponential(1))}
      ${american ? row("American price (BBS-Richardson tree)", fmt(trees.american_bbs_richardson, 6)) : ""}
      ${row("Simulation distance from formula, in standard errors", fmt(mc.standard_errors_from_bs, 2))}
      ${mc.pathwise_delta ? row("Delta from simulation (pathwise)", `${fmt(mc.pathwise_delta.value)} ± ${fmt(mc.pathwise_delta.std_error)}`) : ""}
      ${row("Volatility recovered from the price", iv.status === "ok" ? `${fmt(iv.recovered_vol * 100, 2)}%` : "cannot be recovered here")}
    </details>
  `;
}

// The example's price under three models for volatility 5% to 60%, computed by this
// engine (POST /price: call, spot 100, strike 100, 1 year, rate 5%, no dividend).
// Rows: [volatility %, Black-Scholes, Heston, Merton].
const CURVE = [[5,5.2833,5.4637,7.5698],[6,5.5399,5.7003,7.6643],[7,5.8288,5.9645,7.7995],[8,6.1399,6.2508,7.9709],[9,6.4667,6.5548,8.1726],[10,6.805,6.8725,8.3995],[11,7.1518,7.2011,8.6471],[12,7.5051,7.5382,8.9118],[13,7.8636,7.8821,9.1908],[14,8.226,8.2314,9.4817],[15,8.5917,8.585,9.7827],[16,8.9599,8.942,10.0922],[17,9.3303,9.302,10.409],[18,9.7023,9.6642,10.7321],[19,10.0759,10.0284,11.0607],[20,10.4506,10.3942,11.394],[21,10.8263,10.7613,11.7314],[22,11.2028,11.1296,12.0725],[23,11.58,11.4988,12.4168],[24,11.9578,11.8687,12.7639],[25,12.336,12.2393,13.1135],[26,12.7146,12.6105,13.4653],[27,13.0935,12.9821,13.8191],[28,13.4726,13.354,14.1746],[29,13.8519,13.7263,14.5317],[30,14.2313,14.0987,14.8902],[31,14.6107,14.4714,15.2499],[32,14.9902,14.8441,15.6107],[33,15.3697,15.2169,15.9725],[34,15.7491,15.5898,16.3351],[35,16.1284,15.9626,16.6986],[36,16.5077,16.3354,17.0626],[37,16.8868,16.7082,17.4273],[38,17.2657,17.0808,17.7925],[39,17.6444,17.4533,18.1581],[40,18.023,17.8257,18.5241],[41,18.4013,18.1978,18.8905],[42,18.7793,18.5698,19.2571],[43,19.1571,18.9415,19.6239],[44,19.5346,19.313,19.9908],[45,19.9118,19.6843,20.3579],[46,20.2886,20.0553,20.7251],[47,20.6652,20.426,21.0923],[48,21.0414,20.7963,21.4595],[49,21.4172,21.1664,21.8266],[50,21.7926,21.5361,22.1938],[51,22.1676,21.9054,22.5608],[52,22.5423,22.2744,22.9276],[53,22.9165,22.643,23.2944],[54,23.2903,23.0112,23.6609],[55,23.6636,23.379,24.0273],[56,24.0365,23.7463,24.3934],[57,24.4089,24.1133,24.7593],[58,24.7808,24.4798,25.1249],[59,25.1523,24.8458,25.4902],[60,25.5232,25.2114,25.8552]];

function drawChart() {
  const svg = $("chart");
  const width = svg.clientWidth;
  const height = width < 500 ? 260 : 380;
  const [left, right, top, bottom] = [30, 12, 12, 26];
  const x = (vol) => left + ((vol - 5) / 55) * (width - left - right);
  const y = (price) => top + ((27 - price) / 23) * (height - top - bottom);
  const picked = CURVE[Number($("nerves").value) - 5];
  const series = [[3, "var(--mint)"], [1, "var(--text)"], [2, "var(--coral)"]];

  const grid = [5, 10, 15, 20, 25].map((p) =>
    `<line class="grid" x1="${left}" x2="${width - right}" y1="${y(p)}" y2="${y(p)}"/><text x="0" y="${y(p) + 4}">${p}</text>`);
  const ticks = [5, 20, 40, 60].map((v) =>
    `<text x="${x(v)}" y="${height - 4}" text-anchor="${v === 60 ? "end" : "middle"}">${v}%</text>`);
  const lines = series.map(([i, color]) =>
    `<polyline fill="none" stroke="${color}" stroke-width="4" stroke-linejoin="round" points="${CURVE.map((r) => `${x(r[0])},${y(r[i])}`).join(" ")}"/>`);
  const marker = `<line x1="${x(picked[0])}" x2="${x(picked[0])}" y1="${top}" y2="${height - bottom}" stroke="var(--text)" stroke-dasharray="4 4"/>`;
  const dots = [series[0], series[2], series[1]].map(([i, color]) =>
    `<circle cx="${x(picked[0])}" cy="${y(picked[i])}" r="7" fill="${color}" stroke="var(--bg)" stroke-width="2"/>`);

  svg.setAttribute("viewBox", `0 0 ${width} ${height}`);
  svg.setAttribute("height", height);
  svg.innerHTML = [...grid, ...ticks, ...lines, marker, ...dots].join("");
}

function explore() {
  const [vol, bs, heston, merton] = CURVE[Number($("nerves").value) - 5];
  $("nervesValue").textContent = `${vol}%`;
  $("nerves").setAttribute("aria-valuetext", `${vol}% volatility, price ${bs.toFixed(2)}`);
  $("examplePrice").textContent = bs.toFixed(2);
  $("exampleBs").textContent = bs.toFixed(2);
  $("exampleHeston").textContent = heston.toFixed(2);
  $("exampleMerton").textContent = merton.toFixed(2);
  drawChart();
}

$("nerves").addEventListener("input", explore);
new ResizeObserver(drawChart).observe($("chart").parentElement);
explore();

$("form").addEventListener("submit", (e) => { e.preventDefault(); price({ reveal: true }); });
$("form").addEventListener("input", markStale);
price({ reveal: false });
