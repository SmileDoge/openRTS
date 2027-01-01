// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The hump's printed sheets (dispatch/hump_sheets.hpp) with made-up cars: nothing lies over anything else or over the
// page's edge, every column has its own, a cut goes to the next page whole, what is not known is left empty; the marks
// of a car; the PDF; the same page drawn by Windows on a picture. With a folder given the sheets are left there.

#include <openrts/core/core.hpp>
#include <openrts/dispatch/hump_sheets.hpp>
#include <openrts/formats/png_file.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace {

using namespace openrts;
namespace sg = openrts::signalling;
using dispatch::HumpSheet;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
}

const dispatch::SheetFont& font() { return *dispatch::SheetFont::system(); }

// A made-up list: cuts of those numbers of cars, the marks and the notes of all kinds; `gaps`: with a car of no number
// and one of no known weight.
dispatch::HumpSheetData data_of(const std::vector<int>& cuts, const bool gaps = true) {
    static constexpr std::array<const char*, 5> stations{"Северная", "Заречная-Сортировочная", "Новый Порт", "Верхние Ключи-Пассажирские", "Луговая"};
    static constexpr std::array<const char*, 5> cargoes{"УГОЛЬ КАМЕННЫЙ", "", "БЕНЗИН", "ЛЕС КРУГЛЫЙ", "АММИАК БЕЗВОДНЫЙ СЖИЖЕННЫЙ"};
    dispatch::HumpSheetData data{.station = "Горка", .code = "123456", .park = {}, .cuts = {}, .paper = {.train = {.number = "2001", .track = "10", .arrived_s = 8 * 3600 + 5 * 60, .made_s = 8 * 3600 + 21 * 60, .car_mm = 14000}, .cars = {}}};
    int n = 0;
    for (std::size_t i = 0; i < cuts.size(); ++i) {
        int kg = 0;
        sg::HumpCut cut{.track = std::to_string(static_cast<int>(i) * 7 % 18 + 21), .cars = cuts[i], .weight_t = 0, .length = cuts[i] * 10, .note = {}, .last = {}, .mark = {}};
        for (int k = 0; k < cuts[i]; ++k, ++n) {
            const auto kind = i % 5;
            sg::HumpCar car{.number = std::to_string(10000000 + n * 37), .to = stations[kind], .cargo = cargoes[kind], .weight_kg = kind == 1 ? 23'700 : 88'600 + n * 100, .load_kg = kind == 1 ? 0 : 64'900 + n * 100,
                            .code = kind == 1 ? "654321" : "", .consignee = n % 4 == 0 ? "1234" : "", .marks = kind == 2 ? "ЛВ" : kind == 4 ? "СЖ" : "", .roll = {}, .note = kind == 0 ? "УГОЛЬ КАМЕННЫЙ" : ""};
            if (n == 5 && gaps) car.number = "gondola_12-1000_without_a_number_7";
            if (n == 6) car.marks = "ДБ НВ ОХР";
            if (n == 7 && gaps) car.weight_kg = 0, car.load_kg = -1;
            kg += car.weight_kg;
            cut.last = car.number;
            data.paper.cars.push_back(std::move(car));
        }
        cut.weight_t = (kg + 500) / 1000;
        data.cuts.push_back(std::move(cut));
    }
    return data;
}

struct Found {
    std::size_t page = 0;
    const dispatch::SheetText* text = nullptr;
};
std::vector<Found> all_of(const dispatch::SheetDocument& d, const std::string& words) {
    std::vector<Found> out;
    for (std::size_t p = 0; p < d.pages.size(); ++p)
        for (const auto& t : d.pages[p].texts)
            if (t.text == words) out.push_back({p, &t});
    return out;
}

// Nothing over the edges, no two texts over one another, no line through a text.
void layout_of(const dispatch::SheetDocument& d, const std::string& what) {
    for (std::size_t p = 0; p < d.pages.size(); ++p) {
        const auto& texts = d.pages[p].texts;
        const std::string where = what + ", page " + std::to_string(p + 1) + ": ";
        check(!texts.empty(), where + "empty");
        const auto high = [](const dispatch::SheetText& t) { return t.size_pt * dispatch::millimetres_a_point * 0.72; };
        for (std::size_t a = 0; a < texts.size(); ++a) {
            const auto& t = texts[a];
            check(t.x >= 9.9 && t.x + t.width <= d.width - 9.5 && t.y - high(t) >= 9.0 && t.y <= d.height - 9.0, where + "over the edge: " + t.text);
            for (std::size_t b = a + 1; b < texts.size(); ++b) {
                const auto& u = texts[b];
                if (t.x < u.x + u.width && u.x < t.x + t.width && t.y - high(t) < u.y && u.y - high(u) < t.y) check(false, where + "«" + t.text + "» over «" + u.text + "»");
            }
            for (const auto& l : d.pages[p].lines)
                if (std::abs(l.y0 - l.y1) < 0.01 && l.y0 < t.y - 0.1 && l.y0 > t.y - high(t) + 0.1 && l.x0 < t.x + t.width && l.x1 > t.x) check(false, where + "a line through «" + t.text + "»");
        }
    }
}

// The train's index where it is written, blanks to fill in where it is not.
void index_line() {
    for (const auto kind : {HumpSheet::cuts, HumpSheet::cars}) {
        const auto has = [&](const dispatch::SheetDocument& d, const std::string& words) {
            std::string text;
            for (const auto& t : d.pages.front().texts) text += t.text + " ";
            return text.find(words) != std::string::npos;
        };
        auto data = data_of({1, 2, 1, 3});
        check(!has(dispatch::hump_sheet(kind, data, font()), "18200"), "no index written: none is made up");
        data.paper.train.index = "18200-045-19000";
        auto d = dispatch::hump_sheet(kind, data, font());
        layout_of(d, "a sheet with an index");
        check(has(d, "18200-045-19000"), "the index is in its place");
        // Stations with no codes are written in words.
        data.paper.train.index = "Заречная-Сортировочная - 045 - Верхние Ключи-Пассажирские";
        d = dispatch::hump_sheet(kind, data, font());
        layout_of(d, "a sheet with a long index");
        check(has(d, "Пассажирские"), "a long one whole");
    }
}

void short_sheet() {
    const auto data = data_of({1, 2, 1, 3, 1, 4, 2, 1, 1, 2, 3, 1});
    const auto d = dispatch::hump_sheet(HumpSheet::cuts, data, font());
    layout_of(d, "the sorting list");
    check(d.pages.size() == 1, "12 cuts are on one page");
    const auto edges = dispatch::hump_sheet_columns(HumpSheet::cuts);
    check(edges.size() == 9 && edges.back() <= 200.01, "eight columns between the margins");
    // The columns' numbers in a row of their own.
    double row = 0.0;
    for (const auto& f : all_of(d, "8"))
        if (std::abs(f.text->x - edges[7] - 0.5) < 0.01) row = f.text->y;
    check(row > 0.0, "the row of the columns' numbers");
    for (int c = 1; c <= 8; ++c) {
        const auto found = all_of(d, std::to_string(c));
        check(std::any_of(found.begin(), found.end(), [&](const Found& f) { return f.text->y == row && std::abs(f.text->x - edges[static_cast<std::size_t>(c - 1)] - 0.5) < 0.01; }), "column " + std::to_string(c) + " has its number");
    }
    // The first cut's row under them, the cells each in its column.
    const auto cell = [&](const std::string& words, const std::size_t column) {
        const auto found = all_of(d, words);
        return std::any_of(found.begin(), found.end(), [&](const Found& f) { return f.text->y > row && std::abs(f.text->x - edges[column] - 0.5) < 0.01; });
    };
    check(cell("21", 1) && cell("10000000", 3) && cell("89", 4) && cell("Северная", 6), "the first cut: its track, control number, weight, station");
    check(cell("654321", 6) && all_of(d, "Заречная-Сортировочная").empty(), "a long name gives way to its code");
    check(cell("ЛВ", 7), "the mark of the humping");
    const auto cut = std::find_if(d.pages[0].texts.begin(), d.pages[0].texts.end(), [](const auto& t) { return t.text.starts_with("Верхние") && t.text.ends_with("…"); });
    check(cut != d.pages[0].texts.end() && cut->width <= edges[7] - edges[6], "a long name with no code is cut off");
    // The sums: every track once, the cars all there.
    check(all_of(d, "Итог распускаемого состава:").size() == 1, "the sums");
    const auto head = std::find_if(d.pages[0].texts.begin(), d.pages[0].texts.end(), [](const auto& t) { return t.text.find("Н0000") != std::string::npos; });
    check(head != d.pages[0].texts.end() && head->text.find("Число вагонов 22") != std::string::npos, "the line of the cars, the length, the weight and the gauge");
    check(all_of(d, "Горка 123456").size() == 1, "the station and its code");
}

void long_sheet() {
    const auto data = data_of({2, 30, 1, 5, 12, 1, 1, 9, 2, 60, 3, 1});
    const auto d = dispatch::hump_sheet(HumpSheet::cars, data, font());
    layout_of(d, "the cars' list");
    check(d.pages.size() >= 3, "127 cars go over the page: " + std::to_string(d.pages.size()));
    const auto edges = dispatch::hump_sheet_columns(HumpSheet::cars);
    check(edges.size() == 16 && edges.back() <= 200.01, "fifteen columns between the margins");
    // The table's head on every page that has cars.
    std::vector<std::size_t> heads(d.pages.size());
    for (const auto& f : all_of(d, "№ вагона"))
        if (std::abs(f.text->x - edges[4] - 0.5) < 0.01) ++heads[f.page];
    std::size_t cars = 0, at = 0;
    std::vector<std::size_t> pages_of_cut;
    for (std::size_t i = 0; i < data.cuts.size(); ++i) {
        std::size_t first = 0, last = 0;
        for (int k = 0; k < data.cuts[i].cars; ++k, ++at) {
            if (data.paper.cars[at].number.size() != 8) {
                ++cars;
                continue;
            }
            const auto found = all_of(d, data.paper.cars[at].number);
            // The very first and the last are in the line over the table too, but not alone there.
            check(found.size() == 1 && std::abs(found[0].text->x - edges[4] - 0.5) < 0.01, "car " + data.paper.cars[at].number + " has one row");
            if (found.empty()) continue;
            check(heads[found[0].page] == 1, "its page has the columns' names");
            if (k == 0) first = found[0].page;
            last = found[0].page;
            ++cars;
        }
        pages_of_cut.push_back(last - first + 1);
    }
    check(cars == 127, "every car is there");
    check(pages_of_cut[1] == 1 && pages_of_cut[4] == 1 && pages_of_cut[7] == 1, "a cut that goes on a page is not parted, thirty cars too");
    check(pages_of_cut[9] == 2, "a cut of sixty cars goes on two: " + std::to_string(pages_of_cut[9]));
    // Its number stands on the second one again.
    const auto tens = all_of(d, "10");
    check(std::count_if(tens.begin(), tens.end(), [&](const Found& f) { return std::abs(f.text->x - edges[0] - 0.5) < 0.01; }) == 2, "whose cars these are is said on the next page");
    // The sums whole on one page.
    std::size_t sums = 99;
    for (const auto& f : all_of(d, "Итог распускаемого состава:")) sums = f.page;
    check(sums < d.pages.size(), "the sums are there");
    if (sums < d.pages.size()) {
        const auto& texts = d.pages[sums].texts;
        const auto title = std::find_if(texts.begin(), texts.end(), [](const auto& t) { return t.text == "Количество вагонов"; });
        int in_all = 0;
        if (title != texts.end())
            for (const auto& t : texts)
                if (t.y > title->y && std::abs(t.x - title->x) < 0.01) in_all += std::atoi(t.text.c_str());
        check(in_all == 127, "and count every car: " + std::to_string(in_all));
    }
    // What is not known has no words: the group consignment everywhere, the weights of the car that has none.
    for (const auto& page : d.pages)
        for (const auto& t : page.texts)
            if (std::abs(t.x - edges[11] - 0.5) < 0.01 && t.size_pt > 8.0) check(false, "the mark of a group consignment is not invented: " + t.text);
    const auto unweighed = all_of(d, data.paper.cars[7].number);
    if (!unweighed.empty())
        for (const auto& t : d.pages[unweighed[0].page].texts)
            if (t.y == unweighed[0].text->y && t.x > edges[5] && t.x < edges[7]) check(false, "a weight that is not known is left empty: " + t.text);
    const auto named = std::find_if(d.pages[0].texts.begin(), d.pages[0].texts.end(), [](const auto& t) { return t.text.starts_with("…") && t.text.ends_with("number_7"); });
    check(named != d.pages[0].texts.end() || std::any_of(d.pages.begin(), d.pages.end(), [](const auto& p) { return std::any_of(p.texts.begin(), p.texts.end(), [](const auto& t) { return t.text.starts_with("…") && t.text.ends_with("_7"); }); }),
          "a car with no number is told by the end of its name");
}

// A list made by hand: no cars, no train, tracks not given yet.
void bare_sheets() {
    dispatch::HumpSheetData data{.station = "Горка", .code = {}, .park = {}, .cuts = {}, .paper = {}};
    data.cuts.push_back({.track = "21", .cars = 2, .weight_t = 0, .length = 0, .note = {}, .last = {}, .mark = {}});
    data.cuts.push_back({.track = "", .cars = 1, .weight_t = 60, .length = 10, .note = {}, .last = {}, .mark = "ЗМЧ"});
    for (const auto kind : {HumpSheet::cuts, HumpSheet::cars}) {
        const auto d = dispatch::hump_sheet(kind, data, font());
        layout_of(d, "a bare list");
        check(d.pages.size() == 1 && all_of(d, "0").empty() && all_of(d, "—").empty(), "what is not known is an empty cell");
    }
    check(!all_of(dispatch::hump_sheet(HumpSheet::cuts, data, font()), "ЗМЧ").empty(), "the mark written is printed");
    data.cuts.clear();
    for (const auto kind : {HumpSheet::cuts, HumpSheet::cars}) layout_of(dispatch::hump_sheet(kind, data, font()), "an empty list");
    // The most a list may have.
    dispatch::HumpSheetData full = data_of(std::vector<int>(sg::hump_list_most, 8));
    for (const auto kind : {HumpSheet::cuts, HumpSheet::cars}) layout_of(dispatch::hump_sheet(kind, full, font()), "the longest list");
}

void words() {
    const auto& f = font();
    const auto lines = dispatch::sheet_lines("Отметка об условиях роспуска", 17.0, 8.0, 4, f);
    check(lines.size() >= 2 && std::all_of(lines.begin(), lines.end(), [&](const auto& l) { return f.width_mm(l, 8.0) <= 17.0; }), "a text goes to the next line at a space");
    const auto off = dispatch::sheet_lines("один два три четыре пять шесть семь", 12.0, 8.0, 2, f);
    check(off.size() == 2 && off[1].ends_with("…"), "what does not go in is cut off");
    check(dispatch::sheet_lines("", 12.0, 8.0, 2, f).empty() && dispatch::sheet_lines("сверхдлинноеслово", 12.0, 8.0, 3, f).size() == 1, "no text, one long word");
}

void marks() {
    const auto of = [](sg::PaperCar car) { return dispatch::car_marks(car); };
    check(of({.kind = "tanker", .dangerous = true, .load_kg = 60000, .code = "211056"}) == "ЛВ", "petrol");
    check(of({.kind = "tanker", .dangerous = true, .load_kg = 0, .code = "211056"}) == "ОП", "an empty tank car of it: dangerous, no more is known");
    check(of({.kind = "tanker", .load_kg = 40000, .code = "226074"}) == "СЖ" && of({.kind = "tanker", .load_kg = 40000, .code = "721484"}) == "МЕТ", "gas, methanol");
    check(of({.kind = "gondola", .load_kg = 69000, .code = "161113"}).empty() && of({.kind = "gondola", .load_kg = 0}).empty(), "coal, an empty car: nothing");
    check(of({.kind = "passenger"}) == "ПАС" && of({.kind = "boxcar", .load_kg = 30000, .code = "434034"}) == "КТС", "a passenger car, potash");
    check(of({.kind = "boxcar", .load_kg = 30000, .danger = "класс 3"}) == "ОП", "dangerous by a dispatcher's word");
    check(of({.kind = "tanker", .load_kg = 30000, .code = "214005"}).empty() && of({.kind = "tanker", .load_kg = 30000, .code = "214043"}) == "ЛВ", "diesel fuel only where its class says so");
    check(dispatch::humping_letters("ЛВ") == "Х" && dispatch::humping_letters("ДБ НВ, ОХР") == "ФУ" && dispatch::humping_letters("ОП").empty(), "the letters");
    const std::vector<sg::HumpCar> cars{{.marks = "ЛВ"}, {.marks = "СЖ ЛВ"}, {}};
    check(dispatch::joined_marks(cars) == "ЛВ СЖ", "each mark once");
}

void files(const std::filesystem::path& folder) {
    if (font().family().empty()) {
        std::printf("no font here: the PDF is not checked\n");
        return;
    }
    const auto data = data_of({1, 2, 1, 3, 1, 4, 2, 30, 1, 2, 3, 1}, false);
    std::error_code gone;
    for (const auto kind : {HumpSheet::cuts, HumpSheet::cars}) {
        const auto d = dispatch::hump_sheet(kind, data, font());
        std::string error;
        const auto pdf = dispatch::sheet_pdf(d, font(), error);
        check(error.empty() && pdf.starts_with("%PDF-1.") && pdf.ends_with("%%EOF\n"), "a PDF: " + error);
        check(pdf.size() < 400'000, "with the letters it needs alone: " + std::to_string(pdf.size()));
        // The table of its objects tells the truth.
        const auto table = static_cast<std::size_t>(std::atoll(pdf.c_str() + pdf.rfind("startxref") + 10));
        check(pdf.compare(table, 4, "xref") == 0, "the table is where it is said");
        std::size_t objects = 0;
        for (auto at = pdf.find('\n', table + 5) + 21; pdf.compare(at, 7, "trailer") != 0 && at + 20 < pdf.size(); at += 20) {
            ++objects;
            const auto place = static_cast<std::size_t>(std::atoll(pdf.substr(at, 10).c_str()));
            check(pdf.compare(place, std::to_string(objects).size() + 5, std::to_string(objects) + " 0 ob") == 0, "object " + std::to_string(objects) + " is where it is said");
        }
        check(objects == 8 + d.pages.size() * 2, "its objects");
        const auto path = dispatch::save_sheet_pdf(d, font(), folder, error);
        const auto again = dispatch::save_sheet_pdf(d, font(), folder, error);
        check(!path.empty() && !again.empty() && path != again && std::filesystem::file_size(path, gone) == pdf.size(), "saved, a second one beside the first: " + error);
        std::filesystem::remove(again, gone);
    }
}

#ifdef _WIN32
// The way to the printer, on a picture instead: the page drawn by Windows with the same function.
void picture(const std::filesystem::path& folder, const bool keep) {
    if (font().family().empty()) return;
    const auto data = data_of({1, 2, 1, 3, 1, 4, 2, 30, 1, 2, 3, 1}, false);
    for (const auto kind : {HumpSheet::cuts, HumpSheet::cars}) {
        const auto d = dispatch::hump_sheet(kind, data, font());
        constexpr double dots = 150.0;
        const int w = static_cast<int>(d.width / 25.4 * dots), h = static_cast<int>(d.height / 25.4 * dots);
        BITMAPINFO info{};
        info.bmiHeader = {.biSize = sizeof(BITMAPINFOHEADER), .biWidth = w, .biHeight = -h, .biPlanes = 1, .biBitCount = 32, .biCompression = BI_RGB};
        void* bits = nullptr;
        const HDC device = CreateCompatibleDC(nullptr);
        const HBITMAP bitmap = CreateDIBSection(device, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        const auto had = SelectObject(device, bitmap);
        for (std::size_t p = 0; p < d.pages.size(); ++p) {
            PatBlt(device, 0, 0, w, h, WHITENESS);
            check(dispatch::draw_sheet_page(device, d, p, font(), dots, dots), "the page is drawn");
            GdiFlush();
            const auto* pixel = static_cast<const std::uint8_t*>(bits);
            std::vector<std::uint8_t> rgba(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4, 255);
            const auto dark = [&](const int x, const int y) { return pixel[(static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4] < 128; };
            for (std::size_t i = 0; i < rgba.size(); i += 4)
                for (std::size_t k = 0; k < 3; ++k) rgba[i + k] = pixel[i + 2 - k];
            // Ink in each text's box, none at the edges.
            for (const auto& t : d.pages[p].texts) {
                if (t.text.find_first_not_of("_/ ") == std::string::npos) continue;
                bool ink = false;
                const int x0 = static_cast<int>(t.x / 25.4 * dots), x1 = static_cast<int>((t.x + t.width) / 25.4 * dots), y1 = static_cast<int>(t.y / 25.4 * dots), y0 = y1 - static_cast<int>(t.size_pt / 72.0 * dots * 0.8);
                for (int y = std::max(0, y0); y <= std::min(h - 1, y1); ++y)
                    for (int x = std::max(0, x0); x <= std::min(w - 1, x1) && !ink; ++x) ink = dark(x, y);
                check(ink, "the text is drawn there: " + t.text);
            }
            bool edge = false;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < static_cast<int>(8.0 / 25.4 * dots); ++x) edge = edge || dark(x, y) || dark(w - 1 - x, y);
            check(!edge, "nothing in the margins");
            if (keep) {
                const auto png = formats::encode_png(static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), rgba);
                std::ofstream(folder / ((kind == HumpSheet::cuts ? "gdi-cuts-" : "gdi-cars-") + std::to_string(p + 1) + ".png"), std::ios::binary).write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
            }
        }
        SelectObject(device, had);
        DeleteObject(bitmap);
        DeleteDC(device);
    }
}
#endif

// A cut that has gone to another track: its actual one among its marks; in the cars' sheet in its first car's note.
void gone_elsewhere() {
    auto data = data_of({1, 2, 1, 3, 1, 4, 2, 1, 1, 2, 3, 1});
    data.went = {{1, "28"}, {2, "31"}, {5, "32"}};
    for (const auto kind : {HumpSheet::cuts, HumpSheet::cars}) {
        const auto d = dispatch::hump_sheet(kind, data, font());
        const std::string what = kind == HumpSheet::cuts ? "the sorting list with actual tracks" : "the cars' sheet with actual tracks";
        layout_of(d, what);
        for (const auto& [cut, track] : data.went) {
            const auto words = ui::trf("went to %s (a printed sheet)", track.c_str());
            std::size_t n = 0;
            for (const auto& page : d.pages)
                for (const auto& t : page.texts) n += t.text.starts_with(words) ? 1u : 0u;
            check(n == 1, what + ": " + words + " " + std::to_string(n) + " times");
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    core::Utf8CommandLine command_line(argc, argv);
    core::utf8_console();
    ui::set_ui_language(ui::UiLanguage::russian);
    std::printf("the sheets' font: %s\n", font().family().empty() ? "none" : font().family().c_str());
    const bool keep = argc > 1;
    const auto folder = keep ? std::filesystem::path(reinterpret_cast<const char8_t*>(argv[1])) : std::filesystem::temp_directory_path() / "openrts-hump-sheets-test";
    std::error_code gone;
    if (!keep) std::filesystem::remove_all(folder, gone);
    std::filesystem::create_directories(folder, gone);
    words();
    marks();
    index_line();
    short_sheet();
    long_sheet();
    bare_sheets();
    gone_elsewhere();
    files(folder);
#ifdef _WIN32
    picture(folder, keep);
#endif
    if (!keep) std::filesystem::remove_all(folder, gone);
    if (failures == 0) std::printf("the hump's sheets: every check has passed\n");
    return failures == 0 ? 0 : 1;
}
