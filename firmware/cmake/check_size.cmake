# SPDX-License-Identifier: MPL-2.0
# Fails the build if the flash image of ELF (text + data) exceeds LIMIT bytes.
execute_process(COMMAND ${SIZE} ${ELF} OUTPUT_VARIABLE out RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${SIZE} failed on ${ELF}")
endif()
string(REGEX MATCH "\n[ \t]*([0-9]+)[ \t]+([0-9]+)" match "${out}")
math(EXPR flash "${CMAKE_MATCH_1} + ${CMAKE_MATCH_2}")
if(flash GREATER LIMIT)
    message(FATAL_ERROR "Flash image ${flash} B exceeds ${LIMIT} B")
endif()
message(STATUS "Flash image ${flash} B of at most ${LIMIT} B")
