# This file is part of the Avitab project. See the README and LICENSE for details.

# Compile the real driver and data cache against SDK/UI test doubles. Do not
# link the simulator or the graphics implementation into this offline test.
add_executable(avitab_tcas_test
    TcasTest.cpp
    "${PROJECT_SOURCE_DIR}/src/sim/xplane/XPlaneSimDriver.cpp"
    "${PROJECT_SOURCE_DIR}/src/sim/xplane/DataCache.cpp"
    "${PROJECT_SOURCE_DIR}/src/sim/xplane/DataRefExport.cpp"
)
target_include_directories(avitab_tcas_test BEFORE PRIVATE
    stubs
    "${PROJECT_SOURCE_DIR}/src"
    "${PROJECT_SOURCE_DIR}/src/core"
    "${XPLANE_SDK}/CHeaders"
)
target_compile_definitions(avitab_tcas_test PRIVATE
    XPLM=1 XPLM400 XPLM303 XPLM301 XPLM300 XPLM210 XPLM200
    APL=$<BOOL:${APPLE}> IBM=$<BOOL:${WIN32}> LIN=$<AND:$<BOOL:${UNIX}>,$<NOT:$<BOOL:${APPLE}>>>
)
target_link_libraries(avitab_tcas_test PRIVATE avitab_core_lib)

foreach(case normal requested-less capacity legacy zero-count negative-count
        short-lat short-lon short-psi short-ele empty-lat empty-lon empty-psi empty-ele
        short-read zero-read negative-size negative-read oversized-read
        missing-ref std-exception unknown-exception null-ref)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${case}")
    add_test(NAME tcas_${case} COMMAND avitab_tcas_test ${case})
    set_tests_properties(tcas_${case} PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${case}"
        TIMEOUT 20
    )
endforeach()
