# Executed by `cmake --build ... --target package_portable`.
# Copies the curated staged runtime (excluding PDB symbols) alongside license
# and notice files into a self-contained portable directory and ZIP archive.

if(NOT EXISTS "${STAGE_DIR}/bin/64bit/obscam.exe")
    message(FATAL_ERROR "Staged executable not found at '${STAGE_DIR}/bin/64bit/obscam.exe'. Build 'obscam' first.")
endif()

set(_pkg_name "Obscam-${VERSION}-windows-x64")
set(_pkg_dir "${PACKAGE_ROOT}/${_pkg_name}")
set(_pkg_zip "${PACKAGE_ROOT}/${_pkg_name}.zip")

file(REMOVE_RECURSE "${_pkg_dir}")
file(REMOVE "${_pkg_zip}")
file(MAKE_DIRECTORY "${_pkg_dir}")

foreach(_sub IN ITEMS bin data obs-plugins)
    if(IS_DIRECTORY "${STAGE_DIR}/${_sub}")
        file(COPY "${STAGE_DIR}/${_sub}"
             DESTINATION "${_pkg_dir}"
             PATTERN "*.pdb" EXCLUDE
             PATTERN "ffmpegmediaplugin*.dll" EXCLUDE)
    endif()
endforeach()

foreach(_doc IN ITEMS LICENSE THIRD_PARTY_NOTICES.md README.md)
    if(EXISTS "${SOURCE_DIR}/${_doc}")
        file(COPY "${SOURCE_DIR}/${_doc}" DESTINATION "${_pkg_dir}")
    endif()
endforeach()

file(WRITE "${_pkg_dir}/Launch Obscam.bat"
"@echo off\r\nstart \"\" \"%~dp0bin\\64bit\\obscam.exe\" %*\r\n")

execute_process(
    COMMAND "${CMAKE_COMMAND}" -E tar cf "${_pkg_zip}" --format=zip "${_pkg_name}"
    WORKING_DIRECTORY "${PACKAGE_ROOT}"
    RESULT_VARIABLE _zip_rc
)
if(NOT _zip_rc EQUAL 0)
    message(FATAL_ERROR "Failed to create portable archive '${_pkg_zip}' (exit code ${_zip_rc}).")
endif()

file(SIZE "${_pkg_zip}" _zip_bytes)
message(STATUS "Created portable package: ${_pkg_zip} (${_zip_bytes} bytes)")
