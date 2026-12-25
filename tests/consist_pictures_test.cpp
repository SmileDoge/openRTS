// The consist editor's cards' pictures (viewer/src/consist_pictures.hpp),
// with no window and no video card: the folder they are kept in is held
// under its size (the files longest unused go first, a half-written one
// left behind goes too), a car that is not there gives no picture and no
// file. With the test installation: pictures of a sample of its cars are
// made on this thread, written as files, and the second time taken from
// those files.

#include "consist_pictures.hpp"

#include <openrts/core/core.hpp>
#include <openrts/core/installation.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/editor/consist.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

using openrts::viewer::ConsistPictures;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

void write(const std::filesystem::path& file, const std::size_t bytes, const std::chrono::hours ago) {
    std::filesystem::create_directories(file.parent_path());
    {
        std::ofstream out(file, std::ios::binary);
        const std::string filler(bytes, 'x');
        out.write(filler.data(), static_cast<std::streamsize>(filler.size()));
    }
    std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now() - ago);
}

void folder_checks(const std::filesystem::path& scratch) {
    std::error_code error;
    const auto folder = scratch / "kept";
    std::filesystem::remove_all(folder, error);
    // Five pictures of 1000 bytes, the first the longest unused; a note that is none of ours.
    for (int i = 0; i < 5; ++i) write(folder / ("p" + std::to_string(i) + ".png"), 1000, std::chrono::hours(50 - i * 10));
    write(folder / "note.txt", 300, std::chrono::hours(90));
    write(folder / "old.png.new", 200, std::chrono::hours(3));
    write(folder / "fresh.png.new", 200, std::chrono::hours(0));

    // Under its size: nothing goes but the old leftover.
    check(ConsistPictures::clean(folder, 6000, 3000) == 5000, "a folder under its size keeps its pictures");
    check(!std::filesystem::exists(folder / "old.png.new"), "a half-written file left hours ago goes");
    check(std::filesystem::exists(folder / "fresh.png.new"), "a file being written now stays");
    for (int i = 0; i < 5; ++i) check(std::filesystem::exists(folder / ("p" + std::to_string(i) + ".png")), "picture " + std::to_string(i) + " kept");

    // Over it: down to `after`, the longest unused first.
    check(ConsistPictures::clean(folder, 4500, 2500) == 2000, "a folder over its size is cleaned down");
    check(!std::filesystem::exists(folder / "p0.png") && !std::filesystem::exists(folder / "p1.png") && !std::filesystem::exists(folder / "p2.png"),
          "the longest unused pictures go first");
    check(std::filesystem::exists(folder / "p3.png") && std::filesystem::exists(folder / "p4.png"), "the pictures used lately stay");
    check(std::filesystem::exists(folder / "note.txt"), "a file that is not a picture is left alone");
    // No folder at all: nothing, and no failure.
    check(ConsistPictures::clean(scratch / "none_such", 10, 5) == 0, "a folder that is not there");
    std::filesystem::remove_all(folder, error);
}

void missing_car_check(const std::filesystem::path& scratch) {
    std::error_code error;
    const auto folder = scratch / "missing";
    std::filesystem::remove_all(folder, error);
    openrts::core::Vfs vfs;
    vfs.build_index();
    const auto made = ConsistPictures::make(vfs, folder, "no_such_folder", "no_such_car", false);
    check(made.pixels.empty() && !made.error.empty(), "a car that is not there gives no picture");
    check(!std::filesystem::exists(folder) || std::filesystem::is_empty(folder), "and no file");
    std::filesystem::remove_all(folder, error);
}

void content_checks(const std::filesystem::path& root, const std::filesystem::path& scratch) {
    std::error_code error;
    const auto folder = scratch / "pictures";
    std::filesystem::remove_all(folder, error);
    openrts::core::Vfs vfs;
    openrts::core::mount_installation(vfs, root, openrts::core::load_installation_config(root));
    vfs.build_index();
    const auto stock = openrts::editor::list_stock(vfs);
    check(stock.size() > 100, "the installation's cars are listed");
    if (stock.size() <= 100) return;
    // A sample across the whole list: every car of a step that gives 48.
    const std::size_t step = stock.size() / 48;
    std::size_t asked = 0, made_now = 0, no_model = 0, from_files = 0, covered = 0;
    double ms = 0.0, slowest = 0.0;
    std::string slowest_car;
    std::vector<const openrts::editor::StockItem*> drawn;
    for (std::size_t i = 0; i < stock.size(); i += step) {
        const auto& item = stock[i];
        ++asked;
        const auto made = ConsistPictures::make(vfs, folder, item.folder, item.name, item.engine);
        if (made.pixels.empty()) {
            ++no_model;
            std::cout << "  no picture: " << item.folder << "/" << item.name << ": " << made.error << '\n';
            continue;
        }
        check(made.pixels.size() == std::size_t{ConsistPictures::width} * ConsistPictures::height * 4, "a picture's size: " + item.name);
        check(!made.from_file, "the first picture of a car is drawn, not read: " + item.name);
        ++made_now;
        ms += made.ms;
        if (made.ms > slowest) {
            slowest = made.ms;
            slowest_car = item.folder + "/" + item.name;
        }
        // The car fills a good part of it: over a twelfth of its pixels are not clear.
        std::size_t solid = 0;
        for (std::size_t p = 3; p < made.pixels.size(); p += 4) solid += made.pixels[p] > 128 ? 1 : 0;
        if (solid * 12 > made.pixels.size() / 4) ++covered;
        else std::cout << "  thin picture: " << item.folder << "/" << item.name << ": " << solid << " solid pixels\n";
        drawn.push_back(&item);
    }
    check(made_now * 10 >= asked * 8, "pictures are made for most of the cars asked for");
    check(covered * 10 >= made_now * 9, "the cars fill their pictures");
    // The second time: from the files.
    const auto begun = std::chrono::steady_clock::now();
    for (const auto* item : drawn) {
        const auto again = ConsistPictures::make(vfs, folder, item->folder, item->name, item->engine);
        if (again.from_file && again.pixels.size() == std::size_t{ConsistPictures::width} * ConsistPictures::height * 4) ++from_files;
    }
    const double again_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begun).count();
    check(from_files == drawn.size(), "the second time every picture comes from its file");
    std::uintmax_t bytes = 0;
    std::size_t files = 0;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        bytes += it->file_size(error);
        ++files;
    }
    check(files == drawn.size(), "a file a picture, none left half-written");
    std::cout << "consist pictures: " << stock.size() << " cars, asked " << asked << ", drawn " << made_now << " (" << (made_now ? ms / static_cast<double>(made_now) : 0.0)
              << " ms each, the slowest " << slowest << " ms: " << slowest_car << "), no picture " << no_model << ", filling the picture " << covered << "; again from files "
              << from_files << " in " << again_ms << " ms; " << files << " files, " << bytes << " bytes\n";
    // Left for a look (the build tree's scratch); the next run starts clean.
}

} // namespace

int main(const int argc, char** argv) {
    const auto scratch = argc > 2 ? std::filesystem::path(argv[2]) : std::filesystem::temp_directory_path() / "openrts_consist_pictures_test";
    folder_checks(scratch);
    missing_car_check(scratch);
    if (argc > 1) content_checks(std::filesystem::path(argv[1]), scratch);
    if (failures == 0) std::cout << "consist_pictures_test: ok\n";
    return failures == 0 ? 0 : 1;
}
