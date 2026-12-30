cmake_minimum_required(VERSION 3.22)
project(WaveDrum VERSION 0.1.0)
set(CMAKE_CXX_STANDARD 17)
if(EXISTS "${CMAKE_SOURCE_DIR}/JUCE/CMakeLists.txt")
  add_subdirectory(JUCE)
else()
  include(FetchContent)
  FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(juce)
endif()
juce_add_plugin(WaveDrum
  PRODUCT_NAME "Wave Drum"
  COMPANY_NAME "Prisma Audio"
  BUNDLE_ID com.prismaaudio.wavedrum
  PLUGIN_MANUFACTURER_CODE PrsA
  PLUGIN_CODE WvDr
  FORMATS VST3 Standalone
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  NEEDS_WEB_BROWSER TRUE
  VST3_CATEGORIES Instrument Drum
  COPY_PLUGIN_AFTER_BUILD FALSE)
file(GLOB UI_ICONS CONFIGURE_DEPENDS UI/icons/*.svg)
juce_add_binary_data(WaveDrumUI SOURCES UI/index.html UI/bridge.js UI/icons.js ${UI_ICONS})
target_sources(WaveDrum PRIVATE Source/Plugin.cpp)
if(APPLE)
  target_sources(WaveDrum PRIVATE Source/WebViewMac.mm)
  target_link_libraries(WaveDrum PRIVATE "-framework WebKit")
endif()
target_compile_definitions(WaveDrum PUBLIC JUCE_WEB_BROWSER=1 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(WaveDrum PRIVATE WaveDrumUI juce::juce_audio_utils juce::juce_gui_extra
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)

# the S88 screens travel inside the VST3 (drawn by tools/s88/make.js)
add_custom_command(TARGET WaveDrum_VST3 POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/S88"
  "$<TARGET_FILE_DIR:WaveDrum_VST3>/../Resources/S88" VERBATIM)

option(WAVEDRUM_TESTS "Build the test that runs without a window" OFF)
if(WAVEDRUM_TESTS)
  add_executable(WaveDrumTest tests/test.cpp)
  target_include_directories(WaveDrumTest PRIVATE $<TARGET_PROPERTY:WaveDrum,INCLUDE_DIRECTORIES>)
  target_compile_definitions(WaveDrumTest PRIVATE $<TARGET_PROPERTY:WaveDrum,COMPILE_DEFINITIONS>)
  target_link_libraries(WaveDrumTest PRIVATE WaveDrum)
endif()
