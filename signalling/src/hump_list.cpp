// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The sorting list and the program of a hump yard (include/openrts/signalling/hump.hpp): which row of the list each task
// of the program is.
//
// The rows are the train's cuts in the order they go, and so are the tasks: the program is a run of the list's rows. Its
// rows come from the list loaded into it (feed) or from the tracks the ДСПГ types (lay), which are written into the list.
// The tasks without a row: one put in before rows of a loaded list; those of a list that is no more (`stray_`); typed ones
// past the list's end, or for another train than its own. The server uncouples none of those.

#include <openrts/signalling/hump.hpp>

#include <openrts/ui/text.hpp>

#include <algorithm>
#include <optional>

namespace openrts::signalling {

using ui::tr;
using ui::trf;

namespace {

// A change of the list may have set off before the console has seen a track just typed: that one holds. A console that
// does not say what it has seen (HumpAsk::written) is believed to have seen what is older than this.
constexpr Tick seen_ticks = 10;
constexpr std::size_t written_most = 1000; // tracks typed, remembered for that

[[nodiscard]] std::int64_t cars_from(const std::vector<HumpCut>& cuts, const std::size_t row) {
    std::int64_t cars = 0;
    for (std::size_t i = row; i < cuts.size(); ++i) cars += std::max(0, cuts[i].cars);
    return cars;
}

// A changed list beside the one it was.
struct Rows {
    std::vector<std::int32_t> were; // of each row now: the one it was or is a part of; -1: a new one
    bool shorter = false;           // the train's first cars are not in it any more
};
// By the train's cars where both lists have them: the boundaries of the cuts are between the same cars. Of lists written by
// hand: by the rows that are alike from both ends. None: it is another list.
[[nodiscard]] std::optional<Rows> rows_were(const std::vector<HumpCut>& old, const std::vector<HumpCar>& had, const std::vector<HumpCut>& now, const std::vector<HumpCar>& has) {
    if (old.empty() || now.empty()) return std::nullopt;
    Rows rows;
    rows.were.assign(now.size(), -1);
    const auto known = [](const std::vector<HumpCut>& cuts, const std::vector<HumpCar>& cars) { return !cars.empty() && cars_from(cuts, 0) == static_cast<std::int64_t>(cars.size()); };
    if (known(now, has)) {
        if (!known(old, had) || has.size() > had.size()) return std::nullopt;
        const auto off = had.size() - has.size();
        if (!std::equal(has.begin(), has.end(), had.begin() + static_cast<std::ptrdiff_t>(off), [](const HumpCar& a, const HumpCar& b) { return a.number == b.number; })) return std::nullopt;
        rows.shorter = off > 0;
        // The row of the old list that has the car, and its first car.
        const auto row_of = [&](const std::int64_t car) {
            std::int64_t first = 0;
            std::size_t i = 0;
            while (i + 1 < old.size() && first + std::max(0, old[i].cars) <= car) first += std::max(0, old[i++].cars);
            return std::pair{static_cast<std::int32_t>(i), first};
        };
        auto at = static_cast<std::int64_t>(off);
        for (std::size_t j = 0; j < now.size(); ++j) {
            const auto cars = std::max(0, now[j].cars);
            if (cars == 0) continue;
            // One that begins where it did has given cars away or taken some from behind; one that does not is a part of
            // a row, or has taken the last cars of the row before it.
            const auto [row, first] = row_of(at);
            rows.were[j] = first == at ? row : row_of(at + cars - 1).first;
            at += cars;
        }
        return rows;
    }
    const auto n = old.size(), m = now.size(), least = std::min(n, m);
    std::size_t head = 0, tail = 0;
    while (head < least && old[head] == now[head]) ++head;
    while (tail < least - head && old[n - 1 - tail] == now[m - 1 - tail]) ++tail;
    if (n != m && head + tail == 0) return std::nullopt;
    for (std::size_t j = 0; j < m; ++j) rows.were[j] = j >= m - tail ? static_cast<std::int32_t>(n - (m - j)) : j < n - tail ? static_cast<std::int32_t>(j) : -1;
    return rows;
}

} // namespace

bool HumpControl::typed(const std::int32_t row) const {
    return std::find(typed_.begin(), typed_.end(), row) != typed_.end();
}

std::size_t HumpControl::let_go() const {
    for (const auto& c : cuts_)
        if (c.coupled && c.row >= 0) return static_cast<std::size_t>(c.row);
    auto rows = done_;
    for (std::size_t i = 0; i < coming_cars_.size(); ++i) {
        if (i < view_.queue.size()) {
            if (view_.queue[i].row >= 0) rows = static_cast<std::size_t>(view_.queue[i].row) + 1;
        } else if (rows < view_.list.size() && view_.list[rows].cars == coming_cars_[i]) {
            ++rows; // the program was emptied before it has come to the first switch
        }
    }
    return rows;
}

// --- The train at the hump and the list's

HumpControl::Train HumpControl::train_of(const State& state, const HumpCars::Body& body) const {
    Train train{.numbers = {}, .cars = body.cars};
    for (const auto& mark : state.trains)
        if (!mark.number.empty() && std::any_of(mark.sections.begin(), mark.sections.end(), [&](const SectionId s) { return std::find(body.sections.begin(), body.sections.end(), s) != body.sections.end(); }))
            train.numbers.push_back(mark.number);
    return train;
}

// The one that is pushed; with no hump signal open, those on the approach tracks.
void HumpControl::find_trains(const State& state, const HumpCars& cars) {
    std::vector<Train> pushed;
    trains_.clear();
    for (const auto& body : cars.bodies) {
        if (!body.engine || body.cars == 0) continue;
        const auto on = [&](const SectionId sec) { return sec != SectionId::none && std::find(body.sections.begin(), body.sections.end(), sec) != body.sections.end(); };
        bool open = on(hump().gate), here = open;
        for (const auto& a : hump().approaches) {
            if (!on(a.section) && std::none_of(a.sections.begin(), a.sections.end(), on)) continue;
            here = true;
            const auto aspect = state.signals[ix(a.signal)].hump;
            open = open || (aspect != Aspect::red && aspect != Aspect::white);
        }
        if (here) (open ? pushed : trains_).push_back(train_of(state, body));
    }
    if (!pushed.empty()) trains_ = std::move(pushed);
}

// Another number, and not as many cars as the list has to go yet: either alone may be the list's train after all.
bool HumpControl::another(const Train& train) const {
    const auto& number = view_.paper.train.number;
    return !number.empty() && !train.numbers.empty() && std::find(train.numbers.begin(), train.numbers.end(), number) == train.numbers.end() && train.cars != cars_from(view_.list, let_go());
}

bool HumpControl::another_train() const {
    return !trains_.empty() && std::all_of(trains_.begin(), trains_.end(), [&](const Train& t) { return another(t); });
}

void HumpControl::unlisted() {
    if (!view_.uncouple || told_) return;
    const auto& queue = view_.queue;
    const auto task = std::find_if(queue.begin(), queue.end(), [](const HumpView::Task& t) { return t.row < 0; });
    if (task == queue.end()) return;
    told_ = true;
    const bool last = std::all_of(task, queue.end(), [](const HumpView::Task& t) { return t.row < 0; });
    if (view_.list.empty()) tell(tr("The shunter uncouples: there is no sorting list"));
    else if (!last || stray_ > 0) tell(tr("The shunter uncouples: a cut of the program is not in the list"));
    else if (another_train()) tell(tr("The shunter uncouples: the list is another train's"));
    else tell(tr("The shunter uncouples: the list has no more cuts"));
}

// --- The program from the list

void HumpControl::feed() {
    if (!view_.program) return;
    for (feed_to_ = std::min(feed_to_, view_.list.size()); view_.queue.size() < hump_program_most && fed_ < feed_to_;) {
        const auto row = fed_++;
        if (track(view_.list[row].track)) view_.queue.push_back({view_.list[row].track, static_cast<std::int32_t>(row)});
        else tell(trf("Cut %d of the list has no track of this hump: it is left out", static_cast<int>(row) + 1));
    }
    if (fed_ >= feed_to_) feed_to_ = 0;
}

void HumpControl::write(const HumpView::Task& task, const Tick now) {
    if (task.row < 0 || static_cast<std::size_t>(task.row) >= view_.list.size()) return;
    auto& has = view_.list[static_cast<std::size_t>(task.row)].track;
    if (!typed(task.row)) typed_.push_back(task.row);
    if (written_.size() >= written_most) written_.erase(written_.begin());
    written_.push_back({.row = task.row, .was = has, .number = ++view_.written, .at = now});
    had_.try_emplace(task.row, track(has) ? has : std::string());
    has = task.track;
    plans();
}

void HumpControl::plans() {
    view_.planned.clear();
    for (const auto& [row, had] : had_)
        if (!had.empty() && static_cast<std::size_t>(row) < view_.list.size() && view_.list[static_cast<std::size_t>(row)].track != had) view_.planned.emplace_back(row, had);
}

void HumpControl::lay(const Tick now) {
    auto& queue = view_.queue;
    auto at = queue.size();
    while (at > stray_ && queue[at - 1].row < 0) --at;
    if (at == queue.size() || fed_ >= view_.list.size() || fed_ < feed_to_ || another_train()) return;
    for (; at < queue.size() && fed_ < view_.list.size(); ++at) {
        queue[at].row = static_cast<std::int32_t>(fed_++);
        std::erase_if(view_.went, [&](const auto& w) { return w.first == queue[at].row; }); // it is to go again
        write(queue[at], now);
    }
    told_ = false;
}

// The next cut's track has been left out: the typed ones move down by a row each. A loaded row keeps its own.
void HumpControl::put_in(const std::string& goes, const Tick now) {
    auto& queue = view_.queue;
    std::size_t rows = 0;
    while (rows < queue.size() && typed(queue[rows].row)) ++rows;
    const bool move = stray_ == 0 && std::all_of(queue.begin() + static_cast<std::ptrdiff_t>(rows), queue.end(), [](const HumpView::Task& t) { return t.row < 0; });
    queue.insert(queue.begin(), {goes, -1});
    if (stray_ > 0) ++stray_;
    if (move) {
        for (std::size_t i = 0; i < rows; ++i) {
            queue[i].row = queue[i + 1].row;
            write(queue[i], now);
        }
        queue[rows].row = -1;
        lay(now);
    }
    front_tries_.clear();
}

// The first track is one too many: the typed ones behind it move up by a row each, as the cars of its row are still to go.
// Of a loaded list, or once those cars have gone with the cut before them, its row goes with it.
void HumpControl::strike(const Tick now) {
    auto& queue = view_.queue;
    const auto first = queue.front().row;
    const auto next = let_go();
    const auto has_left = [&](const std::size_t row) { return std::any_of(trains_.begin(), trains_.end(), [&](const Train& t) { return t.cars == cars_from(view_.list, row); }); };
    std::size_t rows = 0;
    while (rows < queue.size() && typed(queue[rows].row)) ++rows;
    const bool gone = has_left(next + 1) && !has_left(next);
    queue.erase(queue.begin());
    if (stray_ > 0) --stray_;
    if (rows > 0 && !gone) {
        auto row = first;
        for (std::size_t i = 0; i + 1 < rows; ++i) {
            std::swap(queue[i].row, row);
            write(queue[i], now);
        }
        // `row` is the last one's, free now.
        std::erase(typed_, row);
        if (static_cast<std::size_t>(row) + 1 == fed_) fed_ = static_cast<std::size_t>(row);
        lay(now);
    } else if (!gone && first >= 0 && queue.empty() && static_cast<std::size_t>(first) + 1 == fed_ && feed_to_ == 0) {
        fed_ = static_cast<std::size_t>(first); // the next track typed is for that cut
    }
    feed();
    front_tries_.clear();
}

// The rows of its tasks are free again, with the tracks they have.
void HumpControl::empty() {
    for (const auto& t : view_.queue)
        if (t.row >= 0) {
            fed_ = static_cast<std::size_t>(t.row);
            break;
        }
    std::erase_if(typed_, [&](const std::int32_t row) { return static_cast<std::size_t>(row) >= fed_; });
    view_.queue.clear();
    feed_to_ = 0;
    stray_ = 0;
    told_ = false;
    front_tries_.clear();
}

// --- The list changed on the console

void HumpControl::take_list(const HumpAsk& ask, const Tick now) {
    asked_.reset();
    view_.taken = ask.number;
    const auto ends = [&] {
        if (ask.number != 0) return; // it waits for its number, then it looks at the list
        if (view_.list != ask.cuts || view_.paper != ask.paper) asked_ = Asked{.list = ask.cuts, .paper = ask.paper};
    };
    const auto rows = rows_were(view_.list, view_.paper.cars, ask.cuts, ask.paper.cars);
    if (!rows) {
        another_list(ask, now);
        return ends();
    }
    const auto old = view_.list;
    auto list = ask.cuts;
    const auto& were = rows->were;
    // The cars let go are no longer to be divided otherwise, and where a cut that has gone was to go is known. Once they
    // all have gone the list is a piece of paper.
    const bool rolling = done_ < old.size() || std::any_of(cuts_.begin(), cuts_.end(), [](const Cut& c) { return c.row >= 0; });
    const auto gone = rolling ? static_cast<std::int32_t>(let_go()) : 0;
    bool kept = true;
    for (std::int32_t i = 0; i < gone; ++i) {
        const auto parts = std::count(were.begin(), were.end(), i);
        const auto j = static_cast<std::size_t>(std::find(were.begin(), were.end(), i) - were.begin());
        kept = kept && (parts == 0 ? rows->shorter : parts == 1 && list[j].cars == old[static_cast<std::size_t>(i)].cars);
    }
    if (!kept) {
        tell(tr("Its cars are let go already: the list stays as it was"));
        return ends();
    }
    for (std::size_t j = 0; j < list.size(); ++j) {
        if (were[j] < 0 || (j > 0 && were[j - 1] == were[j])) continue;
        // The first track typed there that the console had not seen: it has what was there before.
        const auto unseen = std::find_if(written_.begin(), written_.end(), [&](const Written& w) { return w.row == were[j] && (ask.number != 0 ? w.number > ask.written : w.at + seen_ticks >= now); });
        if ((rolling && static_cast<std::size_t>(were[j]) < done_) || (unseen != written_.end() && unseen->was == list[j].track)) list[j].track = old[static_cast<std::size_t>(were[j])].track;
    }
    // What the list had before a track was typed is known of a row until its track is corrected in the list.
    const auto before = std::move(had_);
    had_.clear();
    const auto keep_plan = [&](const std::size_t j, const std::int32_t row) {
        if (const auto had = before.find(row); had != before.end()) had_.insert_or_assign(static_cast<std::int32_t>(j), had->second);
    };
    for (std::size_t j = 0; j < list.size(); ++j)
        if (were[j] >= 0 && list[j].track == old[static_cast<std::size_t>(were[j])].track) keep_plan(j, were[j]);
    const auto now_at = [&](const std::size_t row) { // the first row of the new list from that one of the old on
        std::size_t j = 0;
        while (j < were.size() && were[j] >= 0 && static_cast<std::size_t>(were[j]) < row) ++j;
        return j;
    };
    const auto now_is = [&](const std::int32_t row) {
        const auto it = std::find(were.begin(), were.end(), row);
        return row >= 0 && it != were.end() ? static_cast<std::int32_t>(it - were.begin()) : -1;
    };

    // The program: each task's row, or the rows it is divided into.
    const auto tasks = std::move(view_.queue);
    const auto typed_rows = std::move(typed_);
    view_.queue.clear();
    typed_.clear();
    for (std::size_t j = 0; j < were.size(); ++j)
        if (std::find(typed_rows.begin(), typed_rows.end(), were[j]) != typed_rows.end()) typed_.push_back(static_cast<std::int32_t>(j));
    for (auto& w : written_) w.row = now_is(w.row);
    std::erase_if(written_, [](const Written& w) { return w.row < 0; });
    std::size_t at = 0;
    const auto divide = [&](const std::int32_t row, const std::string& goes, const bool on_hump) {
        bool rest = false;
        for (std::size_t j = 0; j < list.size(); ++j) {
            if (were[j] != row) continue;
            auto& cut = list[j];
            if (!rest) {
                if (!cut.track.empty() && !track(cut.track)) tell(trf("There is no track %s on this hump", cut.track.c_str()));
                if (!track(cut.track)) {
                    cut.track = goes;
                    keep_plan(j, row);
                }
            } else if (!track(cut.track)) {
                // The rest of a divided one: the next track typed is for it where that has no row yet, else it goes where
                // the whole of it was to go.
                cut.track = goes;
                keep_plan(j, row);
                if (at >= stray_ && at < tasks.size() && tasks[at].row < 0) {
                    cut.track = tasks[at++].track;
                    had_.insert_or_assign(static_cast<std::int32_t>(j), std::string());
                    if (!typed(static_cast<std::int32_t>(j))) typed_.push_back(static_cast<std::int32_t>(j));
                }
            }
            if (rest || !on_hump) view_.queue.push_back({cut.track, static_cast<std::int32_t>(j)});
            rest = true;
        }
    };
    for (const auto& c : cuts_)
        if (c.coupled && c.row >= 0 && static_cast<std::size_t>(c.row) < old.size()) divide(c.row, old[static_cast<std::size_t>(c.row)].track, true);
    while (at < tasks.size()) {
        const auto& task = tasks[at++];
        if (task.row < 0) view_.queue.push_back(task);
        else divide(task.row, task.track, false);
    }

    // Where a cut has gone is said of its row as long as that is the same cut, with the same task.
    std::erase_if(view_.went, [&](const auto& w) {
        const auto j = now_is(w.first);
        if (j < 0) return true;
        const auto &a = old[static_cast<std::size_t>(w.first)], &b = list[static_cast<std::size_t>(j)];
        return a.cars != b.cars || a.track != b.track || a.last != b.last;
    });
    for (auto& w : view_.went) w.first = now_is(w.first);
    done_ = now_at(done_);
    for (auto& c : cuts_) {
        c.row = now_is(c.row);
        if (c.coupled && c.row >= 0) done_ = static_cast<std::size_t>(c.row) + 1;
    }
    feed_to_ = feed_to_ >= old.size() ? list.size() : now_at(feed_to_);
    fed_ = now_at(fed_);
    view_.list = std::move(list);
    view_.paper = ask.paper;
    // One cut more than the program has room for waits in the list.
    const auto fed = fed_;
    while (view_.queue.size() > (view_.program ? hump_program_most : 1) && view_.queue.back().row >= 0) {
        fed_ = static_cast<std::size_t>(view_.queue.back().row);
        if (view_.program) feed_to_ = std::max(feed_to_, fed);
        else std::erase(typed_, view_.queue.back().row);
        view_.queue.pop_back();
    }
    feed();
    lay(now);
    plans();
    if (view_.queue.empty() || tasks.empty() || view_.queue.front().track != tasks.front().track) front_tries_.clear();
    ends();
}

// Of another train, or of this one made anew another way: none of its rows has gone. The typed tracks are laid on it from
// its first row where they are for the train it is made of.
void HumpControl::another_list(const HumpAsk& ask, const Tick now) {
    auto& queue = view_.queue;
    const bool by_list = std::any_of(queue.begin(), queue.end(), [](const HumpView::Task& t) { return t.row >= 0; });
    const auto begins = std::min(coming_.size(), queue.size());
    const bool by_hand = std::all_of(queue.begin() + static_cast<std::ptrdiff_t>(begins), queue.end(), [&](const HumpView::Task& t) { return t.row < 0 || typed(t.row); });
    for (auto& t : queue) t.row = -1;
    for (auto& c : cuts_) c.row = -1;
    view_.list = ask.cuts;
    view_.paper = ask.paper;
    view_.went.clear();
    typed_.clear();
    written_.clear();
    had_.clear();
    plans();
    told_ = false;
    done_ = fed_ = feed_to_ = 0;
    if (view_.list.empty()) return; // the tracks wait for the next one
    const bool whole = std::any_of(trains_.begin(), trains_.end(), [&](const Train& t) { return t.cars == cars_from(view_.list, 0); });
    stray_ = by_hand && (whole || (!by_list && stray_ == 0 && !another_train())) ? begins : queue.size();
    lay(now);
}

void HumpControl::show() {
    if (!asked_ || asked_->shown) return;
    std::swap(view_.list, asked_->list);
    std::swap(view_.paper, asked_->paper);
    asked_->shown = true;
}

void HumpControl::show_no_more() {
    if (!asked_ || !asked_->shown) return;
    view_.list = std::move(asked_->list);
    view_.paper = std::move(asked_->paper);
    asked_.reset();
}

} // namespace openrts::signalling
