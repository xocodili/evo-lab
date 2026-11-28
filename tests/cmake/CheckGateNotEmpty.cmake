# Fails if the Catch2 filter FILTER matches no test case of TEST_EXE (a gate that gates nothing).
# Usage: cmake -DTEST_EXE=<evo-lab-tests> -DFILTER=[gate1] -P CheckGateNotEmpty.cmake
if(NOT TEST_EXE OR NOT FILTER)
  message(FATAL_ERROR "CheckGateNotEmpty: TEST_EXE and FILTER are required")
endif()
execute_process(
  COMMAND ${TEST_EXE} --list-tests ${FILTER}
  OUTPUT_VARIABLE listing
  ERROR_VARIABLE listing_err
  RESULT_VARIABLE rc
)
string(REGEX MATCH "([0-9]+) matching test case" found "${listing}")
if(NOT found)
  message(FATAL_ERROR "CheckGateNotEmpty: could not read the test count for ${FILTER} (rc ${rc}):\n${listing}${listing_err}")
endif()
set(count ${CMAKE_MATCH_1})
if(count EQUAL 0)
  message(FATAL_ERROR "CheckGateNotEmpty: ${FILTER} matches 0 test cases")
endif()
message(STATUS "${FILTER}: ${count} test cases")
