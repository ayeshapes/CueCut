# cuecut_engine: pure scheduling library. May link nlohmann/json and nothing else
# (enforced by a guard in the top-level CMakeLists.txt).
add_library(cuecut_engine STATIC
    src/actor.cpp
    src/actor_hold_rules.cpp
    src/actor_payment_rules.cpp
    src/civil_date.cpp
    src/constraint.cpp
    src/cost_breakdown.cpp
    src/crew.cpp
    src/drop_and_pickup.cpp
    src/dynamic_bitset.cpp
    src/engine.cpp
    src/equipment.cpp
    src/graph.cpp
    src/hard_constraint.cpp
    src/id_table.cpp
    src/instance_json.cpp
    src/location.cpp
    src/lock.cpp
    src/logger.cpp
    src/money.cpp
    src/page_count.cpp
    src/payment_rule.cpp
    src/payment_rule_registry.cpp
    src/problem_instance.cpp
    src/production_calendar.cpp
    src/scene.cpp
    src/schedule.cpp
    src/shortest_path.cpp
    src/status.cpp
    src/time_model.cpp
    src/travel_matrix.cpp)
target_include_directories(cuecut_engine PUBLIC include)
target_link_libraries(cuecut_engine
    PUBLIC  nlohmann_json::nlohmann_json
    PRIVATE cuecut_warnings)

# Separate target: the spdlog adapter for the engine's Logger interface.
add_subdirectory(logging)

# Separate target: the independent validator. Depends on the engine's data model, never the
# other way round, and shares no code with the search (docs/specs/validator.md).
add_subdirectory(validator)
