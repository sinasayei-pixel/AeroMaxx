cmake_minimum_required(VERSION 3.22)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
project(AeroMax VERSION 1.0.0)
set(CMAKE_CXX_STANDARD 17)
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)
juce_add_plugin(AeroMax COMPANY_NAME "AeroMax" PLUGIN_MANUFACTURER_CODE Armx PLUGIN_CODE Arm1
    FORMATS VST3 Standalone PRODUCT_NAME "AeroMax" VST3_CATEGORIES Fx Dynamics)
target_sources(AeroMax PRIVATE Source/Plugin.cpp)
target_compile_definitions(AeroMax PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(AeroMax PRIVATE juce::juce_audio_utils juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)
