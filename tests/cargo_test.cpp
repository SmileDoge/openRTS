// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Cargo formats: RTSCargo.dat's WagonTypes, RTSObjects.dat, a .sd's
// ESD_Pickup_Object, a world Pickup, the cargo kinds (docs/reverse/cargo.md).

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include <openrts/core/vfs.hpp>
#include <openrts/formats/cargo.hpp>
#include <openrts/formats/route_world.hpp>
#include <openrts/formats/shape_description.hpp>

#include "test_temp.hpp"

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    if (!ok) {
        ++failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

bool near(float a, float b) {
    return std::abs(a - b) < 1e-3f;
}

void wagon_types() {
    using namespace openrts::formats;
    const std::string text = R"(SIMISA@@@@@@@@@@JINX0D0t______

CargoTypes (
	Cargo ( ID ( COAL ) Name ( "Coal" ) Density ( 5000.0 ) Texture ( "coal.ace" ) SMSTrigger ( 1 2 ) )
)
WagonTypes (
	WagonType (
		Name ( "Hopper" )
		WagonName (
			Pattern ( "*Hopper*e.wag" )
			Pattern ( "R_HopperDos_CNII-DVZ*e.wag" )
		)
		LoadingType ( PILE )
		LoadingType ( DUMP )
		IntakePoints (
			IntakePoint ( 0.0 4.35 0.0 2.0 )
			DumpPoint ( 0.0 1.0 -1.8  0.2 )
			DumpPoint ( 0.0 1.0  1.8  0.2 )
		)
		Capacity ( 0.55 )
		DumpSpeed ( 0.72 )
		MaximumWeight ( 370.0 )
	)
	WagonType (
		Name ( "Gondola" )
		WagonName ( Pattern ( "*Gondola*e.wag" ) Filename ( "RRT_TD_MailCar_0001.wag" ) )
		LoadingType ( PILE )
		LoadingType ( CONTAINER )
		LoadingAreas (
		LoadingArea (
			BoundingBox ( -1.45 1.30 -6.40 1.50 3.40 6.40 )
				DumpFromSide ( BOTTOM )
			)
		)
		MaximumWeight ( 658.0 )
		DumpSpeed ( 2.5 )
		DumpMaxVelocity ( 0.0 )
	)
	WagonType (
		Name ( Flatcar )
		WagonName ( Filename ( mdd_Flatcar_trainz-13-7024-512e.wag ) )
		LoadingType ( CONTAINER )
		LoadingAreas ( 3
			LoadingArea ( BoundingBox ( -1.5 1.30 -12.26 1.5 6.0 12.26 ) )
			LoadingArea ( BoundingBox ( -1.5 1.30 0.04 1.5 6.0 12.25 ) LoadingType ( STACK ) )
			LoadingArea ( BoundingBox ( -1.5 1.30 -12.25 1.5 6.0 -0.04 ) Invisible ( 1 ) )
		)
	)
	WagonType (
		Name ( "Dumpcar" )
		WagonName ( Filename ( dump_anim.wag ) )
		LoadingType ( PILE ) LoadingType ( DUMP )
		LoadingAreas ( LoadingArea ( BoundingBox ( -1.45 1.30 -6.40 1.50 3.40 6.40 )
			LoadingAnimation ( LoadingUnloading ( 2 ) Nodes ( 1 BODY ) AnimTime ( 4 ) ) ) )
		LoadingAnimation ( LoadingUnloading ( 3 ) Nodes ( 2 HATCH_L HATCH_R ) ForLoadingType ( PILE ) AnimFrame ( 10 ) )
	)
)
)";
    CargoDescriptions descriptions;
    parse_cargo_descriptions(text, descriptions);
    check(descriptions.wagons.size() == 4, "four WagonTypes, CargoTypes skipped: " + std::to_string(descriptions.wagons.size()));
    if (descriptions.wagons.size() != 4) return;
    const auto& dump = descriptions.wagons[3];
    check(dump.animations.size() == 2, "a dump car's two LoadingAnimations");
    if (dump.animations.size() == 2) {
        check(dump.animations[0].loading_unloading == 2 && dump.animations[0].nodes == std::vector<std::string>{"BODY"}
                  && near(dump.animations[0].time, 4.0f) && dump.animations[0].areas == 1,
              "an area's: tipping while unloading, for its own area");
        check(dump.animations[1].nodes.size() == 2 && dump.animations[1].nodes[1] == "HATCH_R" && dump.animations[1].frame == 10
                  && dump.animations[1].loading == cargo_pile && near(dump.animations[1].time, 2.0f),
              "the car's: its hatches, frame 10, AnimTime 2 s by default");
    }
    const auto& hopper = descriptions.wagons[0];
    check(hopper.name == "Hopper", "the hopper's name");
    check(hopper.loading == (cargo_pile | cargo_dump), "the hopper's loading types");
    check(hopper.intakes.size() == 1 && near(hopper.intakes[0].position[1], 4.35f) && near(hopper.intakes[0].tolerance, 2.0f),
          "the hopper's intake point");
    check(hopper.dumps.size() == 2 && near(hopper.dumps[1].position[2], 1.8f), "the hopper's dump points");
    check(near(hopper.capacity, 0.55f) && near(hopper.maximum_weight, 370.0f) && near(hopper.dump_speed, 0.72f), "the hopper's numbers");
    check(hopper.dump_max_velocity < 0.0f, "no DumpMaxVelocity: -1");
    const auto& gondola = descriptions.wagons[1];
    check(gondola.areas.size() == 1 && gondola.areas[0].dump_side == "bottom", "the gondola's area");
    check(gondola.areas.size() == 1 && near(gondola.areas[0].box.low[2], -6.4f) && near(gondola.areas[0].box.high[1], 3.4f),
          "the gondola's box");
    check(near(gondola.areas[0].box.volume(), 2.95f * 2.1f * 12.8f), "the box's volume");
    check(gondola.dump_max_velocity == 0.0f, "DumpMaxVelocity 0");
    const auto& flat = descriptions.wagons[2];
    check(flat.areas.size() == 3 && flat.areas[1].loading == cargo_stack && flat.areas[2].invisible, "the flat car's areas");
    check(flat.loading == cargo_container, "an area's LoadingType is not the car's");

    check(descriptions.find("ru_Hopper_X_0001e.wag") == &hopper, "a pattern matches, any case");
    check(descriptions.find("TRAINS/TRAINSET/x/R_HopperDos_CNII-DVZ_3e.wag") == &hopper, "a path's file name matches");
    check(descriptions.find("rrt_td_mailcar_0001.wag") == &gondola, "a Filename matches, any case");
    check(descriptions.find("mdd_Flatcar_trainz-13-7024-512e.wag") == &flat, "an unquoted Filename");
    check(descriptions.find("ru_Hopper_X_0001.wag") == nullptr, "the pattern's tail must match");
}

void cargo_objects() {
    using namespace openrts::formats;
    const std::string text = R"(SIMISA@@@@@@@@@@JINX0C3t______
ServiceObjects ( ServiceObject ( ID ( DRAG_NORMAL ) Type ( DRAG ) Shape ( drag.s ) ) )
CargoObjects (
	CargoObject ( ID ( Container1_1 ) Name ( "Container 1_1 loaded" ) LoadingType ( CONTAINER )
		Shape ( t_container1_1.s ) Size ( -1.3 2.8 6.05 1.3 0.0 -6.05 ) Stackable ( 3 ) Mass ( 50t ) MassMaximum ( 150t ) )
	CargoObject ( ID ( zaprail ) LoadingType ( STACK ) LoadingType ( CONTAINER ) Shape ( zaprail.s )
		Size ( -1.000 0.000 -6.250 1.000 0.500 6.250 ) Stackable ( 9 ) Mass ( 0.05t ) )
	CargoObject ( ID ( "flour bag" ) Name ( "Мука, мешок" ) LoadingType ( STACK ) Volume ( 0.06 ) Mass ( 50 ) )
)
)";
    std::vector<CargoObject> objects;
    parse_cargo_objects(text, objects);
    check(objects.size() == 3, "three cargo objects, the service object skipped: " + std::to_string(objects.size()));
    if (objects.size() != 3) return;
    check(objects[0].id == "Container1_1" && objects[0].loading == cargo_container, "the container's id and type");
    check(near(objects[0].mass, 50000.0f) && near(objects[0].mass_maximum, 150000.0f), "50t: 50000 kg");
    check(objects[0].size && near(objects[0].size->low[1], 0.0f) && near(objects[0].size->high[2], 6.05f), "Size sorted");
    check(objects[0].stackable == 3, "Stackable");
    const auto e = objects[0].extent();
    check(near(e[0], 2.6f) && near(e[1], 2.8f) && near(e[2], 12.1f), "the container's extent");
    check(objects[1].loading == (cargo_stack | cargo_container) && near(objects[1].mass, 50.0f), "rails: two types, 0.05t");
    check(objects[2].id == "flour bag" && !objects[2].size && near(objects[2].volume, 0.06f), "a quoted id, Volume");
    check(near(objects[2].extent()[0], std::cbrt(0.06f)), "a Volume's extent is its cube");

    const std::string route = R"(CargoObjects ( CargoObject ( ID ( ZAPRAIL ) LoadingType ( STACK ) Mass ( 1t ) ) ))";
    parse_cargo_objects(route, objects);
    check(objects.size() == 3 && near(objects[1].mass, 1000.0f), "the route's object replaces the global one of its id");
}

void pickup_shape() {
    using namespace openrts::formats;
    const std::string sd = R"(SIMISA@@@@@@@@@@JINX0t1t______

shape ( BGM_CargoType_MAIL.s
	ESD_Detail_Level ( 0 )
	ESD_Pickup_Object ( PickupCraneOriented ( 1 ) PickupCraneType ( 1 ) PickupType ( 12 0.0 )
		CargoTable ( Item ( CONTAINER Container mail1 -1 -1 ) Item ( PILE COAL COAL 10 5t ) )
		SpeedRange ( 0.0 0.5 ) PickupArea ( -1.25 -0.1 -8 1.25 12.4 8 )
		PickupCraneShapeNodes ( Bridge ( MOST ) Hook ( KRUK ) HookInitialHeight ( 6.5 ) ) )
)
)";
    const auto parsed = parse_shape_description(sd);
    check(parsed.ok() && parsed.value->pickup.has_value(), "ESD_Pickup_Object read");
    if (!parsed.ok() || !parsed.value->pickup) return;
    const auto& pickup = *parsed.value->pickup;
    check(pickup.type == 12 && pickup.crane_type == 1 && pickup.crane_oriented == 1, "a crane's type");
    check(near(pickup.speed_max, 0.5f), "SpeedRange");
    check(pickup.area && near(pickup.area->low[2], -8.0f) && near(pickup.area->high[1], 12.4f), "PickupArea");
    check(pickup.table.size() == 2, "two CargoTable items");
    if (pickup.table.size() == 2) {
        check(pickup.table[0].loading == cargo_container && pickup.table[0].object == "mail1" && pickup.table[0].count == -1,
              "a container item, no limit");
        check(pickup.table[1].loading == cargo_pile && pickup.table[1].cargo == "coal" && pickup.table[1].object.empty()
                  && pickup.table[1].count == 10 && near(pickup.table[1].mass, 5000.0f),
              "a bulk item names no object, its mass in tonnes");
    }
    check(pickup.crane_nodes && pickup.crane_nodes->bridge == "MOST" && near(pickup.crane_nodes->hook_height, 6.5f), "the crane's nodes");
    check(pickup_loading(12) == (cargo_container | cargo_stack | cargo_box), "a crane loads containers, stacks and boxes");

    const std::string fuel = R"(shape ( terminal.s ESD_Pickup_Object ( SpeedRange ( 0.0 0.0 ) PickupType ( 7 0 ) PickupAnimData ( 0 1 )
		PickupCapacity ( 10000 1.25 ) CargoType ( GASOLINE ) PickupPoints ( 2 1 2 3 4 5 6 ) PickupLength ( 15.0 ) ) ))";
    const auto rack = parse_shape_description(fuel);
    check(rack.ok() && rack.value->pickup && rack.value->pickup->type == 7, "a rack's type");
    if (rack.ok() && rack.value->pickup) {
        const auto& p = *rack.value->pickup;
        check(p.cargo == "gasoline" && near(p.capacity, 10000.0f) && near(p.speed, 1.25f) && near(p.length, 15.0f), "a rack's numbers");
        check(p.points.size() == 2 && near(p.points[1][0], 4.0f) && near(p.points[1][2], 6.0f), "PickupPoints after their count");
    }
    check(!parse_shape_description("shape ( plain.s ESD_Detail_Level ( 0 ) )").value->pickup, "no pickup");
}

void world_pickup() {
    using namespace openrts::formats;
    const std::string text = R"(SIMISA@@@@@@@@@@JINX0w0t______
Tr_Worldfile (
	Pickup (
		UiD ( 7343 )
		SpeedRange ( 0 5 )
		PickupType ( 4 1 )
		PickupAnimData ( 0 0 )
		PickupCapacity ( 1000 2 )
		TrItemId ( 0 3339 )
		CollideFlags ( 576 )
		FileName ( rm_univ-zapravka.s )
		Position ( 10 20 30 )
		QDirection ( 0 0 0 1 )
	)
)
)";
    const auto tile = parse_world_tile(text, "w+000000+000000.w");
    check(tile.ok() && tile.objects.size() == 1, "a world pickup read");
    if (!tile.ok() || tile.objects.size() != 1) return;
    const auto& object = tile.objects[0];
    check(object.kind == WorldObjectKind::pickup && object.pickup_type == 4 && near(object.pickup_type_value, 1.0f), "PickupType");
    check(near(object.pickup_speed_range[1], 5.0f) && near(object.pickup_capacity[0], 1000.0f) && near(object.pickup_capacity[1], 2.0f),
          "SpeedRange and PickupCapacity");
    check(object.rail_items.size() == 1 && object.rail_items[0] == 3339 && object.uid == 7343, "the common fields still read");
}

void kinds() {
    using namespace openrts::formats;
    CargoKinds kinds;
    check(kinds.find("COAL") && kinds.find("coal")->code == 10 && near(kinds.find("coal")->density, 1500.0f), "coal: code 10, 1500");
    check(kinds.find(54) && kinds.find(54)->id == "iron_ore" && near(kinds.find(54)->pile, 0.2f), "iron ore by code");
    check(kinds.find("coal")->texture == "RTSCargo_coal", "RTS's texture stem");
    const std::string own = "\xEF\xBB\xBF" R"(CargoTypes (
	Cargo ( ID ( ASH ) Name ( "Ash" ) RussianName ( "Зола" ) Density ( 1000 ) Pile ( 0.4 ) )
	Cargo ( ID ( CASTIRON ) Name ( "Cast iron" ) Density ( 7200 ) LoadingType ( STACK ) Texture ( "oRTSCargo_castiron.ace" ) )
	Cargo ( ID ( coal ) Name ( "Not RTS's coal" ) Density ( 1 ) )
))";
    check(kinds.add_own(own) == 2, "two own kinds, RTS's coal kept");
    const auto* ash = kinds.find("ash");
    check(ash && ash->own && ash->code >= 1000 && ash->russian_name == "Зола" && ash->loading == cargo_pile, "ash read");
    check(ash && ash->texture == "oRTSCargo_ash" && near(ash->pile, 0.4f), "ash's texture by its id");
    const auto* iron = kinds.find("CastIron");
    check(iron && iron->texture == "oRTSCargo_castiron" && iron->loading == cargo_stack && iron->code == ash->code + 1, "cast iron");
    check(near(kinds.find("coal")->density, 1500.0f), "coal unchanged");
}

// The kinds openRTS ships (packs/cargo): every one read, the testers' figures.
void shipped_kinds() {
    using namespace openrts::formats;
    std::ifstream file(OPENRTS_SOURCE_DIR "/packs/cargo/TRAINS/TRAINSET/DEFAULT/openRTSCargo.dat", std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    CargoKinds kinds;
    std::string error;
    check(kinds.add_own(bytes, &error) == 39 && error.empty(), "openRTSCargo.dat: thirty-nine kinds (" + error + ")");
    const auto* oilcake = kinds.find("OILCAKE");
    check(oilcake && oilcake->russian_name == "Жмых" && near(oilcake->density, 600.0f) && oilcake->loading == cargo_pile &&
              oilcake->texture == "oRTSCargo_oilcake",
          "oilcake: Жмых, 600 kg/m³, a pile, oRTSCargo_oilcake");
    // The numbers saves and the network use: a kind's place in the file. New
    // kinds go to its end.
    int code = 1000;
    for (const char* id : {"ASH", "CLAY", "GYPSUM", "SHALE", "GLASSSHARDS", "WOODCHIPS", "SALT", "PORODA", "COKE", "SLAG", "CASTIRON", "SINTER", "OILCAKE",
                           "KEROSENE", "BITUMEN", "LIQUIDNITROGEN", "METHANOL", "RESIN", "VEGETABLEOIL", "SYRUP", "MILK", "WINE", "AMMONIA",
                           "PELLETS", "STONE", "SUGARBEET", "BEETPULP", "LIMESTONE", "CLINKER",
                           "WHEAT", "RYE", "BARLEY", "CORN", "PEAS", "OILMEAL", "BRAN", "SUNFLOWER", "RAPESEED", "SCRAP"}) {
        const auto* kind = kinds.find(id);
        check(kind && kind->code == code, std::string(id) + " keeps its number");
        ++code;
    }
    // The testers' six of 2026-12-29.
    for (const auto& [id, name, density] : {std::tuple{"PELLETS", "Железорудные окатыши", 2000.0f}, std::tuple{"STONE", "Бутовый камень", 1500.0f},
                                            std::tuple{"SUGARBEET", "Сахарная свёкла", 600.0f}, std::tuple{"BEETPULP", "Свекловичный жом", 600.0f},
                                            std::tuple{"LIMESTONE", "Известняк", 1300.0f}, std::tuple{"CLINKER", "Цементный клинкер", 1500.0f}}) {
        const auto* kind = kinds.find(id);
        check(kind && kind->russian_name == name && near(kind->density, density) && kind->loading == cargo_pile, std::string(id) + ": its name, its density, a pile");
    }
    // The nine grain ones of the same day; RTS's own grain stays beside them.
    for (const auto& [id, name, density] : {std::tuple{"WHEAT", "Пшеница", 770.0f}, std::tuple{"RYE", "Рожь", 720.0f}, std::tuple{"BARLEY", "Ячмень", 650.0f},
                                            std::tuple{"CORN", "Кукуруза", 750.0f}, std::tuple{"PEAS", "Горох", 800.0f}, std::tuple{"OILMEAL", "Шрот", 600.0f},
                                            std::tuple{"BRAN", "Отруби", 300.0f}, std::tuple{"SUNFLOWER", "Семена подсолнечника", 400.0f},
                                            std::tuple{"RAPESEED", "Рапс", 670.0f}}) {
        const auto* kind = kinds.find(id);
        check(kind && kind->russian_name == name && near(kind->density, density) && kind->loading == cargo_pile, std::string(id) + ": its name, its density, a pile");
        check(kind && kind->texture.starts_with("oRTSCargo_") && kind->texture_instead == "RTSCargo_grain", std::string(id) + ": its texture, RTS's grain till there is one");
    }
    check(kinds.find("grain") && kinds.find("grain")->code == 51 && kinds.find("CLINKER")->texture_instead.empty(), "RTS's grain as it was; no second texture where none is named");
    const auto* scrap = kinds.find("scrap");
    check(scrap && scrap->russian_name == "Стальной лом" && near(scrap->density, 700.0f) && scrap->loading == cargo_pile && scrap->texture == "oRTSCargo_scrap",
          "steel scrap: 700 kg/m³, a pile, its own texture");
    check(std::ifstream(OPENRTS_SOURCE_DIR "/packs/cargo/GLOBAL/TEXTURES/oRTSCargo_scrap1.ace").good(), "the scrap's texture is there");
    const auto* kerosene = kinds.find("kerosene");
    const auto* ammonia = kinds.find("ammonia");
    check(kerosene && kerosene->loading == (cargo_liquid | cargo_tank_oil) && near(kerosene->density, 800.0f) && kerosene->russian_name == "Керосин", "kerosene: a liquid, 800 kg/m³");
    check(ammonia && ammonia->loading == (cargo_gas | cargo_tank_gas) && near(ammonia->density, 610.0f) && ammonia->russian_name == "Аммиак", "ammonia: a gas, 610 kg/m³");
}

std::string shipped_objects_file() {
    std::ifstream file(OPENRTS_SOURCE_DIR "/packs/cargo/TRAINS/TRAINSET/DEFAULT/openRTSObjects.dat", std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

// The cargo objects openRTS ships, for covered cars (testers' list, 2026-12-31).
void shipped_objects() {
    using namespace openrts::formats;
    std::vector<CargoObject> objects;
    std::string error;
    parse_cargo_objects(shipped_objects_file(), objects, &error);
    check(objects.size() == 18 && error.empty(), "openRTSObjects.dat: eighteen objects, " + std::to_string(objects.size()) + " (" + error + ")");
    std::set<std::string> ids, codes;
    for (const auto& o : objects) {
        ids.insert(o.id);
        codes.insert(o.code);
        check(o.id.starts_with("oRTS_") && !o.name.empty() && !o.russian_name.empty() && o.name != o.russian_name, o.id + ": an ID of openRTS's, its two names");
        check(o.loading == cargo_box && o.shape == "gruz0.s" && o.size && o.stackable == 0, o.id + ": a box without a look, as RTS's flour");
        check(o.carload && near(o.mass, 60000.0f) && o.mass_maximum == 0.0f, o.id + ": a carload, 60 t where the car has no pair");
        check(o.code.size() == 6 && !o.label_words.empty(), o.id + ": its code, its words on a label");
    }
    check(ids.size() == 18 && codes.size() == 18, "no ID and no code twice");
    const auto code = [&](const char* id) {
        for (const auto& o : objects)
            if (o.id == id) return o.code;
        return std::string("none");
    };
    check(code("oRTS_copper") == "332146" && code("oRTS_feed") == "541024" && code("oRTS_enamels") == "466552", "rolled copper by its own code, not sheet steel's");
}

// One with a model and a weight of its own (the flat cars' cargoes to come), and RTS's beside it.
void object_fields() {
    using namespace openrts::formats;
    std::vector<CargoObject> objects;
    parse_cargo_objects(R"(CargoObjects (
	CargoObject ( ID ( oRTS_billets ) Name ( "Steel billets" ) RussianName ( "Заготовки стальные" ) LoadingType ( STACK ) Shape ( billets.s )
		Size ( -1.2 0 -3 1.2 0.5 3 ) Stackable ( 2 ) Mass ( 11.5t ) MassMaximum ( 20t ) EtsngCode ( 314059 ) LabelWords ( Заготов "стальн" ) )
	CargoObject ( ID ( muka ) Name ( мешки-мука ) LoadingType ( CONTAINER ) LoadingType ( BOX ) Shape ( gruz0.s ) Size ( -0.1 -0.1 -0.1 0.1 0.1 0.1 ) Mass ( 50.5t ) )
))",
                        objects);
    check(objects.size() == 2, "two objects");
    if (objects.size() != 2) return;
    const auto& billets = objects[0];
    check(!billets.carload && near(billets.mass, 11500.0f) && near(billets.mass_maximum, 20000.0f) && billets.stackable == 2 && billets.code == "314059"
              && near(billets.extent()[2], 6.0f) && billets.label_words == std::vector<std::string>{"заготов", "стальн"},
          "a model, a size, a stack, a weight of its own and a code; its words in small letters");
    const auto& flour = objects[1];
    check(!flour.carload && flour.code.empty() && flour.russian_name.empty() && flour.label_words.empty() && flour.name == "мешки-мука", "RTS's own has none of openRTS's fields");
}

// What an installation, openRTS and a route each say of an object.
void objects_of_the_content() {
    using namespace openrts;
    const auto root = tests::test_temp_folder("openrts_cargo_objects_test");
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
    const auto write = [&](const std::filesystem::path& file, const std::string& text) {
        std::filesystem::create_directories((root / file).parent_path());
        std::ofstream(root / file, std::ios::binary) << text;
    };
    const auto one = [](const char* id, const char* mass) { return std::string("CargoObjects ( CargoObject ( ID ( ") + id + " ) LoadingType ( BOX ) Mass ( " + mass + " ) ) )"; };
    write("TRAINS/OBJECTS/RTSObjects.dat", one("ORTS_Feed", "5t"));
    write("TRAINS/TRAINSET/DEFAULT/openRTSObjects.dat", shipped_objects_file());
    write("ROUTES/Here/RTSObjects.dat", one("orts_slate", "7t"));
    core::Vfs vfs;
    vfs.mount_directory(root);
    vfs.build_index();
    const auto find = [](const std::vector<formats::CargoObject>& objects, const std::string& id) {
        const auto it = std::find_if(objects.begin(), objects.end(), [&](const auto& o) { return core::fold_case(o.id) == core::fold_case(id); });
        return it == objects.end() ? formats::CargoObject{} : *it;
    };
    const auto all = formats::load_cargo_objects(vfs, std::nullopt);
    check(all.size() == 18 && near(find(all, "oRTS_feed").mass, 5000.0f) && !find(all, "oRTS_feed").carload, "one the installation has is the installation's");
    check(find(all, "oRTS_slate").carload, "the others are openRTS's");
    const auto here = formats::load_cargo_objects(vfs, core::VirtualPath::parse("ROUTES/Here"));
    check(here.size() == 18 && near(find(here, "oRTS_slate").mass, 7000.0f) && !find(here, "oRTS_slate").carload, "a route's goes over openRTS's");
    std::filesystem::remove_all(root, ignored);
}

// Tank cars by what they are for (a tester's request, 2026-12-28): the shipped
// TankTypes over RTS's WagonTypes, which call every one LIQUID and GAS.
void tank_types() {
    using namespace openrts::formats;
    CargoDescriptions cars;
    parse_cargo_descriptions(R"(SIMISA@@@@@@@@@@JINX0D0t______
CargoTypes (
	WagonType (
		Name ( "Hopper" ) WagonName ( Pattern ( "*Hopper*e.wag" ) ) LoadingType ( PILE ) Capacity ( 0.5 )
	)
	WagonType (
		Name ( "Tanker" ) WagonName ( Pattern ( "*Tank*e.wag" ) ) LoadingType ( LIQUID ) LoadingType ( GAS ) Capacity ( 0.5 )
	)
)
)",
                             cars);
    std::ifstream file(OPENRTS_SOURCE_DIR "/packs/cargo/TRAINS/TRAINSET/DEFAULT/openRTSCargo.dat", std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    CargoKinds kinds;
    kinds.add_own(bytes);
    const auto* before = cars.find("zdsFr_Tanker-0001e.wag");
    check(before && before->loading == (cargo_liquid | cargo_gas), "without the tank types a tank car is RTS's");
    cars.add_tanks(bytes);
    check(cars.tanks.size() == 5, "five tank types: " + std::to_string(cars.tanks.size()));
    const auto takes = [&](const char* car, const char* kind) {
        const auto* c = cars.find(car);
        const auto* k = kinds.find(kind);
        check(c && k, std::string(car) + ", " + kind + ": known");
        return c && k && (c->loading & k->loading) != 0;
    };
    // The words of the request: vegetable oil into none for chemicals, oil or gas; into a gas tank only gases.
    for (const char* car : {"rzFr_Tanker-0001e.wag", "R_Tank15-1548_51160927_e.wag", "zdsFr_Tanker-0001e.wag", "mdd_tanker-002e.wag", "mdd_Tanker-003e.wag"})
        check(!takes(car, "VEGETABLEOIL") && !takes(car, "MILK"), std::string(car) + ": no vegetable oil, no milk");
    for (const auto& kind : kinds.all())
        if (kind.loading & cargo_tank) {
            const bool gas = kind.id == "gas" || kind.id == "AMMONIA" || kind.id == "LIQUIDNITROGEN";
            check(takes("zdsFr_Tanker-0007e.wag", kind.id.c_str()) == gas, "a gas tank, " + kind.id);
            check((kind.loading & cargo_tank_for) != 0, kind.id + ": says which tanks it goes into");
            check(takes("some_Tank_e.wag", kind.id.c_str()), "a tank nobody named takes " + kind.id);
        }
    check(takes("rzFr_Tanker-0001e.wag", "oil") && takes("tsrFr_Tanker-0027e.wag", "diesel") && !takes("rzFr_Tanker-0001e.wag", "chemical") &&
              !takes("rzFr_Tanker-0001e.wag", "gas"),
          "an oil tank: oil products only");
    check(takes("mdd_Tanker-001e.wag", "METHANOL") && !takes("mdd_Tanker-001e.wag", "gasoline"), "the methanol tank: chemicals");
    check(takes("R_Tank15-1412_57234338_e.wag", "SYRUP") && takes("R_Tank15-1412_57234338_e.wag", "VEGETABLEOIL") && !takes("R_Tank15-1412_57234338_e.wag", "chemical"),
          "the syrup tank: food");
    const auto* hopper = cars.find("My_Hopper_e.wag");
    check(hopper && hopper->loading == cargo_pile && hopper == &cars.wagons[0], "a hopper is not touched");
    // Every rack fills and drains every tank.
    for (const auto& tank : cars.tanks)
        for (const std::uint16_t type : {5, 7, 16}) check((pickup_loading(type) & tank.loading) != 0, "a rack works each tank");
    // A WagonType that says it itself keeps its word.
    CargoDescriptions own;
    parse_cargo_descriptions(R"(SIMISA@@@@@@@@@@JINX0D0t______
CargoTypes ( WagonType ( WagonName ( Pattern ( "zdsFr_Tanker*" ) ) LoadingType ( TANK_FOOD ) ) )
)",
                             own);
    own.add_tanks(bytes);
    const auto* said = own.find("zdsFr_Tanker-0001e.wag");
    check(said && said->loading == cargo_tank_food, "a WagonType's own TANK_FOOD stands");
}

} // namespace

int main() {
    tank_types();
    wagon_types();
    cargo_objects();
    pickup_shape();
    world_pickup();
    kinds();
    shipped_kinds();
    shipped_objects();
    object_fields();
    objects_of_the_content();
    if (failures) std::cerr << failures << " failure(s)\n";
    return failures == 0 ? 0 : 1;
}
