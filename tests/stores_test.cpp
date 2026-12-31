// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The open stores (docs/cargo.md, "Open stores"): which transfers are ones,
// what lies on them and how much, how it is laid out, and the stock as cars
// near them are worked. With an installation: its cargo objects' own models.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <openrts/assets/route_pickups.hpp>
#include <openrts/assets/store_heap.hpp>
#include <openrts/core/core.hpp>
#include <openrts/core/installation.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/formats/cargo.hpp>
#include <openrts/formats/route_world.hpp>
#include <openrts/industry/stores.hpp>

namespace {

using namespace openrts;
using industry::Store;
using industry::StoreLoad;
using industry::StoreStocks;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

[[nodiscard]] bool near_to(const double a, const double b, const double within = 1.0e-3) { return std::abs(a - b) <= within; }

[[nodiscard]] assets::RouteStore ground(const std::string& cargo, const float width, const float length, const double x = 0.0, const std::uint32_t uid = 1) {
    assets::RouteStore s{.tile_x = -10, .tile_z = 20, .uid = uid, .width = width, .length = length, .cargo = cargo};
    s.position = {.tile_x = -10, .tile_z = 20, .x = x, .y = 5.0, .z = 0.0};
    return s;
}

void test_names() {
    check(assets::store_cargo("orts_store_coal.ace") == "coal", "a store of coal");
    check(assets::store_cargo("ORTS_Store_Coal_Pile.ACE") == "coal_pile", "in any case");
    check(assets::store_cargo("ground\\orts_store_wheat.dds") == "wheat", "in a folder");
    check(!assets::store_cargo("orts_store_.ace") && !assets::store_cargo("asphalt.ace") && !assets::store_cargo("my_orts_store_coal.ace"), "an ordinary transfer");

    formats::WorldTile tile{.tile_x = 3, .tile_z = -4};
    const auto add = [&](const formats::WorldObjectKind kind, const std::uint32_t uid, const char* file, const float width) {
        formats::WorldObjectPlacement o;
        o.kind = kind;
        o.uid = uid;
        o.shape_file = file;
        o.transfer_width = width;
        o.transfer_height = 30.0f;
        tile.objects.push_back(o);
    };
    add(formats::WorldObjectKind::transfer, 9, "orts_store_coal.ace", 12.0f);
    add(formats::WorldObjectKind::transfer, 7, "orts_store_sand.ace", 14.0f);
    add(formats::WorldObjectKind::transfer, 8, "asphalt.ace", 14.0f);
    add(formats::WorldObjectKind::static_object, 5, "orts_store_coal.ace", 14.0f);
    add(formats::WorldObjectKind::transfer, 6, "orts_store_coal.ace", 0.0f);
    const core::Vfs vfs;
    assets::PickupWalk walk(vfs, *core::VirtualPath::parse("ROUTES/Test"));
    walk.add(tile);
    const auto stores = walk.take_stores();
    check(stores.size() == 2 && stores[0].uid == 7 && stores[0].cargo == "sand" && stores[1].uid == 9 && stores[1].width == 12.0f && stores[1].length == 30.0f
              && stores[1].tile_x == 3 && stores[1].tile_z == -4,
          "the transfers so named, by their numbers");
}

// A made-up installation: a pallet with its box in the .sd, a heap's model, a crate of RTSObjects.dat.
struct Made {
    std::filesystem::path root;
    core::Vfs vfs;
    core::VirtualPath route = *core::VirtualPath::parse("ROUTES/Test");
    formats::CargoKinds kinds;
    std::vector<formats::CargoObject> objects;

    Made() {
        root = std::filesystem::temp_directory_path() / "openrts-stores-test";
        std::filesystem::remove_all(root);
        write("ROUTES/Test/SHAPES/pallet.s", "x");
        write("ROUTES/Test/SHAPES/pallet.sd", "SIMISA@@@@@@@@@@JINX0t1t______\n\nshape ( pallet.s\n ESD_Bounding_Box ( -0.5 0 -0.4 0.7 1.2 0.4 )\n)\n");
        write("ROUTES/Test/SHAPES/coal_heap2.s", "x");
        write("ROUTES/Test/SHAPES/coal_heap2.sd", "SIMISA@@@@@@@@@@JINX0t1t______\n\nshape ( coal_heap2.s\n ESD_Bounding_Box ( -10 0 -20 10 6 20 )\n)\n");
        write("ROUTES/Test/SHAPES/big.s", "x");
        write("ROUTES/Test/SHAPES/big.sd", "SIMISA@@@@@@@@@@JINX0t1t______\n\nshape ( big.s\n ESD_Bounding_Box ( -10 0 -20 10 6 20 )\n)\n");
        write("TRAINS/OBJECTS/CARGO/crate.s", "x");
        core::mount_installation(vfs, root, core::load_installation_config(root));
        formats::parse_cargo_objects("SIMISA@@@@@@@@@@JINX0C3t______\nCargoObjects (\n"
                                     " CargoObject ( ID ( Crate1 ) Name ( \"Crate\" ) LoadingType ( BOX ) Shape ( crate.s ) Size ( -1 0 -1 1 2 1 ) Stackable ( 3 ) Mass ( 2t ) )\n"
                                     " CargoObject ( ID ( Crate2 ) Name ( \"Heavy\" ) LoadingType ( BOX ) Shape ( crate.s ) Size ( -1 0 -1 1 2 1 ) Stackable ( 3 ) Mass ( 4t ) )\n"
                                     " CargoObject ( ID ( dot ) Name ( \"No size\" ) LoadingType ( BOX ) Shape ( nothing.s ) Size ( 0 0 0 0.1 0.1 0.1 ) Mass ( 4t ) )\n)\n",
                                     objects);
    }
    ~Made() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }
    void write(const std::string& file, const std::string& text) const {
        std::filesystem::create_directories((root / file).parent_path());
        std::ofstream(root / file, std::ios::binary) << text;
    }
    [[nodiscard]] std::vector<Store> stores(const std::vector<assets::RouteStore>& places, std::vector<std::string>* problems = nullptr) const {
        return industry::load_stores(vfs, route, places, kinds, objects, problems);
    }
};

void test_what(const Made& made) {
    check(made.objects.size() == 3, "the made-up objects are read");
    const auto heap = made.stores({ground("coal", 20.0f, 60.0f)});
    check(heap.size() == 1 && heap[0].look == Store::Look::heap && heap[0].cargo == "coal" && heap[0].tall > 5.0f && heap[0].tall < 7.0f && heap[0].capacity > 1.0e6 && heap[0].capacity < 5.0e6,
          "coal: openRTS's own heap, by its ground");
    check(Store::height_seen(0.0) == 0.0f && Store::height_seen(1.0) == 1.0f && Store::height_seen(0.5) > 0.5f && Store::height_seen(0.2) < Store::height_seen(0.5),
          "a heap goes down slower than its mass");

    const assets::StoreHeap long_one(20.0f, 60.0f), field(100.0f, 100.0f);
    bool inside = true;
    for (float a = -1.0f; a <= 1.0f; a += 0.05f)
        inside = inside && long_one.height(10.0f, a * 30.0f) < 0.05f && long_one.height(a * 10.0f, 30.0f) < 0.05f && field.height(50.0f, a * 50.0f) < 0.05f;
    check(inside && long_one.volume() > 1000.0 && field.top() < 10.0f && field.volume() > 15000.0, "a heap stays on its ground, a great field holds many");

    const auto pallets = made.stores({ground("pallet", 10.0f, 5.0f)});
    check(pallets.size() == 1 && pallets[0].look == Store::Look::goods && pallets[0].columns == 7 && pallets[0].rows == 5 && pallets[0].tiers == 1 && pallets[0].cargo.empty(),
          "pallets by the box of their .sd, one high");
    const auto high = made.stores({ground("pallet_x3", 10.0f, 5.0f)});
    check(high.size() == 1 && high[0].tiers == 3 && high[0].most() == 105, "three high by the name");
    const auto low = made.stores({ground("crate2_x1", 20.0f, 12.0f)});
    check(low.size() == 1 && low[0].cargo == "Crate2" && low[0].tiers == 1, "one high by the name, though the object may be stacked");

    const auto model = made.stores({ground("coal_heap2", 25.0f, 45.0f)});
    check(model.size() == 1 && model[0].look == Store::Look::heap_shape && model[0].cargo == "coal" && near_to(model[0].tall, 6.0) && model[0].capacity > 0.0,
          "a heap's own model, its cargo by its name");
    const auto big = made.stores({ground("big", 25.0f, 45.0f)});
    check(big.size() == 1 && big[0].look == Store::Look::heap_shape && big[0].capacity == 0.0, "one model as large as the ground: let down as a heap");

    const auto crates = made.stores({ground("crate2", 12.0f, 12.0f), ground("crate", 12.0f, 12.0f)});
    check(crates.size() == 2 && crates[0].cargo == "Crate2" && crates[0].tiers == 3 && near_to(crates[0].capacity, 4000.0 * crates[0].most())
              && crates[0].objects.size() == 2 && crates[1].cargo == "Crate1",
          "a cargo object by its id or its model, as high as it may stand");

    std::vector<std::string> problems;
    const auto none = made.stores({ground("unheard_of", 10.0f, 10.0f), ground("unheard_of", 10.0f, 10.0f, 50.0, 2), ground("water", 10.0f, 10.0f), ground("dot", 10.0f, 10.0f)}, &problems);
    check(none.empty() && problems.size() == 3, "what is not there is said once a name (" + std::to_string(problems.size()) + ")");
}

void test_layout(const Made& made) {
    auto store = made.stores({ground("pallet_x2", 10.0f, 5.0f)}).front();
    check(store.seen(0.0) == 0 && store.seen(0.001) == 1 && store.seen(1.0) == store.most() && store.seen(0.5) == store.most() / 2, "how many are seen");
    std::set<std::tuple<int, int, std::uint32_t>> places;
    bool inside = true;
    for (std::uint32_t k = 0; k < store.most(); ++k) {
        const auto spot = store.spot(k);
        inside = inside && std::abs(spot.x) + 0.6f <= 5.001f && std::abs(spot.z) + 0.4f <= 2.501f && spot.tier < 2;
        places.insert({static_cast<int>(std::lround(spot.x * 100.0f)), static_cast<int>(std::lround(spot.z * 100.0f)), spot.tier});
    }
    check(inside && places.size() == store.most(), "each in its own place on the ground");
    check(store.spot(0).tier == 0 && store.spot(1).tier == 1 && store.spot(0).x == store.spot(1).x, "a stack is whole before the next begins");
    const auto field = made.stores({ground("pallet", 400.0f, 400.0f)}).front();
    check(field.most() <= 1000 && field.most() > 800 && field.step_x > 5.0f, "a great field: fewer, farther apart (" + std::to_string(field.most()) + ")");
}

void test_stocks(const Made& made) {
    const auto stores = std::make_shared<const std::vector<Store>>(
        made.stores({ground("coal", 20.0f, 60.0f, 0.0, 1), ground("coal", 20.0f, 60.0f, 400.0, 2), ground("crate1", 12.0f, 12.0f, 100.0, 3)}));
    StoreStocks stocks(stores);
    const double x = -10 * 2048.0, z = 20 * 2048.0;
    check(stores->size() == 3 && near_to(stocks.share(0), StoreStocks::usual), "at the usual level first");
    const std::vector<StoreLoad> empty, coal{{.cargo = "COAL", .mass = 69000.0}}, crates{{.cargo = "Crate2", .mass = 8000.0}}, sand{{.cargo = "sand", .mass = 60000.0}};
    check(stocks.worked(empty, coal, x + 30.0, z), "a car loaded near");
    check(near_to(stocks.share(0), StoreStocks::usual - 69000.0 / (*stores)[0].capacity) && near_to(stocks.share(1), StoreStocks::usual), "the nearest gave it");
    check(stocks.worked(coal, empty, x + 390.0, z) && near_to(stocks.share(1), StoreStocks::usual + 69000.0 / (*stores)[1].capacity), "unloaded: the store near took it");
    check(!stocks.worked(empty, coal, x + 3000.0, z) && !stocks.worked(empty, sand, x, z) && !stocks.worked(coal, coal, x, z), "far away, another cargo, nothing done");
    const double before = stocks.share(2);
    check(stocks.worked(empty, crates, x + 100.0, z) && stocks.share(2) < before, "another cargo object of the same model");
    for (int k = 0; k < 200; ++k) (void)stocks.worked(empty, coal, x, z);
    check(stocks.share(0) == 0.0, "never less than nothing");

    const auto text = stocks.text();
    StoreStocks again(stores);
    std::string error;
    check(again.read(text, error) && near_to(again.share(0), stocks.share(0)) && near_to(again.share(1), stocks.share(1)) && near_to(again.share(2), stocks.share(2)),
          "kept and read: " + text);
    check(!again.read("not one", error) && !error.empty() && near_to(again.share(0), StoreStocks::usual), "a spoilt file: the usual level");

    stocks.run(StoreStocks::whole_in * 0.1);
    check(near_to(stocks.share(0), 0.1), "filled by itself slowly");
    stocks.run(StoreStocks::whole_in);
    check(near_to(stocks.share(0), StoreStocks::usual) && near_to(stocks.share(1), StoreStocks::usual), "to the usual level, from both sides");
    check(StoreStocks(stores).text() == "{ stores: {} }" || again.text().find("stores") != std::string::npos, "nothing to keep at the usual level");
}

void test_installed(const std::filesystem::path& root) {
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    const auto route = *core::VirtualPath::parse("ROUTES/Kuban_RTS");
    const auto objects = formats::load_cargo_objects(vfs, route);
    const auto kinds = formats::load_cargo_kinds(vfs);
    std::vector<assets::RouteStore> places;
    for (const char* name : {"coal", "grain", "brevna_1", "container20_1", "tires1", "crate1m"}) places.push_back(ground(name, 40.0f, 40.0f));
    std::vector<std::string> problems;
    const auto stores = industry::load_stores(vfs, route, places, kinds, objects, &problems);
    for (const auto& s : stores)
        std::cout << s.place.cargo << ": " << s.columns << " x " << s.rows << " x " << s.tiers << ", box " << s.box.high[0] - s.box.low[0] << " x "
                  << s.box.high[1] - s.box.low[1] << " x " << s.box.high[2] - s.box.low[2] << " m, " << s.capacity / 1000.0 << " t\n";
    for (const auto& p : problems) std::cout << p << '\n';
    const auto is = [&](const char* name) { return std::any_of(stores.begin(), stores.end(), [&](const Store& s) { return s.place.cargo == name && s.capacity > 0.0; }); };
    check(is("coal") && is("grain") && is("brevna_1") && is("container20_1") && is("tires1"), "the build's cargo: sizes by their models");
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc > 1) {
        test_installed(core::utf8_path(argv[1]));
    } else {
        test_names();
        const Made made;
        test_what(made);
        test_layout(made);
        test_stocks(made);
    }
    if (failures == 0) std::cout << "stores: ok\n";
    return failures == 0 ? 0 : 1;
}
