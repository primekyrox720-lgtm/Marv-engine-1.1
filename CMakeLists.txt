cmake_minimum_required(VERSION 3.18)
project(MobileVulkanEngine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_library(log-lib log)
find_library(android-lib android)
find_library(vulkan-lib vulkan)

add_library(mobile_vulkan_engine SHARED
    engine/VulkanEngine.cpp
    game_racing_demo.cpp
)

target_include_directories(mobile_vulkan_engine PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(mobile_vulkan_engine
    ${android-lib}
    ${log-lib}
    ${vulkan-lib}
)
