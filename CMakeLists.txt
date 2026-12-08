cmake_minimum_required(VERSION 3.24)
project(FlowFX LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)

FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.1
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(glm)

FetchContent_Declare(stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG 6b5799bae8a1fe3792691ef4b72ae26434c3e799)
FetchContent_MakeAvailable(stb)

find_package(Threads REQUIRED)

add_library(flowfx STATIC
    src/FlowFX/FlowFXGroundLayer.cpp
    src/FlowFX/FlowFXMixingField.cpp
    src/FlowFX/FlowFXModules.cpp
    src/FlowFX/FlowFXNoise.cpp
    src/FlowFX/FlowFXPresets.cpp
    src/FlowFX/FlowFXPreview.cpp
    src/FlowFX/FlowFXRenderView.cpp
    src/FlowFX/FlowFXSystem.cpp)
target_include_directories(flowfx PUBLIC src)
target_link_libraries(flowfx PUBLIC glm::glm Threads::Threads)

add_executable(flowfx-preview tools/FlowFXPreviewCLI.cpp)
target_include_directories(flowfx-preview PRIVATE ${stb_SOURCE_DIR})
target_link_libraries(flowfx-preview PRIVATE flowfx)

enable_testing()
add_executable(flowfx-tests tests/FlowFXPhysicsTests.cpp)
target_link_libraries(flowfx-tests PRIVATE flowfx)
add_test(NAME flowfx-tests COMMAND flowfx-tests)
