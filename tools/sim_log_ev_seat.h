#ifndef SANMA_TOOLS_SIM_LOG_EV_SEAT_H
#define SANMA_TOOLS_SIM_LOG_EV_SEAT_H

#include <cstdint>
#include <iostream>
#include <string>
#include <nlohmann/json.hpp>

// Validate the seat per hanchan. Legacy sim logs have no seat metadata.
template <typename Replay>
bool replayEvLog(std::istream& in, const std::string& path, Replay& replay) {
    replay.evSeat = -1;
    std::string line;
    size_t lineNumber = 0;
    while (std::getline(in, line)) {
        ++lineNumber;
        if (line.empty()) continue;
        const auto ev = nlohmann::json::parse(line);
        const auto type = ev.value("type", "");
        if (type == "start_game") {
            const auto seat = ev.find("ev_seat");
            if (seat == ev.end() || !seat->is_number_integer() ||
                seat->get<std::uint64_t>() > 2) {
                std::cerr << path << ':' << lineNumber
                          << ": start_game requires an integer ev_seat from 0 to 2\n";
                return false;
            }
            replay.evSeat = seat->get<int>();
        } else if (replay.evSeat < 0) {
            std::cerr << path << ':' << lineNumber << ": missing start_game with ev_seat\n";
            return false;
        }
        replay.onEvent(ev);
        if (type == "end_game") replay.evSeat = -1;
    }
    return true;
}

#endif
