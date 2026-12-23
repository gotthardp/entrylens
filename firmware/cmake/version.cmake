# SPDX-License-Identifier: MPL-2.0
# Writes OUT, defining NAME as the version in the file VERSION (e.g. 1.3.0) as git sees it: as is
# when built from the commit that last changed VERSION, with -<commits>-g<commit> after later
# commits that change files under DIR (1.3.0-2-g1a2b3c4, the last such commit), and with -dirty
# when the files under DIR differ from the commit or VERSION is not committed yet. Commits
# elsewhere in the repository leave the version as it is. A release is thus the commit that
# changes VERSION.
# Runs on every build and rewrites the file only when the version changes, so unchanged builds
# do not recompile.
file(STRINGS ${VERSION} base LIMIT_COUNT 1)
string(STRIP "${base}" base)
if(NOT base MATCHES "^[0-9A-Za-z.]+$")
    message(FATAL_ERROR "${VERSION} must hold a version such as 1.3.0")
endif()

function(git out)
    execute_process(COMMAND git ${ARGN} WORKING_DIRECTORY ${DIR}
        OUTPUT_VARIABLE value OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        set(value "")
    endif()
    set(${out} "${value}" PARENT_SCOPE)
endfunction()

git(anchor log -1 --format=%H -- ${VERSION})
git(changes status --porcelain -- .)
set(version "${base}")
if(anchor)
    git(count rev-list --count ${anchor}..HEAD -- .)
    if(count AND NOT count STREQUAL "0")
        git(commit log -1 --format=%h -- .)
        string(APPEND version "-${count}-g${commit}")
    endif()
endif()
if(changes OR NOT anchor)
    string(APPEND version "-dirty")
endif()
string(LENGTH "${version}" length)
if(length GREATER 32)
    message(FATAL_ERROR "Version ${version} is longer than 32 characters")
endif()

set(content "#define ${NAME} \"${version}\"\n")
set(old "")
if(EXISTS ${OUT})
    file(READ ${OUT} old)
endif()
if(NOT old STREQUAL content)
    file(WRITE ${OUT} "${content}")
endif()
