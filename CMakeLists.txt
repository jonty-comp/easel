cmake_minimum_required(VERSION 3.10)
project(Easel C)

# The settings built in are easel.cfg, or your own in floppy/easel.cfg if there is one. They are
# given Mac line endings, so that TeachText shows them properly.
set(settings ${CMAKE_CURRENT_SOURCE_DIR}/easel.cfg)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/floppy/easel.cfg)
	set(settings ${CMAKE_CURRENT_SOURCE_DIR}/floppy/easel.cfg)
endif()
file(READ ${settings} text)
string(REPLACE "\n" "\r" text "${text}")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/easel.cfg "${text}")

# bundle.r puts those and the pictures in bundled/ into the application, as resources. It is made
# afresh each time cmake runs, but only touched, and compiled, if they have changed.
set(bundle "")
function(bundle type id file)
	get_filename_component(name "${file}" NAME)
	file(READ "${file}" hex HEX)
	string(REGEX REPLACE "(................................................................)" "\\1\"\n\t$\"" hex ${hex})
	set(bundle "${bundle}data '${type}' (${id}, \"${name}\") {\n\t$\"${hex}\"\n};\n" PARENT_SCOPE)
endfunction()
file(GLOB pictures CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/bundled/*)
set(id 128)
foreach(f ${pictures})
	bundle(EPic ${id} "${f}")
	math(EXPR id "${id} + 1")
endforeach()
bundle(TEXT 128 ${CMAKE_CURRENT_BINARY_DIR}/easel.cfg)
file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/bundle.r CONTENT "${bundle}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${settings} ${pictures})

add_application(Easel CREATOR Easl easel.c easel.r icon.r ${CMAKE_CURRENT_BINARY_DIR}/bundle.r)

# Plain 68000 code: runs on every compact Mac, and the SE/30 doesn't need more.
target_compile_options(Easel PRIVATE -O2 -Wall -Wno-pointer-sign -Wno-array-bounds -Wno-unused-function)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_command(TARGET Easel_APPL POST_BUILD
	COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/macbin.py ${CMAKE_CURRENT_BINARY_DIR}/Easel.bin)
