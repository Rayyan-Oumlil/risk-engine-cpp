#include <cmath>
#include <string>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "api.hpp"

using riskengine::api::BadRequest;
using riskengine::api::json;
namespace api = riskengine::api;

namespace {

json example() { return {{"spot", 100}, {"strike", 100}, {"maturity", 1}, {"vol", 0.2}, {"rate", 0.05}}; }

json with(json changes) {
    json body = example();
    body.update(changes);
    body["mc_paths"] = 4096;
    return body;
}

std::string refusal(const json& body) {
    try {
        api::price(body);
    } catch (const BadRequest& e) {
        return e.what();
    }
    return "accepted";
}

} // namespace

TEST_CASE("the example prices by every method, with nothing to warn about", "[api]") {
    const json out = api::price(example());
    CHECK(std::abs(out["black_scholes"]["price"].get<double>() - 10.4506) < 1e-4);
    CHECK(std::abs(out["trees"]["leisen_reimer"]["price"].get<double>() - 10.4506) < 1e-4);
    CHECK(std::abs(out["monte_carlo"]["price"].get<double>() - 10.4506) < 0.1);
    CHECK(std::abs(out["model_risk"]["heston_cf"].get<double>() - 10.3942) < 1e-4);
    CHECK(out["notes"].empty());
}

TEST_CASE("bad requests are refused by name", "[api]") {
    CHECK(refusal(with({{"spot", 0}})) == "spot must be a number from 0.01 to 1000000.");
    CHECK(refusal(with({{"spot", "100"}})) == "spot must be a number from 0.01 to 1000000.");
    CHECK(refusal(with({{"spot", 1e300}})).starts_with("spot must"));
    CHECK(refusal(with({{"strike", -5}})).starts_with("strike must"));
    CHECK(refusal(with({{"vol", 1e4}})).starts_with("vol must"));
    CHECK(refusal(with({{"vol", 1e-4}})).starts_with("vol must"));
    CHECK(refusal(with({{"rate", 10}})).starts_with("rate must"));
    CHECK(refusal(with({{"maturity", 1000}})).starts_with("maturity must"));
    CHECK(refusal(with({{"type", "banana"}})) == "type must be \"call\" or \"put\".");
    CHECK(refusal(with({{"exercise", 3}})).starts_with("exercise must"));
    CHECK(refusal(with({{"tree_steps", 1e9}})).starts_with("tree_steps must"));
    CHECK(refusal(with({{"tree_steps", 50000}})) == "tree_steps must be a whole number from 1 to 20000.");
    CHECK(refusal(json{{"strike", 100}}) == "spot is missing.");
    CHECK_THROWS_AS(api::parse_body("{oops"), BadRequest);
    CHECK_THROWS_AS(api::parse_body("[1]"), BadRequest);
}

TEST_CASE("no method shows an impossible price at the edges of the accepted range", "[api]") {
    const double spot = GENERATE(0.01, 100.0, 1e6);
    const double strike = GENERATE(0.01, 100.0, 1e6);
    const double vol = GENERATE(0.01, 0.2, 5.0);
    const double rate = GENERATE(-0.2, 0.05, 1.0);
    const double maturity = GENERATE(0.001, 1.0, 100.0);
    const std::string type = GENERATE("call", "put");
    CAPTURE(spot, strike, vol, rate, maturity, type);
    api::Inputs in = api::read_inputs(with({{"spot", spot}, {"strike", strike}, {"vol", vol}, {"rate", rate},
                                            {"maturity", maturity}, {"type", type}}));
    const api::Range bounds = in.bounds(riskengine::Exercise::European);
    for (const json& price : {api::heston_or_null(in, vol), api::merton_or_null(in, vol)}) {
        if (price.is_null()) continue;
        CHECK(price.get<double>() >= bounds.lo);
        CHECK(price.get<double>() <= bounds.hi);
    }
}

TEST_CASE("a method that cannot answer is null and explained", "[api]") {
    // 1% volatility against a 100% rate: the up probability of a CRR tree leaves (0, 1).
    const json trees = api::price(with({{"vol", 0.01}, {"rate", 1.0}, {"maturity", 50}}));
    CHECK(trees["trees"]["crr"]["price"].is_null());
    CHECK(trees["trees"]["crr"]["error_vs_bs"].is_null());
    CHECK(trees["notes"].dump().find("tree cannot price") != std::string::npos);

    const json wild = api::price(with({{"vol", 5.0}}));
    CHECK_FALSE(wild["monte_carlo"]["reliable"].get<bool>());
    CHECK(wild["notes"].dump().find("simulation is not reliable") != std::string::npos);
    CHECK(api::price(with({{"vol", 5.0}, {"type", "put"}}))["monte_carlo"]["reliable"].get<bool>());
}

TEST_CASE("American exercise accepts any step count and is worth at least European", "[api]") {
    const json out = api::price(with({{"type", "put"}, {"exercise", "american"}, {"american_steps", 1001}}));
    CHECK(out["trees"]["american_bbs_richardson"].get<double>() > out["black_scholes"]["price"].get<double>());
}

TEST_CASE("the curve covers the requested volatility and follows the request", "[api]") {
    const json put = api::price(with({{"type", "put"}, {"strike", 80}, {"vol", 0.9}}));
    CHECK(put["curve"].front()[0].get<double>() <= 0.05);
    CHECK(put["curve"].back()[0].get<double>() > 0.9);
    CHECK(put["curve"].front()[1].get<double>() < 0.01); // an 80 put at 5% volatility is nearly worthless
}

TEST_CASE("value at risk refuses a negative deviation and an impossible confidence", "[api]") {
    CHECK(std::abs(api::value_at_risk({{"std_loss", 1}})["var"].get<double>() - 2.32635) < 1e-4);
    CHECK_THROWS_AS(api::value_at_risk({{"std_loss", -1}}), BadRequest);
    CHECK_THROWS_AS(api::value_at_risk({{"std_loss", 1}, {"confidence", 2}}), BadRequest);
}
