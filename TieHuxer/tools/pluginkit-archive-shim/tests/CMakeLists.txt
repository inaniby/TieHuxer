# Host tests for the ZIP-only Archive shim. Fixtures are generated with
# python zipfile; the framework (and therefore the real huxerui::File) is
# linked through huxerui_archive in this build, unlike the standalone host
# compile documented in ../README.md.
find_package(Python3 COMPONENTS Interpreter REQUIRED)

add_executable(huxerui_archive_tests archive_zip_tests.cpp)
target_compile_features(huxerui_archive_tests PRIVATE cxx_std_20)
target_compile_definitions(huxerui_archive_tests PRIVATE ARCHIVE_SHIM_TEST_USE_SDK_FILE)
target_link_libraries(huxerui_archive_tests PRIVATE huxerui_archive)

set(ARCHIVE_TEST_FIXTURES "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
add_custom_command(
        OUTPUT "${ARCHIVE_TEST_FIXTURES}/basic.zip"
        COMMAND Python3::Interpreter
                "${CMAKE_CURRENT_SOURCE_DIR}/make_fixtures.py" "${ARCHIVE_TEST_FIXTURES}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/make_fixtures.py"
        COMMENT "Generating Archive shim ZIP fixtures"
)
add_custom_target(huxerui_archive_test_fixtures
        DEPENDS "${ARCHIVE_TEST_FIXTURES}/basic.zip")
add_dependencies(huxerui_archive_tests huxerui_archive_test_fixtures)

add_test(NAME huxerui_archive_tests
        COMMAND huxerui_archive_tests "${ARCHIVE_TEST_FIXTURES}")
