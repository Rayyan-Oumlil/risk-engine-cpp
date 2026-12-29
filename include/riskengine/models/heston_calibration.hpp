#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#include "riskengine/methods/analytic/implied_vol.hpp"
#include "riskengine/models/heston.hpp"

namespace riskengine {

struct VolQuote {
    double strike;
    double maturity; // years
    double rate;     // zero rate to that maturity
    double vol;      // Black-Scholes implied volatility
};

struct HestonFit {
    HestonParams params;
    std::vector<double> model_vols; // one per quote, in the same order
    double rmse;                    // in volatility: 0.01 is one point
    int iterations;
};

// The Black-Scholes volatility that gives the Heston price, or nothing when the price is too close
// to its lower bound to carry one. The out-of-the-money option is used: its price is all time value.
inline std::optional<double> heston_implied_vol(double spot, double div, const VolQuote& q, const HestonParams& p) {
    const double forward = spot * std::exp((q.rate - div) * q.maturity);
    const OptionType type = q.strike >= forward ? OptionType::Call : OptionType::Put;
    const double price = heston_price(type, spot, q.strike, q.rate, div, q.maturity, p);
    const ImpliedVolResult iv =
        implied_vol({Strike{q.strike}, Maturity{q.maturity}, type}, price, Spot{spot}, Rate{q.rate}, Rate{div});
    return iv.status == ImpliedVolStatus::Ok ? std::optional{iv.vol} : std::nullopt;
}

namespace detail {

constexpr std::size_t kHestonParams = 5;
using HestonVector = std::array<double, kHestonParams>;
using HestonMatrix = std::array<HestonVector, kHestonParams>;

// The search moves in an unbounded space: logarithms keep the variances and speeds positive and
// atanh keeps the correlation inside (-1, 1), so no step can leave the model's domain.
inline HestonVector to_free(const HestonParams& p) {
    return {std::log(p.v0), std::log(p.kappa), std::log(p.theta), std::log(p.xi), std::atanh(p.rho)};
}

inline HestonParams from_free(const HestonVector& x) {
    return {std::exp(x[0]), std::exp(x[1]), std::exp(x[2]), std::exp(x[3]), std::tanh(x[4])};
}

// Solves a x = b for a symmetric positive definite a (Cholesky); nothing when it is not.
inline std::optional<HestonVector> solve_spd(HestonMatrix a, HestonVector b) {
    constexpr std::size_t n = kHestonParams;
    for (std::size_t j = 0; j < n; ++j) {
        for (std::size_t k = 0; k < j; ++k) a[j][j] -= a[j][k] * a[j][k];
        if (!(a[j][j] > 0.0) || !std::isfinite(a[j][j])) return std::nullopt;
        a[j][j] = std::sqrt(a[j][j]);
        for (std::size_t i = j + 1; i < n; ++i) {
            for (std::size_t k = 0; k < j; ++k) a[i][j] -= a[i][k] * a[j][k];
            a[i][j] /= a[j][j];
        }
    }
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t k = 0; k < i; ++k) b[i] -= a[i][k] * b[k];
        b[i] /= a[i][i];
    }
    for (std::size_t i = n; i-- > 0;) {
        for (std::size_t k = i + 1; k < n; ++k) b[i] -= a[k][i] * b[k];
        b[i] /= a[i][i];
    }
    return b;
}

} // namespace detail

// Least-squares fit of the five Heston parameters to quoted implied volatilities, every quote with
// the same weight (Levenberg-Marquardt, finite-difference Jacobian). Fitting volatilities rather
// than prices keeps the short, far-from-the-money options, which are worth almost nothing, in the
// fit. The minimum found is local: `start` matters, and should be a plausible market.
inline HestonFit calibrate_heston(double spot, double div, const std::vector<VolQuote>& quotes, const HestonParams& start) {
    using namespace detail;
    start.validate();
    if (quotes.size() < kHestonParams) throw std::invalid_argument("Heston calibration: needs at least 5 quotes");
    if (!(start.v0 > 0.0 && std::abs(start.rho) < 1.0))
        throw std::invalid_argument("Heston calibration: start needs v0 > 0 and |rho| < 1");

    const auto vols_at = [&](const HestonVector& x) -> std::optional<std::vector<double>> {
        const HestonParams p = from_free(x);
        std::vector<double> vols;
        vols.reserve(quotes.size());
        for (const VolQuote& q : quotes) {
            const auto vol = heston_implied_vol(spot, div, q, p);
            if (!vol) return std::nullopt;
            vols.push_back(*vol);
        }
        return vols;
    };
    const auto squared_error = [&](const std::vector<double>& vols) {
        double sum = 0.0;
        for (std::size_t i = 0; i < quotes.size(); ++i) sum += (vols[i] - quotes[i].vol) * (vols[i] - quotes[i].vol);
        return sum;
    };

    HestonVector x = to_free(start);
    auto first = vols_at(x);
    if (!first) throw std::runtime_error("Heston calibration: the starting point cannot price every quote");
    std::vector<double> vols = std::move(*first);
    double error = squared_error(vols);

    constexpr int kMaxIterations = 100;
    constexpr double kStep = 1e-5, kTolerance = 1e-8, kMaxDamping = 1e12;
    double damping = 1e-3;
    for (int iteration = 1; iteration <= kMaxIterations; ++iteration) {
        std::array<std::vector<double>, kHestonParams> slope; // d vol / d x_j, one per quote
        for (std::size_t j = 0; j < kHestonParams; ++j) {
            HestonVector up = x;
            up[j] += kStep;
            const auto moved = vols_at(up);
            if (!moved) throw std::runtime_error("Heston calibration: a quote lost its volatility near the current point");
            for (std::size_t i = 0; i < quotes.size(); ++i) slope[j].push_back(((*moved)[i] - vols[i]) / kStep);
        }
        HestonMatrix normal{};
        HestonVector descent{};
        for (std::size_t i = 0; i < quotes.size(); ++i)
            for (std::size_t j = 0; j < kHestonParams; ++j) {
                descent[j] -= slope[j][i] * (vols[i] - quotes[i].vol);
                for (std::size_t k = 0; k < kHestonParams; ++k) normal[j][k] += slope[j][i] * slope[k][i];
            }

        // More damping means a shorter step, closer to steepest descent, until one lowers the error.
        bool improved = false;
        double gain = 0.0;
        while (!improved && damping < kMaxDamping) {
            HestonMatrix damped = normal;
            for (std::size_t j = 0; j < kHestonParams; ++j) damped[j][j] += damping * normal[j][j];
            if (const auto step = solve_spd(damped, descent)) {
                HestonVector trial = x;
                for (std::size_t j = 0; j < kHestonParams; ++j) trial[j] += std::clamp((*step)[j], -1.0, 1.0);
                if (auto trial_vols = vols_at(trial)) {
                    const double trial_error = squared_error(*trial_vols);
                    if (trial_error < error) {
                        gain = error - trial_error;
                        x = trial;
                        vols = std::move(*trial_vols);
                        error = trial_error;
                        improved = true;
                    }
                }
            }
            damping = improved ? std::max(damping / 10.0, 1e-12) : damping * 10.0;
        }
        if (!improved || gain <= kTolerance * error || error < 1e-20)
            return {from_free(x), vols, std::sqrt(error / static_cast<double>(quotes.size())), iteration};
    }
    throw std::runtime_error("Heston calibration: no convergence");
}

} // namespace riskengine
