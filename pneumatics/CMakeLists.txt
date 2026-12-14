# openRTS's pneumatics (docs/pneumatics.md): the component solver, the C++
# standard library only (no renderer, network, interface or trains).
add_library(openrts_pneumatics STATIC
    src/driver_valve_395.cpp
    src/flow.cpp
    src/network.cpp)
openrts_configure_target(openrts_pneumatics)
