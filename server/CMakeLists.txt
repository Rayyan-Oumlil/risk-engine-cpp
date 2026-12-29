include(FetchContent)

# SYSTEM: third-party headers, so the engine's -Wall -Werror stays on for our code only.
FetchContent_Declare(
    httplib
    GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git
    GIT_TAG v0.70.0
    SYSTEM
)
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.12.0
    SYSTEM
)
FetchContent_MakeAvailable(httplib nlohmann_json)

add_executable(riskengine_server server_main.cpp)
target_link_libraries(riskengine_server PRIVATE riskengine httplib nlohmann_json::nlohmann_json)
target_compile_definitions(riskengine_server PRIVATE
    RISKENGINE_STATIC_DIR="${CMAKE_CURRENT_SOURCE_DIR}/static")

if(RISKENGINE_BUILD_TESTS)
  add_executable(riskengine_server_tests tests/test_api.cpp)
  target_include_directories(riskengine_server_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(riskengine_server_tests PRIVATE riskengine nlohmann_json::nlohmann_json Catch2::Catch2WithMain)
  add_test(NAME server_api COMMAND riskengine_server_tests)
endif()
