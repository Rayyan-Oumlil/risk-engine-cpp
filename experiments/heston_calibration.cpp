// Report 8.4: the Heston model fitted to a real option market, the DAX quotes of 5 July 2002
// (data/raw/DAX_2002-07-05.csv, 13 strikes by 8 expiries). One row per quote: the market's implied
// volatility and the fitted model's. The parameters go to the metadata.

#include <cmath>

#include "harness/experiment.hpp"
#include "riskengine/io/option_quotes.hpp"

using namespace riskengine;

int main(int argc, char** argv) {
    return harness::run("heston_calibration", argc, argv, [](harness::Experiment& exp) {
        constexpr double kSpot = 4468.17;
        const auto quotes = read_option_quotes("data/raw/DAX_2002-07-05.csv");
        const HestonFit fit = calibrate_heston(kSpot, 0.0, quotes, {0.1, 1.0, 0.1, 0.5, -0.5});
        exp.param("market", "DAX index options, 5 July 2002");
        exp.param("spot", kSpot);
        exp.param("dividend", 0.0);
        exp.param("v0", fit.params.v0);
        exp.param("kappa", fit.params.kappa);
        exp.param("theta", fit.params.theta);
        exp.param("xi", fit.params.xi);
        exp.param("rho", fit.params.rho);
        exp.param("rmse", fit.rmse);
        exp.param("iterations", fit.iterations);

        auto csv = exp.csv({"days", "strike", "market_vol", "model_vol"});
        for (std::size_t i = 0; i < quotes.size(); ++i)
            csv.row(static_cast<int>(std::lround(quotes[i].maturity * 365.0)), quotes[i].strike, quotes[i].vol, fit.model_vols[i]);
    });
}
