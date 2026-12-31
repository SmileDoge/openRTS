// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// An alignment's parts (track/parts.hpp): told by its plan, taken apart
// into objects and put together again with the plan, the curvature, the
// cant and the heights as they were, edited with the straights kept on
// their lines, what stands on the track carried over.

#include <openrts/track/items.hpp>
#include <openrts/track/network.hpp>
#include <openrts/track/parts.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <numbers>
#include <string>

#include <glm/gtc/quaternion.hpp>

namespace {

using namespace openrts;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (ok) return;
    ++failures;
    std::cerr << "FAILED: " << what << '\n';
}

std::string text(const double v) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.9g", v);
    return buffer;
}

track::TrackAlignment& put(scene::Scene& scene, const glm::dvec3& at, const double yaw, const std::vector<track::AlignmentPoint>& points,
                           const std::vector<track::ProfilePoint>& profile) {
    auto& object = scene.create("");
    object.transform().position = at;
    object.transform().rotation = glm::angleAxis(static_cast<float>(yaw), glm::vec3(0.0f, 1.0f, 0.0f));
    auto& a = object.add<track::TrackAlignment>();
    a.points = points;
    a.profile = profile;
    return a;
}

// Straight, transition, arc, transition, straight, then a curve to the
// other side with no transition out; vertical curves over the cuts.
const std::vector<track::AlignmentPoint> two_curves{
    {{0.0, 0.0}},
    {{0.0, 600.0}, 800.0, 60.0, 80.0, 90.0f},
    {{500.0, 1100.0}, 600.0, 40.0, 0.0, 120.0f},
    {{500.0, 1700.0}},
};
const std::vector<track::ProfilePoint> hills{{0.0, 0.0}, {300.0, 1.5, 10000.0}, {900.0, -3.0, 20000.0}, {1500.0, 6.0}};

double worst_between(const track::LaidLine& a, const track::LaidLine& b, const char* const what) {
    check(std::abs(a.length - b.length) < 1e-5, std::string(what) + ": as long (" + text(a.length - b.length) + ")");
    const auto at = [](const track::LaidLine& line, const double s) {
        std::size_t i = 0;
        while (i + 1 < line.pieces.size() && line.pieces[i + 1].s <= s) ++i;
        const auto& piece = line.pieces[i];
        const auto pose = track::advance(piece.start, piece.element, s - piece.s);
        const double cant = piece.cant_start + (piece.cant_end - piece.cant_start) * (s - piece.s) / piece.element.length;
        return std::tuple(pose, piece.element.curvature(s - piece.s), cant, track::Profile(line.heights).height(s));
    };
    double worst = 0.0, bend = 0.0, cant = 0.0, turn = 0.0;
    for (double s = 0.3; s < std::min(a.length, b.length); s += 3.7) {
        const auto [pa, ka, ca, ha] = at(a, s);
        const auto [pb, kb, cb, hb] = at(b, s);
        worst = std::max({worst, glm::length(pa.position - pb.position), std::abs(ha - hb)});
        turn = std::max(turn, std::abs(track::wrap_angle(pa.heading - pb.heading)));
        bend = std::max(bend, std::abs(ka - kb));
        cant = std::max(cant, std::abs(ca - cb));
    }
    check(turn < 1e-7, std::string(what) + ": headings (" + text(turn) + ")");
    check(bend < 1e-7, std::string(what) + ": curvature (" + text(bend) + ")");
    check(cant < 1e-2, std::string(what) + ": cant, mm (" + text(cant) + ")");
    return worst;
}

void told() {
    const auto parts = track::alignment_parts(track::plan_alignment(two_curves));
    using K = track::CurvePartKind;
    const K kinds[] = {K::straight, K::transition, K::arc, K::transition, K::straight, K::transition, K::arc, K::straight};
    check(parts.size() == std::size(kinds), "two curves: eight parts (" + std::to_string(parts.size()) + ")");
    if (parts.size() != std::size(kinds)) return;
    for (std::size_t i = 0; i < parts.size(); ++i) check(parts[i].kind == kinds[i], "the kind of part " + std::to_string(i));
    check(parts[1].into && !parts[3].into && parts[5].into, "transitions into the arc and out of it");
    check(std::abs(parts[1].length() - 60.0) < 1e-9 && std::abs(parts[3].length() - 80.0) < 1e-9, "the transitions' lengths");
    check(std::abs(parts[2].radius - 800.0) < 1e-6 && parts[2].side == 1 && std::abs(parts[2].cant - 90.0) < 1e-6, "the first arc to the right");
    check(std::abs(parts[6].radius - 600.0) < 1e-6 && parts[6].side == -1, "the second to the left");
    check(std::abs(parts[1].turn + parts[2].turn + parts[3].turn - 45.0) < 1e-6, "its parts turn as the curve does");
    // An arc of a half circle and more: several points, one part.
    std::vector<track::AlignmentPoint> round{{{0.0, 0.0}}, {{0.0, 200.0}, 200.0}, {{400.0, 200.0}, 200.0}, {{400.0, -100.0}}};
    const auto ring = track::alignment_parts(track::plan_alignment(round));
    check(ring.size() == 2 && ring[0].kind == K::arc && std::abs(ring[0].turn - 180.0) < 1e-6 && ring[0].first_point == 1 && ring[0].last_point == 2,
          "a half circle of two points is one arc (" + std::to_string(ring.size()) + ")");
}

void apart_and_together() {
    for (const double yaw : {0.0, 1.1}) {
        scene::Scene scene;
        const auto& a = put(scene, {1234.5, 101.25, -987.75}, yaw, two_curves, hills);
        const auto line = track::laid_line(a, scene.ordered().front()->transform());
        check(line.has_value(), "the line laid");
        if (!line) return;
        const auto parts = track::alignment_parts(track::plan_alignment(a.points));
        // Each part an alignment of its own, put one after another.
        scene::Scene split;
        std::optional<track::LaidLine> again;
        scene::Object* before = nullptr;
        for (std::size_t i = 0; i < parts.size(); ++i) {
            const auto made = track::as_alignment(*line, parts[i].first, parts[i].last);
            check(made.has_value(), "part " + std::to_string(i) + " an alignment");
            if (!made) return;
            const auto plan = track::plan_alignment(made->points);
            check(plan.issues.empty(), "part " + std::to_string(i) + " without mistakes");
            check(track::alignment_parts(plan).size() == 1 && track::alignment_parts(plan)[0].kind == parts[i].kind, "part " + std::to_string(i) + " alone");
            auto& own = put(split, made->origin, 0.0, made->points, made->profile);
            auto& object = *split.ordered().back();
            const auto its = track::laid_line(own, object.transform());
            check(its.has_value(), "part " + std::to_string(i) + " laid");
            if (!its) return;
            if (before) {
                const auto at = track::object_connectors(*before, {}).at(1).connector, on = track::object_connectors(object, {}).at(0).connector;
                const auto fit = track::joint_fit(at, on);
                // (The second curve goes over into its straight with no transition: so did it whole.)
                const bool jump = i == 7;
                check(fit.gap < 1e-6 && fit.kink < 1e-7 && fit.grade < 1e-7 && (jump || (fit.curvature < 1e-9 && fit.cant < 1e-3)),
                      "the joint before part " + std::to_string(i) + ": gap " + text(fit.gap) + ", kink " + text(fit.kink) + ", grade " + text(fit.grade)
                          + ", curvature " + text(fit.curvature) + ", cant " + text(fit.cant));
                track::join(*before, 1, object, 0);
            }
            before = &object;
            if (!again) again = *its;
            else track::go_on(*again, *its);
        }
        const double off = worst_between(*line, *again, "taken apart");
        check(off < 1e-5, "taken apart: within 10 micrometres (" + text(off) + ")");
        check(again->heights.size() == line->heights.size(),
              "the vertical curves whole again (" + std::to_string(again->heights.size()) + " of " + std::to_string(line->heights.size()) + ")");
        const auto whole = track::as_alignment(*again, 0, again->pieces.size() - 1);
        check(whole && whole->points.size() == two_curves.size(), "one alignment again");
        if (whole)
            for (std::size_t i = 0; i < whole->points.size() && i < two_curves.size(); ++i) {
                const auto& p = whole->points[i];
                check(std::abs(p.radius - two_curves[i].radius) < 1e-3 && std::abs(p.transition_in - two_curves[i].transition_in) < 1e-5
                          && std::abs(p.transition_out - two_curves[i].transition_out) < 1e-5 && std::abs(p.cant - two_curves[i].cant) < 1e-2f,
                      "point " + std::to_string(i) + " as it was");
            }
        // The curve asked for by any of its parts, no farther than its straights.
        std::vector<scene::ObjectId> ids;
        for (const auto* object : split.ordered()) ids.push_back(object->id());
        for (std::size_t i = 0; i < ids.size(); ++i) {
            const auto curve = track::curve_objects(split, ids[i]);
            const std::size_t want = i == 0 ? 1 : i < 4 ? 5 : i == 4 ? 1 : i < 7 ? 4 : 1;
            check(curve && curve->objects.size() == want,
                  "the curve of part " + std::to_string(i) + ": " + std::to_string(curve ? curve->objects.size() : 0) + " objects of " + std::to_string(want));
        }
        const auto all = track::objects_line(split, ids);
        check(all && all->objects.size() == ids.size() && worst_between(*line, all->line, "the chosen ones") < 1e-5, "all of them one line");
        const scene::ObjectId apart[]{ids[0], ids[2]};
        check(!track::objects_line(split, apart), "two not joined are no line");
        // One of them turned round.
        scene::Scene mixed;
        std::vector<scene::ObjectId> two;
        for (int k = 0; k < 2; ++k) {
            const auto half = track::cut_line(*line, k == 0 ? 0.0 : line->length * 0.52, k == 0 ? line->length * 0.52 : line->length);
            const auto sub = k == 1 ? track::turned_round(half) : half;
            const auto made = track::as_alignment(sub, 0, sub.pieces.size() - 1);
            check(made.has_value(), "a half of it");
            if (!made) return;
            put(mixed, made->origin, 0.0, made->points, made->profile);
            two.push_back(mixed.ordered().back()->id());
        }
        track::join(*mixed.find(two[0]), 1, *mixed.find(two[1]), 1);
        const auto both = track::objects_line(mixed, two);
        check(both && both->objects.size() == 2 && both->objects[1].against && worst_between(*line, both->line, "one of them turned round") < 1e-5,
              "one of them turned round");
    }
}

void long_arc() {
    std::vector<track::AlignmentPoint> round{{{0.0, -50.0}}, {{0.0, 300.0}, 300.0, 0.0, 0.0, 60.0f}, {{600.0, 300.0}, 300.0, 0.0, 0.0, 60.0f}, {{600.0, -300.0}}};
    scene::Scene scene;
    const auto& a = put(scene, {0.0, 0.0, 0.0}, 0.0, round, {{0.0, 0.0}, {900.0, 0.0}});
    const auto line = track::laid_line(a, scene.ordered().front()->transform());
    if (!line) return check(false, "a curve of a half circle laid");
    const auto parts = track::alignment_parts(track::plan_alignment(a.points));
    for (const auto& part : parts) {
        const auto made = track::as_alignment(*line, part.first, part.last);
        check(made && track::alignment_parts(track::plan_alignment(made->points)).size() == 1, "a part of a half circle alone");
    }
    check(track::as_alignment(*line, 0, line->pieces.size() - 1).has_value(), "and whole");
}

void edited() {
    const auto was = track::plan_alignment(two_curves);
    const auto parts = track::alignment_parts(was);
    // The first arc's radius: the legs' lines stay, the ends stay.
    auto made = track::edit_part(two_curves, hills, 2, {.radius = 700.0});
    check(made.ok() && made.points[1].radius == 700.0 && made.points[2] == two_curves[2], "the arc's radius");
    if (made.ok()) {
        const auto now = track::plan_alignment(made.points);
        // A place on the last straight is where it was.
        const double s = parts[7].from + 20.0;
        check(glm::length(now.at(made.moved(s)).position - was.at(s).position) < 1e-6, "what stands on a straight stays there");
        check(std::abs(track::Profile(made.profile).height(made.moved(s)) - track::Profile(hills).height(s)) < 0.2, "and about as high");
        check(std::abs(made.profile.back().chainage - (now.length + hills.back().chainage - was.length)) < 1e-6, "the heights as long as it");
    }
    made = track::edit_part(two_curves, hills, 2, {.cant = 60.0});
    check(made.ok() && made.points[1].cant == 60.0f && made.points[2].cant == 120.0f, "the arc's cant alone");
    made = track::edit_part(two_curves, hills, 3, {.length = 50.0});
    check(made.ok() && made.points[1].transition_out == 50.0 && made.points[1].transition_in == 60.0, "one transition's length");
    made = track::edit_part(two_curves, hills, 0, {.length = 400.0});
    check(made.ok() && std::abs(track::alignment_parts(track::plan_alignment(made.points))[0].length() - 400.0) < 1e-9, "the first straight's length");
    if (made.ok()) {
        const auto now = track::plan_alignment(made.points);
        for (const double s : {parts[0].to - 10.0, parts[2].from + 5.0, parts[7].to})
            check(glm::length(now.at(made.moved(s)).position - was.at(s).position) < 1e-6, "the rest of it stays where it was");
        check(std::abs(track::Profile(made.profile).height(made.moved(parts[2].from)) - track::Profile(hills).height(parts[2].from)) < 1e-6, "its heights too");
    }
    made = track::edit_part(two_curves, hills, 7, {.length = 100.0});
    check(made.ok() && std::abs(track::alignment_parts(track::plan_alignment(made.points))[7].length() - 100.0) < 1e-9, "the last straight's length");
    using P = track::PartEditProblem;
    check(track::edit_part(two_curves, hills, 4, {.length = 100.0}).problem == P::inner_straight, "a straight between two curves has its length from them");
    check(track::edit_part(two_curves, hills, 2, {.radius = 9000.0}).problem == P::no_room, "no room for the radius");
    check(track::edit_part(two_curves, hills, 1, {.length = 1500.0}).problem == P::transitions, "transitions too long");
    check(track::edit_part(two_curves, hills, 40, {.radius = 300.0}).problem == P::not_there, "no such part");
    check(track::edit_part(two_curves, hills, 0, {.length = 100.0}, {false, true}).problem == P::held, "a straight joined at its end");
    // An arc with nothing after it: laid on from its start.
    const std::vector<track::AlignmentPoint> open{{{0.0, 0.0}}, {{0.0, 300.0}, 400.0, 50.0, 0.0, 80.0f}, {{0.0, 0.0}}};
    auto line = open;
    {
        // Its last point where the arc ends.
        line[2].position = {300.0, 600.0};
        const auto plan = track::plan_alignment(line);
        const auto& arc = plan.elements[2];
        const auto end = track::advance(arc.start, arc.element, arc.element.length);
        line[2].position = end.position;
    }
    const auto lone = track::alignment_parts(track::plan_alignment(line));
    check(lone.size() == 3 && lone[2].kind == track::CurvePartKind::arc, "a straight, a transition, an arc with nothing after it");
    made = track::edit_part(line, {}, 2, {.radius = 500.0});
    check(made.ok(), "its radius");
    if (made.ok()) {
        const auto now = track::plan_alignment(made.points);
        const auto its = track::alignment_parts(now);
        check(std::abs(its[2].radius - 500.0) < 1e-3 && std::abs(its[2].turn - lone[2].turn) < 1e-6 && std::abs(its[1].length() - 50.0) < 1e-6,
              "the arc turns as much at the new radius");
        check(glm::length(now.elements[1].start.position - track::plan_alignment(line).elements[1].start.position) < 1e-6, "from the same place");
    }
    made = track::edit_part(line, {}, 2, {.length = 120.0});
    check(made.ok() && std::abs(track::alignment_parts(track::plan_alignment(made.points))[2].length() - 120.0) < 1e-6, "and its length");
    check(track::edit_part(line, {}, 2, {.radius = 500.0}, {true, false}).problem == P::no_straight, "joined there: no straight to give way");
    std::vector<track::AlignmentPoint> back(line.rbegin(), line.rend());
    std::swap(back[1].transition_in, back[1].transition_out);
    made = track::edit_part(back, {}, 0, {.radius = 500.0});
    check(made.ok() && glm::length(made.points.back().position - line[0].position) < 1e-6
              && std::abs(track::alignment_parts(track::plan_alignment(made.points))[0].radius - 500.0) < 1e-3,
          "the other way round: laid back from its end");
}

void carried() {
    scene::Scene scene;
    put(scene, {}, 0.0, two_curves, hills);
    const auto track_id = scene.ordered().front()->id();
    auto& other = scene.create("");
    auto& signal = scene.create("");
    auto& a = signal.add<track::TrackAttachment>();
    a.track.id = track_id;
    a.distance = 900.0;
    signal.add<track::TrackSignal>().heads.push_back({.offset = 2.5});
    auto& post = scene.create("");
    auto& p = post.add<track::TrackAttachment>();
    p.track.id = track_id;
    p.distance = 100.0;
    auto& items = post.add<track::TrackSpeedPost>().items;
    items.push_back({});
    items.back().track.id = track_id;
    items.back().distance = 850.0;
    std::size_t told_of = 0;
    // What is past 800 m goes to the other object, whose path runs back from 1500.
    track::carry_on_track(
        scene,
        [&](const track::TrackSpot& spot) -> std::optional<track::CarriedSpot> {
            if (spot.track != track_id || spot.distance < 800.0) return std::nullopt;
            return track::CarriedSpot{{other.id(), 0, 1500.0 - spot.distance}, true};
        },
        [&](scene::Object&) { ++told_of; });
    check(a.track.id == other.id() && a.distance == 600.0 && a.reversed, "the signal carried, turned round with the path");
    check(signal.get<track::TrackSignal>()->heads[0].offset == -2.5, "its head on the same side of it");
    check(p.track.id == track_id && p.distance == 100.0 && !p.reversed, "the post's own place stays");
    check(items.back().track.id == other.id() && items.back().distance == 650.0, "its item carried");
    check(told_of == 2, "each told of once before");
}

} // namespace

int main() {
    told();
    apart_and_together();
    long_arc();
    edited();
    carried();
    if (failures == 0) std::cout << "track parts: ok\n";
    return failures == 0 ? 0 : 1;
}
