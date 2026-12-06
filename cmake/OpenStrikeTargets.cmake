# Helper functions shared by every Open-Strike target.

# Apply the project warning set; OS_WARNINGS_AS_ERRORS turns warnings into errors.
function(os_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        if(OS_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor)
        if(OS_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

# MinGW keeps libstdc++ dynamic (see the root CMakeLists.txt); copy the runtime DLLs next
# to an executable so it launches from Explorer without MSYS2 on PATH.
function(os_copy_mingw_runtime target)
    if(NOT MINGW)
        return()
    endif()
    get_filename_component(_mingw_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    foreach(_dll libstdc++-6.dll libgcc_s_seh-1.dll libwinpthread-1.dll)
        if(EXISTS "${_mingw_bin}/${_dll}")
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${_mingw_bin}/${_dll}" "$<TARGET_FILE_DIR:${target}>"
                COMMENT "Copying ${_dll} next to ${target}")
        endif()
    endforeach()
endfunction()
