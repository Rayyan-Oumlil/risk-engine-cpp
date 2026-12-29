#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "riskengine/io/option_quotes.hpp"
#include "sha256.hpp"

using namespace riskengine;
using Catch::Matchers::WithinAbs;

namespace {

const std::filesystem::path kDax = std::filesystem::path(RISKENGINE_DATA_DIR) / "DAX_2002-07-05.csv";
constexpr double kDaxSpot = 4468.17;
constexpr HestonParams kStart{0.1, 1.0, 0.1, 0.5, -0.5};

} // namespace

TEST_CASE("Heston calibration recovers the parameters behind a surface, from two starts", "[heston][calibration]") {
    const HestonParams truth{0.09, 1.8, 0.06, 0.6, -0.65};
    std::vector<VolQuote> quotes;
    for (double t : {0.1, 0.5, 1.0, 2.0})
        for (double k : {80.0, 90.0, 100.0, 110.0, 120.0}) {
            const VolQuote q{k, t, 0.03, 0.0};
            quotes.push_back({k, t, 0.03, heston_implied_vol(100.0, 0.01, q, truth).value()});
        }
    for (const HestonParams& start : {kStart, HestonParams{0.04, 3.0, 0.04, 0.3, -0.2}}) {
        const HestonFit fit = calibrate_heston(100.0, 0.01, quotes, start);
        CHECK(fit.rmse < 1e-7);
        CHECK_THAT(fit.params.v0, WithinAbs(truth.v0, 1e-4));
        CHECK_THAT(fit.params.kappa, WithinAbs(truth.kappa, 1e-3));
        CHECK_THAT(fit.params.theta, WithinAbs(truth.theta, 1e-4));
        CHECK_THAT(fit.params.xi, WithinAbs(truth.xi, 1e-3));
        CHECK_THAT(fit.params.rho, WithinAbs(truth.rho, 1e-3));
    }
}

// Sepp (2003) and QuantLib's testDAXCalibration both report a sum of squared errors of 177.2, in
// squared volatility points. QuantLib rounds expiries to weeks and reads the rates off the curve.
TEST_CASE("Heston calibration reaches the published fit of the DAX quotes", "[heston][calibration]") {
    std::vector<VolQuote> quotes = read_option_quotes(kDax);
    REQUIRE(quotes.size() == 104);
    std::vector<std::array<double, 2>> curve{{0.0, 0.0357}};
    for (const VolQuote& q : quotes)
        if (q.maturity > curve.back()[0]) curve.push_back({q.maturity, q.rate});
    for (VolQuote& q : quotes) {
        q.maturity = std::floor((q.maturity * 365.0 + 3.0) / 7.0) * 7.0 / 365.0;
        const auto hi = std::find_if(curve.begin() + 1, curve.end() - 1, [&](const auto& c) { return c[0] >= q.maturity; });
        const auto lo = hi - 1;
        q.rate = (*lo)[1] + ((*hi)[1] - (*lo)[1]) * (q.maturity - (*lo)[0]) / ((*hi)[0] - (*lo)[0]);
    }
    const HestonFit fit = calibrate_heston(kDaxSpot, 0.0, quotes, kStart);
    const double sum = fit.rmse * fit.rmse * 1e4 * static_cast<double>(quotes.size());
    CAPTURE(fit.params.v0, fit.params.kappa, fit.params.theta, fit.params.xi, fit.params.rho, fit.iterations);
    CHECK_THAT(sum, WithinAbs(177.2, 1.0));
}

TEST_CASE("Heston calibration refuses what it cannot fit", "[heston][calibration]") {
    const std::vector<VolQuote> few(4, VolQuote{100.0, 1.0, 0.0, 0.2});
    CHECK_THROWS_AS(calibrate_heston(100.0, 0.0, few, kStart), std::invalid_argument);
    CHECK_THROWS_AS(calibrate_heston(100.0, 0.0, std::vector<VolQuote>(5, few[0]), {0.0, 1.0, 0.1, 0.5, -0.5}),
                    std::invalid_argument);
}

TEST_CASE("Option quote files: malformed input is an error, and the DAX file matches its manifest", "[calibration][data]") {
    const auto path = std::filesystem::temp_directory_path() / "riskengine_quotes_test.csv";
    for (const char* bad : {"strike,days\n100,10\n", "strike,days,rate,implied_vol\n100,10,0.03\n",
                            "strike,days,rate,implied_vol\n100,10,0.03,0.2x\n", "strike,days,rate,implied_vol\n100,10,0.03,-0.2\n"}) {
        std::ofstream(path, std::ios::binary) << bad;
        CHECK_THROWS_AS(read_option_quotes(path), std::runtime_error);
    }
    std::filesystem::remove(path);
    CHECK_THROWS_AS(read_option_quotes(path), std::runtime_error);

    const auto slurp = [](const std::filesystem::path& p) {
        std::ostringstream text;
        text << std::ifstream(p, std::ios::binary).rdbuf();
        return text.str();
    };
    CHECK(slurp(kDax.parent_path() / "manifest.json").find(riskengine::test::sha256_hex(slurp(kDax))) != std::string::npos);
}
