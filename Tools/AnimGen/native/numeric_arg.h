#pragma once
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace model {
inline double finiteNumber(const std::string& input, const char* argument) {
    size_t end = 0;
    double value;
    try {
        value = std::stod(input, &end);
    } catch (const std::invalid_argument&) {
        throw std::runtime_error(std::string("Invalid ") + argument + ": " + input);
    } catch (const std::out_of_range&) {
        throw std::runtime_error(std::string("Out of range ") + argument + ": " + input);
    }
    if (end != input.size() || !std::isfinite(value))
        throw std::runtime_error(std::string("Invalid ") + argument + ": " + input);
    return value;
}

inline std::pair<double, double> finitePair(const std::string& input, const char* argument) {
    const size_t comma = input.find(',');
    if (comma == std::string::npos)
        throw std::runtime_error(std::string("Expected two values for ") + argument);
    return {finiteNumber(input.substr(0, comma), argument), finiteNumber(input.substr(comma + 1), argument)};
}
}
