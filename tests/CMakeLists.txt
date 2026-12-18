# Whole-plugin tests: pitch tracking and correction, harmonies, every correction module, effects, limiter, latency in
# every routing, processor stress, state, presets and editor snapshots.
#   StVoxPluginTests [--snapshot <dir>] [--render <in.wav> <out.wav> [param=value ...]] [--voice <out.wav>]
juce_add_console_app(StVoxPluginTests PRODUCT_NAME "StVoxPluginTests")
target_sources(StVoxPluginTests PRIVATE PluginTests.cpp Snapshots.cpp)
target_compile_features(StVoxPluginTests PRIVATE cxx_std_20)
target_link_libraries(StVoxPluginTests PRIVATE STVOX)
target_include_directories(StVoxPluginTests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../Source")
target_include_directories(StVoxPluginTests PRIVATE $<TARGET_PROPERTY:STVOX,INCLUDE_DIRECTORIES>)
target_compile_definitions(StVoxPluginTests PRIVATE $<TARGET_PROPERTY:STVOX,COMPILE_DEFINITIONS> $<TARGET_PROPERTY:STVOX,INTERFACE_COMPILE_DEFINITIONS>)
