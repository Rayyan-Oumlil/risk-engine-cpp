#pragma once

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "riskengine/models/heston_calibration.hpp"

namespace riskengine {

// Reads "strike,days,rate,implied_vol" lines, with expiries in calendar days over 365. Throws on
// anything else, so a damaged file can never be read as a smaller market.
inline std::vector<VolQuote> read_option_quotes(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    std::string line;
    const auto next = [&] {
        if (!std::getline(in, line)) return false;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        return true;
    };
    if (!next() || line != "strike,days,rate,implied_vol")
        throw std::runtime_error(path.string() + ": not an option quote file");
    std::vector<VolQuote> quotes;
    while (next()) {
        if (line.empty()) continue;
        std::istringstream cells(line);
        double strike = 0, days = 0, rate = 0, vol = 0;
        char a = 0, b = 0, c = 0;
        const bool read = static_cast<bool>(cells >> strike >> a >> days >> b >> rate >> c >> vol);
        if (!read || a != ',' || b != ',' || c != ',' || !(cells >> std::ws).eof() || !(strike > 0 && days > 0 && vol > 0))
            throw std::runtime_error(path.string() + ": malformed line '" + line + "'");
        quotes.push_back({strike, days / 365.0, rate, vol});
    }
    return quotes;
}

} // namespace riskengine
