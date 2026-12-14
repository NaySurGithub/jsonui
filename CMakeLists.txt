cmake_minimum_required(VERSION 3.28)
project(jsonui VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
option(JSONUI_REFERENCE_PARSER "Use legacy Perlin parser for offline differential tests only" OFF)
option(JSONUI_BUILD_TESTS "Build headless conformance tests" ${PROJECT_IS_TOP_LEVEL})
option(JSONUI_BUILD_TOOLS "Build pack inspection tool" ${PROJECT_IS_TOP_LEVEL})
set(JSONUI_GLAZE_SOURCE_DIR "" CACHE PATH "Optional local Glaze checkout")
add_library(jsonui STATIC
    src/json/Value.cpp
    src/api/Context.cpp
    src/compiler/Controls.cpp
    src/expressions/Expression.cpp
    src/assets/Library.cpp
    src/assets/Assets.cpp
    src/runtime/Evaluate.cpp
    src/runtime/Input.cpp
    src/runtime/Focus.cpp
    src/runtime/WidgetState.cpp
    src/render/Sprite.cpp
    src/layout/Animations.cpp
    src/layout/BindingOrder.cpp
    src/layout/Bindings.cpp
    src/layout/Dimensions.cpp
    src/layout/Measurement.cpp
    src/layout/Placement.cpp
    src/layout/WidgetVisuals.cpp
    src/layout/Sliders.cpp)
add_library(jsonui::jsonui ALIAS jsonui)
target_compile_features(jsonui PUBLIC cxx_std_23)
set_target_properties(jsonui PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(jsonui PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
if(MSVC)
    target_compile_options(jsonui PRIVATE /utf-8 /bigobj)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        target_compile_options(jsonui PRIVATE /Zc:preprocessor)
    endif()
endif()
if(JSONUI_REFERENCE_PARSER)
    message(WARNING "jsonui: using the reference parser, not Glaze; only for offline comparison")
    target_compile_definitions(jsonui PRIVATE JSONUI_REFERENCE_PARSER=1)
else()
    if(NOT TARGET glaze::glaze)
        if(JSONUI_GLAZE_SOURCE_DIR)
            add_subdirectory("${JSONUI_GLAZE_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/glaze" EXCLUDE_FROM_ALL)
        else()
            include(FetchContent)
            FetchContent_Declare(glaze GIT_REPOSITORY https://github.com/stephenberry/glaze.git GIT_TAG v9.1.0 GIT_SHALLOW TRUE)
            FetchContent_MakeAvailable(glaze)
        endif()
    endif()
    target_sources(jsonui PRIVATE src/json/GlazeParser.cpp)
    target_link_libraries(jsonui PRIVATE glaze::glaze)
endif()
if(JSONUI_BUILD_TESTS)
    enable_testing()
    foreach(name layout_regression api_test merge_test expression_test input_test focus_test sprite_test assets_test widgets_test runtime_test animation_test value_test)
        add_executable(jsonui_${name} tests/${name}.cpp)
        target_link_libraries(jsonui_${name} PRIVATE jsonui::jsonui)
        add_test(NAME ${name} COMMAND jsonui_${name})
    endforeach()
    add_executable(jsonui_preview_document_test tests/preview_document_test.cpp tools/preview/Document.cpp)
    target_include_directories(jsonui_preview_document_test PRIVATE tools/preview)
    target_link_libraries(jsonui_preview_document_test PRIVATE jsonui::jsonui)
    add_test(NAME preview_document_test COMMAND jsonui_preview_document_test)
endif()
if(JSONUI_BUILD_TOOLS)
    add_executable(jsonui-inspect tools/inspect/main.cpp)
    target_link_libraries(jsonui-inspect PRIVATE jsonui::jsonui)
    add_executable(jsonui-example examples/basic.cpp)
    target_link_libraries(jsonui-example PRIVATE jsonui::jsonui)
    if(JSONUI_BUILD_TESTS)
        add_test(NAME example COMMAND jsonui-example "${CMAKE_CURRENT_SOURCE_DIR}/examples/demo")
    endif()
endif()

option(JSONUI_BUILD_WEB_PREVIEW "Build the browser preview using Conduit" OFF)
if(JSONUI_BUILD_WEB_PREVIEW)
    include(cmake/WebPreview.cmake)
endif()
