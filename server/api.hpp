// The dashboard's two endpoints as plain functions from JSON to JSON, so they can be tested
// without a socket (server/tests/test_api.cpp). server_main.cpp puts them behind HTTP.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <optional>
#include <stdexcept>
#include <string>

#include <nlohmann/json.hpp>

#include "riskengine/methods/analytic/black_scholes.hpp"
#include "riskengine/methods/analytic/implied_vol.hpp"
#include "riskengine/methods/montecarlo/engine.hpp"
#include "riskengine/methods/montecarlo/greeks.hpp"
#include "riskengine/methods/tree/binomial.hpp"
#include "riskengine/models/gbm.hpp"
#include "riskengine/models/heston.hpp"
#include "riskengine/models/merton.hpp"
#include "riskengine/payoffs/vanilla.hpp"
#include "riskengine/risk/var.hpp"

namespace riskengine::api {

using json = nlohmann::json;

// The request is wrong and the message says how, in words that can be shown to a visitor.
struct BadRequest : std::invalid_argument {
    using std::invalid_argument::invalid_argument;
};

struct Range {
    double lo, hi;
};

inline json parse_body(const std::string& text) {
    json body = json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (!body.is_object()) throw BadRequest("The request must be a JSON object.");
    return body;
}

inline double number(const json& body, const char* key, Range range, std::optional<double> fallback = std::nullopt) {
    if (!body.contains(key)) {
        if (fallback) return *fallback;
        throw BadRequest(std::string(key) + " is missing.");
    }
    const json& v = body.at(key);
    if (!v.is_number() || !(v.get<double>() >= range.lo && v.get<double>() <= range.hi)) {
        char text[160];
        std::snprintf(text, sizeof text, "%s must be a number from %.10g to %.10g.", key, range.lo, range.hi);
        throw BadRequest(text);
    }
    return v.get<double>();
}

// Integer in [1, max_value]. The ceiling matters: tree induction is O(n^2) and a simulation's cost
// is its path count, so an unbounded value from a request could hang the server.
inline std::size_t count(const json& body, const char* key, std::size_t fallback, std::size_t max_value) {
    if (!body.contains(key)) return fallback;
    const json& v = body.at(key);
    if (!v.is_number_integer() || v.get<double>() < 1.0 || v.get<double>() > static_cast<double>(max_value))
        throw BadRequest(std::string(key) + " must be a whole number from 1 to " + std::to_string(max_value) + ".");
    return v.get<std::size_t>();
}

// One of two words; anything else is an error rather than a silent default.
inline bool is_second(const json& body, const char* key, const char* first, const char* second) {
    if (!body.contains(key) || body.at(key) == first) return false;
    if (body.at(key) == second) return true;
    throw BadRequest(std::string(key) + " must be \"" + first + "\" or \"" + second + "\".");
}

// Limits no option price can cross without free money. A method whose answer lies outside them has
// failed numerically, whatever it returned.
inline Range price_bounds(OptionType type, Exercise exercise, double s, double k, double r, double q, double t) {
    const double fs = s * std::exp(-q * t), fk = k * std::exp(-r * t);
    const bool call = type == OptionType::Call, american = exercise == Exercise::American;
    const double own = call ? fs : fk, other = call ? fk : fs;
    double lo = std::max(own - other, 0.0), hi = own;
    if (american) {
        lo = std::max(lo, call ? s - k : k - s);
        hi = std::max(hi, call ? s : k);
    }
    const double slack = 1e-6 * std::max({s, k, fs, fk});
    return {lo - slack, hi + slack};
}

// The method's price, or null when it failed or left the bounds. The caller must say so in "notes".
template <class F>
json checked_price(F&& f, Range bounds) {
    try {
        const double price = f();
        if (price >= bounds.lo && price <= bounds.hi) return std::max(price, 0.0);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "method failed: %s\n", e.what());
    }
    return nullptr;
}

inline json minus(const json& a, double b) { return a.is_null() ? json(nullptr) : json(a.get<double>() - b); }

struct Inputs {
    double spot, strike, rate, div, vol, maturity;
    OptionType type;
    Exercise exercise;

    MarketState market() const { return {Spot{spot}, Rate{rate}, Rate{div}, Vol{vol}}; }
    VanillaOption option() const { return {Strike{strike}, Maturity{maturity}, type}; }
    Range bounds(Exercise e) const { return price_bounds(type, e, spot, strike, rate, div, maturity); }
};

inline Inputs read_inputs(const json& body) {
    return {
        .spot = number(body, "spot", {0.01, 1e6}),
        .strike = number(body, "strike", {0.01, 1e6}),
        .rate = number(body, "rate", {-0.2, 1.0}, 0.05),
        .div = number(body, "dividend", {-0.2, 1.0}, 0.0),
        .vol = number(body, "vol", {0.01, 5.0}),
        .maturity = number(body, "maturity", {0.001, 100.0}),
        .type = is_second(body, "type", "call", "put") ? OptionType::Put : OptionType::Call,
        .exercise = is_second(body, "exercise", "european", "american") ? Exercise::American : Exercise::European,
    };
}

// Illustrative settings, not fitted to a market: the models start from the request's volatility.
inline json heston_or_null(const Inputs& in, double vol) {
    const HestonParams p{vol * vol, 2.0, vol * vol, 0.3, -0.7};
    return checked_price([&] { return heston_price(in.type, in.spot, in.strike, in.rate, in.div, in.maturity, p); },
                         in.bounds(Exercise::European));
}

inline json merton_or_null(const Inputs& in, double vol) {
    const MertonParams p{0.25, -0.2, 0.1};
    return checked_price([&] { return merton_price(in.type, in.spot, in.strike, in.rate, in.div, vol, in.maturity, p); },
                         in.bounds(Exercise::European));
}

// Rows of [volatility, Black-Scholes, Heston, Merton] around the request, for the chart.
inline json volatility_curve(const Inputs& in) {
    constexpr int kPoints = 40;
    const double lo = std::min(0.05, in.vol), hi = std::max(0.6, std::min(1.5 * in.vol, 5.0));
    json rows = json::array();
    for (int i = 0; i <= kPoints; ++i) {
        const double vol = lo + (hi - lo) * i / kPoints;
        MarketState market = in.market();
        market.vol = Vol{vol};
        rows.push_back({vol, black_scholes_price(in.option(), market), heston_or_null(in, vol), merton_or_null(in, vol)});
    }
    return rows;
}

inline json tree_prices(const json& body, const Inputs& in, double bs) {
    constexpr std::size_t kMaxSteps = 20'000; // the report's own reference size (Appendix C)
    const unsigned n = static_cast<unsigned>(count(body, "tree_steps", 1000, kMaxSteps));
    const unsigned lr_n = n % 2 == 0 ? n + 1 : n; // Leisen-Reimer requires an odd step count
    const auto price = [&](TreeMethod method, Exercise exercise, unsigned steps) {
        return checked_price([&] { return binomial_price(method, in.option(), exercise, in.market(), steps); },
                             in.bounds(exercise));
    };
    const json crr = price(TreeMethod::Crr, Exercise::European, n);
    const json lr = price(TreeMethod::LeisenReimer, Exercise::European, lr_n);
    json out = {
        {"crr", {{"price", crr}, {"steps", n}, {"error_vs_bs", minus(crr, bs)}}},
        {"leisen_reimer", {{"price", lr}, {"steps", lr_n}, {"error_vs_bs", minus(lr, bs)}}},
    };
    if (in.exercise == Exercise::American) {
        // Richardson extrapolation is clean only when the step count is a multiple of 4 (report 4.2).
        const unsigned steps = (static_cast<unsigned>(count(body, "american_steps", 2000, kMaxSteps)) + 3) / 4 * 4;
        out["american_bbs_richardson"] = price(TreeMethod::BbsRichardson, Exercise::American, steps);
    }
    return out;
}

inline json monte_carlo(const json& body, const Inputs& in, double bs) {
    const std::size_t paths = count(body, "mc_paths", 1 << 18, std::size_t{1} << 22);
    const VanillaPayoff payoff{in.strike, in.type};
    const MonteCarlo<GBM, VanillaPayoff> mc(payoff, Maturity{in.maturity},
                                            MonteCarloConfig{.paths = paths, .threads = 4, .antithetic = true});
    const Estimate est = mc.price(in.market(), SeedKey{2026});
    // A call's value sits in outcomes about sigma sqrt(T) deviations out. Past 2.5, some 200,000 paths
    // hardly visit them: the price comes out far too low and its standard error does not show it.
    const bool reliable = in.type == OptionType::Put || in.vol * std::sqrt(in.maturity) <= 2.5;
    json out = {
        {"price", est.value},
        {"std_error", est.std_error},
        {"paths", paths},
        {"reliable", reliable},
        {"standard_errors_from_bs", est.std_error > 0 ? (est.value - bs) / est.std_error : 0.0},
    };
    if (in.type == OptionType::Call) { // pathwise delta is defined for the vanilla call payoff here
        const Estimate delta = mc_greek(Greek::Delta, GreekMethod::Pathwise, payoff, Maturity{in.maturity}, in.market(),
                                        SeedKey{7}, GreekConfig{.paths = paths, .threads = 4});
        out["pathwise_delta"] = {{"value", delta.value}, {"std_error", delta.std_error}};
    }
    return out;
}

inline json notes(const json& out) {
    json list = json::array();
    const json& trees = out.at("trees");
    if (trees.at("crr").at("price").is_null() || trees.at("leisen_reimer").at("price").is_null() ||
        (trees.contains("american_bbs_richardson") && trees.at("american_bbs_richardson").is_null()))
        list.push_back("A tree cannot price this: over one step the interest rate moves the price more than the volatility does.");
    if (!out.at("monte_carlo").at("reliable").get<bool>())
        list.push_back("The simulation is not reliable here: too few paths reach the rare, very high prices that make up the value.");
    if (out.at("model_risk").at("heston_cf").is_null())
        list.push_back("Heston could not be computed reliably for these numbers.");
    if (out.at("model_risk").at("merton_series").is_null())
        list.push_back("Merton could not be computed reliably for these numbers.");
    return list;
}

inline json price(const json& body) {
    const Inputs in = read_inputs(body);
    const double bs = black_scholes_price(in.option(), in.market());
    const Greeks g = black_scholes_greeks(in.option(), in.market());

    json out;
    out["black_scholes"] = {
        {"price", bs},
        {"delta", g.delta},
        {"gamma", g.gamma},
        {"vega_per_vol_point", vega_per_vol_point(g)},
        {"theta_per_day", theta_per_calendar_day(g)},
        {"rho", g.rho},
    };
    out["trees"] = tree_prices(body, in, bs);
    out["monte_carlo"] = monte_carlo(body, in, bs);
    out["model_risk"] = {{"heston_cf", heston_or_null(in, in.vol)}, {"merton_series", merton_or_null(in, in.vol)}};
    out["curve"] = volatility_curve(in);

    // Implied vol round trip on the Black-Scholes price, as a sanity check on the inputs.
    const ImpliedVolResult iv = implied_vol(in.option(), bs, Spot{in.spot}, Rate{in.rate}, Rate{in.div});
    out["implied_vol_check"] = {{"recovered_vol", iv.vol}, {"status", to_string(iv.status)}};
    out["notes"] = notes(out);
    return out;
}

inline json value_at_risk(const json& body) {
    const double mu = number(body, "mean_loss", {-1e12, 1e12}, 0.0);
    const double sd = number(body, "std_loss", {0.0, 1e12});
    const double alpha = number(body, "confidence", {0.5, 0.99999}, 0.99);
    const RiskMeasures m = normal_var_es(mu, sd, alpha);
    return {{"confidence", alpha}, {"var", m.var}, {"expected_shortfall", m.es}};
}

} // namespace riskengine::api
