# The code every platform shares: the engine synth, the car sheets, the gearbox, the voices and their mix. No game, no
# Windows, no Android code here.
add_library(core STATIC
  synth/engine_synth.cpp synth/turbo.cpp synth/cylinders.cpp synth/pipes.cpp synth/rotary.cpp synth/chambers.cpp synth/car_spec.cpp
  synth/json.cpp catalog.cpp gearbox.cpp render.cpp audio.cpp)
target_include_directories(core PUBLIC . synth)
set_target_properties(core PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
