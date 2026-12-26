# Whole-plugin tests: pitch tracking and correction, harmonies, every correction module, effects, limiter, latency in
# every routing, processor stress, state, presets, sessions of the released version and editor snapshots.
#   StVoxPluginTests [--state-compat [parts]] [--snapshot <dir>] [--render <in.wav> <out.wav> [param=value ...]] [--voice <out.wav>] [--paint-profile]
juce_add_console_app(StVoxPluginTests PRODUCT_NAME "StVoxPluginTests")
target_sources(StVoxPluginTests PRIVATE PluginTests.cpp DisplayTests.cpp PitchBench.cpp Snapshots.cpp StateCompat.cpp)
target_compile_features(StVoxPluginTests PRIVATE cxx_std_20)
target_link_libraries(StVoxPluginTests PRIVATE STVOX)
target_include_directories(StVoxPluginTests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../Source")
target_include_directories(StVoxPluginTests PRIVATE $<TARGET_PROPERTY:STVOX,INCLUDE_DIRECTORIES>)
target_compile_definitions(StVoxPluginTests PRIVATE $<TARGET_PROPERTY:STVOX,COMPILE_DEFINITIONS> $<TARGET_PROPERTY:STVOX,INTERFACE_COMPILE_DEFINITIONS>)

# sessions and references of the released version (see fixtures/README.md), embedded so the tool runs anywhere
file(GLOB STVOX_STATE_FIXTURES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/fixtures/*.gz")
juce_add_binary_data(StVoxStateFixtures HEADER_NAME "StateFixtures.h" NAMESPACE "StateFixtures" SOURCES ${STVOX_STATE_FIXTURES})
target_link_libraries(StVoxPluginTests PRIVATE StVoxStateFixtures)

if(APPLE)
    target_link_libraries(StVoxPluginTests PRIVATE "-framework AudioToolbox")
endif()

# The tests keep processors on the stack, two at a time in places (about 460 kB each): the 8 MB a Mac gives its main
# thread, not the 1 MB Windows gives by default.
if(MSVC)
    target_link_options(StVoxPluginTests PRIVATE /STACK:8388608)
endif()
