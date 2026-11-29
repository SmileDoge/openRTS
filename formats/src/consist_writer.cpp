// Writes .con files for the consist editor. The game reads them through
// parse_consist; the layout follows the files RTS and TSRE produce.

#include "openrts/formats/rolling_stock.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <string_view>

namespace openrts::formats {
namespace {

[[nodiscard]] std::string quote(const std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    out += text;
    out.push_back('"');
    return out;
}

[[nodiscard]] std::string token(const std::string_view text) {
    if (text.find_first_of(" \t\r\n()\"") == std::string_view::npos) return std::string(text);
    return quote(text);
}

[[nodiscard]] std::string number(const double value, const int decimals) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, value);
    return buffer;
}

[[nodiscard]] std::string utf16_file(const std::string_view text) {
    std::string out("\xFF\xFE", 2);
    out.reserve(text.size() * 2 + 2);
    const auto put = [&](const std::uint32_t unit) {
        out.push_back(static_cast<char>(unit & 0xFF));
        out.push_back(static_cast<char>((unit >> 8) & 0xFF));
    };
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        std::uint32_t code = c;
        std::size_t length = 1;
        if (c >= 0xF0) {
            code = c & 0x07u;
            length = 4;
        } else if (c >= 0xE0) {
            code = c & 0x0Fu;
            length = 3;
        } else if (c >= 0xC0) {
            code = c & 0x1Fu;
            length = 2;
        }
        if (i + length > text.size()) length = 1;
        for (std::size_t k = 1; k < length; ++k) code = (code << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3Fu);
        i += length;
        if (code >= 0x10000) {
            code -= 0x10000;
            put(0xD800 + (code >> 10));
            put(0xDC00 + (code & 0x3FF));
        } else {
            put(code);
        }
    }
    return out;
}

} // namespace

std::string write_consist(const ConsistDefinition& consist) {
    std::string out = "SIMISA@@@@@@@@@@JINX0D0t______\r\n\r\nTrain (\r\n\tTrainCfg ( ";
    out += quote(consist.name);
    out += "\r\n\t\tName ( ";
    out += quote(consist.name);
    out += " )\r\n";
    if (consist.serial) out += "\t\tSerial ( " + std::to_string(*consist.serial) + " )\r\n";
    out += "\t\tMaxVelocity ( " + number(consist.max_velocity, 5) + " 1.00000 )\r\n";
    if (consist.next_uid) out += "\t\tNextWagonUID ( " + std::to_string(*consist.next_uid) + " )\r\n";
    if (consist.next_wagon_id) out += "\t\tNextWagonId ( " + std::to_string(*consist.next_wagon_id) + " )\r\n";
    out += "\t\tDurability ( " + number(consist.durability, 5) + " )\r\n";

    for (const auto& entry : consist.entries) {
        const auto indent = entry.engine ? "\t\tEngine (\r\n" : "\t\tWagon (\r\n";
        out += indent;
        out += "\t\t\tUiD ( " + std::to_string(entry.uid) + " )\r\n";
        out += entry.engine ? "\t\t\tEngineData ( " : "\t\t\tWagonData ( ";
        out += token(entry.name);
        out += " ";
        out += token(entry.folder);
        out += " )\r\n";
        if (entry.flipped) out += "\t\t\tFlip ( )\r\n";
        if (entry.cold) out += "\t\t\tCold ( )\r\n";
        if (entry.handbrake) out += "\t\t\tHandbrakePercent ( " + number(*entry.handbrake, 5) + " )\r\n";
        if (entry.place_drag != 0) out += "\t\t\tPlaceDrag ( " + std::to_string(entry.place_drag) + " )\r\n";
        if (entry.shoes[0] != BrakeShoe::unknown) {
            std::string shoes = brake_shoe_name(entry.shoes[0]);
            if (entry.shoes[1] != entry.shoes[0] && entry.shoes[1] != BrakeShoe::unknown) {
                shoes += " ";
                shoes += brake_shoe_name(entry.shoes[1]);
            }
            out += "\t\t\tORTSBrakeShoes ( " + shoes + " )\r\n";
        }
        for (const auto& freight : entry.freight) {
            out += "\t\t\tFreightAnim (\r\n";
            if (!freight.raw.empty()) {
                out += freight.raw;
            } else {
                out += "\t\t\t\tFreightAnimShape ( " + quote(freight.shape) + " " + std::to_string(freight.shape_location) + " )\r\n";
                out += "\t\t\t\tFreightAnimPosition ( " + number(freight.position[0], 5) + " " + number(freight.position[1], 5) + " " +
                       number(freight.position[2], 5) + " )\r\n";
                if (freight.mass != 0.0f) out += "\t\t\t\tFreightAnimMass ( " + number(freight.mass, 5) + " )\r\n";
                if (freight.volume != 0.0f) out += "\t\t\t\tFreightAnimVolume ( " + number(freight.volume, 5) + " )\r\n";
                if (!freight.cargo_type.empty()) out += "\t\t\t\tFreightAnimCargoType ( " + quote(freight.cargo_type) + " )\r\n";
                if (freight.cargo_id != 0) out += "\t\t\t\tFreightAnimCargoID ( " + std::to_string(freight.cargo_id) + " )\r\n";
            }
            out += "\t\t\t)\r\n";
        }
        out += entry.engine ? "\t\t)\r\n" : "\t\t)\r\n";
    }
    out += "\t)\r\n)\r\n";
    return out;
}

bool save_consist(const std::filesystem::path& file, const ConsistDefinition& consist, std::string& error) {
    const auto bytes = utf16_file(write_consist(consist));
    const auto temp = std::filesystem::path(file).concat(".tmp");
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "cannot create " + temp.string();
            return false;
        }
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!out) {
            error = "cannot write " + temp.string();
            std::error_code ignored;
            std::filesystem::remove(temp, ignored);
            return false;
        }
    }
    std::error_code ec;
    if (std::filesystem::exists(file, ec)) {
        auto backup = std::filesystem::path(file);
        backup += ".bak";
        std::filesystem::copy_file(file, backup, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            error = "cannot back up " + std::filesystem::path(file).string() + ": " + ec.message();
            std::filesystem::remove(temp, ec);
            return false;
        }
        std::filesystem::remove(file, ec);
        if (ec) {
            error = "cannot replace " + std::filesystem::path(file).string() + ": " + ec.message();
            std::filesystem::remove(temp, ec);
            return false;
        }
    }
    std::filesystem::rename(temp, file, ec);
    if (ec) {
        error = "cannot rename " + temp.string() + ": " + ec.message();
        return false;
    }
    return true;
}

} // namespace openrts::formats
