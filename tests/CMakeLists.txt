# A test that falls on the build server and nowhere else: debug information in
# its program and in `library`, a PDB beside it, for the stack its crash report
# prints (crash_stack.hpp). /Z7: in the objects, as sccache wants; the code
# stays the same.
function(openrts_test_with_pdb test library)
    if(MSVC)
        target_compile_options(${test} PRIVATE /Z7)
        target_compile_options(${library} PRIVATE /Z7)
        target_link_options(${test} PRIVATE /DEBUG /OPT:REF /OPT:ICF)
    endif()
endfunction()

add_executable(openrts_core_smoke core_smoke.cpp)
openrts_configure_target(openrts_core_smoke)
openrts_copy_wgpu_runtime(openrts_core_smoke)
target_link_libraries(openrts_core_smoke PRIVATE openrts_core openrts_assets openrts_renderer)
add_test(NAME openrts.core_smoke COMMAND openrts_core_smoke)

add_executable(openrts_rts_material_test rts_material_test.cpp)
openrts_configure_target(openrts_rts_material_test)
openrts_copy_wgpu_runtime(openrts_rts_material_test)
target_link_libraries(openrts_rts_material_test PRIVATE openrts_renderer)
add_test(NAME openrts.rts_material COMMAND openrts_rts_material_test)

add_executable(openrts_light_rings_test light_rings_test.cpp)
openrts_configure_target(openrts_light_rings_test)
openrts_copy_wgpu_runtime(openrts_light_rings_test)
target_link_libraries(openrts_light_rings_test PRIVATE openrts_renderer)
add_test(NAME openrts.light_rings COMMAND openrts_light_rings_test)

# The mist, the lamps' light in the air, the signals' lenses as lamps.
add_executable(openrts_mist_test mist_test.cpp)
openrts_configure_target(openrts_mist_test)
openrts_copy_wgpu_runtime(openrts_mist_test)
target_link_libraries(openrts_mist_test PRIVATE openrts_renderer)
add_test(NAME openrts.mist COMMAND openrts_mist_test)

# The signals' lamps warming up and cooling down, the light in their hoods.
add_executable(openrts_signal_filament_test signal_filament_test.cpp)
openrts_configure_target(openrts_signal_filament_test)
openrts_copy_wgpu_runtime(openrts_signal_filament_test)
target_link_libraries(openrts_signal_filament_test PRIVATE openrts_renderer)
add_test(NAME openrts.signal_filament COMMAND openrts_signal_filament_test)

# Raindrops and snow on a cab's glass, not on labels laid over its walls
# (renderer::lies_on_surface, formats::shows_through).
add_executable(openrts_glass_labels_test glass_labels_test.cpp)
openrts_configure_target(openrts_glass_labels_test)
openrts_copy_wgpu_runtime(openrts_glass_labels_test)
target_link_libraries(openrts_glass_labels_test PRIVATE openrts_renderer)
add_test(NAME openrts.glass_labels COMMAND openrts_glass_labels_test)

add_executable(openrts_pbr_material_test pbr_material_test.cpp)
openrts_configure_target(openrts_pbr_material_test)
target_link_libraries(openrts_pbr_material_test PRIVATE openrts_renderer)
add_test(NAME openrts.pbr_material COMMAND openrts_pbr_material_test)

# What a pixel of the models' shader pays for, counted in its WGSL.
add_executable(openrts_pixel_cost_test pixel_cost_test.cpp)
openrts_configure_target(openrts_pixel_cost_test)
target_compile_definitions(openrts_pixel_cost_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME openrts.pixel_cost COMMAND openrts_pixel_cost_test)

add_executable(openrts_sky_light_test sky_light_test.cpp)
openrts_configure_target(openrts_sky_light_test)
target_link_libraries(openrts_sky_light_test PRIVATE openrts_renderer)
add_test(NAME openrts.sky_light COMMAND openrts_sky_light_test)

add_executable(openrts_rts_sky_test rts_sky_test.cpp)
openrts_configure_target(openrts_rts_sky_test)
openrts_copy_wgpu_runtime(openrts_rts_sky_test)
target_link_libraries(openrts_rts_sky_test PRIVATE openrts_renderer)
add_test(NAME openrts.rts_sky COMMAND openrts_rts_sky_test)

add_executable(openrts_terrain_test terrain_test.cpp)
openrts_configure_target(openrts_terrain_test)
openrts_copy_wgpu_runtime(openrts_terrain_test)
target_link_libraries(openrts_terrain_test PRIVATE openrts_renderer)
add_test(NAME openrts.terrain COMMAND openrts_terrain_test)

add_executable(openrts_terrain_cdlod_test terrain_cdlod_test.cpp)
openrts_configure_target(openrts_terrain_cdlod_test)
openrts_copy_wgpu_runtime(openrts_terrain_cdlod_test)
target_link_libraries(openrts_terrain_cdlod_test PRIVATE openrts_renderer)
add_test(NAME openrts.terrain_cdlod COMMAND openrts_terrain_cdlod_test)

add_executable(openrts_grass_blockers_test grass_blockers_test.cpp)
openrts_configure_target(openrts_grass_blockers_test)
openrts_copy_wgpu_runtime(openrts_grass_blockers_test)
target_link_libraries(openrts_grass_blockers_test PRIVATE openrts_renderer)
add_test(NAME openrts.grass_blockers COMMAND openrts_grass_blockers_test)

add_executable(openrts_grass_growing_test grass_growing_test.cpp)
openrts_configure_target(openrts_grass_growing_test)
openrts_copy_wgpu_runtime(openrts_grass_growing_test)
target_link_libraries(openrts_grass_growing_test PRIVATE openrts_renderer)
add_test(NAME openrts.grass_growing COMMAND openrts_grass_growing_test)

add_executable(openrts_lightning_test lightning_test.cpp)
openrts_configure_target(openrts_lightning_test)
openrts_copy_wgpu_runtime(openrts_lightning_test)
target_link_libraries(openrts_lightning_test PRIVATE openrts_renderer)
add_test(NAME openrts.lightning COMMAND openrts_lightning_test)

add_executable(openrts_snow_eddies_test snow_eddies_test.cpp)
openrts_configure_target(openrts_snow_eddies_test)
openrts_copy_wgpu_runtime(openrts_snow_eddies_test)
target_link_libraries(openrts_snow_eddies_test PRIVATE openrts_renderer)
add_test(NAME openrts.snow_eddies COMMAND openrts_snow_eddies_test)

add_executable(openrts_snow_wind_test snow_wind_test.cpp)
openrts_configure_target(openrts_snow_wind_test)
openrts_copy_wgpu_runtime(openrts_snow_wind_test)
target_link_libraries(openrts_snow_wind_test PRIVATE openrts_renderer)
add_test(NAME openrts.snow_wind COMMAND openrts_snow_wind_test)

add_executable(openrts_frustum_test frustum_test.cpp)
openrts_configure_target(openrts_frustum_test)
openrts_copy_wgpu_runtime(openrts_frustum_test)
target_link_libraries(openrts_frustum_test PRIVATE openrts_renderer)
add_test(NAME openrts.frustum COMMAND openrts_frustum_test)

# The spheres tested four at a time (renderer/sphere_cull.hpp) against the plain tests.
add_executable(openrts_sphere_cull_test sphere_cull_test.cpp)
openrts_configure_target(openrts_sphere_cull_test)
openrts_copy_wgpu_runtime(openrts_sphere_cull_test)
target_link_libraries(openrts_sphere_cull_test PRIVATE openrts_renderer)
add_test(NAME openrts.sphere_cull COMMAND openrts_sphere_cull_test)

# The route's still objects, tiles coming and going: the list brought over against one made from nothing.
add_executable(openrts_still_objects_test still_objects_test.cpp)
openrts_configure_target(openrts_still_objects_test)
openrts_copy_wgpu_runtime(openrts_still_objects_test)
target_include_directories(openrts_still_objects_test PRIVATE ${CMAKE_SOURCE_DIR}/viewer/src)
target_link_libraries(openrts_still_objects_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.still_objects COMMAND openrts_still_objects_test)

add_executable(openrts_lamp_panes_test lamp_panes_test.cpp)
openrts_configure_target(openrts_lamp_panes_test)
openrts_copy_wgpu_runtime(openrts_lamp_panes_test)
target_link_libraries(openrts_lamp_panes_test PRIVATE openrts_renderer)
add_test(NAME openrts.renderer_lamp_panes COMMAND openrts_lamp_panes_test)
add_executable(openrts_thin_wires_test thin_wires_test.cpp)
openrts_configure_target(openrts_thin_wires_test)
openrts_copy_wgpu_runtime(openrts_thin_wires_test)
target_link_libraries(openrts_thin_wires_test PRIVATE openrts_renderer)
add_test(NAME openrts.renderer_thin_wires COMMAND openrts_thin_wires_test)

add_executable(openrts_mirror_faces_test mirror_faces_test.cpp)
openrts_configure_target(openrts_mirror_faces_test)
target_link_libraries(openrts_mirror_faces_test PRIVATE openrts_assets openrts_formats)
add_test(NAME openrts.car_mirror_faces COMMAND openrts_mirror_faces_test)
add_executable(openrts_wagon_plate_test wagon_plate_test.cpp)
openrts_configure_target(openrts_wagon_plate_test)
target_link_libraries(openrts_wagon_plate_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.wagon_plate COMMAND openrts_wagon_plate_test)

add_executable(openrts_side_mirror_view_test side_mirror_view_test.cpp)
openrts_configure_target(openrts_side_mirror_view_test)
openrts_copy_wgpu_runtime(openrts_side_mirror_view_test)
target_link_libraries(openrts_side_mirror_view_test PRIVATE openrts_renderer)
add_test(NAME openrts.renderer_side_mirror_view COMMAND openrts_side_mirror_view_test)

add_executable(openrts_bc7_test bc7_test.cpp)
openrts_configure_target(openrts_bc7_test)
openrts_copy_wgpu_runtime(openrts_bc7_test)
target_link_libraries(openrts_bc7_test PRIVATE openrts_renderer openrts_formats)
add_test(NAME openrts.bc7 COMMAND openrts_bc7_test)

add_executable(openrts_bc_gpu_test bc_gpu_test.cpp)
openrts_configure_target(openrts_bc_gpu_test)
openrts_copy_wgpu_runtime(openrts_bc_gpu_test)
target_link_libraries(openrts_bc_gpu_test PRIVATE openrts_renderer openrts_formats)
add_test(NAME openrts.bc_gpu COMMAND openrts_bc_gpu_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.bc7 COMMAND openrts_bc7_test "${OPENRTS_TEST_ROOT}")
endif()

add_executable(openrts_vfs_test vfs_test.cpp)
openrts_configure_target(openrts_vfs_test)
target_link_libraries(openrts_vfs_test PRIVATE openrts_core)
add_test(NAME openrts.vfs COMMAND openrts_vfs_test)

# openRTS's materials: JSON5, the material files, merging and selectors.
add_executable(openrts_material_test material_test.cpp)
openrts_configure_target(openrts_material_test)
target_link_libraries(openrts_material_test PRIVATE openrts_renderer)
target_compile_definitions(openrts_material_test PRIVATE OPENRTS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME openrts.material COMMAND openrts_material_test)

add_executable(openrts_retire_queue_test retire_queue_test.cpp)
openrts_configure_target(openrts_retire_queue_test)
add_test(NAME openrts.retire_queue COMMAND openrts_retire_queue_test)

add_executable(openrts_track_test track_test.cpp)
openrts_configure_target(openrts_track_test)
target_link_libraries(openrts_track_test PRIVATE openrts_simulation)
add_test(NAME openrts.track COMMAND openrts_track_test)

# The world's cars: ids given once, released, saved and restored, the
# server's uids (docs/car-architecture.md, step 1).
add_executable(openrts_car_registry_test car_registry_test.cpp)
openrts_configure_target(openrts_car_registry_test)
target_link_libraries(openrts_car_registry_test PRIVATE openrts_simulation)
add_test(NAME openrts.car_registry COMMAND openrts_car_registry_test)

# A car's data by its description (docs/mods-api.md §6.5): read by a path,
# set for one car alone on its own copy, which its train reads.
add_executable(openrts_car_data_test car_data_test.cpp)
openrts_configure_target(openrts_car_data_test)
target_link_libraries(openrts_car_data_test PRIVATE openrts_simulation)
add_test(NAME openrts.car_data COMMAND openrts_car_data_test)

add_executable(openrts_scene_test scene_test.cpp)
openrts_configure_target(openrts_scene_test)
target_link_libraries(openrts_scene_test PRIVATE openrts_scene openrts_simulation openrts_text)
add_test(NAME openrts.scene COMMAND openrts_scene_test)

add_executable(openrts_pneumatics_test pneumatics_test.cpp)
openrts_configure_target(openrts_pneumatics_test)
target_link_libraries(openrts_pneumatics_test PRIVATE openrts_pneumatics)
add_test(NAME openrts.pneumatics COMMAND openrts_pneumatics_test)

add_executable(openrts_pneumatics_devices_test pneumatics_devices_test.cpp)
openrts_configure_target(openrts_pneumatics_devices_test)
target_link_libraries(openrts_pneumatics_devices_test PRIVATE openrts_pneumatics)
add_test(NAME openrts.pneumatics.devices COMMAND openrts_pneumatics_devices_test)

add_executable(openrts_pneumatics_car_test pneumatics_car_test.cpp)
openrts_configure_target(openrts_pneumatics_car_test)
target_link_libraries(openrts_pneumatics_car_test PRIVATE openrts_pneumatics)
add_test(NAME openrts.pneumatics.car COMMAND openrts_pneumatics_car_test)

add_executable(openrts_pneumatics_292_test pneumatics_292_test.cpp)
openrts_configure_target(openrts_pneumatics_292_test)
target_link_libraries(openrts_pneumatics_292_test PRIVATE openrts_pneumatics)
add_test(NAME openrts.pneumatics.292 COMMAND openrts_pneumatics_292_test)

# The catalogue of references (docs/pneumatics.md): what openrts-pneumatics
# catalogue prints, its runs on several threads.
add_executable(openrts_pneumatics_catalogue_test pneumatics_catalogue_test.cpp
    ${PROJECT_SOURCE_DIR}/tools/pneumatics/src/catalogue.cpp ${PROJECT_SOURCE_DIR}/tools/pneumatics/src/stock.cpp)
openrts_configure_target(openrts_pneumatics_catalogue_test)
target_include_directories(openrts_pneumatics_catalogue_test PRIVATE ${PROJECT_SOURCE_DIR}/tools/pneumatics/src)
target_link_libraries(openrts_pneumatics_catalogue_test PRIVATE openrts_simulation openrts_formats openrts_pneumatics)
add_test(NAME openrts.pneumatics.catalogue COMMAND openrts_pneumatics_catalogue_test)

add_executable(openrts_train_test train_test.cpp)
openrts_configure_target(openrts_train_test)
target_link_libraries(openrts_train_test PRIVATE openrts_simulation openrts_formats openrts_pneumatics)
target_compile_definitions(openrts_train_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME openrts.train COMMAND openrts_train_test)

# The world's step whatever order its trains step in (docs/net-protocol-v2.md,
# step 3: "State ownership" 4 and 6).
add_executable(openrts_world_order_test world_order_test.cpp)
openrts_configure_target(openrts_world_order_test)
target_link_libraries(openrts_world_order_test PRIVATE openrts_simulation openrts_formats)
add_test(NAME openrts.world_order COMMAND openrts_world_order_test)

add_executable(openrts_world_threads_test world_threads_test.cpp)
openrts_configure_target(openrts_world_threads_test)
target_link_libraries(openrts_world_threads_test PRIVATE openrts_simulation openrts_formats)
add_test(NAME openrts.world_threads COMMAND openrts_world_threads_test)

# A switch under a train is never free nor thrown: a train following another
# closer than ClearanceDist (2026-12-14).
add_executable(openrts_junction_occupancy_test junction_occupancy_test.cpp)
openrts_configure_target(openrts_junction_occupancy_test)
target_link_libraries(openrts_junction_occupancy_test PRIVATE openrts_simulation openrts_formats)
add_test(NAME openrts.junction_occupancy COMMAND openrts_junction_occupancy_test)

add_executable(openrts_signal_test signal_test.cpp)
openrts_configure_target(openrts_signal_test)
target_link_libraries(openrts_signal_test PRIVATE openrts_simulation openrts_formats)
add_test(NAME openrts.signal COMMAND openrts_signal_test)
# The same with Uspensk's signal names on their masts (content).
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.signal_names COMMAND openrts_signal_test "${OPENRTS_TEST_ROOT}")
endif()

# Level crossings: openRTS's approach section against RTS's distance / speed,
# on a synthetic track with one crossing.
add_executable(openrts_crossings_test crossings_test.cpp)
openrts_configure_target(openrts_crossings_test)
target_link_libraries(openrts_crossings_test PRIVATE openrts_simulation openrts_formats)
add_test(NAME openrts.crossings COMMAND openrts_crossings_test)

# Road cars at a lit level crossing (viewer/src/road_crossing.cpp): they stop
# when they can, pass when they could not stop as the lights came on.
add_executable(openrts_road_crossing_test road_crossing_test.cpp ../viewer/src/road_crossing.cpp)
openrts_configure_target(openrts_road_crossing_test)
add_test(NAME openrts.road_crossing COMMAND openrts_road_crossing_test)

add_executable(openrts_shape_text_test shape_text_test.cpp)
openrts_configure_target(openrts_shape_text_test)
target_link_libraries(openrts_shape_text_test PRIVATE openrts_formats)
add_test(NAME openrts.shape_text COMMAND openrts_shape_text_test)

# A train display's canvas (docs/train-displays.md, "The canvas"): the
# commands checked and carried out, a display's Luau script drawing with
# Garry's Mod's surface functions. No GPU.
add_executable(openrts_display_canvas_test display_canvas_test.cpp ../viewer/src/display_canvas.cpp ../viewer/src/display_script.cpp)
openrts_configure_target(openrts_display_canvas_test)
target_link_libraries(openrts_display_canvas_test PRIVATE openrts_formats openrts_script)
add_test(NAME openrts.display_canvas COMMAND openrts_display_canvas_test)

add_executable(openrts_sound_test sound_test.cpp)
openrts_configure_target(openrts_sound_test)
target_link_libraries(openrts_sound_test PRIVATE openrts_audio openrts_formats openrts_core)
add_test(NAME openrts.sound COMMAND openrts_sound_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.sound_ed9m COMMAND openrts_sound_test "${OPENRTS_TEST_ROOT}")
endif()

# ACE mipmaps: built levels and the files' own chains.
add_executable(openrts_ace_mip_test ace_mip_test.cpp)
openrts_configure_target(openrts_ace_mip_test)
target_link_libraries(openrts_ace_mip_test PRIVATE openrts_formats openrts_core)
add_test(NAME openrts.ace_mip COMMAND openrts_ace_mip_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.ace_mips COMMAND openrts_ace_mip_test "${OPENRTS_TEST_ROOT}")
endif()

# Night and seasonal textures, scenery lamps (ESD_Alternative_Texture, ESD_LightSources).
add_executable(openrts_alternative_texture_test alternative_texture_test.cpp)
openrts_configure_target(openrts_alternative_texture_test)
target_link_libraries(openrts_alternative_texture_test PRIVATE openrts_renderer openrts_simulation openrts_formats openrts_core)
add_test(NAME openrts.alternative_texture COMMAND openrts_alternative_texture_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.night_textures COMMAND openrts_alternative_texture_test "${OPENRTS_TEST_ROOT}")
endif()

# How RTS samples a cab screen's textures (linear, repeated: a point UV at
# the image's corner mixes its four corners); installed, the 2ЭС4К's MSUD's
# ЭПТ page under its full-screen frame (black before 2026-12-13).
add_executable(openrts_cab_screen_sampling_test cab_screen_sampling_test.cpp ../viewer/src/cab_screens.cpp ../viewer/src/screen_glyphs.cpp ../viewer/src/screen_glow.cpp)
openrts_configure_target(openrts_cab_screen_sampling_test)
target_link_libraries(openrts_cab_screen_sampling_test PRIVATE openrts_formats openrts_core glm::glm)
add_test(NAME openrts.cab_screen_sampling COMMAND openrts_cab_screen_sampling_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.cab_screen_sampling COMMAND openrts_cab_screen_sampling_test "${OPENRTS_TEST_ROOT}")
endif()

# Characters a cab screen's font lacks: look-alikes, I and V put together
# from the font's Т, Н and Х (a dot font here, the КЛУБ's installed).
add_executable(openrts_screen_glyphs_test screen_glyphs_test.cpp ../viewer/src/screen_glyphs.cpp)
openrts_configure_target(openrts_screen_glyphs_test)
target_link_libraries(openrts_screen_glyphs_test PRIVATE openrts_formats openrts_core)
add_test(NAME openrts.screen_glyphs COMMAND openrts_screen_glyphs_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.screen_glyphs COMMAND openrts_screen_glyphs_test "${OPENRTS_TEST_ROOT}")
endif()

# The САВПЭ's screen as a vacuum fluorescent display: its text's colour and
# glow, the other displays as they were.
add_executable(openrts_screen_glow_test screen_glow_test.cpp ../viewer/src/cab_screens.cpp ../viewer/src/screen_glyphs.cpp ../viewer/src/screen_glow.cpp)
openrts_configure_target(openrts_screen_glow_test)
target_link_libraries(openrts_screen_glow_test PRIVATE openrts_formats openrts_core glm::glm)
add_test(NAME openrts.screen_glow COMMAND openrts_screen_glow_test)

# The RTS wire format, package names and the startup snapshot (openrts_net).
add_executable(openrts_net_test net_test.cpp)
openrts_configure_target(openrts_net_test)
target_link_libraries(openrts_net_test PRIVATE openrts_net)
add_test(NAME openrts.net COMMAND openrts_net_test)

add_executable(openrts_net_v2_test net_v2_test.cpp)
openrts_configure_target(openrts_net_v2_test)
target_link_libraries(openrts_net_v2_test PRIVATE openrts_net)
add_test(NAME openrts.net_v2 COMMAND openrts_net_v2_test)

# A snapshot in openRTS terms on a synthetic track: distances, junctions,
# train fronts, remote trains' motion.
# The openRTS server: the login, the snapshot, the relays, couplings, over
# TCP with openRTS's client; with an installation, Kuban against rts_server.exe.
add_executable(openrts_server_test server_test.cpp)
openrts_configure_target(openrts_server_test)
target_link_libraries(openrts_server_test PRIVATE openrts_server ZLIB::ZLIB)
target_compile_definitions(openrts_server_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME openrts.server COMMAND openrts_server_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.server_kuban COMMAND openrts_server_test "${OPENRTS_TEST_ROOT}")
endif()

# The industry's statistics of a network game: loading and unloading by
# the sender, the loaded cars' runs by the driver, JSON and CSV.
add_executable(openrts_industry_stats_test industry_stats_test.cpp)
openrts_configure_target(openrts_industry_stats_test)
target_link_libraries(openrts_industry_stats_test PRIVATE openrts_server)
add_test(NAME openrts.industry_stats COMMAND openrts_industry_stats_test)

# Where the cars of a network game go to be worked (docs/cargo.md,
# "Destinations"): chosen by the server, told to the players, ordered by
# hand, kept through cuts and placements; with the content, Kuban's.
add_executable(openrts_car_destinations_test car_destinations_test.cpp)
openrts_configure_target(openrts_car_destinations_test)
target_link_libraries(openrts_car_destinations_test PRIVATE openrts_server)
add_test(NAME openrts.car_destinations COMMAND openrts_car_destinations_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.car_destinations COMMAND openrts_car_destinations_test "${OPENRTS_TEST_ROOT}")
endif()

# The wagons' own numbers and the index of a route's cars (docs/server.md,
# "The cars' index"), the numbers in the placements, the stations' codes.
add_executable(openrts_car_cards_test car_cards_test.cpp)
openrts_configure_target(openrts_car_cards_test)
target_link_libraries(openrts_car_cards_test PRIVATE openrts_server openrts_signalling_derive)
target_compile_definitions(openrts_car_cards_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME openrts.car_cards COMMAND openrts_car_cards_test)

# The points where freight trains appear (docs/server.md): the train made of
# what is installed, the track it is put on, how many are kept, their file;
# with the content, an electrified route's and one without a wire.
add_executable(openrts_tape_desk_test tape_desk_test.cpp)
openrts_configure_target(openrts_tape_desk_test)
target_link_libraries(openrts_tape_desk_test PRIVATE openrts_server openrts_tape)
add_test(NAME openrts.tape_desk COMMAND openrts_tape_desk_test)

add_executable(openrts_spawn_points_test spawn_points_test.cpp)
openrts_configure_target(openrts_spawn_points_test)
target_link_libraries(openrts_spawn_points_test PRIVATE openrts_server)
add_test(NAME openrts.spawn_points COMMAND openrts_spawn_points_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.spawn_points COMMAND openrts_spawn_points_test "${OPENRTS_TEST_ROOT}")
endif()

add_executable(openrts_net_world_test net_world_test.cpp)
openrts_configure_target(openrts_net_world_test)
target_link_libraries(openrts_net_world_test PRIVATE openrts_net_world openrts_formats)
add_test(NAME openrts.net_world COMMAND openrts_net_world_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.net_multdata COMMAND openrts_net_test "${OPENRTS_TEST_ROOT}")
endif()

add_executable(openrts_path_test path_test.cpp)
openrts_configure_target(openrts_path_test)
target_link_libraries(openrts_path_test PRIVATE openrts_simulation openrts_formats)
add_test(NAME openrts.path COMMAND openrts_path_test)

# Labels hidden behind the scene (occlusion queries) and the wide helper lines, on a headless device.
if(OPENRTS_ENABLE_WGPU)
    add_executable(openrts_occlusion_probe_test occlusion_probe_test.cpp)
    openrts_configure_target(openrts_occlusion_probe_test)
    target_link_libraries(openrts_occlusion_probe_test PRIVATE openrts_renderer)
    openrts_copy_wgpu_runtime(openrts_occlusion_probe_test)
    add_test(NAME openrts.occlusion_probe COMMAND openrts_occlusion_probe_test)

    # Auto exposure (PBR stage 3): the measured light and the factor.
    add_executable(openrts_auto_exposure_test auto_exposure_test.cpp)
    openrts_configure_target(openrts_auto_exposure_test)
    target_link_libraries(openrts_auto_exposure_test PRIVATE openrts_renderer)
    openrts_copy_wgpu_runtime(openrts_auto_exposure_test)
    add_test(NAME openrts.auto_exposure COMMAND openrts_auto_exposure_test)

    # Every loop of the shaders has a constant over it (their modules go without wgpu's count).
    add_executable(openrts_shader_loops_test shader_loops_test.cpp)
    openrts_configure_target(openrts_shader_loops_test)
    target_compile_definitions(openrts_shader_loops_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    target_link_libraries(openrts_shader_loops_test PRIVATE openrts_renderer)
    openrts_copy_wgpu_runtime(openrts_shader_loops_test)
    add_test(NAME openrts.shader_loops COMMAND openrts_shader_loops_test)

    # The sky's light over its round of six frames: what a whole one makes.
    add_executable(openrts_sky_light_round_test sky_light_round_test.cpp)
    openrts_configure_target(openrts_sky_light_round_test)
    target_link_libraries(openrts_sky_light_round_test PRIVATE openrts_renderer)
    openrts_copy_wgpu_runtime(openrts_sky_light_round_test)
    add_test(NAME openrts.sky_light_round COMMAND openrts_sky_light_round_test)

    # A lamp's cone test (rts_light_shapes.hpp): no point the light's shape lights is left out.
    add_executable(openrts_light_cone_test light_cone_test.cpp)
    openrts_configure_target(openrts_light_cone_test)
    target_link_libraries(openrts_light_cone_test PRIVATE openrts_renderer)
    openrts_copy_wgpu_runtime(openrts_light_cone_test)
    add_test(NAME openrts.light_cone COMMAND openrts_light_cone_test)

    # The clusters' lamps (effects/light_clusters.wgsl) on the video card: none reaching a point is lost.
    add_executable(openrts_light_cluster_test light_cluster_test.cpp)
    openrts_configure_target(openrts_light_cluster_test)
    target_link_libraries(openrts_light_cluster_test PRIVATE openrts_renderer)
    openrts_copy_wgpu_runtime(openrts_light_cluster_test)
    add_test(NAME openrts.light_clusters COMMAND openrts_light_cluster_test)

    # Every scene shader builds into its pipelines (models, terrain, tone pass).
    add_executable(openrts_shader_compile_test shader_compile_test.cpp)
    openrts_configure_target(openrts_shader_compile_test)
    target_link_libraries(openrts_shader_compile_test PRIVATE openrts_renderer)
    openrts_copy_wgpu_runtime(openrts_shader_compile_test)
    add_test(NAME openrts.shader_compile COMMAND openrts_shader_compile_test)

    # The ground after the solid models: the picture as with the ground first.
    add_executable(openrts_ground_order_test ground_order_test.cpp)
    openrts_configure_target(openrts_ground_order_test)
    target_link_libraries(openrts_ground_order_test PRIVATE openrts_renderer)
    openrts_copy_wgpu_runtime(openrts_ground_order_test)
    add_test(NAME openrts.ground_order COMMAND openrts_ground_order_test)

    # The models' short shader draws what the whole one draws.
    add_executable(openrts_plain_shader_test plain_shader_test.cpp)
    openrts_configure_target(openrts_plain_shader_test)
    target_link_libraries(openrts_plain_shader_test PRIVATE openrts_renderer)
    openrts_copy_wgpu_runtime(openrts_plain_shader_test)
    add_test(NAME openrts.plain_shader COMMAND openrts_plain_shader_test)

    # Models made on the loading threads while their shared pages are first drawn from: none lost.
    add_executable(openrts_model_pages_test model_pages_test.cpp)
    openrts_configure_target(openrts_model_pages_test)
    target_link_libraries(openrts_model_pages_test PRIVATE openrts_renderer)
    openrts_copy_wgpu_runtime(openrts_model_pages_test)
    add_test(NAME openrts.model_pages COMMAND openrts_model_pages_test)

    # They fell on the build server's software Direct3D 12 and not on this
    # system's (2026-12-26).
    foreach(test IN ITEMS openrts_ground_order_test openrts_plain_shader_test openrts_model_pages_test)
        openrts_test_with_pdb(${test} openrts_renderer)
    endforeach()

    # Lights whose texture gives none (a route board's black letters) laid over, lamps added.
    add_executable(openrts_glow_paint_test glow_paint_test.cpp)
    openrts_configure_target(openrts_glow_paint_test)
    target_link_libraries(openrts_glow_paint_test PRIVATE openrts_renderer)
    openrts_copy_wgpu_runtime(openrts_glow_paint_test)
    add_test(NAME openrts.glow_paint COMMAND openrts_glow_paint_test)
endif()

add_executable(openrts_electrification_test electrification_test.cpp)
openrts_configure_target(openrts_electrification_test)
target_link_libraries(openrts_electrification_test PRIVATE openrts_simulation openrts_formats)
add_test(NAME openrts.electrification COMMAND openrts_electrification_test)

add_executable(openrts_retarder_test retarder_test.cpp)
openrts_configure_target(openrts_retarder_test)
target_link_libraries(openrts_retarder_test PRIVATE openrts_simulation openrts_formats)
add_test(NAME openrts.retarders COMMAND openrts_retarder_test)

# The track map's retarder layer: pick, drag (ImGui without a window).
if(TARGET openrts_trackmap)
    add_executable(openrts_retarder_map_test retarder_map_test.cpp)
    openrts_configure_target(openrts_retarder_map_test)
    target_link_libraries(openrts_retarder_map_test PRIVATE openrts_trackmap)
    add_test(NAME openrts.retarder_map COMMAND openrts_retarder_map_test)
    # Collapsed windows as wide as their title (ui/layout.hpp, 2026-12-22).
    add_executable(openrts_collapsed_windows_test collapsed_windows_test.cpp)
    openrts_configure_target(openrts_collapsed_windows_test)
    target_link_libraries(openrts_collapsed_windows_test PRIVATE openrts_ui)
    add_test(NAME openrts.collapsed_windows COMMAND openrts_collapsed_windows_test)
    # The start menu's Mods tab, its boxes and buttons pressed (2026-12-25).
    if(TARGET openrts_mods_tab)
        add_executable(openrts_mods_tab_test mods_tab_test.cpp)
        openrts_configure_target(openrts_mods_tab_test)
        target_link_libraries(openrts_mods_tab_test PRIVATE openrts_mods_tab)
        add_test(NAME openrts.mods_tab COMMAND openrts_mods_tab_test)
    endif()
    # The map's names kept apart (label_layout.hpp, 2026-12-21).
    add_executable(openrts_trackmap_labels_test trackmap_labels_test.cpp)
    openrts_configure_target(openrts_trackmap_labels_test)
    target_link_libraries(openrts_trackmap_labels_test PRIVATE openrts_trackmap)
    add_test(NAME openrts.trackmap_labels COMMAND openrts_trackmap_labels_test)
endif()

add_executable(openrts_train_lights_test train_lights_test.cpp)
openrts_configure_target(openrts_train_lights_test)
target_link_libraries(openrts_train_lights_test PRIVATE openrts_simulation openrts_formats)
add_test(NAME openrts.train_lights COMMAND openrts_train_lights_test)

# openrts-ace's formats: PNG and ACE written and read back (a real DXT1 one with the content).
add_executable(openrts_ace_png_test ace_png_test.cpp)
openrts_configure_target(openrts_ace_png_test)
target_link_libraries(openrts_ace_png_test PRIVATE openrts_formats ZLIB::ZLIB)
add_test(NAME openrts.ace_png COMMAND openrts_ace_png_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.ace_png COMMAND openrts_ace_png_test "${OPENRTS_TEST_ROOT}")
endif()

# A world tile's objects: every kind keeps its QDirection.
add_executable(openrts_world_parse_test world_parse_test.cpp)
openrts_configure_target(openrts_world_parse_test)
target_link_libraries(openrts_world_parse_test PRIVATE openrts_formats)
add_test(NAME openrts.world_parse COMMAND openrts_world_parse_test)

# Where a route is on the globe: its own point's projection, MSTS's map, the .trk's block.
add_executable(openrts_route_geo_test route_geo_test.cpp)
openrts_configure_target(openrts_route_geo_test)
target_link_libraries(openrts_route_geo_test PRIVATE openrts_formats)
add_test(NAME openrts.route_geo COMMAND openrts_route_geo_test)

# Marks and lines out of .gpx, .kml and .kmz files.
add_executable(openrts_geo_marks_test geo_marks_test.cpp)
openrts_configure_target(openrts_geo_marks_test)
target_link_libraries(openrts_geo_marks_test PRIVATE openrts_formats)
add_test(NAME openrts.geo_marks COMMAND openrts_geo_marks_test)

add_executable(openrts_cargo_test cargo_test.cpp)
openrts_configure_target(openrts_cargo_test)
target_link_libraries(openrts_cargo_test PRIVATE openrts_formats)
target_compile_definitions(openrts_cargo_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME openrts.cargo COMMAND openrts_cargo_test)

# The ЕТСНГ cargo classifier (etsng/): its table, the search, the codes of the
# game's kinds; with the content, of the installation's.
add_executable(openrts_etsng_test etsng_test.cpp)
openrts_configure_target(openrts_etsng_test)
target_link_libraries(openrts_etsng_test PRIVATE openrts_etsng openrts_formats openrts_core)
target_compile_definitions(openrts_etsng_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME openrts.etsng COMMAND openrts_etsng_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.etsng COMMAND openrts_etsng_test "${OPENRTS_TEST_ROOT}")
endif()

add_executable(openrts_cargo_sim_test cargo_sim_test.cpp)
openrts_configure_target(openrts_cargo_sim_test)
target_link_libraries(openrts_cargo_sim_test PRIVATE openrts_simulation openrts_formats)
add_test(NAME openrts.cargo_sim COMMAND openrts_cargo_sim_test)

# The industries: labels, places of work, where a car goes next (docs/cargo.md); with the
# content, Kuban's.
add_executable(openrts_industry_test industry_test.cpp)
openrts_configure_target(openrts_industry_test)
target_link_libraries(openrts_industry_test PRIVATE openrts_industry openrts_simulation openrts_formats)
target_compile_definitions(openrts_industry_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME openrts.industry COMMAND openrts_industry_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.industry COMMAND openrts_industry_test "${OPENRTS_TEST_ROOT}")
endif()

# The open stores: the transfers, what lies on them, their stocks (docs/cargo.md); with the
# content, its cargo objects' models.
add_executable(openrts_stores_test stores_test.cpp)
openrts_configure_target(openrts_stores_test)
target_link_libraries(openrts_stores_test PRIVATE openrts_industry openrts_assets openrts_formats openrts_core)
add_test(NAME openrts.stores COMMAND openrts_stores_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.stores COMMAND openrts_stores_test "${OPENRTS_TEST_ROOT}")
endif()

# The works: their file, their stocks, what they make (docs/cargo.md, "Works"); with the content,
# openRTS's groups of its cargo objects.
add_executable(openrts_works_test works_test.cpp)
openrts_configure_target(openrts_works_test)
target_link_libraries(openrts_works_test PRIVATE openrts_industry openrts_assets openrts_formats openrts_core)
target_compile_definitions(openrts_works_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME openrts.works COMMAND openrts_works_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.works COMMAND openrts_works_test "${OPENRTS_TEST_ROOT}")
endif()

# A car loaded from the start (docs/cargo.md, "Loaded from the start"): a
# consist's FreightAnim that names a cargo is the car's load, one that names
# none stays fastened; the loads a placement keeps.
add_executable(openrts_consist_cargo_test consist_cargo_test.cpp)
openrts_configure_target(openrts_consist_cargo_test)
target_link_libraries(openrts_consist_cargo_test PRIVATE openrts_net_world openrts_net openrts_simulation openrts_formats)
add_test(NAME openrts.consist_cargo COMMAND openrts_consist_cargo_test)

# A car's weight limit from its loaded pair, *e.wag and *f.wag (docs/cargo.md,
# "A car's weight limit"); with the content, the cars that get one.
add_executable(openrts_loaded_pair_test loaded_pair_test.cpp)
openrts_configure_target(openrts_loaded_pair_test)
target_link_libraries(openrts_loaded_pair_test PRIVATE openrts_industry openrts_net_world openrts_net openrts_simulation openrts_formats openrts_core)
add_test(NAME openrts.loaded_pair COMMAND openrts_loaded_pair_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.loaded_pair COMMAND openrts_loaded_pair_test "${OPENRTS_TEST_ROOT}")
endif()

# A pickup's several points at once (docs/cargo.md, "Several points"): a car
# at each point, one point a car, the stock and the whole rate shared fairly,
# no flicker at the edge, the same whatever order the cars come in.
add_executable(openrts_cargo_points_test cargo_points_test.cpp)
openrts_configure_target(openrts_cargo_points_test)
target_link_libraries(openrts_cargo_points_test PRIVATE openrts_simulation openrts_formats)
add_test(NAME openrts.cargo_points COMMAND openrts_cargo_points_test)

# RTS scenarios (.act): header, services, trains, events; Kuban's with the content.
add_executable(openrts_activity_test activity_test.cpp)
openrts_configure_target(openrts_activity_test)
target_link_libraries(openrts_activity_test PRIVATE openrts_formats)
add_test(NAME openrts.activity COMMAND openrts_activity_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.activity COMMAND openrts_activity_test "${OPENRTS_TEST_ROOT}")
endif()

# A scenario's events run on a made-up world; with the content, Novokuznetsk's
# "Скорый поезд 77" played through when it is installed.
add_executable(openrts_activity_run_test activity_run_test.cpp ../viewer/src/activity_view.cpp)
openrts_configure_target(openrts_activity_run_test)
target_link_libraries(openrts_activity_run_test PRIVATE openrts_formats openrts_simulation openrts_text)
add_test(NAME openrts.activity_run COMMAND openrts_activity_run_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.activity_run COMMAND openrts_activity_run_test "${OPENRTS_TEST_ROOT}")
endif()

# Every scenario of the installation played through on a made-up world.
add_executable(openrts_activity_play_test activity_play_test.cpp ../viewer/src/activity_view.cpp)
openrts_configure_target(openrts_activity_play_test)
target_link_libraries(openrts_activity_play_test PRIVATE openrts_formats openrts_simulation openrts_text)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.activity_play COMMAND openrts_activity_play_test "${OPENRTS_TEST_ROOT}")
endif()

# A traffic train's lines of a saved game; one saved up to 0.78.0.
add_executable(openrts_saved_traffic_test saved_traffic_test.cpp ../viewer/src/saved_traffic.cpp)
openrts_configure_target(openrts_saved_traffic_test)
target_link_libraries(openrts_saved_traffic_test PRIVATE openrts_simulation)
add_test(NAME openrts.saved_traffic COMMAND openrts_saved_traffic_test)

# The frame limit: the setting in front, 30 frames/s in the background.
add_executable(openrts_frame_limiter_test frame_limiter_test.cpp ../viewer/src/frame_limiter.cpp)
openrts_configure_target(openrts_frame_limiter_test)
add_test(NAME openrts.frame_limiter COMMAND openrts_frame_limiter_test)

# The driver's head on its neck in the cab: braking, the stop, joints, frame rate.
add_executable(openrts_head_motion_test head_motion_test.cpp ../viewer/src/head_motion.cpp)
openrts_configure_target(openrts_head_motion_test)
target_link_libraries(openrts_head_motion_test PRIVATE glm::glm)
add_test(NAME openrts.head_motion COMMAND openrts_head_motion_test)

# openRTS's КЛУБ's electronic map on Kuban's route database (content).
add_executable(openrts_electronic_map_test electronic_map_test.cpp)
openrts_configure_target(openrts_electronic_map_test)
target_link_libraries(openrts_electronic_map_test PRIVATE openrts_simulation)
target_compile_definitions(openrts_electronic_map_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.electronic_map COMMAND openrts_electronic_map_test "${OPENRTS_TEST_ROOT}")
endif()

# The engineer's keys in the prompts: E and Shift+E on foot in openRTS's keys.
add_executable(openrts_key_layout_test key_layout_test.cpp ../viewer/src/key_layout.cpp)
openrts_configure_target(openrts_key_layout_test)
target_link_libraries(openrts_key_layout_test PRIVATE openrts_ui openrts_simulation)
add_test(NAME openrts.key_layout COMMAND openrts_key_layout_test)

# The mouse's look smoothed: the whole move taken, a jump spread over the frames.
add_executable(openrts_mouse_look_test mouse_look_test.cpp)
openrts_configure_target(openrts_mouse_look_test)
add_test(NAME openrts.mouse_look COMMAND openrts_mouse_look_test)

# The rail joints along the track: RTS's layout and openRTS's.
add_executable(openrts_rail_joints_test rail_joints_test.cpp)
openrts_configure_target(openrts_rail_joints_test)
target_link_libraries(openrts_rail_joints_test PRIVATE openrts_simulation)
add_test(NAME openrts.rail_joints COMMAND openrts_rail_joints_test)

# The tape (RTS's "tape roll"): the line as RTS writes it, the file's name, a line a game second.
add_executable(openrts_tape_test tape_test.cpp)
openrts_configure_target(openrts_tape_test)
target_link_libraries(openrts_tape_test PRIVATE openrts_simulation)
add_test(NAME openrts.tape COMMAND openrts_tape_test)

# The tape read back (tape/): its brake journal, profile, analysis and rules, table and CSV.
add_executable(openrts_tape_analysis_test tape_analysis_test.cpp)
openrts_configure_target(openrts_tape_analysis_test)
target_link_libraries(openrts_tape_analysis_test PRIVATE openrts_tape openrts_text)
add_test(NAME openrts.tape_analysis COMMAND openrts_tape_analysis_test)

# Trains with legacy DLLs under the realistic air: the DLL's valve, openRTS's
# valve over Brakes.dll (the DLL controller on outputs made by the test).
add_executable(openrts_dll_air_test dll_air_test.cpp)
openrts_configure_target(openrts_dll_air_test)
target_link_libraries(openrts_dll_air_test PRIVATE openrts_trainplugin openrts_simulation openrts_formats)
add_test(NAME openrts.dll_air COMMAND openrts_dll_air_test)

# Brake distributors: the built-in ones on the stand, the Luau 292 as the
# built-in one, Luau's sandbox and time limit.
add_executable(openrts_cab_brakes_test cab_brakes_test.cpp)
openrts_configure_target(openrts_cab_brakes_test)
target_link_libraries(openrts_cab_brakes_test PRIVATE openrts_simulation)
add_test(NAME openrts.cab_brakes COMMAND openrts_cab_brakes_test)

# The speed recorder's УКБМ check and КПД-3 screen, openRTS's.
add_executable(openrts_recorder_test recorder_test.cpp)
openrts_configure_target(openrts_recorder_test)
target_link_libraries(openrts_recorder_test PRIVATE openrts_simulation)
add_test(NAME openrts.recorder COMMAND openrts_recorder_test)

add_executable(openrts_klub_test klub_test.cpp)
openrts_configure_target(openrts_klub_test)
target_link_libraries(openrts_klub_test PRIVATE openrts_simulation)
add_test(NAME openrts.klub COMMAND openrts_klub_test)

add_executable(openrts_distributor_test distributor_test.cpp)
openrts_configure_target(openrts_distributor_test)
target_link_libraries(openrts_distributor_test PRIVATE openrts_simulation openrts_script)
target_compile_definitions(openrts_distributor_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME openrts.distributor COMMAND openrts_distributor_test)

# Cab keys held down repeat once per key delay (RTS 0x414340).
add_executable(openrts_key_repeat_test key_repeat_test.cpp ../viewer/src/key_repeat.cpp)
openrts_configure_target(openrts_key_repeat_test)
add_test(NAME openrts.key_repeat COMMAND openrts_key_repeat_test)

# openRTS's body motion: the track's errors, cars not in step, curves, joints.
add_executable(openrts_body_motion_test body_motion_test.cpp)
openrts_configure_target(openrts_body_motion_test)
target_link_libraries(openrts_body_motion_test PRIVATE openrts_simulation)
add_test(NAME openrts.body_motion COMMAND openrts_body_motion_test)

# A scenario train's timetable: its stops on the route, the boarding (F6, Ctrl+Num7).
add_executable(openrts_timetable_test timetable_test.cpp)
openrts_configure_target(openrts_timetable_test)
target_link_libraries(openrts_timetable_test PRIVATE openrts_simulation)
add_test(NAME openrts.timetable COMMAND openrts_timetable_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.timetable COMMAND openrts_timetable_test "${OPENRTS_TEST_ROOT}")
endif()

# The graphics settings the start menu and the game share: defaults, presets, what is written.
add_executable(openrts_graphics_settings_test graphics_settings_test.cpp ../viewer/src/graphics_settings.cpp ../viewer/src/viewer_state.cpp)
openrts_configure_target(openrts_graphics_settings_test)
openrts_copy_wgpu_runtime(openrts_graphics_settings_test)
target_link_libraries(openrts_graphics_settings_test PRIVATE openrts_renderer ZLIB::ZLIB)
add_test(NAME openrts.graphics_settings COMMAND openrts_graphics_settings_test)

# The train physics settings the start menu and the game share: derailment's default, presets, what is remembered.
add_executable(openrts_brake_settings_test brake_settings_test.cpp ../viewer/src/brake_settings_ui.cpp ../viewer/src/viewer_state.cpp)
openrts_configure_target(openrts_brake_settings_test)
target_link_libraries(openrts_brake_settings_test PRIVATE openrts_text openrts_core)
add_test(NAME openrts.brake_settings COMMAND openrts_brake_settings_test)

add_executable(openrts_graphics_quality_test graphics_quality_test.cpp ../viewer/src/graphics_quality.cpp ../viewer/src/graphics_settings.cpp ../viewer/src/viewer_state.cpp)
openrts_configure_target(openrts_graphics_quality_test)
openrts_copy_wgpu_runtime(openrts_graphics_quality_test)
target_link_libraries(openrts_graphics_quality_test PRIVATE openrts_renderer openrts_text ZLIB::ZLIB)
add_test(NAME openrts.graphics_quality COMMAND openrts_graphics_quality_test)

# The video memory and the graphics API (renderer/video_memory.hpp): the automatic
# API on Intel's integrated graphics, the driver shown, the textures' step down,
# the floods of lines counted (testers 2026-12-21).
add_executable(openrts_graphics_memory_test graphics_memory_test.cpp)
openrts_configure_target(openrts_graphics_memory_test)
openrts_copy_wgpu_runtime(openrts_graphics_memory_test)
target_link_libraries(openrts_graphics_memory_test PRIVATE openrts_renderer openrts_text)
add_test(NAME openrts.graphics_memory COMMAND openrts_graphics_memory_test)

# openRTS's dynamic weather: deterministic, without jumps, by the season, a change by hand.
add_executable(openrts_weather_cycle_test weather_cycle_test.cpp ../viewer/src/weather_cycle.cpp)
openrts_configure_target(openrts_weather_cycle_test)
target_include_directories(openrts_weather_cycle_test PRIVATE ${PROJECT_SOURCE_DIR}/include)
add_test(NAME openrts.weather_cycle COMMAND openrts_weather_cycle_test)

# The start menu's updates: versions, the release JSON, an archive laid over a folder.
if(TARGET openrts_update)
    add_executable(openrts_update_test update_test.cpp)
    openrts_configure_target(openrts_update_test)
    target_link_libraries(openrts_update_test PRIVATE openrts_update)
    add_test(NAME openrts.update COMMAND openrts_update_test)
endif()

add_executable(openrts_ui_text_test ui_text_test.cpp)
openrts_configure_target(openrts_ui_text_test)
target_link_libraries(openrts_ui_text_test PRIVATE openrts_text openrts_pneumatics openrts_anim)
# It reads the server's sources for the keys it writes.
target_compile_definitions(openrts_ui_text_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME openrts.ui_text COMMAND openrts_ui_text_test)

# The dispatchers' station diagram (diagram/): the layout, routes, a click.
if(TARGET openrts_diagram_ui)
    add_executable(openrts_diagram_test diagram_test.cpp)
    openrts_configure_target(openrts_diagram_test)
    target_link_libraries(openrts_diagram_test PRIVATE openrts_diagram_ui openrts_text)
    target_compile_definitions(openrts_diagram_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.diagram COMMAND openrts_diagram_test)
endif()

# The diagram's builder: synthetic stations, edits, parks; with content,
# Краснодар-1 and every station of Kuban and Uspensk (stage 1a).
if(TARGET openrts_diagram AND TARGET openrts_signalling_derive)
    add_executable(openrts_diagram_builder_test diagram_builder_test.cpp)
    openrts_configure_target(openrts_diagram_builder_test)
    target_link_libraries(openrts_diagram_builder_test PRIVATE openrts_diagram openrts_signalling_derive openrts_simulation openrts_formats
                                                               openrts_core openrts_text)
    add_test(NAME openrts.diagram_builder COMMAND openrts_diagram_builder_test)
    # CI's runner crashed in this test and nowhere else (2026-12-21).
    openrts_test_with_pdb(openrts_diagram_builder_test openrts_diagram)
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.diagram_builder COMMAND openrts_diagram_builder_test "${OPENRTS_TEST_ROOT}")
    endif()
endif()

# The timetables' library (timetables/, docs/timetables.md): the file, the
# train model and its running times, the conflicts, the forecast, a made
# timetable; with a game folder, the timetable read from Kuban's scenarios.
add_executable(openrts_timetables_test timetables_test.cpp)
openrts_configure_target(openrts_timetables_test)
target_link_libraries(openrts_timetables_test PRIVATE openrts_timetables openrts_timetables_rts openrts_core openrts_text)
add_test(NAME openrts.timetables COMMAND openrts_timetables_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.timetables COMMAND openrts_timetables_test "${OPENRTS_TEST_ROOT}")
endif()

# The interlocking on the simulator's line (signalling/): routes, refusals,
# time delays, responsible commands, the canonical form and its hash, the
# session's mirror, snapshots; and the recordings of simulator sessions kept
# as regression tests (tests/data/signalling, docs/signalling-recordings.md).
if(TARGET openrts_signalling_sim)
    add_executable(openrts_signalling_test signalling_test.cpp)
    openrts_configure_target(openrts_signalling_test)
    target_link_libraries(openrts_signalling_test PRIVATE openrts_signalling_sim openrts_text)
    target_compile_definitions(openrts_signalling_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.signalling COMMAND openrts_signalling_test)
    # The hump yards (signalling/hump.hpp) on a made-up station.
    add_executable(openrts_signalling_hump_test signalling_hump_test.cpp)
    openrts_configure_target(openrts_signalling_hump_test)
    target_link_libraries(openrts_signalling_hump_test PRIVATE openrts_signalling_sim openrts_signalling_derive openrts_signalling openrts_core openrts_text)
    add_test(NAME openrts.signalling_hump COMMAND openrts_signalling_hump_test)
    add_executable(openrts_signalling_replay signalling_replay_test.cpp)
    openrts_configure_target(openrts_signalling_replay)
    target_link_libraries(openrts_signalling_replay PRIVATE openrts_signalling_sim openrts_text)
    target_compile_definitions(openrts_signalling_replay PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.signalling_replay COMMAND openrts_signalling_replay)
    # A map's signalling file (signalling/signalling_file.hpp).
    add_executable(openrts_signalling_file_test signalling_file_test.cpp)
    openrts_configure_target(openrts_signalling_file_test)
    target_link_libraries(openrts_signalling_file_test PRIVATE openrts_signalling_sim openrts_core openrts_text)
    target_compile_definitions(openrts_signalling_file_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.signalling_file COMMAND openrts_signalling_file_test)
    # A server's line and its consoles over a wire, in one process: the
    # seats, the mirrors against the server's state, the wire's faults.
    add_executable(openrts_signalling_net_test signalling_net_test.cpp)
    openrts_configure_target(openrts_signalling_net_test)
    target_link_libraries(openrts_signalling_net_test PRIVATE openrts_signalling_sim openrts_text)
    target_compile_definitions(openrts_signalling_net_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.signalling_net COMMAND openrts_signalling_net_test)
    add_executable(openrts_signalling_graph_test signalling_graph_test.cpp)
    openrts_configure_target(openrts_signalling_graph_test)
    target_link_libraries(openrts_signalling_graph_test PRIVATE openrts_signalling_sim openrts_text)
    target_compile_definitions(openrts_signalling_graph_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.signalling_graph COMMAND openrts_signalling_graph_test)
    # The last minutes of a line, played again to the same state byte for byte
    # (signalling/history.hpp); with a game folder, on Kuban with trains.
    add_executable(openrts_signalling_history_test signalling_history_test.cpp)
    openrts_configure_target(openrts_signalling_history_test)
    target_link_libraries(openrts_signalling_history_test PRIVATE openrts_signalling_sim openrts_text)
    target_compile_definitions(openrts_signalling_history_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.signalling_history COMMAND openrts_signalling_history_test)
    if(TARGET openrts_signalling_route AND TARGET openrts_server)
        target_link_libraries(openrts_signalling_history_test PRIVATE openrts_server openrts_signalling_route openrts_simulation openrts_formats openrts_core)
        target_compile_definitions(openrts_signalling_history_test PRIVATE OPENRTS_WITH_ROUTES=1)
        if(OPENRTS_TEST_ROOT)
            add_test(NAME openrts.content.signalling_history COMMAND openrts_signalling_history_test "${OPENRTS_TEST_ROOT}")
        endif()
    endif()
    # Why a signal shows what it shows (signalling/explain.hpp): every reason named with its object, and at every
    # tick of these worlds and of the recordings its conditions met if and only if the signal is open; with a game
    # folder, on Kuban with trains.
    add_executable(openrts_signalling_why_test signalling_why_test.cpp)
    openrts_configure_target(openrts_signalling_why_test)
    target_link_libraries(openrts_signalling_why_test PRIVATE openrts_signalling_sim openrts_text)
    target_compile_definitions(openrts_signalling_why_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.signalling_why COMMAND openrts_signalling_why_test)
    if(TARGET openrts_signalling_route AND TARGET openrts_server)
        target_link_libraries(openrts_signalling_why_test PRIVATE openrts_server openrts_signalling_route openrts_simulation openrts_formats openrts_core)
        target_compile_definitions(openrts_signalling_why_test PRIVATE OPENRTS_WITH_ROUTES=1)
        if(OPENRTS_TEST_ROOT)
            add_test(NAME openrts.content.signalling_why COMMAND openrts_signalling_why_test "${OPENRTS_TEST_ROOT}")
        endif()
    endif()
    # The tests made of cases (signalling/signal_test.hpp): one signal at one moment, on grounds. The repository's
    # are of the learning station; those made of the installed routes' cases are other people's maps and lie in a
    # developer's own folder: here, or in the environment's OPENRTS_SIGNAL_CASES. None: that one is skipped.
    set(OPENRTS_SIGNAL_CASES "" CACHE PATH "Folder of a developer's own signalling tests, made of the installed routes' cases")
    add_executable(openrts_signalling_case_test signalling_case_test.cpp)
    openrts_configure_target(openrts_signalling_case_test)
    target_link_libraries(openrts_signalling_case_test PRIVATE openrts_signalling openrts_core openrts_text)
    target_compile_definitions(openrts_signalling_case_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.signalling_cases COMMAND openrts_signalling_case_test)
    add_test(NAME openrts.signalling_cases_own COMMAND openrts_signalling_case_test "${OPENRTS_SIGNAL_CASES}")
    set_tests_properties(openrts.signalling_cases_own PROPERTIES SKIP_RETURN_CODE 77)
endif()

# A console's bells (dispatch/sounds.hpp): when the approach bell and the
# selector's calls ring, what they sound like, the setting's text.
if(TARGET openrts_dispatch)
    # ... and the АРМ's player of them (arm/src/sound.cpp), mixed without a device.
    add_executable(openrts_signalling_sound_test signalling_sound_test.cpp "${PROJECT_SOURCE_DIR}/arm/src/sound.cpp"
        "${PROJECT_SOURCE_DIR}/viewer/src/console_bell.cpp")
    openrts_configure_target(openrts_signalling_sound_test)
    target_include_directories(openrts_signalling_sound_test PRIVATE "${PROJECT_SOURCE_DIR}/arm/src" "${PROJECT_SOURCE_DIR}/viewer/src")
    target_link_libraries(openrts_signalling_sound_test PRIVATE openrts_dispatch openrts_signalling_sim openrts_audio openrts_text)
    target_compile_definitions(openrts_signalling_sound_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.signalling_sound COMMAND openrts_signalling_sound_test)
    # The АРМ's radio with the drivers (arm/src/server_link.cpp) against a server on the loopback.
    add_executable(openrts_arm_radio_test arm_radio_test.cpp "${PROJECT_SOURCE_DIR}/arm/src/server_link.cpp")
    openrts_configure_target(openrts_arm_radio_test)
    target_include_directories(openrts_arm_radio_test PRIVATE "${PROJECT_SOURCE_DIR}/arm/src")
    target_link_libraries(openrts_arm_radio_test PRIVATE openrts_dispatch openrts_signalling_sim openrts_server openrts_net openrts_core openrts_text)
    add_test(NAME openrts.arm_radio COMMAND openrts_arm_radio_test)
    # The server it runs itself for a hump yard's seat (arm/src/local_server.cpp); with a game folder two of them at once.
    add_executable(openrts_arm_local_server_test arm_local_server_test.cpp "${PROJECT_SOURCE_DIR}/arm/src/local_server.cpp")
    openrts_configure_target(openrts_arm_local_server_test)
    target_include_directories(openrts_arm_local_server_test PRIVATE "${PROJECT_SOURCE_DIR}/arm/src")
    target_link_libraries(openrts_arm_local_server_test PRIVATE openrts_dispatch openrts_signalling_sim openrts_core openrts_text)
    if(WIN32)
        target_link_libraries(openrts_arm_local_server_test PRIVATE ws2_32 iphlpapi shell32)
    endif()
    if(TARGET openrts_server_app)
        add_dependencies(openrts_arm_local_server_test openrts_server_app)
        add_test(NAME openrts.arm_local_server COMMAND openrts_arm_local_server_test "$<TARGET_FILE:openrts_server_app>")
        if(OPENRTS_TEST_ROOT)
            add_test(NAME openrts.content.arm_local_server COMMAND openrts_arm_local_server_test "$<TARGET_FILE:openrts_server_app>" "${OPENRTS_TEST_ROOT}")
        endif()
    else()
        add_test(NAME openrts.arm_local_server COMMAND openrts_arm_local_server_test)
    endif()
    # The ГИД's rows and the mini-diagram beside it on them (dispatch/graph.hpp): rows apart,
    # «по окну» scrolling, plates on the rows at every height, block sections and badges clear.
    add_executable(openrts_dispatch_graph_layout_test dispatch_graph_layout_test.cpp)
    openrts_configure_target(openrts_dispatch_graph_layout_test)
    target_link_libraries(openrts_dispatch_graph_layout_test PRIVATE openrts_dispatch openrts_etsng openrts_text)
    target_compile_definitions(openrts_dispatch_graph_layout_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.dispatch_graph_layout COMMAND openrts_dispatch_graph_layout_test)
    # A hump yard's console: its diagram, its sorting list (dispatch/hump_desk.hpp).
    add_executable(openrts_dispatch_hump_test dispatch_hump_test.cpp)
    openrts_configure_target(openrts_dispatch_hump_test)
    target_link_libraries(openrts_dispatch_hump_test PRIVATE openrts_dispatch openrts_signalling_derive openrts_signalling openrts_core)
    add_test(NAME openrts.dispatch_hump COMMAND openrts_dispatch_hump_test)
    # Its printed sheets: their layout, the PDF, the printer's way on a picture (dispatch/hump_sheets.hpp).
    add_executable(openrts_dispatch_hump_sheets_test dispatch_hump_sheets_test.cpp)
    openrts_configure_target(openrts_dispatch_hump_sheets_test)
    target_link_libraries(openrts_dispatch_hump_sheets_test PRIVATE openrts_dispatch openrts_ui openrts_formats openrts_signalling openrts_core)
    if(WIN32)
        target_link_libraries(openrts_dispatch_hump_sheets_test PRIVATE gdi32)
    endif()
    add_test(NAME openrts.dispatch_hump_sheets COMMAND openrts_dispatch_hump_sheets_test)
    # With a game folder: the variant buttons of its routes' stations, their names clear of the others.
    if(TARGET openrts_signalling_route)
        target_link_libraries(openrts_dispatch_graph_layout_test PRIVATE openrts_signalling_route openrts_simulation openrts_formats openrts_core)
        target_compile_definitions(openrts_dispatch_graph_layout_test PRIVATE OPENRTS_WITH_ROUTES=1)
        if(OPENRTS_TEST_ROOT)
            add_test(NAME openrts.content.variant_buttons COMMAND openrts_dispatch_graph_layout_test "${OPENRTS_TEST_ROOT}")
        endif()
    endif()
endif()

# The flank switches of routes and the joints that do not clear (signalling/flanks.hpp, Infrastructure::tight; rules
# 28): a small station for each case, its routes set, refused and explained.
if(TARGET openrts_signalling_derive)
    add_executable(openrts_signalling_flanks_test signalling_flanks_test.cpp)
    openrts_configure_target(openrts_signalling_flanks_test)
    target_link_libraries(openrts_signalling_flanks_test PRIVATE openrts_signalling_derive openrts_signalling openrts_core openrts_text)
    add_test(NAME openrts.signalling_flanks COMMAND openrts_signalling_flanks_test)
endif()

# The interlocking's infrastructure of a real route (stage 1): a station and a
# stretch written as the derivation gives them, built, its routes found, a
# route set and used; with a game folder, Kuban whole. `--report <game>`
# prints a route's numbers.
if(TARGET openrts_signalling_route)
    add_executable(openrts_signalling_route_test signalling_route_test.cpp)
    openrts_configure_target(openrts_signalling_route_test)
    target_link_libraries(openrts_signalling_route_test PRIVATE openrts_signalling_route openrts_signalling_sim openrts_timetables openrts_simulation openrts_assets openrts_formats openrts_core openrts_text)
    # The content checks lay the routes out with openRTS's corrections of them (packs/signalling).
    target_compile_definitions(openrts_signalling_route_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.signalling_route COMMAND openrts_signalling_route_test)
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.signalling_route COMMAND openrts_signalling_route_test "${OPENRTS_TEST_ROOT}")
    endif()
endif()
# A map author's part of the signalling (signalling/author.hpp): his corrections, the questions to him, a station's part
# of a line built alone; with a game folder on the installed routes.
if(TARGET openrts_signalling_route)
    add_executable(openrts_signalling_author_test signalling_author_test.cpp)
    openrts_configure_target(openrts_signalling_author_test)
    target_link_libraries(openrts_signalling_author_test PRIVATE openrts_signalling_route openrts_signalling_sim openrts_simulation openrts_assets openrts_formats openrts_core openrts_text)
    target_compile_definitions(openrts_signalling_author_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.signalling_author COMMAND openrts_signalling_author_test)
    # The group signals (signalling/group_signals.hpp) on made-up stations; with a game folder, Uspensk_RTS.
    add_executable(openrts_signalling_group_test signalling_group_test.cpp)
    openrts_configure_target(openrts_signalling_group_test)
    target_link_libraries(openrts_signalling_group_test PRIVATE openrts_signalling_route openrts_simulation openrts_formats openrts_core openrts_text)
    target_compile_definitions(openrts_signalling_group_test PRIVATE OPENRTS_WITH_ROUTES=1)
    add_test(NAME openrts.signalling_group COMMAND openrts_signalling_group_test)
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.signalling_group COMMAND openrts_signalling_group_test "${OPENRTS_TEST_ROOT}")
    endif()
    # What the author says of single routes and tracks, his bans (signalling/author_rules.hpp).
    add_executable(openrts_signalling_own_rules_test signalling_own_rules_test.cpp)
    openrts_configure_target(openrts_signalling_own_rules_test)
    target_link_libraries(openrts_signalling_own_rules_test PRIVATE openrts_signalling_route openrts_simulation openrts_assets openrts_formats openrts_core openrts_text)
    add_test(NAME openrts.signalling_own_rules COMMAND openrts_signalling_own_rules_test)
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.signalling_own_rules COMMAND openrts_signalling_own_rules_test "${OPENRTS_TEST_ROOT}" Kuban_RTS)
    endif()
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.signalling_author COMMAND openrts_signalling_author_test "${OPENRTS_TEST_ROOT}")
    endif()
endif()
# What a signal shows (signalling/data/cis/aspects.json5): the table's checks, and the table against the code it was
# written from (signalling_aspects_before.hpp) on every situation; with a game folder on every installed route.
if(TARGET openrts_signalling_route)
    add_executable(openrts_signalling_aspects_test signalling_aspects_test.cpp)
    openrts_configure_target(openrts_signalling_aspects_test)
    target_link_libraries(openrts_signalling_aspects_test PRIVATE openrts_signalling_route openrts_signalling_sim openrts_simulation openrts_assets openrts_formats openrts_core openrts_text)
    target_compile_definitions(openrts_signalling_aspects_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.signalling_aspects COMMAND openrts_signalling_aspects_test)
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.signalling_aspects COMMAND openrts_signalling_aspects_test "${OPENRTS_TEST_ROOT}")
    endif()
endif()
# The cars and locomotives of the trains for a dispatcher's card (server/src/train_sheets.cpp).
if(TARGET openrts_signalling_route AND TARGET openrts_server)
    add_executable(openrts_train_sheets_test train_sheets_test.cpp)
    openrts_configure_target(openrts_train_sheets_test)
    target_link_libraries(openrts_train_sheets_test PRIVATE openrts_server openrts_signalling openrts_formats openrts_core openrts_text)
    add_test(NAME openrts.train_sheets COMMAND openrts_train_sheets_test)
endif()
# The interlocking on the server's own route (--signalling-route,
# server/src/signalling_route_host.cpp) on Kuban: a reception asked at the
# server's console, a TRAFFIC train running in by it, the switches thrown in
# the game.
if(TARGET openrts_signalling_route AND TARGET openrts_server)
    add_executable(openrts_signalling_server_test signalling_server_test.cpp)
    openrts_configure_target(openrts_signalling_server_test)
    target_link_libraries(openrts_signalling_server_test PRIVATE openrts_server openrts_signalling_route openrts_signalling_sim openrts_simulation openrts_formats openrts_core openrts_text)
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.signalling_server COMMAND openrts_signalling_server_test "${OPENRTS_TEST_ROOT}")
    endif()
endif()
# The route's own signals compared with the interlocking's (server/src/signalling_compare.cpp).
if(TARGET openrts_signalling_route AND TARGET openrts_server)
    add_executable(openrts_signalling_compare_test signalling_compare_test.cpp)
    openrts_configure_target(openrts_signalling_compare_test)
    target_link_libraries(openrts_signalling_compare_test PRIVATE openrts_server openrts_signalling_route openrts_signalling_sim openrts_simulation openrts_formats openrts_core openrts_text)
    add_test(NAME openrts.signalling_compare COMMAND openrts_signalling_compare_test)
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.signalling_compare COMMAND openrts_signalling_compare_test "${OPENRTS_TEST_ROOT}")
    endif()
    # A zone's signals lit by the interlocking (server/src/signalling_lights.cpp), on Kuban.
    add_executable(openrts_signalling_zone_test signalling_zone_test.cpp)
    openrts_configure_target(openrts_signalling_zone_test)
    target_link_libraries(openrts_signalling_zone_test PRIVATE openrts_server openrts_signalling_route openrts_signalling_sim openrts_simulation openrts_formats openrts_core openrts_text)
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.signalling_zone COMMAND openrts_signalling_zone_test "${OPENRTS_TEST_ROOT}")
    endif()
    # Cars rolled over a real route's hump (signalling/hump.hpp): a game folder with Uspensk_RTS.
    add_executable(openrts_signalling_hump_route_test signalling_hump_route_test.cpp)
    openrts_configure_target(openrts_signalling_hump_route_test)
    target_link_libraries(openrts_signalling_hump_route_test PRIVATE openrts_server openrts_signalling_route openrts_signalling_sim openrts_simulation openrts_formats openrts_core openrts_text)
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.signalling_hump COMMAND openrts_signalling_hump_route_test "${OPENRTS_TEST_ROOT}")
    endif()
    # The train a ДСПГ has put before it (server/hump_train.hpp): made-up files; with a game folder, that hump.
    add_executable(openrts_signalling_hump_train_test signalling_hump_train_test.cpp)
    openrts_configure_target(openrts_signalling_hump_train_test)
    target_link_libraries(openrts_signalling_hump_train_test PRIVATE openrts_server openrts_signalling_route openrts_signalling_sim openrts_simulation openrts_formats openrts_core openrts_text)
    add_test(NAME openrts.signalling_hump_train COMMAND openrts_signalling_hump_train_test)
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.signalling_hump_train COMMAND openrts_signalling_hump_train_test "${OPENRTS_TEST_ROOT}")
    endif()
    # The codes in the rails, section by section (signalling/coding): the table and the learning station; with a game
    # folder trains through a zone of Kuban, joint by joint.
    add_executable(openrts_signalling_coding_test signalling_coding_test.cpp)
    openrts_configure_target(openrts_signalling_coding_test)
    target_link_libraries(openrts_signalling_coding_test PRIVATE openrts_server openrts_trainplugin openrts_signalling_route openrts_signalling_sim openrts_simulation openrts_formats openrts_core openrts_text)
    target_compile_definitions(openrts_signalling_coding_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.signalling_coding COMMAND openrts_signalling_coding_test)
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.signalling_coding COMMAND openrts_signalling_coding_test "${OPENRTS_TEST_ROOT}")
    endif()
endif()
# What a signal shows, read in one place (simulation/signal_reading.hpp): by itself with openRTS's signalling
# answering for a head and the sources looked through; with the content, on routes with trains against each
# reader's own formula of before.
if(TARGET openrts_server)
    add_executable(openrts_signal_reading_test signal_reading_test.cpp)
    openrts_configure_target(openrts_signal_reading_test)
    target_link_libraries(openrts_signal_reading_test PRIVATE openrts_server openrts_simulation openrts_formats openrts_core)
    target_compile_definitions(openrts_signal_reading_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.signal_reading COMMAND openrts_signal_reading_test)
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.signal_reading COMMAND openrts_signal_reading_test "${OPENRTS_TEST_ROOT}")
    endif()
endif()

# The legacy DLL host end to end with its fake locomotive DLL (no RTS content needed).
if(TARGET openrts_dllhost32)
    add_executable(openrts_dllhost_test dllhost_test.cpp)
    openrts_configure_target(openrts_dllhost_test)
    target_link_libraries(openrts_dllhost_test PRIVATE openrts_trainplugin)
    add_dependencies(openrts_dllhost_test openrts_dllhost32)
    add_test(NAME openrts.dllhost COMMAND openrts_dllhost_test
        "${OPENRTS_DLLHOST_DIR}/$<CONFIG>/openrts-dllhost32.exe"
        "${OPENRTS_DLLHOST_DIR}/$<CONFIG>/openrts_fake_loco.dll")
endif()
# The same with the 64-bit host and the fake locomotive built for x64.
if(TARGET openrts_dllhost_test AND TARGET openrts_dllhost64)
    add_dependencies(openrts_dllhost_test openrts_dllhost64)
    add_test(NAME openrts.dllhost64 COMMAND openrts_dllhost_test
        "${OPENRTS_DLLHOST64_DIR}/$<CONFIG>/openrts-dllhost64.exe"
        "${OPENRTS_DLLHOST64_DIR}/$<CONFIG>/openrts_fake_loco64.dll")
endif()

# A legacy DLL (through the x86 host) and a native plugin with the same logic
# give the same results for one scripted run (docs/train-dll.md, parity).
if(TARGET openrts_dllhost32 AND TARGET openrts_fake_native)
    add_executable(openrts_plugin_parity_test plugin_parity_test.cpp)
    openrts_configure_target(openrts_plugin_parity_test)
    target_link_libraries(openrts_plugin_parity_test PRIVATE openrts_trainplugin)
    add_dependencies(openrts_plugin_parity_test openrts_dllhost32 openrts_fake_native)
    add_test(NAME openrts.plugin_parity COMMAND openrts_plugin_parity_test
        "${OPENRTS_DLLHOST_DIR}/$<CONFIG>/openrts-dllhost32.exe"
        "${OPENRTS_DLLHOST_DIR}/$<CONFIG>/openrts_fake_loco.dll"
        "$<TARGET_FILE:openrts_fake_native>")
endif()

# Tests on real RTS content, when an installation is given:
#   cmake -DOPENRTS_TEST_ROOT=D:/Games/RTS ...
set(OPENRTS_TEST_ROOT "" CACHE PATH "RTS installation for content tests (empty: skipped)")
if(OPENRTS_TEST_ROOT AND TARGET openrts_dllhost32 AND TARGET openrts_train_check)
    # Every installed DLL loads, answers DLLVersion and accepts the host functions.
    add_test(NAME openrts.content.dll_probe COMMAND "${OPENRTS_DLLHOST_DIR}/$<CONFIG>/openrts-dllhost32.exe"
        --probe "${OPENRTS_TEST_ROOT}/TRAINS/TRAINSET" --rts "${OPENRTS_TEST_ROOT}/RTS")
    set_tests_properties(openrts.content.dll_probe PROPERTIES
        PASS_REGULAR_EXPRESSION "[0-9]+ accepted, [0-9]+ refused" FAIL_REGULAR_EXPRESSION "crashed")
    # The VL10k DLL drives the train simulation through the host.
    add_test(NAME openrts.content.dll_vl10k COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll tsrLoco_VL10k-1461 vl10k-1461a vl10k-1461b --script "${CMAKE_CURRENT_SOURCE_DIR}/data/vl10k.script")
    # Section b cut off and coupled back: the DLLs keep their state (RTS 0x4F995C).
    add_test(NAME openrts.content.dll_vl10k_couple COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll tsrLoco_VL10k-1461 vl10k-1461a vl10k-1461b --script "${CMAKE_CURRENT_SOURCE_DIR}/data/vl10k_couple.script")
    # The ED9M's reverser, a KEY switch the DLL locks while another head cab has its key in.
    add_test(NAME openrts.content.dll_ed9m COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_ED9M-0062 mdd_ED9M-0062_G mdd_ED9M-0062_M mdd_ED9M-0062_P mdd_ED9M-0062_GR
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/ed9m.script" --seconds 30)
    # Driven from the rear head car: its slaves from it outward, the far head car last.
    add_test(NAME openrts.content.dll_ed9m_rear COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_ED9M-0062 mdd_ED9M-0062_G mdd_ED9M-0062_M mdd_ED9M-0062_P mdd_ED9M-0062_GR
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/ed9m_rear.script" --seconds 11)
    # A ВЛ80С of three sections driven from the rear cab: the sections ahead of the master pull too.
    add_test(NAME openrts.content.dll_vl80s_rear_cab COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_VL80s-261 vl80s-261a vl80s-261b vl80s-309a --start on
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/vl80s_rear_cab.script" --seconds 68)
    # A turned cab's doors: the ED4M's rear head car (Flip in the consist)
    # and an ЭР9П placed the other way open the driver's left.
    add_test(NAME openrts.content.dll_ed4m_rear_doors COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll consist "ED4M-0050 4vag"
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/ed4m_rear_doors.script" --seconds 11)
    # The ED4M's ЭПТ on openRTS's cab brakes: its «НМ» and «ТМ» cocks shut
    # (the valve off the pipe) the handle still applies and holds it; VI
    # applies it too (testers 2026-12-17).
    add_test(NAME openrts.content.dll_ed4m_ept_cocks COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll consist "ED4M-0383 4 vag" --brakes openrts
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/ed4m_ept_cocks.script")
    add_test(NAME openrts.content.dll_er9p_turned_doors COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_ER9P-218 mdd_ER9P_01! mdd_ER9P_02! mdd_ER9P_08 mdd_ER9P_09
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/er9p_turned_doors.script" --seconds 11)
    # The ЭР9П's 334 on openRTS's cab brakes: I charges, V vents.
    add_test(NAME openrts.content.dll_er9p_334 COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_ER9P-199 mdd_ER9P_01 mdd_ER9P_02 mdd_ER9P_03 mdd_ER9P_09! --brakes openrts
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/er9p_334.script" --seconds 18)
    # The ЧС2's compressors at its DLL's rate: both, then one (its rate halved).
    add_test(NAME openrts.content.dll_chs2_compressors_both COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll tsrLoco_CHS2-077 tsrLoco_chs2-077 --start on --brakes openrts
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/chs2_compressors_both.script" --seconds 31)
    add_test(NAME openrts.content.dll_chs2_compressors_one COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll tsrLoco_CHS2-077 tsrLoco_chs2-077 --start on --brakes openrts
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/chs2_compressors_one.script" --seconds 31)
    # The EP20's two cabs: openRTS's valve takes the working one's handle.
    add_test(NAME openrts.content.dll_ep20_cabs COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_EP20-063 mdd_EP20-063 --start on --air own
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/ep20_cabs.script" --seconds 11)
    if(EXISTS "${OPENRTS_TEST_ROOT}/USAVPP_ROUTES")
        add_test(NAME openrts.content.dll_ep20_autopilot_menu COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
            --dll mdd_EP20-077 mdd_EP20-077 --start on
            --script "${CMAKE_CURRENT_SOURCE_DIR}/data/ep20_autopilot_menu.script" --seconds 43)
    endif()
    # Changing ends on a six-car ED9M: the new cab's ЭПК key and КЛУБ.
    add_test(NAME openrts.content.dll_ed9m_change_ends COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_ED9M-0060 mdd_ED9M-0060_G mdd_ED9M-0060_M mdd_ED9M-0060_P mdd_ED9M-0060_M mdd_ED9M-0060_MR mdd_ED9M-0060_GR
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/ed9m_change_ends.script" --seconds 35)
    # openRTS's КЛУБ-У beside Brakes.dll's on the ED9M, step by step
    # (docs/brakes-dll-replacement.md, step 3): with the ЭК, and its modes.
    add_test(NAME openrts.content.klub_ed9m COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_ED9M-0060 mdd_ED9M-0060_G mdd_ED9M-0060_M mdd_ED9M-0060_P mdd_ED9M-0060_M mdd_ED9M-0060_MR mdd_ED9M-0060_GR
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/ed9m_klub.script" --klub shadow)
    add_test(NAME openrts.content.klub_ed9m_modes COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_ED9M-0060 mdd_ED9M-0060_G mdd_ED9M-0060_M mdd_ED9M-0060_P mdd_ED9M-0060_M mdd_ED9M-0060_MR mdd_ED9M-0060_GR
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/ed9m_klub_modes.script" --klub shadow)
    # Its screens beside Brakes.dll's: the БЛОК (2ЭС6, ЭП20), KLUB_BILTYPE 2
    # (ЭП2К), two cabs (ЭП20, ЭП2К, ЭП1), САУТ's speed (ЭП1); standing, the
    # ЭК, К799 and the aspects (tests/data/golden/klub_*.script).
    add_test(NAME openrts.content.klub_2es6 COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_2ES6-114 mdd_2ES6-114a mdd_2ES6-114b --start on --seconds 66
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/klub_2es6.script" --klub shadow)
    add_test(NAME openrts.content.klub_ep20 COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_EP20-001 mdd_EP20-001 --start on --seconds 66
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/klub_ep20.script" --klub shadow)
    add_test(NAME openrts.content.klub_ep2k COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_EP2K-025 mdd_EP2k-025 --start on --seconds 66
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/klub_ep2k.script" --klub shadow)
    # A DLL's own lamp colours (the ЭП2К's "Тускло / Ярко"): InternalLight
    # filled from the .sd and its changes taken back.
    add_test(NAME openrts.content.ep2k_lamp_dim COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_EP2K-025 mdd_EP2k-025 --start on --seconds 8
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/ep2k_lamp_dim.script")
    # The САВПЭ's stops on Novokuznetsk (Prokopyevsk p.3 pass.): 14
    # platforms, each voiced from line 33 of Usavp.sms.
    add_test(NAME openrts.content.savpe_novokuznetsk COMMAND openrts_path_check "${OPENRTS_TEST_ROOT}" Novokuznetsk x "#30" --savpe)
    set_tests_properties(openrts.content.savpe_novokuznetsk PROPERTIES PASS_REGULAR_EXPRESSION "14 stops, 14 voiced \\(line 33\\)"
        FAIL_REGULAR_EXPRESSION " [1-9][0-9]* files missing")
    # The device along that path: every announcement's files there.
    add_test(NAME openrts.content.savpe_novokuznetsk_heard COMMAND openrts_path_check "${OPENRTS_TEST_ROOT}" Novokuznetsk x "#30" --savpe)
    set_tests_properties(openrts.content.savpe_novokuznetsk_heard PROPERTIES PASS_REGULAR_EXPRESSION "heard: [1-9][0-9]* announcements, [0-9]+ silent, 0 files missing")
    # The Moscow line (testers 2026-12-17): voiced from the files installed
    # (this installation has none of its name files, only the trains'
    # numbered phrases), none missing; Нара with a leaving and an arriving
    # phrase; and a route of another line not voiced by chance (Зерново by
    # Kuzbass's).
    add_test(NAME openrts.content.savpe_moscow_installed COMMAND openrts_path_check "${OPENRTS_TEST_ROOT}" Kievskij_hod_RTS x "#12" --savpe)
    set_tests_properties(openrts.content.savpe_moscow_installed PROPERTIES PASS_REGULAR_EXPRESSION "39 stops, 3[0-9] voiced \\(line 20\\)"
        FAIL_REGULAR_EXPRESSION " [1-9][0-9]* files missing")
    add_test(NAME openrts.content.savpe_moscow_heard COMMAND openrts_path_check "${OPENRTS_TEST_ROOT}" Kievskij_hod_RTS x "#12" --savpe)
    set_tests_properties(openrts.content.savpe_moscow_heard PROPERTIES
        PASS_REGULAR_EXPRESSION "heard: [1-9][0-9]* announcements, [0-9]+ silent, 0 files missing")
    add_test(NAME openrts.content.savpe_moscow_nara COMMAND openrts_path_check "${OPENRTS_TEST_ROOT}" Kievskij_hod_RTS x "#12" --savpe)
    set_tests_properties(openrts.content.savpe_moscow_nara PROPERTIES
        PASS_REGULAR_EXPRESSION "Нара +station +at +[0-9]+ m, platform +[0-9]+ m, km +[0-9.]+  name \\[[a-z0-9_.]*\\] approach \\[[a-z0-9][a-z0-9_./+ ]*\\] arrival \\[[a-z0-9]")
    add_test(NAME openrts.content.savpe_no_chance_line COMMAND openrts_path_check "${OPENRTS_TEST_ROOT}" Kievskij_hod_RTS x "#7" --savpe)
    set_tests_properties(openrts.content.savpe_no_chance_line PROPERTIES PASS_REGULAR_EXPRESSION "12 stops, 0 voiced \\(line -1\\)")
    # Pavlovsk's airport path stops twice at Ильичёвск-II, at its parks
    # Взлётная and Аэропорт: told by the platforms' names (testers 2026-12-21).
    add_test(NAME openrts.content.savpe_station_twice COMMAND openrts_path_check "${OPENRTS_TEST_ROOT}" Pavlovsk_RTS x "#14" --savpe)
    set_tests_properties(openrts.content.savpe_station_twice PROPERTIES
        PASS_REGULAR_EXPRESSION "Ильичёвск-II \\(парк Взлётная\\)[^\n]*\n[^\n]*Ильичёвск-II \\(парк Аэропорт\\)")
    # Its line's odd trains run with the kilometres falling, by the line's
    # own timetables (MDD's наряд: 6001 Павловск-1 - Ильичёвск-2; testers
    # 2026-12-21).
    add_test(NAME openrts.content.savpe_odd_way COMMAND openrts_path_check "${OPENRTS_TEST_ROOT}" Pavlovsk_RTS x "#14" --savpe)
    set_tests_properties(openrts.content.savpe_odd_way PROPERTIES PASS_REGULAR_EXPRESSION "line 2: [0-9]+ trains, [0-9]+ points, odd trains km falling")
    add_test(NAME openrts.content.ep2d_saut_permitted COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_EP2D-0002 mdd_EP2D_LP_01 --start on --seconds 14
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/ep2d_saut_permitted.script" --klub openrts)
    # openRTS's КЛУБ on the ЭП2Д, the testers' rules of 2026-12-21: Б after Ж
    # (without the ЭК) and the keypad's ОТПР as К280; КЖ without the ЭК at a
    # stand, 0 until a track number is entered.
    add_test(NAME openrts.content.klub_ep2d_white_after_yellow COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_EP2D-0002 mdd_EP2D_LP_01 --start on --seconds 110
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/ep2d_klub_white_after_yellow.script" --klub openrts)
    add_test(NAME openrts.content.klub_ep2d_kzh_standing COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_EP2D-0002 mdd_EP2D_LP_01 --start on --seconds 19
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/ep2d_klub_kzh_standing.script" --klub openrts)
    # The ЭП2Д braking by its trailer cars on openRTS's cab brakes: its motor
    # cars keep the electric brake, as under RTS (testers 2026-12-12).
    add_test(NAME openrts.content.ep2d_edt_trailers COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_EP2D-0181 mdd_EP2D_HP_01 mdd_EP2D_HP_02 mdd_EP2D_HP_03 mdd_EP2D_HP_04 mdd_EP2D_HP_10! mdd_EP2D_HP_09! --seconds 27
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/ep2d_edt_trailers.script" --brakes openrts)
    # The ЭП2Д's 394 in Va with the ЭПТ on: no ЭПТ braking, the ВР by the
    # pipe alone (testers 2026-12-13: every cylinder at 3.8 by the ЭПТ).
    add_test(NAME openrts.content.ep2d_394_va COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_EP2D-0181 mdd_EP2D_HP_01 mdd_EP2D_HP_02 mdd_EP2D_HP_03 mdd_EP2D_HP_04 mdd_EP2D_HP_10! mdd_EP2D_HP_09! --start on
        --seconds 43 --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/ep2d_394_va.script" --brakes openrts --numbers books)
    add_test(NAME openrts.content.klub_ep1 COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_EP1-002 mdd_EP1-002_RTS --start on --seconds 66
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/klub_ep1.script" --klub shadow)
    # The same in the game's way: openRTS's КЛУБ in place of Brakes.dll's
    # (Brakes.dll's switched off), on the realistic air and openRTS's brakes.
    # ТСКБМ (PB_SETUP 4) in openRTS's КЛУБ: beside Brakes.dll's, and working the train.
    add_test(NAME openrts.content.klub_ed9m_tskbm COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_ED9M-0060 mdd_ED9M-0060_G mdd_ED9M-0060_M mdd_ED9M-0060_P mdd_ED9M-0060_M mdd_ED9M-0060_MR mdd_ED9M-0060_GR
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/ed9m_tskbm.script" --klub shadow)
    add_test(NAME openrts.content.klub_ed9m_tskbm_own COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_ED9M-0060 mdd_ED9M-0060_G mdd_ED9M-0060_M mdd_ED9M-0060_P mdd_ED9M-0060_M mdd_ED9M-0060_MR mdd_ED9M-0060_GR
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/ed9m_tskbm.script" --klub openrts --brakes openrts)
    # Brakes.dll not loaded where every part of it is openRTS's (the КЛУБ's
    # cabs on openRTS's brakes; docs/brakes-dll-replacement.md "The rest", 7).
    add_test(NAME openrts.content.klub_ed9m_no_brakes_dll COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_ED9M-0060 mdd_ED9M-0060_G mdd_ED9M-0060_M mdd_ED9M-0060_P mdd_ED9M-0060_M mdd_ED9M-0060_MR mdd_ED9M-0060_GR
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/ed9m_klub.script" --klub openrts --brakes openrts --brakes-dll none)
    add_test(NAME openrts.content.klub_ep20_no_brakes_dll COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_EP20-001 mdd_EP20-001 --start on --seconds 66
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/klub_ep20.script" --klub openrts --brakes openrts --brakes-dll none)
    # The speed recorder and ALSN vigilance of a cab without the КЛУБ
    # (SL_SPEED1, the ВЛ10): beside Brakes.dll's, and working the train.
    add_test(NAME openrts.content.recorder_vl10 COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_vl10-127 mdd_VL10-127A mdd_VL10-127B --start on --seconds 680
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/vl10_recorder.script" --klub shadow)
    # A ВЛ85 with САУТ (PB_SETUP 17): its vigilance waits for САУТ's power.
    add_test(NAME openrts.content.recorder_vl85_saut COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_VL85-200 mdd_VL85-200a mdd_VL85-200b --start on --seconds 60
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/vl85_saut_recorder.script" --klub shadow)
    # Without Brakes.dll: a ВЛ85 with САУТ alone and a ВЛ80с with the КПД
    # stand silent.
    add_test(NAME openrts.content.recorder_vl85_saut_own COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_VL85-165 mdd_VL85-165a mdd_VL85-165b --start on --seconds 31
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/recorder_no_brakes_dll.script" --klub openrts --brakes openrts --brakes-dll none)
    # A 2ТЭ116's speed recorder: no code ahead is Б, the ВК's Б on К stays
    # (testers 2026-12-12); Brakes.dll's and openRTS's on one script.
    add_test(NAME openrts.content.recorder_vk_white COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_2TE116-773 mdd_2te116-773a mdd_2te116-773b --start on --seconds 41
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/recorder_vk_white.script")
    add_test(NAME openrts.content.recorder_vk_white_own COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_2TE116-773 mdd_2te116-773a mdd_2te116-773b --start on --seconds 41
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/recorder_vk_white.script" --klub openrts --brakes openrts --brakes-dll none)
    # The same cab before another train's cars: no code past them (2026-12-25).
    add_test(NAME openrts.content.recorder_cars_ahead_own COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_2TE116-773 mdd_2te116-773a mdd_2te116-773b --start on --seconds 47
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/recorder_cars_ahead.script" --klub openrts --brakes openrts --brakes-dll none)
    # And before a shunting signal: no codes from it either.
    add_test(NAME openrts.content.recorder_shunting_own COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_2TE116-773 mdd_2te116-773a mdd_2te116-773b --start on --seconds 29
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/recorder_shunting.script" --klub openrts --brakes openrts --brakes-dll none)
    # openRTS's brake gauges on the cab's displays the train's DLL reads:
    # the 2ЭС6's ТЦ1 from its ТЦ2 (testers 2026-12-10).
    add_test(NAME openrts.content.2es6_cylinder_gauges COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_2ES6-474 mdd_2ES6-474a mdd_2ES6-474b --start on --seconds 21
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/2es6_cylinder_gauges.script" --klub openrts --brakes openrts --brakes-dll none)
    add_test(NAME openrts.content.vl80s_kpd_gauges COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_VL80s-1274 vl80s-1274a vl80s-1274b --start on --seconds 10
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/vl80s_kpd_gauges.script" --klub openrts --brakes openrts --brakes-dll none)
    add_test(NAME openrts.content.recorder_vl80_kpd_own COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_VL80cm-3001 mdd_VL80cm-3001a mdd_VL80cm-3001b --start on --seconds 31
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/recorder_no_brakes_dll.script" --klub openrts --brakes openrts --brakes-dll none)
    # The ЧС7 started on runs on: the УКБМ powered at the start in the driver's
    # section alone (the second's vented the pipe after 12 s, 2026-12-19).
    add_test(NAME openrts.content.chs7_started_on_runs COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll consist "CHS7-187" --start on --seconds 46
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/chs7_started_on_runs.script" --klub openrts --brakes openrts --numbers books --brakes-dll none)
    # The ВЛ10's compressor on openRTS's brakes: none under 25 kV AC (a DC
    # engine), its governor under 3 kV DC (testers 2026-11-23).
    foreach(kind ac dc)
        add_test(NAME openrts.content.vl10_compressor_${kind} COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
            --dll mdd_vl10u-053 mdd_VL10u-053A mdd_VL10u-053B --start on --brakes openrts --seconds 150
            --script "${CMAKE_CURRENT_SOURCE_DIR}/data/vl10_compressor_${kind}.script")
    endforeach()
    # The Д1's second diesel from the head cab: the control cable through
    # its trailers (SMECable in the .rtswag's Wagon block; testers 2026-11-30).
    add_test(NAME openrts.content.d1_second_diesel COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll tsrDMU_D1-770_RTS D1-770-1-rts D1-770-2-rts D1-770-4-rts D1-770-3-rts --start on --seconds 45
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/d1_second_diesel.script")
    # The ВЛ82М's armrest: its DLL reads the cab's windows (testers 2026-12-01).
    add_test(NAME openrts.content.vl82m_armrest COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll ev_VL82m-032 vl82m-032a vl82m-032b --start on --seconds 8
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/vl82m_armrest.script")
    # The 2TE10L's and TEP10L's driver's armrest: their DLL reads the cab's
    # windows as RTS fills them (testers 2026-12-10).
    add_test(NAME openrts.content.te10l_armrest COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_2TE10L-3621 2TE10L-3621a 2TE10L-3621b --start on --seconds 6
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/te10l_armrest.script")
    add_test(NAME openrts.content.tep10l_armrest COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_TEP10L-115 TEP10L-115 --start on --seconds 6
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/te10l_armrest.script")
    add_test(NAME openrts.content.recorder_vl10_own COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_vl10-127 mdd_VL10-127A mdd_VL10-127B --start on --seconds 680
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/vl10_recorder.script" --klub openrts --brakes openrts)
    # The same without Brakes.dll at all (2026-11-24): the cab without the
    # КЛУБ, its vigilance the speed recorder's, the ALSN delay openRTS's.
    add_test(NAME openrts.content.recorder_vl10_no_brakes_dll COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_vl10-127 mdd_VL10-127A mdd_VL10-127B --start on --seconds 680
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/vl10_recorder.script" --klub openrts --brakes openrts --brakes-dll none)
    # САУТ (PB_SETUP 1) in openRTS's КЛУБ, working the train.
    add_test(NAME openrts.content.klub_ed9m_saut_own COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_ED9M-0060 mdd_ED9M-0060_G mdd_ED9M-0060_M mdd_ED9M-0060_P mdd_ED9M-0060_M mdd_ED9M-0060_MR mdd_ED9M-0060_GR
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/ed9m_saut.script" --seconds 600 --klub openrts --brakes openrts)
    add_test(NAME openrts.content.klub_ed9m_own COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_ED9M-0060 mdd_ED9M-0060_G mdd_ED9M-0060_M mdd_ED9M-0060_P mdd_ED9M-0060_M mdd_ED9M-0060_MR mdd_ED9M-0060_GR
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/ed9m_klub.script" --klub openrts --brakes openrts)
    add_test(NAME openrts.content.klub_ed9m_modes_own COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_ED9M-0060 mdd_ED9M-0060_G mdd_ED9M-0060_M mdd_ED9M-0060_P mdd_ED9M-0060_M mdd_ED9M-0060_MR mdd_ED9M-0060_GR
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/golden/ed9m_klub_modes.script" --klub openrts --brakes openrts)
    # The start state: the ED9M started cold.
    add_test(NAME openrts.content.dll_ed9m_cold COMMAND openrts_train_check "${OPENRTS_TEST_ROOT}"
        --dll mdd_ED9M-0062 mdd_ED9M-0062_G mdd_ED9M-0062_GR --start cold
        --script "${CMAKE_CURRENT_SOURCE_DIR}/data/ed9m_cold.script" --seconds 2)
endif()

# The installed routes' electrification: Pavlovsk AC and DC, Kuban AC,
# Chernyshevsk DC.
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.electrification COMMAND openrts_electrification_test "${OPENRTS_TEST_ROOT}")
endif()

# The installed routes' track retarders (Novokuznetsk, Stepy_Priazovya):
# every point on the track.
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.retarders COMMAND openrts_retarder_test "${OPENRTS_TEST_ROOT}")
endif()

# The engineer on foot in the VL10k's cab: sits, stands, walks through the
# doors, gets off and climbs in.
if(OPENRTS_TEST_ROOT AND TARGET openrts_viewer)
    add_executable(openrts_engineer_test engineer_test.cpp
        ../viewer/src/cab_view.cpp ../viewer/src/cab_screens.cpp ../viewer/src/screen_glyphs.cpp ../viewer/src/screen_glow.cpp ../viewer/src/engineer.cpp ../viewer/src/walk_rules.cpp ../viewer/src/key_layout.cpp ../viewer/src/camera.cpp)
    openrts_configure_target(openrts_engineer_test)
    target_link_libraries(openrts_engineer_test PRIVATE openrts_assets openrts_audio openrts_formats openrts_renderer openrts_trainplugin openrts_text)
    add_test(NAME openrts.content.engineer_vl10k COMMAND openrts_engineer_test "${OPENRTS_TEST_ROOT}")
endif()

# The engineer's walking rules without content: the way out through a cab's
# outer door by its rooms (the M62's cab.sd), the see-through primitives of
# world objects he walks through (trees' cards, grass).
add_executable(openrts_walk_rules_test walk_rules_test.cpp ../viewer/src/walk_rules.cpp)
openrts_configure_target(openrts_walk_rules_test)
target_link_libraries(openrts_walk_rules_test PRIVATE openrts_formats openrts_core glm::glm)
add_test(NAME openrts.walk_rules COMMAND openrts_walk_rules_test)

# openRTS's braking sound: the squeal's highs remade, a train braking to a
# stop squeals, its moan ends with the stop, all quiet standing.
add_executable(openrts_brake_squeal_test brake_squeal_test.cpp ../viewer/src/train_extra_sounds.cpp)
openrts_configure_target(openrts_brake_squeal_test)
target_link_libraries(openrts_brake_squeal_test PRIVATE openrts_audio openrts_core)
add_test(NAME openrts.brake_squeal COMMAND openrts_brake_squeal_test)

# openRTS's pantograph arcs: at the touch and the leaving, on ice only at
# the leading pantograph, none on a dead line; the made crack.
add_executable(openrts_pantograph_arcs_test pantograph_arcs_test.cpp ../viewer/src/pantograph_arcs.cpp)
openrts_configure_target(openrts_pantograph_arcs_test)
target_link_libraries(openrts_pantograph_arcs_test PRIVATE openrts_audio openrts_core)
add_test(NAME openrts.pantograph_arcs COMMAND openrts_pantograph_arcs_test)

# The САВПЭ's loudspeaker: clean leaves the file, a car's and a worn-out one
# keep the voice's band, its level and length, hold the peaks.
add_executable(openrts_speaker_filter_test speaker_filter_test.cpp)
openrts_configure_target(openrts_speaker_filter_test)
target_link_libraries(openrts_speaker_filter_test PRIVATE openrts_audio)
add_test(NAME openrts.speaker_filter COMMAND openrts_speaker_filter_test)

# The voice at a poor link: the listener's reserve on drawn arrivals; the
# server and its listeners through a spoiled UDP, no network.
add_executable(openrts_voice_playout_test voice_playout_test.cpp)
openrts_configure_target(openrts_voice_playout_test)
target_link_libraries(openrts_voice_playout_test PRIVATE openrts_audio)
add_test(NAME openrts.voice_playout COMMAND openrts_voice_playout_test)

add_executable(openrts_voice_link_test voice_link_test.cpp)
openrts_configure_target(openrts_voice_link_test)
target_link_libraries(openrts_voice_link_test PRIVATE openrts_server openrts_net openrts_audio)
add_test(NAME openrts.voice_link COMMAND openrts_voice_link_test)

add_executable(openrts_discord_presence_test discord_presence_test.cpp)
openrts_configure_target(openrts_discord_presence_test)
target_link_libraries(openrts_discord_presence_test PRIVATE openrts_platform)
add_test(NAME openrts.discord_presence COMMAND openrts_discord_presence_test)

add_executable(openrts_log_console_test log_console_test.cpp)
openrts_configure_target(openrts_log_console_test)
openrts_copy_wgpu_runtime(openrts_log_console_test)
target_link_libraries(openrts_log_console_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.log_console COMMAND openrts_log_console_test)

add_executable(openrts_console_place_test console_place_test.cpp)
openrts_configure_target(openrts_console_place_test)
openrts_copy_wgpu_runtime(openrts_console_place_test)
target_link_libraries(openrts_console_place_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.console_place COMMAND openrts_console_place_test)

# The server's car data on a player's own trains (viewer/src/game_mods_world.cpp).
add_executable(openrts_game_car_data_test game_car_data_test.cpp)
openrts_configure_target(openrts_game_car_data_test)
openrts_copy_wgpu_runtime(openrts_game_car_data_test)
target_link_libraries(openrts_game_car_data_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.game_car_data COMMAND openrts_game_car_data_test)

# A train's cars made ready before the train is built (mods/train_spawn.hpp):
# the server's way and single player's give the same train for the same mod
# and the same draft.
add_executable(openrts_train_spawn_test train_spawn_test.cpp)
openrts_configure_target(openrts_train_spawn_test)
openrts_copy_wgpu_runtime(openrts_train_spawn_test)
target_link_libraries(openrts_train_spawn_test PRIVATE openrts_viewer_core openrts_server openrts_mods openrts_mods_engine)
add_test(NAME openrts.train_spawn COMMAND openrts_train_spawn_test)

# The budgets of openRTS's own Luau scripts (distributors, displays, track
# formulas): operations, not real time; what they compute is the same with
# the usual budgets and with none. `--dump <file>` writes it as exact numbers.
add_executable(openrts_script_budget_test script_budget_test.cpp ../viewer/src/display_canvas.cpp ../viewer/src/display_script.cpp)
openrts_configure_target(openrts_script_budget_test)
target_link_libraries(openrts_script_budget_test PRIVATE openrts_simulation openrts_track openrts_formats openrts_script openrts_text)
target_compile_definitions(openrts_script_budget_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME openrts.script_budget COMMAND openrts_script_budget_test)

# Native modules of mods (docs/mods-api.md, "Native modules"): the SDK's
# example module, pure C, built here as a mod author would build it, and
# loaded through the mods host with every rule that keeps a program out.
add_subdirectory("${PROJECT_SOURCE_DIR}/sdk/native/examples/hello" "${CMAKE_BINARY_DIR}/sdk-native-hello")
add_executable(openrts_native_module_test native_module_test.cpp)
openrts_configure_target(openrts_native_module_test)
target_link_libraries(openrts_native_module_test PRIVATE openrts_mods openrts_core openrts_text)
target_compile_definitions(openrts_native_module_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_dependencies(openrts_native_module_test openrts_native_hello)
add_test(NAME openrts.native_module COMMAND openrts_native_module_test "$<TARGET_FILE:openrts_native_hello>")

# The handover's state into the train that took the cars in (net_session.cpp).
add_executable(openrts_handover_merge_test handover_merge_test.cpp)
openrts_configure_target(openrts_handover_merge_test)
openrts_copy_wgpu_runtime(openrts_handover_merge_test)
target_link_libraries(openrts_handover_merge_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.handover_merge COMMAND openrts_handover_merge_test)

# The way back after a broken connection (2026-12-20): the viewer's
# NetRejoin against the server over a stalled link, the train his again.
add_executable(openrts_net_rejoin_test net_rejoin_test.cpp)
openrts_configure_target(openrts_net_rejoin_test)
openrts_copy_wgpu_runtime(openrts_net_rejoin_test)
target_link_libraries(openrts_net_rejoin_test PRIVATE openrts_viewer_core openrts_server)
add_test(NAME openrts.net_rejoin COMMAND openrts_net_rejoin_test)

# Where the cars go to be worked, in the game (viewer/src/car_works.cpp).
add_executable(openrts_car_works_test car_works_test.cpp)
openrts_configure_target(openrts_car_works_test)
openrts_copy_wgpu_runtime(openrts_car_works_test)
target_link_libraries(openrts_car_works_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.car_works COMMAND openrts_car_works_test)

# The trains' heads on the consoles' maps: the arrow by the way a train
# goes, at a stand by its driver's car (viewer/src/track_control.cpp).
add_executable(openrts_train_heads_test train_heads_test.cpp)
openrts_configure_target(openrts_train_heads_test)
openrts_copy_wgpu_runtime(openrts_train_heads_test)
target_link_libraries(openrts_train_heads_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.train_heads COMMAND openrts_train_heads_test)

# The benchmark: frames summarised, a run's course, the result's file and
# its message for Discord (viewer/src/benchmark.cpp).
add_executable(openrts_benchmark_test benchmark_test.cpp)
openrts_configure_target(openrts_benchmark_test)
openrts_copy_wgpu_runtime(openrts_benchmark_test)
target_link_libraries(openrts_benchmark_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.benchmark COMMAND openrts_benchmark_test)

# The exhausts' smoke against its plain form (viewer/src/smoke_puffs.hpp).
add_executable(openrts_smoke_puffs_test smoke_puffs_test.cpp)
openrts_configure_target(openrts_smoke_puffs_test)
openrts_copy_wgpu_runtime(openrts_smoke_puffs_test)
target_link_libraries(openrts_smoke_puffs_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.smoke_puffs COMMAND openrts_smoke_puffs_test)

# The main pass's draws kept between frames (renderer/src/draw_groups.hpp).
add_executable(openrts_draw_groups_test draw_groups_test.cpp)
openrts_configure_target(openrts_draw_groups_test)
target_include_directories(openrts_draw_groups_test PRIVATE "${PROJECT_SOURCE_DIR}/renderer/src")
add_test(NAME openrts.draw_groups COMMAND openrts_draw_groups_test)

# Windows' power throttling off for a program, read back from Windows
# (platform/src/power_throttling.cpp).
add_executable(openrts_power_throttling_test power_throttling_test.cpp)
openrts_configure_target(openrts_power_throttling_test)
target_link_libraries(openrts_power_throttling_test PRIVATE openrts_platform)
add_test(NAME openrts.power_throttling COMMAND openrts_power_throttling_test)

# The frames going on while Windows holds a window (platform/src/event_pump.cpp).
add_executable(openrts_event_pump_test event_pump_test.cpp)
openrts_configure_target(openrts_event_pump_test)
target_link_libraries(openrts_event_pump_test PRIVATE openrts_platform)
add_test(NAME openrts.event_pump COMMAND openrts_event_pump_test)

# The system's file and folder dialogs beside COM as the sound leaves it (viewer/src/file_dialog.cpp).
add_executable(openrts_file_dialog_test file_dialog_test.cpp "${PROJECT_SOURCE_DIR}/viewer/src/file_dialog.cpp")
openrts_configure_target(openrts_file_dialog_test)
target_include_directories(openrts_file_dialog_test PRIVATE "${PROJECT_SOURCE_DIR}/viewer/src")
if(WIN32)
    target_link_libraries(openrts_file_dialog_test PRIVATE comdlg32 ole32 shell32)
endif()
add_test(NAME openrts.file_dialog COMMAND openrts_file_dialog_test)
set_tests_properties(openrts.file_dialog PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 200)

# The gamepad as the keyboard and the mouse (viewer/src/gamepad.cpp).
add_executable(openrts_gamepad_test gamepad_test.cpp)
openrts_configure_target(openrts_gamepad_test)
openrts_copy_wgpu_runtime(openrts_gamepad_test)
target_link_libraries(openrts_gamepad_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.gamepad COMMAND openrts_gamepad_test)

# The player's own control desk: its axes and buttons as the cab's controls
# (viewer/src/desk_controls.cpp), with a desk and a cab made up here.
add_executable(openrts_desk_controls_test desk_controls_test.cpp)
openrts_configure_target(openrts_desk_controls_test)
openrts_copy_wgpu_runtime(openrts_desk_controls_test)
target_link_libraries(openrts_desk_controls_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.desk_controls COMMAND openrts_desk_controls_test)

# The cab keys of a shape with a desk at each end (viewer/src/legacy_cab.cpp):
# the desk the engineer is at only.
add_executable(openrts_cab_keys_test cab_keys_test.cpp)
openrts_configure_target(openrts_cab_keys_test)
openrts_copy_wgpu_runtime(openrts_cab_keys_test)
target_link_libraries(openrts_cab_keys_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.cab_keys COMMAND openrts_cab_keys_test)

# The cab for other programs (viewer/src/cab_api.cpp): the protocol on a made-up
# cab, and its port on 127.0.0.1 with a page of a browser turned away.
add_executable(openrts_cab_api_test cab_api_test.cpp)
openrts_configure_target(openrts_cab_api_test)
openrts_copy_wgpu_runtime(openrts_cab_api_test)
target_link_libraries(openrts_cab_api_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.cab_api COMMAND openrts_cab_api_test)

add_executable(openrts_savpe_test savpe_test.cpp)
openrts_configure_target(openrts_savpe_test)
target_link_libraries(openrts_savpe_test PRIVATE openrts_simulation openrts_trainplugin openrts_formats)
add_test(NAME openrts.savpe COMMAND openrts_savpe_test)

add_executable(openrts_savpe_route_test savpe_route_test.cpp)
openrts_configure_target(openrts_savpe_route_test)
openrts_copy_wgpu_runtime(openrts_savpe_route_test)
target_link_libraries(openrts_savpe_route_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.savpe_route COMMAND openrts_savpe_route_test)

# The timetable maker's window in an ImGui of the test's own: the doors' order
# and the voice chosen, kept for the next trains, saved with each.
if(TARGET openrts_ui)
    add_executable(openrts_savpe_maker_test savpe_maker_test.cpp)
    openrts_configure_target(openrts_savpe_maker_test)
    openrts_copy_wgpu_runtime(openrts_savpe_maker_test)
    target_link_libraries(openrts_savpe_maker_test PRIVATE openrts_viewer_core openrts_ui openrts_formats openrts_text)
    add_test(NAME openrts.savpe_maker COMMAND openrts_savpe_maker_test)
endif()

add_executable(openrts_ray_mask_test ray_mask_test.cpp)
openrts_configure_target(openrts_ray_mask_test)
target_link_libraries(openrts_ray_mask_test PRIVATE openrts_renderer)
add_test(NAME openrts.ray_mask COMMAND openrts_ray_mask_test)
add_executable(openrts_ray_hit_test ray_hit_test.cpp)
openrts_configure_target(openrts_ray_hit_test)
openrts_copy_wgpu_runtime(openrts_ray_hit_test)
target_link_libraries(openrts_ray_hit_test PRIVATE openrts_renderer)
# The surface a ray meets on the GPU, once a graphics API (skipped without ray queries).
add_test(NAME openrts.ray_hit.vulkan COMMAND openrts_ray_hit_test vulkan)
add_test(NAME openrts.ray_hit.dx12 COMMAND openrts_ray_hit_test dx12)
# Figures held by bones, once a graphics API (skipped where there is none).
add_executable(openrts_bones_gpu_test bones_gpu_test.cpp)
openrts_configure_target(openrts_bones_gpu_test)
openrts_copy_wgpu_runtime(openrts_bones_gpu_test)
target_link_libraries(openrts_bones_gpu_test PRIVATE openrts_renderer openrts_anim)
target_compile_definitions(openrts_bones_gpu_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
foreach(api vulkan dx12 opengl)
    add_test(NAME openrts.bones_gpu.${api} COMMAND openrts_bones_gpu_test ${api})
endforeach()
# The terrain's pipelines, once a graphics API (skipped where there is none).
add_executable(openrts_terrain_gpu_test terrain_gpu_test.cpp)
openrts_configure_target(openrts_terrain_gpu_test)
openrts_copy_wgpu_runtime(openrts_terrain_gpu_test)
target_link_libraries(openrts_terrain_gpu_test PRIVATE openrts_renderer)
foreach(api vulkan dx12 opengl)
    add_test(NAME openrts.terrain_gpu.${api} COMMAND openrts_terrain_gpu_test ${api})
endforeach()
# The rays' tables filled by the loading threads while they are first read from: nothing lost.
add_executable(openrts_ray_tables_test ray_tables_test.cpp)
openrts_configure_target(openrts_ray_tables_test)
openrts_copy_wgpu_runtime(openrts_ray_tables_test)
target_link_libraries(openrts_ray_tables_test PRIVATE openrts_renderer)
add_test(NAME openrts.ray_tables COMMAND openrts_ray_tables_test)

add_executable(openrts_opacity_micromap_test opacity_micromap_test.cpp)
openrts_configure_target(openrts_opacity_micromap_test)
target_link_libraries(openrts_opacity_micromap_test PRIVATE openrts_renderer)
add_test(NAME openrts.opacity_micromap COMMAND openrts_opacity_micromap_test)

# ZDSimulator routes: the files read, the side tracks laid out (a made-up route).
add_executable(openrts_zds_route_test zds_route_test.cpp ${CMAKE_SOURCE_DIR}/tools/zds-convert/src/layout.cpp)
openrts_configure_target(openrts_zds_route_test)
target_link_libraries(openrts_zds_route_test PRIVATE openrts_formats openrts_core glm::glm)
add_test(NAME openrts.zds_route COMMAND openrts_zds_route_test)

# Dynamic track: a world file's Dyntrack read, RTS's piece of track bent along it.
add_executable(openrts_dynamic_track_test dynamic_track_test.cpp)
openrts_configure_target(openrts_dynamic_track_test)
target_link_libraries(openrts_dynamic_track_test PRIVATE openrts_renderer openrts_formats openrts_core glm::glm)
add_test(NAME openrts.dynamic_track COMMAND openrts_dynamic_track_test)

# A car whose files are not here: its stand-in and its dark box.
add_executable(openrts_stand_in_car_test stand_in_car_test.cpp)
openrts_configure_target(openrts_stand_in_car_test)
target_link_libraries(openrts_stand_in_car_test PRIVATE openrts_renderer openrts_formats openrts_core glm::glm)
add_test(NAME openrts.stand_in_car COMMAND openrts_stand_in_car_test)

# The ZDS converter's RTS route: main tracks fitted, written, read back and walked.
add_executable(openrts_zds_rts_route_test zds_rts_route_test.cpp ${CMAKE_SOURCE_DIR}/tools/zds-convert/src/layout.cpp
               ${CMAKE_SOURCE_DIR}/tools/zds-convert/src/route_writer.cpp ${CMAKE_SOURCE_DIR}/tools/zds-convert/src/location.cpp
               ${CMAKE_SOURCE_DIR}/tools/zds-convert/src/convert.cpp ${CMAKE_SOURCE_DIR}/tools/zds-convert/src/msts_text.cpp
               ${CMAKE_SOURCE_DIR}/tools/zds-convert/src/textures.cpp ${CMAKE_SOURCE_DIR}/tools/zds-convert/src/shape_writer.cpp
               ${CMAKE_SOURCE_DIR}/tools/zds-convert/src/scenery.cpp ${CMAKE_SOURCE_DIR}/tools/zds-convert/src/lamps.cpp
               ${CMAKE_SOURCE_DIR}/tools/zds-convert/src/signal_set.cpp ${CMAKE_SOURCE_DIR}/tools/zds-convert/src/electrification.cpp)
openrts_configure_target(openrts_zds_rts_route_test)
target_link_libraries(openrts_zds_rts_route_test PRIVATE openrts_simulation openrts_formats openrts_core openrts_track glm::glm ZLIB::ZLIB)
add_test(NAME openrts.zds_rts_route COMMAND openrts_zds_rts_route_test)

# The consist editor's document (docs/consist-editor.md, stage 1): a .con kept
# whole, edited car by car; with the test installation, every .con of it
# read there and written to a scratch folder in the build tree.
add_executable(openrts_consist_document_test consist_document_test.cpp)
openrts_configure_target(openrts_consist_document_test)
target_link_libraries(openrts_consist_document_test PRIVATE openrts_formats openrts_core)
add_test(NAME openrts.consist_document COMMAND openrts_consist_document_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.consist_document COMMAND openrts_consist_document_test "${OPENRTS_TEST_ROOT}" "${CMAKE_BINARY_DIR}/consist_document_scratch")
endif()

# The map editor's shell: a point in the game panel, the target's steady
# size, the MCP server (both protocol eras, token, Origin, HTTP).
if(TARGET openrts_editor)
    add_executable(openrts_editor_test editor_test.cpp)
    openrts_configure_target(openrts_editor_test)
    target_link_libraries(openrts_editor_test PRIVATE openrts_editor openrts_mcp openrts_core)
    add_test(NAME openrts.editor COMMAND openrts_editor_test)
    # Its look (ui/look.hpp): on round the editor's frame, ImGui's own style
    # and font after it as before (the game's windows keep theirs).
    add_executable(openrts_editor_look_test editor_look_test.cpp)
    openrts_configure_target(openrts_editor_look_test)
    target_link_libraries(openrts_editor_look_test PRIVATE openrts_editor openrts_ui openrts_core)
    add_test(NAME openrts.editor_look COMMAND openrts_editor_look_test)
    # What is not saved asked about before a project is left (editor/src/host.cpp, let_go).
    add_executable(openrts_editor_unsaved_test editor_unsaved_test.cpp)
    openrts_configure_target(openrts_editor_unsaved_test)
    target_link_libraries(openrts_editor_unsaved_test PRIVATE openrts_editor openrts_mcp openrts_project openrts_assets openrts_ui openrts_core)
    add_test(NAME openrts.editor_unsaved COMMAND openrts_editor_unsaved_test)
    # Its copy: made, put back after the editor was killed (editor/src/autosave.hpp).
    add_executable(openrts_editor_autosave_test editor_autosave_test.cpp)
    openrts_configure_target(openrts_editor_autosave_test)
    target_link_libraries(openrts_editor_autosave_test PRIVATE openrts_editor openrts_mcp openrts_project openrts_assets openrts_ui openrts_core)
    add_test(NAME openrts.editor_autosave COMMAND openrts_editor_autosave_test)
    # Its Signalling window (editor/src/signalling_tools.cpp): two stations laid from nothing, their interlocking, its lights.
    add_executable(openrts_editor_signalling_test editor_signalling_test.cpp)
    openrts_configure_target(openrts_editor_signalling_test)
    target_link_libraries(openrts_editor_signalling_test PRIVATE openrts_editor openrts_mcp openrts_project openrts_assets openrts_signalling_route openrts_ui openrts_core)
    add_test(NAME openrts.editor_signalling COMMAND openrts_editor_signalling_test)
    # Its gizmo by the mouse (editor/src/objects.cpp, draw_gizmo): arrows, rings and handles dragged over the picture.
    add_executable(openrts_editor_gizmo_test editor_gizmo_test.cpp)
    openrts_configure_target(openrts_editor_gizmo_test)
    target_link_libraries(openrts_editor_gizmo_test PRIVATE openrts_editor openrts_mcp openrts_project openrts_assets openrts_ui openrts_core)
    add_test(NAME openrts.editor_gizmo COMMAND openrts_editor_gizmo_test)

    add_executable(openrts_editor_figures_test editor_figures_test.cpp)
    openrts_configure_target(openrts_editor_figures_test)
    target_link_libraries(openrts_editor_figures_test PRIVATE openrts_editor openrts_mcp openrts_project openrts_assets openrts_ui openrts_core)
    add_test(NAME openrts.editor_figures COMMAND openrts_editor_figures_test)
    # The consist editor's model (docs/consist-editor.md, stages 1, 2): edits as
    # steps of the undo, the totals, the checks, saving.
    add_executable(openrts_consist_editor_test consist_editor_test.cpp)
    openrts_configure_target(openrts_consist_editor_test)
    target_link_libraries(openrts_consist_editor_test PRIVATE openrts_editor openrts_formats openrts_text openrts_core)
    add_test(NAME openrts.consist_editor COMMAND openrts_consist_editor_test)
    # Its window (stage 2) in an ImGui of the test's own: clicks, keys, drops.
    add_executable(openrts_consist_window_test consist_window_test.cpp)
    openrts_configure_target(openrts_consist_window_test)
    target_link_libraries(openrts_consist_window_test PRIVATE openrts_editor openrts_ui openrts_formats openrts_text openrts_core)
    target_include_directories(openrts_consist_window_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.consist_window COMMAND openrts_consist_window_test)
    # Its train as the pictures place it (docs/consist-editor.md, "The 3D
    # view"): places, turns, lengths, the side picture's window; no window.
    add_executable(openrts_consist_scene_test consist_scene_test.cpp)
    openrts_configure_target(openrts_consist_scene_test)
    target_link_libraries(openrts_consist_scene_test PRIVATE openrts_editor openrts_formats openrts_text openrts_core)
    add_test(NAME openrts.consist_scene COMMAND openrts_consist_scene_test)
    # The consist editor's catalogue of cars (docs/consist-editor.md): the
    # sections from the cars' files, the search, the cache file, with no window.
    add_executable(openrts_consist_catalog_test consist_catalog_test.cpp)
    openrts_configure_target(openrts_consist_catalog_test)
    target_link_libraries(openrts_consist_catalog_test PRIVATE openrts_editor openrts_formats openrts_text openrts_core)
    add_test(NAME openrts.consist_catalog COMMAND openrts_consist_catalog_test)
    # Its train's picture and catalogue in its window, in an ImGui of the
    # test's own with no graphics: clicks, drags, the wheel, a card taken.
    add_executable(openrts_consist_views_test consist_views_test.cpp)
    openrts_configure_target(openrts_consist_views_test)
    target_link_libraries(openrts_consist_views_test PRIVATE openrts_editor openrts_ui openrts_formats openrts_text openrts_core)
    target_include_directories(openrts_consist_views_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.consist_views COMMAND openrts_consist_views_test)
    # The data of a car (docs/consist-editor.md, stage 3): fields set, taken back
    # and kept in a project; with the test installation, on every car of it (in
    # four parts side by side), the project in the build tree.
    add_executable(openrts_car_data_editor_test car_data_editor_test.cpp)
    openrts_configure_target(openrts_car_data_editor_test)
    target_link_libraries(openrts_car_data_editor_test PRIVATE openrts_editor openrts_simulation openrts_formats openrts_text openrts_core)
    add_test(NAME openrts.car_data_editor COMMAND openrts_car_data_editor_test)
    if(OPENRTS_TEST_ROOT)
        foreach(part RANGE 3)
            add_test(NAME openrts.content.car_data_editor_${part}
                COMMAND openrts_car_data_editor_test "${OPENRTS_TEST_ROOT}" "${CMAKE_BINARY_DIR}/car_data_scratch" ${part} 4)
        endforeach()
    endif()
    # What does not hold together in a car's data, and the curves it gives
    # (docs/car-editor.md); with the test installation, over every car of it.
    add_executable(openrts_car_checks_test car_checks_test.cpp)
    openrts_configure_target(openrts_car_checks_test)
    target_link_libraries(openrts_car_checks_test PRIVATE openrts_editor openrts_simulation openrts_formats openrts_text openrts_core)
    add_test(NAME openrts.car_checks COMMAND openrts_car_checks_test)
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.car_checks COMMAND openrts_car_checks_test "${OPENRTS_TEST_ROOT}")
    endif()
    # A car as a tree of its parts, outside and cab; with the test
    # installation, every twelfth engine's ("all" after its folder: every one's).
    add_executable(openrts_car_tree_test car_tree_test.cpp)
    openrts_configure_target(openrts_car_tree_test)
    target_link_libraries(openrts_car_tree_test PRIVATE openrts_editor openrts_simulation openrts_assets openrts_formats openrts_text openrts_core)
    add_test(NAME openrts.car_tree COMMAND openrts_car_tree_test)
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.car_tree COMMAND openrts_car_tree_test "${OPENRTS_TEST_ROOT}")
        set_tests_properties(openrts.content.car_tree PROPERTIES TIMEOUT 300)
    endif()
    # The Inspector's body for cars in an ImGui of the test's own.
    add_executable(openrts_car_panel_test car_panel_test.cpp)
    openrts_configure_target(openrts_car_panel_test)
    target_link_libraries(openrts_car_panel_test PRIVATE openrts_editor openrts_ui openrts_formats openrts_text openrts_core)
    target_include_directories(openrts_car_panel_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.car_panel COMMAND openrts_car_panel_test)
    # The car editor's mode in one too: its tree, the picture's clicks and eye.
    add_executable(openrts_car_view_test car_view_test.cpp)
    openrts_configure_target(openrts_car_view_test)
    target_link_libraries(openrts_car_view_test PRIVATE openrts_editor openrts_ui openrts_mcp openrts_formats openrts_text openrts_core)
    target_include_directories(openrts_car_view_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.car_view COMMAND openrts_car_view_test)
    # Its live world (docs/editor.md 3.1): steps, undo, paste, lights.
    add_executable(openrts_editor_world_test editor_world_test.cpp)
    openrts_configure_target(openrts_editor_world_test)
    target_link_libraries(openrts_editor_world_test PRIVATE openrts_editor openrts_project openrts_assets openrts_scene openrts_core)
    target_include_directories(openrts_editor_world_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_world COMMAND openrts_editor_world_test)
    # Prefabs in it (docs/scene.md, "Prefabs"): copies, their changes, the prefab open, its windows.
    add_executable(openrts_editor_prefab_test editor_prefab_test.cpp)
    openrts_configure_target(openrts_editor_prefab_test)
    target_link_libraries(openrts_editor_prefab_test PRIVATE openrts_editor openrts_mcp openrts_project openrts_assets openrts_scene openrts_core)
    target_include_directories(openrts_editor_prefab_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_prefab COMMAND openrts_editor_prefab_test)
    # Prefabs in "Where it is used" and "Rename or move" (docs/editor.md, stage 6).
    add_executable(openrts_prefab_links_test prefab_links_test.cpp)
    openrts_configure_target(openrts_prefab_links_test)
    target_link_libraries(openrts_prefab_links_test PRIVATE openrts_editor openrts_project openrts_assets openrts_scene openrts_text openrts_core)
    target_include_directories(openrts_prefab_links_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.prefab_links COMMAND openrts_prefab_links_test)
    # Its shared materials (docs/editor.md 3.1): the files' changes, the window, the tools.
    add_executable(openrts_editor_materials_test editor_materials_test.cpp)
    openrts_configure_target(openrts_editor_materials_test)
    target_link_libraries(openrts_editor_materials_test PRIVATE openrts_editor openrts_project openrts_assets openrts_formats openrts_scene openrts_ui openrts_core)
    target_include_directories(openrts_editor_materials_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_materials COMMAND openrts_editor_materials_test)
    # Its graph window (docs/graph-editor.md): the canvas by a mouse, the files, a kind with pins, the animation's part, the tools.
    add_executable(openrts_editor_graph_test editor_graph_test.cpp)
    openrts_configure_target(openrts_editor_graph_test)
    target_link_libraries(openrts_editor_graph_test PRIVATE openrts_editor openrts_graph openrts_anim openrts_project openrts_assets openrts_formats openrts_scene openrts_ui openrts_mcp openrts_core)
    target_include_directories(openrts_editor_graph_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    target_compile_definitions(openrts_editor_graph_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME openrts.editor_graph COMMAND openrts_editor_graph_test)
    # Its terrain tools (docs/editor.md 3.3): brushes, undo, heightmaps.
    add_executable(openrts_editor_terrain_test editor_terrain_test.cpp)
    openrts_configure_target(openrts_editor_terrain_test)
    target_link_libraries(openrts_editor_terrain_test PRIVATE openrts_editor openrts_project openrts_assets openrts_formats openrts_scene openrts_core)
    target_include_directories(openrts_editor_terrain_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_terrain COMMAND openrts_editor_terrain_test)
    # Its track laying (docs/editor.md stage 4, part 2): pieces, the magnet, drawing, joints.
    add_executable(openrts_editor_track_test editor_track_test.cpp)
    openrts_configure_target(openrts_editor_track_test)
    target_link_libraries(openrts_editor_track_test PRIVATE openrts_editor openrts_track openrts_project openrts_assets openrts_formats openrts_scene openrts_core)
    target_include_directories(openrts_editor_track_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_track COMMAND openrts_editor_track_test)
    # Its moves of files (docs/editor.md, "Moving assets"): shown first, over
    # scenes not saved, one step of the undo.
    add_executable(openrts_editor_asset_move_test editor_asset_move_test.cpp)
    openrts_configure_target(openrts_editor_asset_move_test)
    target_link_libraries(openrts_editor_asset_move_test PRIVATE openrts_editor openrts_project openrts_assets openrts_scene openrts_text openrts_core)
    target_include_directories(openrts_editor_asset_move_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_asset_move COMMAND openrts_editor_asset_move_test)
    # The Assets window's tiles, ImGui without a window.
    add_executable(openrts_editor_asset_tiles_test editor_asset_tiles_test.cpp)
    openrts_configure_target(openrts_editor_asset_tiles_test)
    target_link_libraries(openrts_editor_asset_tiles_test PRIVATE openrts_editor)
    target_include_directories(openrts_editor_asset_tiles_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_asset_tiles COMMAND openrts_editor_asset_tiles_test)
    # Models brought in from elsewhere (docs/editor.md 2.3): what goes with them, their window.
    add_executable(openrts_editor_import_test editor_import_test.cpp)
    openrts_configure_target(openrts_editor_import_test)
    target_link_libraries(openrts_editor_import_test PRIVATE openrts_editor openrts_project openrts_assets openrts_formats openrts_mcp openrts_ui openrts_core)
    target_include_directories(openrts_editor_import_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_import COMMAND openrts_editor_import_test)
    # Its train paths (docs/editor.md stage 5): drawn, changed, checked, built, read back.
    add_executable(openrts_editor_train_path_test editor_train_path_test.cpp)
    openrts_configure_target(openrts_editor_train_path_test)
    target_link_libraries(openrts_editor_train_path_test PRIVATE openrts_editor openrts_track openrts_project openrts_simulation openrts_assets openrts_formats openrts_scene openrts_core)
    target_include_directories(openrts_editor_train_path_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_train_path COMMAND openrts_editor_train_path_test)
    # The ground brought to the track (docs/editor.md 3.3) and a drawn track's profile along the ground.
    add_executable(openrts_editor_track_ground_test editor_track_ground_test.cpp)
    openrts_configure_target(openrts_editor_track_ground_test)
    target_link_libraries(openrts_editor_track_ground_test PRIVATE openrts_editor openrts_track openrts_project openrts_simulation openrts_assets openrts_formats openrts_scene openrts_core)
    target_include_directories(openrts_editor_track_ground_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_track_ground COMMAND openrts_editor_track_ground_test)

    # Its signals (docs/editor.md, 2026-12-28): their letters, flags, types, the window, the build.
    add_executable(openrts_editor_signal_test editor_signal_test.cpp)
    openrts_configure_target(openrts_editor_signal_test)
    target_link_libraries(openrts_editor_signal_test PRIVATE openrts_editor openrts_ui openrts_track openrts_project openrts_simulation openrts_assets openrts_formats openrts_scene openrts_core)
    target_include_directories(openrts_editor_signal_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_signal COMMAND openrts_editor_signal_test)

    # Its contact lines (docs/editor.md, "Contact line"): laid, changed, checked, built, their current.
    add_executable(openrts_editor_catenary_test editor_catenary_test.cpp)
    openrts_configure_target(openrts_editor_catenary_test)
    target_link_libraries(openrts_editor_catenary_test PRIVATE openrts_editor openrts_ui openrts_track openrts_project openrts_simulation openrts_assets openrts_formats openrts_scene openrts_core)
    target_include_directories(openrts_editor_catenary_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_catenary COMMAND openrts_editor_catenary_test)
    # Its map overlays (docs/editor.md 3.4): images, map tiles, their cache.
    add_executable(openrts_editor_overlay_test editor_overlay_test.cpp)
    openrts_configure_target(openrts_editor_overlay_test)
    target_link_libraries(openrts_editor_overlay_test PRIVATE openrts_editor openrts_project openrts_formats openrts_platform openrts_ui openrts_imgui openrts_core)
    target_include_directories(openrts_editor_overlay_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_overlay COMMAND openrts_editor_overlay_test)
    # Its layers of marks and lines (docs/editor.md 3.4): .gpx and .kml on the route's ground.
    add_executable(openrts_editor_marks_test editor_marks_test.cpp)
    openrts_configure_target(openrts_editor_marks_test)
    target_link_libraries(openrts_editor_marks_test PRIVATE openrts_editor openrts_project openrts_formats openrts_platform openrts_ui openrts_imgui openrts_core)
    target_include_directories(openrts_editor_marks_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_marks COMMAND openrts_editor_marks_test)
    # Relief from geodata (docs/editor.md stage 7): HGT, GeoTIFF, UTM, the cache, the tiles.
    add_executable(openrts_editor_dem_test editor_dem_test.cpp)
    openrts_configure_target(openrts_editor_dem_test)
    target_link_libraries(openrts_editor_dem_test PRIVATE openrts_editor openrts_project openrts_assets openrts_formats openrts_scene openrts_platform openrts_core ZLIB::ZLIB)
    target_include_directories(openrts_editor_dem_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_dem COMMAND openrts_editor_dem_test)
    # Its Fill tool (docs/editor.md stage 8): the scatter brush, its files, the undo, the build.
    add_executable(openrts_editor_fill_test editor_fill_test.cpp)
    openrts_configure_target(openrts_editor_fill_test)
    target_link_libraries(openrts_editor_fill_test PRIVATE openrts_editor openrts_track openrts_project openrts_assets openrts_formats openrts_scene openrts_core)
    target_include_directories(openrts_editor_fill_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_fill COMMAND openrts_editor_fill_test)
    # Its roads (docs/editor.md, "Roads"): drawn, laid with their ground, undone, built.
    add_executable(openrts_editor_road_test editor_road_test.cpp)
    openrts_configure_target(openrts_editor_road_test)
    target_link_libraries(openrts_editor_road_test PRIVATE openrts_editor openrts_track openrts_project openrts_simulation openrts_assets openrts_formats openrts_scene openrts_core)
    target_include_directories(openrts_editor_road_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_road COMMAND openrts_editor_road_test)
    # Its platforms (docs/editor.md, "Platforms"): placed along the track, their ground, following it, undone, built.
    add_executable(openrts_editor_platform_test editor_platform_test.cpp)
    openrts_configure_target(openrts_editor_platform_test)
    target_link_libraries(openrts_editor_platform_test PRIVATE openrts_editor openrts_track openrts_project openrts_simulation openrts_assets openrts_formats openrts_scene openrts_core)
    target_include_directories(openrts_editor_platform_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_platform COMMAND openrts_editor_platform_test)
    # Its fences (docs/editor.md, "Fences"): drawn, on the ground, their gates, along the track, undone, built.
    add_executable(openrts_editor_fence_test editor_fence_test.cpp)
    openrts_configure_target(openrts_editor_fence_test)
    target_link_libraries(openrts_editor_fence_test PRIVATE openrts_editor openrts_track openrts_project openrts_simulation openrts_assets openrts_formats openrts_scene openrts_core)
    target_include_directories(openrts_editor_fence_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_fence COMMAND openrts_editor_fence_test)
    # The Track tool's aids (docs/editor.md, "Track tools"): the ruler, a track beside, a curve between straights.
    add_executable(openrts_editor_track_aids_test editor_track_aids_test.cpp)
    openrts_configure_target(openrts_editor_track_aids_test)
    target_link_libraries(openrts_editor_track_aids_test PRIVATE openrts_editor openrts_track openrts_project openrts_assets openrts_formats openrts_scene openrts_core)
    target_include_directories(openrts_editor_track_aids_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_track_aids COMMAND openrts_editor_track_aids_test)
    add_executable(openrts_editor_track_parts_test editor_track_parts_test.cpp)
    openrts_configure_target(openrts_editor_track_parts_test)
    target_link_libraries(openrts_editor_track_parts_test PRIVATE openrts_editor openrts_track openrts_project openrts_assets openrts_formats openrts_scene openrts_core)
    target_include_directories(openrts_editor_track_parts_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_track_parts COMMAND openrts_editor_track_parts_test)
    # The ground's covers (docs/editor.md 3.3): a new project's grid, a
    # picture that becomes a cover, a tile filled.
    add_executable(openrts_editor_ground_covers_test editor_ground_covers_test.cpp)
    openrts_configure_target(openrts_editor_ground_covers_test)
    target_link_libraries(openrts_editor_ground_covers_test PRIVATE openrts_editor openrts_project openrts_assets openrts_formats openrts_scene openrts_core)
    target_include_directories(openrts_editor_ground_covers_test PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
    add_test(NAME openrts.editor_ground_covers COMMAND openrts_editor_ground_covers_test)
endif()

add_executable(openrts_moving_cars_test moving_cars_test.cpp)
openrts_configure_target(openrts_moving_cars_test)
target_link_libraries(openrts_moving_cars_test PRIVATE openrts_renderer)
add_test(NAME openrts.moving_cars COMMAND openrts_moving_cars_test)

# A picture of models from their side (the consist editor's cards of cars,
# docs/consist-editor.md): made with no card.
add_executable(openrts_side_picture_test side_picture_test.cpp)
openrts_configure_target(openrts_side_picture_test)
target_link_libraries(openrts_side_picture_test PRIVATE openrts_assets openrts_formats openrts_core)
add_test(NAME openrts.side_picture COMMAND openrts_side_picture_test)

# The consist editor's cards' pictures (viewer/src/consist_pictures.hpp):
# their folder held under its size; with the test installation, pictures of
# a sample of its cars made, kept as files and read back.
if(TARGET openrts_viewer_core AND TARGET openrts_editor)
    add_executable(openrts_consist_pictures_test consist_pictures_test.cpp)
    openrts_configure_target(openrts_consist_pictures_test)
    openrts_copy_wgpu_runtime(openrts_consist_pictures_test)
    target_link_libraries(openrts_consist_pictures_test PRIVATE openrts_viewer_core)
    add_test(NAME openrts.consist_pictures COMMAND openrts_consist_pictures_test)
    if(OPENRTS_TEST_ROOT)
        add_test(NAME openrts.content.consist_pictures
                 COMMAND openrts_consist_pictures_test "${OPENRTS_TEST_ROOT}" "${CMAKE_BINARY_DIR}/consist_pictures_scratch")
    endif()
endif()

# openRTS's own model (docs/editor.md, 2.2): the .orc container, the MSTS
# shape importer, the import cache.
add_executable(openrts_asset_model_test asset_model_test.cpp)
openrts_configure_target(openrts_asset_model_test)
target_link_libraries(openrts_asset_model_test PRIVATE openrts_assets openrts_formats openrts_core)
add_test(NAME openrts.asset_model COMMAND openrts_asset_model_test)
if(OPENRTS_TEST_ROOT)
    # In four parts side by side: every shape and texture of the installation once.
    foreach(part RANGE 3)
        add_test(NAME openrts.content.asset_model_${part} COMMAND openrts_asset_model_test "${OPENRTS_TEST_ROOT}" ${part} 4)
    endforeach()
endif()

# openRTS's own terrain tile and the height sampler (docs/editor.md 3.2).
add_executable(openrts_terrain_tile_test terrain_tile_test.cpp)
openrts_configure_target(openrts_terrain_tile_test)
target_link_libraries(openrts_terrain_tile_test PRIVATE openrts_renderer openrts_assets openrts_formats openrts_core)
add_test(NAME openrts.terrain_tile COMMAND openrts_terrain_tile_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.terrain_tile COMMAND openrts_terrain_tile_test "${OPENRTS_TEST_ROOT}")
endif()

# The track's model (docs/editor.md stage 4): clothoids, alignments,
# pieces, the components' files; the installed routes' track as the scene.
add_executable(openrts_track_parts_test track_parts_test.cpp)
openrts_configure_target(openrts_track_parts_test)
target_link_libraries(openrts_track_parts_test PRIVATE openrts_track openrts_scene openrts_core)
add_test(NAME openrts.track_parts COMMAND openrts_track_parts_test)

add_executable(openrts_track_model_test track_model_test.cpp)
openrts_configure_target(openrts_track_model_test)
target_link_libraries(openrts_track_model_test PRIVATE openrts_track openrts_text)
add_test(NAME openrts.track_model COMMAND openrts_track_model_test)
# The overhead contact line (docs/editor.md): the masts' places, the wires,
# their models, no window.
add_executable(openrts_catenary_test catenary_test.cpp)
openrts_configure_target(openrts_catenary_test)
openrts_copy_wgpu_runtime(openrts_catenary_test)
target_link_libraries(openrts_catenary_test PRIVATE openrts_renderer openrts_track openrts_assets openrts_scene)
add_test(NAME openrts.catenary COMMAND openrts_catenary_test)

# Roads (track/road.hpp): the line, its heights, crossings and mouths, the
# mesh and the model the renderer makes of it.
add_executable(openrts_road_test road_test.cpp)
openrts_configure_target(openrts_road_test)
openrts_copy_wgpu_runtime(openrts_road_test)
target_link_libraries(openrts_road_test PRIVATE openrts_renderer openrts_track openrts_assets openrts_scene)
add_test(NAME openrts.road COMMAND openrts_road_test)

# Platforms (track/platform_body.hpp): the edge by the clearance, islands,
# the mesh, the models on it, the issues.
add_executable(openrts_platform_test platform_test.cpp)
openrts_configure_target(openrts_platform_test)
openrts_copy_wgpu_runtime(openrts_platform_test)
target_link_libraries(openrts_platform_test PRIVATE openrts_renderer openrts_track openrts_assets openrts_scene)
add_test(NAME openrts.platform COMMAND openrts_platform_test)
# Fences (track/fence.hpp): the posts, the corners, the gates, the mesh,
# the issues.
add_executable(openrts_fence_test fence_test.cpp)
openrts_configure_target(openrts_fence_test)
openrts_copy_wgpu_runtime(openrts_fence_test)
target_link_libraries(openrts_fence_test PRIVATE openrts_renderer openrts_track openrts_assets openrts_scene)
add_test(NAME openrts.fence COMMAND openrts_fence_test)
add_executable(openrts_track_build_test track_build_test.cpp)
openrts_configure_target(openrts_track_build_test)
target_link_libraries(openrts_track_build_test PRIVATE openrts_track openrts_simulation openrts_formats)
add_test(NAME openrts.track_build COMMAND openrts_track_build_test)
add_executable(openrts_track_scene_test track_scene_test.cpp)
openrts_configure_target(openrts_track_scene_test)
target_link_libraries(openrts_track_scene_test PRIVATE openrts_project openrts_track openrts_assets openrts_simulation openrts_formats openrts_core)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.track_scene COMMAND openrts_track_scene_test "${OPENRTS_TEST_ROOT}")
endif()

# The glTF importer (docs/editor.md 3.1): a small glTF made by the test.
add_executable(openrts_gltf_import_test gltf_import_test.cpp)
openrts_configure_target(openrts_gltf_import_test)
target_link_libraries(openrts_gltf_import_test PRIVATE openrts_assets openrts_formats openrts_core)
add_test(NAME openrts.gltf_import COMMAND openrts_gltf_import_test)

# Skeletal animation (docs/animation.md): the graphs, the clips, those who
# play them, a glTF with bones made by the test. `--bench` measures.
add_executable(openrts_anim_test anim_test.cpp)
openrts_configure_target(openrts_anim_test)
target_link_libraries(openrts_anim_test PRIVATE openrts_anim openrts_assets openrts_text)
target_compile_definitions(openrts_anim_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME openrts.anim COMMAND openrts_anim_test)

# The graph editor without its window (docs/graph-editor.md): the canvas, the
# commands and their undo, a kind of graph with pins. `--bench` measures.
add_executable(openrts_graph_canvas_test graph_canvas_test.cpp)
openrts_configure_target(openrts_graph_canvas_test)
target_link_libraries(openrts_graph_canvas_test PRIVATE openrts_graph openrts_anim openrts_text)
target_compile_definitions(openrts_graph_canvas_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME openrts.graph_canvas COMMAND openrts_graph_canvas_test)

# BMP and TGA: every kind read, wrong headers refused, spoilt and cut files.
add_executable(openrts_bmp_tga_test bmp_tga_test.cpp)
openrts_configure_target(openrts_bmp_tga_test)
target_link_libraries(openrts_bmp_tga_test PRIVATE openrts_formats)
add_test(NAME openrts.bmp_tga COMMAND openrts_bmp_tga_test)

# The model importers (docs/editor.md 3.1): small models made by the test,
# the files of each format spoilt and cut too.
add_executable(openrts_model_import_test model_import_test.cpp)
openrts_configure_target(openrts_model_import_test)
target_link_libraries(openrts_model_import_test PRIVATE openrts_assets openrts_formats openrts_core)
add_test(NAME openrts.model_import COMMAND openrts_model_import_test)

# The map editor's pictures of a material: the lit ball, a model's part.
add_executable(openrts_material_preview_test material_preview_test.cpp)
openrts_configure_target(openrts_material_preview_test)
target_link_libraries(openrts_material_preview_test PRIVATE openrts_assets openrts_formats openrts_core)
add_test(NAME openrts.material_preview COMMAND openrts_material_preview_test)

# Projects and building them into routes (docs/editor.md, 2.3).
add_executable(openrts_project_build_test project_build_test.cpp)
openrts_configure_target(openrts_project_build_test)
target_link_libraries(openrts_project_build_test PRIVATE openrts_project)
add_test(NAME openrts.project_build COMMAND openrts_project_build_test)
# The signals' names and flags in the .rtsdb (docs/editor.md, 2026-12-28).
add_executable(openrts_signal_units_test signal_units_test.cpp)
openrts_configure_target(openrts_signal_units_test)
target_link_libraries(openrts_signal_units_test PRIVATE openrts_project openrts_track openrts_simulation openrts_scene)
add_test(NAME openrts.signal_units COMMAND openrts_signal_units_test)
# A project's consists and cars' data in its built route, for the game and the server.
add_executable(openrts_project_trains_test project_trains_test.cpp)
openrts_configure_target(openrts_project_trains_test)
target_link_libraries(openrts_project_trains_test PRIVATE openrts_project openrts_server openrts_track openrts_scene)
add_test(NAME openrts.project_trains COMMAND openrts_project_trains_test)
# Which files use which (docs/editor.md, "Asset references").
add_executable(openrts_project_references_test project_references_test.cpp)
openrts_configure_target(openrts_project_references_test)
target_link_libraries(openrts_project_references_test PRIVATE openrts_project openrts_track openrts_scene)
add_test(NAME openrts.project_references COMMAND openrts_project_references_test)

# Moving files with the references to them (docs/editor.md, "Moving assets").
add_executable(openrts_project_move_test project_move_test.cpp)
openrts_configure_target(openrts_project_move_test)
target_link_libraries(openrts_project_move_test PRIVATE openrts_project openrts_track openrts_scene openrts_text)
add_test(NAME openrts.project_move COMMAND openrts_project_move_test)
# The copies of what is not saved (docs/editor.md, "Autosave").
add_executable(openrts_project_autosave_test project_autosave_test.cpp)
openrts_configure_target(openrts_project_autosave_test)
target_link_libraries(openrts_project_autosave_test PRIVATE openrts_project openrts_core)
add_test(NAME openrts.project_autosave COMMAND openrts_project_autosave_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.project_build COMMAND openrts_project_build_test "${OPENRTS_TEST_ROOT}")
endif()

# Prefabs: a scene used as an object of another, and built into the route
# (docs/scene.md, "Prefabs").
add_executable(openrts_prefab_test prefab_test.cpp)
openrts_configure_target(openrts_prefab_test)
target_link_libraries(openrts_prefab_test PRIVATE openrts_project)
add_test(NAME openrts.prefab COMMAND openrts_prefab_test)

# Blocks: the map editor's own figures and brushes (docs/scene.md, "Blocks").
add_executable(openrts_block_test block_test.cpp)
openrts_configure_target(openrts_block_test)
target_link_libraries(openrts_block_test PRIVATE openrts_scene openrts_core)
add_test(NAME openrts.scene_block COMMAND openrts_block_test)

# The blocks of the built route: models of those near one another.
add_executable(openrts_block_models_test block_models_test.cpp)
openrts_configure_target(openrts_block_models_test)
target_link_libraries(openrts_block_models_test PRIVATE openrts_project openrts_assets openrts_scene openrts_core)
add_test(NAME openrts.project_block_models COMMAND openrts_block_models_test)

# A world tile as a scene and back (docs/editor.md, 2.5).
add_executable(openrts_world_scene_test world_scene_test.cpp)
openrts_configure_target(openrts_world_scene_test)
target_link_libraries(openrts_world_scene_test PRIVATE openrts_assets)
add_test(NAME openrts.world_scene COMMAND openrts_world_scene_test)
if(OPENRTS_TEST_ROOT)
    add_test(NAME openrts.content.world_scene COMMAND openrts_world_scene_test "${OPENRTS_TEST_ROOT}")
endif()

# The track retarders' sound (viewer/src/retarder_sounds.cpp): triggers,
# the cars braked, openRTS's own script.
add_executable(openrts_retarder_sounds_test retarder_sounds_test.cpp)
openrts_configure_target(openrts_retarder_sounds_test)
openrts_copy_wgpu_runtime(openrts_retarder_sounds_test)
target_link_libraries(openrts_retarder_sounds_test PRIVATE openrts_viewer_core)
add_test(NAME openrts.retarder_sounds COMMAND openrts_retarder_sounds_test)

# A file's time on the system clock without clock_cast (MSVC's needs icu.dll,
# missing on some Windows: a network game's join ended there, 2026-12-15).
add_executable(openrts_file_time_test file_time_test.cpp)
openrts_configure_target(openrts_file_time_test)
target_include_directories(openrts_file_time_test PRIVATE ${PROJECT_SOURCE_DIR}/include)
add_test(NAME openrts.file_time COMMAND openrts_file_time_test)

# People in the world: the platforms' crowd (viewer/src/people_places.cpp),
# the pack of figures (packs/people), another player's figure between its words.
add_executable(openrts_people_test people_test.cpp ../viewer/src/people_places.cpp)
openrts_configure_target(openrts_people_test)
target_link_libraries(openrts_people_test PRIVATE openrts_anim openrts_renderer openrts_net openrts_core glm::glm)
add_test(NAME openrts.people COMMAND openrts_people_test "${PROJECT_SOURCE_DIR}/packs/people")

# The same crowd on an installed route's own platforms.
if(OPENRTS_TEST_ROOT AND TARGET openrts_viewer)
    add_executable(openrts_platform_people_test platform_people_test.cpp
        ../viewer/src/platform_people.cpp ../viewer/src/people_places.cpp ../viewer/src/animated_figures.cpp ../viewer/src/person_models.cpp
        ../viewer/src/cab_view.cpp ../viewer/src/cab_screens.cpp ../viewer/src/screen_glyphs.cpp ../viewer/src/screen_glow.cpp ../viewer/src/walk_rules.cpp)
    openrts_configure_target(openrts_platform_people_test)
    target_link_libraries(openrts_platform_people_test PRIVATE openrts_anim openrts_assets openrts_audio openrts_formats openrts_renderer openrts_simulation openrts_trainplugin openrts_text)
    add_test(NAME openrts.content.platform_people COMMAND openrts_platform_people_test "${OPENRTS_TEST_ROOT}")
endif()

# Script mods, stage 1 (docs/mods-api.md, "the base"): manifests, where mods
# are found, the host of each side and its sandbox, the SDK's examples
# (it reads them from the sources). `openrts_mods_test --bench` measures.
add_executable(openrts_mods_test mods_test.cpp)
openrts_configure_target(openrts_mods_test)
target_link_libraries(openrts_mods_test PRIVATE openrts_mods openrts_scene openrts_script openrts_text openrts_trainplugin)
target_compile_definitions(openrts_mods_test PRIVATE OPENRTS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME openrts.mods COMMAND openrts_mods_test)
# Its misbehaving mods are timed (a 50 ms limit, a tick's 10 ms): alone, not
# beside seven other tests on the CPU.
set_tests_properties(openrts.mods PROPERTIES RUN_SERIAL TRUE)

# Every source file begins with its header (tests/source_headers.cmake).
add_test(NAME openrts.source_headers COMMAND "${CMAKE_COMMAND}" "-DROOT=${PROJECT_SOURCE_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/source_headers.cmake")
