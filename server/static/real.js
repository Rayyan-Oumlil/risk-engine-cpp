// The two sections on real markets. Their numbers are the report's, computed by the engine and
// written to report.json by tools/make_page_data.py. Uses $ and ticks from app.js.

const CRASH_NAMES = {
  black_monday_1987: "Black Monday, one day in October 1987",
  october_2008_week: "Financial crisis, one week in October 2008",
  covid_2020_week: "Covid, 6 to 16 March 2020",
};

let expiries = null;

function expiryName(days) {
  return days < 60 ? `${days} days` : `${Math.round(days / 30.4)} months`;
}

function chosenExpiry() {
  return expiries.find((e) => e.days === Number($("expiry").value));
}

function describeStrike([strike, market, model]) {
  const gap = model - market;
  return `Strike ${strike}: market ${market.toFixed(1)}%, Heston ${model.toFixed(1)}% (${gap < 0 ? "−" : "+"}${Math.abs(gap).toFixed(1)} points)`;
}

// Market volatilities as dots, the fitted model as a line. One vertical scale for every expiry,
// so the curve really flattens on screen when it does in the market.
function drawFit() {
  const svg = $("fit");
  const width = svg.clientWidth;
  if (!width || !expiries) return;
  const { quotes } = chosenExpiry();
  const every = expiries.flatMap((e) => e.quotes);
  const vols = every.flatMap((q) => [q[1], q[2]]);
  const [yMin, yMax] = [Math.min(...vols) - 3, Math.max(...vols) + 3];
  const [xMin, xMax] = [Math.min(...every.map((q) => q[0])), Math.max(...every.map((q) => q[0]))];
  const height = 250;
  const [left, right, top, bottom] = [40, 12, 8, 22];
  const x = (strike) => left + ((strike - xMin) / (xMax - xMin)) * (width - left - right);
  const y = (vol) => top + ((yMax - vol) / (yMax - yMin)) * (height - top - bottom);

  const grid = ticks(yMin, yMax, 4).map((v) =>
    `<line class="grid" x1="${left}" x2="${width - right}" y1="${y(v)}" y2="${y(v)}"/><text x="0" y="${y(v) + 4}">${v}%</text>`);
  const marks = ticks(xMin, xMax, 4).map((v) => `<text x="${x(v)}" y="${height - 4}" text-anchor="middle">${v}</text>`);
  const line = `<polyline fill="none" stroke="var(--red)" stroke-width="2" points="${quotes.map((q) => `${x(q[0])},${y(q[2])}`).join(" ")}"/>`;
  const dots = quotes.map((q) => `<circle cx="${x(q[0])}" cy="${y(q[1])}" r="4" fill="var(--ink)" stroke="#fff" stroke-width="1.5"/>`);

  svg.setAttribute("viewBox", `0 0 ${width} ${height}`);
  svg.setAttribute("height", height);
  svg.innerHTML = [...grid, ...marks, `<line id="hair" class="marker" y1="${top}" y2="${height - bottom}" visibility="hidden"/>`, line, ...dots].join("");
  svg.onpointermove = (e) => {
    const at = e.clientX - svg.getBoundingClientRect().left;
    const near = quotes.reduce((a, b) => (Math.abs(x(b[0]) - at) < Math.abs(x(a[0]) - at) ? b : a));
    $("hair").setAttribute("x1", x(near[0]));
    $("hair").setAttribute("x2", x(near[0]));
    $("hair").setAttribute("visibility", "visible");
    $("fitPoint").textContent = describeStrike(near);
  };
  svg.onpointerleave = () => {
    $("hair").setAttribute("visibility", "hidden");
    $("fitPoint").textContent = "";
  };
}

function showExpiry() {
  const { days, gap, quotes } = chosenExpiry();
  $("fitGap").textContent = `${expiryName(days)} before the end: Heston is typically off by ${gap.toFixed(1)} points of volatility.`;
  $("fitRows").innerHTML = quotes.map(([strike, market, model]) =>
    `<tr><td>${strike}</td><td>${market.toFixed(1)}%</td><td>${model.toFixed(1)}%</td><td>${(model - market).toFixed(1).replace("-", "−")}</td></tr>`).join("");
  drawFit();
}

function crashBars({ id, price, vol, loss, priceOnly, volOnly }, longest) {
  const bar = (label, value, total) => `<div class="bar-row${total ? " total" : ""}"><span>${label}</span>
    <span class="track"><i style="--share:${value / longest}"></i><b>${value.toFixed(1)}</b></span></div>`;
  return `<div class="crash"><h3>${CRASH_NAMES[id]}</h3>
    <p class="small">Market ${String(price).replace("-", "−")}%, volatility +${vol} points</p>
    ${bar("Loss", loss, true)}${bar("From price alone", priceOnly)}${bar("From volatility alone", volOnly)}</div>`;
}

async function showReport() {
  try {
    const res = await fetch("/report.json");
    if (!res.ok) throw new Error(`report.json answered ${res.status}`);
    const report = await res.json();
    expiries = report.expiries;
    $("expiry").innerHTML = expiries.map((e) => `<option value="${e.days}">${expiryName(e.days)}</option>`).join("");
    const longest = Math.max(...report.crashes.map((c) => c.loss));
    $("crashes").innerHTML = report.crashes.map((c) => crashBars(c, longest)).join("");
    showExpiry();
    new ResizeObserver(drawFit).observe($("fit").parentElement);
  } catch (e) {
    console.error(e);
    $("real").innerHTML = `<p class="err">These results could not be loaded. Reload the page to try again.</p>`;
  }
}

$("expiry").addEventListener("change", showExpiry);
showReport();
