# Reads the rndr version from builder.json, the one place it is kept; builder's rules read it there too.
#
# Sets two variables in the including scope:
#   RNDR_VERSION       - the plain semver "X.Y.Z" builder.json gives. Fed to project(RNDR VERSION ...), so it
#                        also drives RNDR_VERSION_MAJOR/MINOR/PATCH.
#   RNDR_VERSION_FULL  - `git describe` of the latest rndr-* tag (e.g. "0.2.10-4-g6d6fcc8" or "...-dirty"), which
#                        captures commits-since-tag and the dirty state for build provenance; RNDR_VERSION when git
#                        or the tags are unavailable (e.g. a source tarball without a .git directory).

file(READ "${CMAKE_CURRENT_LIST_DIR}/../builder.json" _rndr_manifest)
string(JSON RNDR_VERSION GET "${_rndr_manifest}" version)
set(RNDR_VERSION_FULL "${RNDR_VERSION}")

find_package(Git QUIET)
if (Git_FOUND)
    execute_process(
            COMMAND ${GIT_EXECUTABLE} describe --tags --dirty --match "rndr-*"
            WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}/..
            OUTPUT_VARIABLE _rndr_git_full
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
            RESULT_VARIABLE _rndr_git_result)
    if (_rndr_git_result EQUAL 0)
        string(REGEX REPLACE "^rndr-" "" RNDR_VERSION_FULL "${_rndr_git_full}")
    endif ()
endif ()

message(STATUS "rndr version: ${RNDR_VERSION} (${RNDR_VERSION_FULL})")
