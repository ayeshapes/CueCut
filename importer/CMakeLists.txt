# cuecut_importer: reads external data into engine types. Depends on the engine only.
add_library(cuecut_importer src/importer.cpp)
target_include_directories(cuecut_importer PUBLIC include)
target_link_libraries(cuecut_importer
    PUBLIC  cuecut_engine
    PRIVATE cuecut_warnings)
