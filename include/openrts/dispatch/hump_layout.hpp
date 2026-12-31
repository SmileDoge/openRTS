#pragma once

// The diagram of a hump yard for the console of its duty officer (hump_desk.hpp; docs/native-signalling-
// implementation.md, "The hump"), worked out from the graph (signalling::Hump), whatever the hump: the approach
// tracks in the middle on the left, the bunches above and below them, each track of the yard a row of its own, the
// throat past the tracks on the right to its first signals. A diagram of the same kind as a station's
// (diagram/layout.hpp), drawn and clicked as one; the station's own says which track lies over which and which way
// the cars roll. No ImGui here.

#include <openrts/diagram/layout.hpp>
#include <openrts/signalling/infrastructure.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace openrts::dispatch {

struct HumpDiagram {
    diagram::Layout layout;
    // Where the graph's edges lie on it, from their a to their b (sim::StationView::shapes' like).
    std::map<std::uint32_t, std::vector<diagram::Point>> shapes;
    std::vector<diagram::Point> brakes; // the retarders, by Hump::brakes
    std::vector<diagram::Point> tracks; // over each of Hump::tracks, right of its number: where its cars are counted
    double left = 0.0, right = 0.0;     // the borders of the hump's console, columns
    double top = 0.0, bottom = 0.0;     // ... rows

    // Where a cut on that section is drawn on its way to a track (of Hump::tracks; none: anywhere there).
    [[nodiscard]] std::optional<diagram::Point> place(signalling::SectionId section, std::optional<std::size_t> track) const;

    struct Part { // a section's piece between two switches
        signalling::SectionId section = signalling::SectionId::none;
        std::vector<bool> tracks; // of Hump::tracks: those a cut comes to over it
        diagram::Point middle;
    };
    std::vector<Part> parts;
};

[[nodiscard]] HumpDiagram hump_diagram(const signalling::Infrastructure& in, const signalling::Hump& hump, const diagram::Layout& station);

} // namespace openrts::dispatch
