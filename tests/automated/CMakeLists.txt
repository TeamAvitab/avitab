# This file is part of the Avitab project. See the README and LICENSE for details.

add_executable(avitab_chart_service_test ChartServiceTest.cpp)
target_include_directories(avitab_chart_service_test PRIVATE "${PROJECT_SOURCE_DIR}/src/core")
target_link_libraries(avitab_chart_service_test PRIVATE avitab_core_lib)

foreach(case valid malformed-json invalid-hash-type mixed missing-directory directory-error)
    # Keep the real logger's output separate when CTest runs cases in parallel.
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${case}")
    add_test(NAME chart_service_${case} COMMAND avitab_chart_service_test ${case})
    set_tests_properties(chart_service_${case} PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${case}"
        TIMEOUT 20
    )
endforeach()
