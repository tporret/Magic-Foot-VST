cmake_minimum_required(VERSION 3.24)

project(MagicFoot VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)
include(CTest)

FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.15
    GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(JUCE)

FetchContent_Declare(namcore
    GIT_REPOSITORY https://github.com/sdatkinson/NeuralAmpModelerCore.git
    GIT_TAG d3189ed482ded880c128bf312941266c4fa5ceec
    GIT_SUBMODULES Dependencies/eigen
    SOURCE_SUBDIR magicfoot-library-only
)
FetchContent_MakeAvailable(namcore)
file(GLOB nam_sources CONFIGURE_DEPENDS
    "${namcore_SOURCE_DIR}/NAM/*.cpp"
    "${namcore_SOURCE_DIR}/NAM/wavenet/*.cpp")
add_library(MagicFootNam STATIC Source/dsp/NamCapture.cpp ${nam_sources})
target_compile_features(MagicFootNam PRIVATE cxx_std_20)
target_compile_definitions(MagicFootNam PRIVATE NAM_SAMPLE_FLOAT NOMINMAX WIN32_LEAN_AND_MEAN)
target_include_directories(MagicFootNam SYSTEM PRIVATE
    "${namcore_SOURCE_DIR}"
    "${namcore_SOURCE_DIR}/Dependencies/eigen"
    "${namcore_SOURCE_DIR}/Dependencies/nlohmann")
set_target_properties(MagicFootNam PROPERTIES POSITION_INDEPENDENT_CODE ON)
# Architecture registration is performed by otherwise unreferenced translation units.
set(nam_link "$<LINK_LIBRARY:WHOLE_ARCHIVE,MagicFootNam>")
juce_add_plugin(MagicFoot
    COMPANY_NAME "MagicFoot"
    BUNDLE_ID "com.magicfoot.audio"
    PLUGIN_MANUFACTURER_CODE MFtg
    PLUGIN_CODE Mftg
    FORMATS VST3 Standalone
    PRODUCT_NAME "MagicFoot"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
)

target_sources(MagicFoot
    PRIVATE
        Source/PluginEditor.cpp
        Source/PluginProcessor.cpp
        Source/Ub99Bank.cpp
        Source/SpxPresets.cpp
        Source/SpxEditor.cpp
        Source/AmpEditor.cpp
        Source/UserPresets.cpp
        Source/dsp/MultiTapDelay.cpp
        Source/dsp/SpxParameters.cpp
        Source/dsp/SpxEffects.cpp
        Source/dsp/AmpEngine.cpp
        Source/dsp/CompEngine.cpp)

target_compile_definitions(MagicFoot
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_ASIO=1
        JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=1
        JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(MagicFoot
    PRIVATE
        ${nam_link}
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

set(nam_licenses "${CMAKE_CURRENT_BINARY_DIR}/NAM-Licenses")
file(MAKE_DIRECTORY "${nam_licenses}")
configure_file("${namcore_SOURCE_DIR}/LICENSE" "${nam_licenses}/NeuralAmpModelerCore-LICENSE.txt" COPYONLY)
configure_file("${namcore_SOURCE_DIR}/Dependencies/eigen/LICENSE" "${nam_licenses}/Eigen-LICENSE.txt" COPYONLY)
foreach(license README MPL2 BSD MINPACK APACHE)
    configure_file("${namcore_SOURCE_DIR}/Dependencies/eigen/COPYING.${license}"
                   "${nam_licenses}/Eigen-COPYING.${license}" COPYONLY)
endforeach()
configure_file(ThirdPartyNotices.txt "${nam_licenses}/ThirdPartyNotices.txt" COPYONLY)
configure_file(nlohmann-json-LICENSE.txt "${nam_licenses}/nlohmann-json-LICENSE.txt" COPYONLY)
configure_file(LICENSE "${nam_licenses}/MagicFoot-AGPL-3.0.txt" COPYONLY)
configure_file(GPL-3.0.txt "${nam_licenses}/GPL-3.0.txt" COPYONLY)
configure_file("${juce_SOURCE_DIR}/LICENSE.md" "${nam_licenses}/JUCE-LICENSE.md" COPYONLY)
set(juce_license_files
    "modules/juce_audio_devices/native/asio/LICENSE.txt|ASIO-LICENSE.txt"
    "modules/juce_audio_processors_headless/format_types/VST3_SDK/LICENSE.txt|VST3-SDK-LICENSE.txt"
    "modules/juce_audio_formats/codecs/flac/Flac Licence.txt|FLAC-LICENSE.txt"
    "modules/juce_audio_formats/codecs/oggvorbis/Ogg Vorbis Licence.txt|Ogg-Vorbis-LICENSE.txt"
    "modules/juce_core/zip/zlib/LICENSE|zlib-LICENSE.txt"
    "modules/juce_graphics/fonts/harfbuzz/COPYING|HarfBuzz-LICENSE.txt"
    "modules/juce_graphics/unicode/sheenbidi/LICENSE|SheenBidi-LICENSE.txt"
    "modules/juce_graphics/image_formats/pnglib/LICENSE|libpng-LICENSE.txt"
    "modules/juce_graphics/image_formats/jpglib/README|IJG-README.txt")
foreach(license_pair IN LISTS juce_license_files)
    string(REPLACE "|" ";" license_pair "${license_pair}")
    list(GET license_pair 0 license_source)
    list(GET license_pair 1 license_dest)
    configure_file("${juce_SOURCE_DIR}/${license_source}" "${nam_licenses}/${license_dest}" COPYONLY)
endforeach()
get_target_property(nam_vst3_bundle MagicFoot_VST3 JUCE_PLUGIN_ARTEFACT_FILE)
add_custom_command(TARGET MagicFoot_VST3 POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${nam_licenses}" "${nam_vst3_bundle}/Contents/Resources/Licenses")
add_custom_command(TARGET MagicFoot_Standalone POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${nam_licenses}" "$<TARGET_FILE_DIR:MagicFoot_Standalone>/Licenses")

if(BUILD_TESTING)
    add_executable(MultiTapDelayTests
        Tests/MultiTapDelayTests.cpp
        Source/dsp/MultiTapDelay.cpp
    )
    target_include_directories(MultiTapDelayTests PRIVATE Source)
    add_test(NAME MultiTapDelayTests COMMAND MultiTapDelayTests)

    add_executable(Ub99BankTests
        Tests/Ub99BankTests.cpp
        Source/Ub99Bank.cpp
        Source/dsp/MultiTapDelay.cpp
    )
    target_include_directories(Ub99BankTests PRIVATE Source)
    add_test(NAME Ub99BankTests COMMAND Ub99BankTests)

    add_executable(SpxTests
        Tests/SpxTests.cpp
        Source/SpxPresets.cpp
        Source/Ub99Bank.cpp
        Source/dsp/SpxParameters.cpp
        Source/dsp/SpxEffects.cpp
        Source/dsp/AmpEngine.cpp
        Source/dsp/CompEngine.cpp)
    target_include_directories(SpxTests PRIVATE Source)
    target_link_libraries(SpxTests PRIVATE ${nam_link})
    add_test(NAME SpxTests COMMAND SpxTests)

    add_executable(SpxPluginTests Tests/SpxPluginTests.cpp)
    target_include_directories(SpxPluginTests PRIVATE Source)
    target_link_libraries(SpxPluginTests PRIVATE MagicFoot juce::juce_audio_utils)
    add_test(NAME SpxPluginTests COMMAND SpxPluginTests)

    add_executable(NamTests Tests/NamTests.cpp)
    target_include_directories(NamTests PRIVATE Source)
    target_link_libraries(NamTests PRIVATE MagicFoot juce::juce_audio_utils)
    target_compile_definitions(NamTests PRIVATE NAM_FIXTURE_DIRECTORY="${namcore_SOURCE_DIR}/example_models")
    add_test(NAME NamTests COMMAND NamTests)

    add_executable(BenchmarkTests Tests/BenchmarkTests.cpp)
    target_include_directories(BenchmarkTests PRIVATE Source)
    target_link_libraries(BenchmarkTests PRIVATE MagicFoot juce::juce_audio_utils)

    add_executable(Vst3RoutingTests Tests/Vst3RoutingTests.cpp)
    target_compile_definitions(Vst3RoutingTests PRIVATE JUCE_PLUGINHOST_VST3=1)
    target_link_libraries(Vst3RoutingTests PRIVATE juce::juce_audio_processors_headless)
    add_dependencies(Vst3RoutingTests MagicFoot_VST3)
    get_target_property(magicfoot_vst3_bundle MagicFoot_VST3 JUCE_PLUGIN_ARTEFACT_FILE)
    add_test(NAME Vst3RoutingTests COMMAND Vst3RoutingTests "${magicfoot_vst3_bundle}")
endif()
