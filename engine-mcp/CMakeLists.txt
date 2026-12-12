add_library(engine-mcp STATIC src/json.cpp src/encode.cpp src/server.cpp src/cinema_tools.cpp src/stopmotion_tools.cpp src/svg.cpp src/svg_tools.cpp src/svg_preview.cpp)
target_include_directories(engine-mcp PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
    ${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/svgpp2
)
target_link_libraries(engine-mcp PUBLIC engine-core engine-sprites engine-cinema engine_options)
engine_set_strict_warnings(engine-mcp)
engine_enable_sanitizers(engine-mcp)
add_library(Engine::Mcp ALIAS engine-mcp)
