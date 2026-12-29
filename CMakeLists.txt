cmake_minimum_required(VERSION 3.22)
project(LeadLove VERSION 1.0.0)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
include(FetchContent)
FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(juce)
juce_add_plugin(LeadLove
  PRODUCT_NAME "LEAD LOVE" COMPANY_NAME "LeadLove"
  PLUGIN_MANUFACTURER_CODE Ldlv PLUGIN_CODE Llv1
  FORMATS VST3 Standalone)
target_sources(LeadLove PRIVATE src/Plugin.cpp)
target_compile_definitions(LeadLove PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(LeadLove PRIVATE juce::juce_audio_utils juce::juce_dsp
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)
