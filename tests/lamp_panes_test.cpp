// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// A car's lamp behind its own glass is drawn a centimetre in front of it
// (renderer/lamp_panes.hpp): by the ЭП1М's headlight, its pane 9 to 12 cm in
// front of the lamp and slanting; a lamp with no pane over its middle, one
// in front of its glass, one far behind it and a beam's quad standing along
// the pane stay where they are.
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

#include <glm/ext/matrix_transform.hpp>

#include <openrts/renderer/lamp_panes.hpp>

namespace {

using namespace openrts;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

bool close(const float a, const float b) { return std::abs(a - b) < 1e-4f; }

// A pane by its corners, two triangles.
std::vector<glm::vec3> pane(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d) { return {a, b, c, a, c, d}; }

} // namespace

int main() {
    const glm::mat4 still{1.0f};
    const auto lamp = glm::translate(still, {0.0f, 4.43f, 10.321f});
    // The glass from z 10.411 at its top to 10.445 at its foot.
    const auto headlight = pane({-0.29f, 4.202f, 10.445f}, {0.29f, 4.202f, 10.445f}, {0.29f, 4.655f, 10.411f}, {-0.29f, 4.655f, 10.411f});
    const float ahead = renderer::lamp_ahead_of_panes(headlight, lamp, 0.318f);
    check(close(ahead, 0.124f + renderer::lamp_pane_gap), "past the whole slanting pane (" + std::to_string(ahead) + ")");
    // A small lamp clears the glass over itself alone.
    const float small = renderer::lamp_ahead_of_panes(headlight, lamp, 0.01f);
    check(small > 0.09f && small < 0.12f, "a small lamp: the glass over it alone (" + std::to_string(small) + ")");
    // The other end's, turned round.
    auto turned = headlight;
    for (auto& p : turned) p = {-p.x, p.y, -p.z};
    const auto back = glm::rotate(glm::translate(still, {0.0f, 4.43f, -10.321f}), 3.14159265f, glm::vec3{0.0f, 1.0f, 0.0f});
    check(close(renderer::lamp_ahead_of_panes(turned, back, 0.318f), ahead), "the rear cab's as the front one's");
    check(renderer::lamp_ahead_of_panes(turned, lamp, 0.318f) == 0.0f, "the other end's glass is not its own");

    // Drawn nearer to the eye, past the pane, and where it was on the screen.
    const glm::vec3 at{1.0f, 2.0f, 10.0f}, forward{0.0f, 0.0f, 1.0f};
    for (const auto& eye : {glm::vec3{1.0f, 2.0f, 20.0f}, glm::vec3{6.0f, 3.0f, 15.0f}, glm::vec3{-30.0f, 2.0f, 15.0f}}) {
        const auto shown = renderer::lamp_shown(at, forward, 0.1f, eye);
        check(glm::length(glm::cross(glm::normalize(shown.at - eye), glm::normalize(at - eye))) < 1e-4f, "a lamp behind glass: on the line from the eye to its place");
        check(close(shown.scale, glm::distance(shown.at, eye) / glm::distance(at, eye)), "a lamp behind glass: as big on the screen");
    }
    check(close(renderer::lamp_shown(at, forward, 0.1f, {1.0f, 2.0f, 20.0f}).at.z, 10.1f), "seen from its front: as far forward as the pane takes");
    check(close(renderer::lamp_shown(at, forward, 0.1f, {6.0f, 2.0f, 15.0f}).at.z, 10.1f), "seen aslant: past the same pane");
    check(glm::distance(renderer::lamp_shown(at, forward, 0.1f, {-30.0f, 2.0f, 10.1f}).at, at) < 0.31f, "seen along the pane: not far off");
    check(renderer::lamp_shown(at, forward, 0.0f, {6.0f, 2.0f, 15.0f}).at == at, "no glass before it: where it stands");

    check(renderer::lamp_ahead_of_panes({}, lamp, 0.318f) == 0.0f, "no glass: it stays");
    check(renderer::lamp_ahead_of_panes(headlight, glm::translate(still, {1.0f, 4.43f, 10.321f}), 0.8f) == 0.0f,
          "a pane beside its middle is not its own");
    check(renderer::lamp_ahead_of_panes(headlight, glm::translate(still, {0.0f, 4.43f, 10.5f}), 0.318f) == 0.0f,
          "in front of its glass already");
    check(renderer::lamp_ahead_of_panes(headlight, glm::translate(still, {0.0f, 4.43f, 10.1f}), 0.318f) == 0.0f,
          "a lamp in the cab, its window 0.3 m off");
    // A beam's quad turned along the way it shines, cut by the glass.
    const auto beam = glm::rotate(glm::translate(still, {0.0f, 4.43f, 10.43f}), 1.5707963f, glm::vec3{0.0f, 1.0f, 0.0f});
    check(renderer::lamp_ahead_of_panes(headlight, beam, 1.0f) == 0.0f, "a beam's quad standing along the pane's way stays");
    // Two panes, one behind the other: past the frontmost within the reach.
    auto both = headlight;
    for (const auto& p : pane({-0.3f, 4.1f, 10.46f}, {0.3f, 4.1f, 10.46f}, {0.3f, 4.8f, 10.46f}, {-0.3f, 4.8f, 10.46f})) both.push_back(p);
    check(close(renderer::lamp_ahead_of_panes(both, lamp, 0.318f), 0.139f + renderer::lamp_pane_gap), "past the frontmost of two");

    if (failures == 0) std::cout << "lamps behind their glass: ok\n";
    return failures == 0 ? 0 : 1;
}
