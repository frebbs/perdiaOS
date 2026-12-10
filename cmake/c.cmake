# cmake/c.cmake: build perdiaOS programs written in C, with Open Watcom v2 (docs/C.md).
#
# Included by CMakeLists.txt after the assembly programs and libraries, before the floppy's list of files is used:
# each user/bin/<name>.c is a program of its own, built into build/bin/<name> and added to PERDIA_PROGRAM_FILES (or, for a
# program only for the tests, PERDIA_TEST_PROGRAM_ARGS), so it goes on the floppy as /bin/<name> as an assembly program does. Decided 2026-12-10 (PLAN.md, "Tools"): the
# kernel, the boot code, the drivers and the window server stay in NASM; new user programs and libraries may be C.
#
# A C program is built in four steps (docs/C.md, "How a C program is built"):
#   1. wcc compiles each source file into an OMF object file (build/c/<name>/<file>.o);
#   2. tools/mkpex.py start reads the objects' wants and writes the program's first object: the 32 bytes the header
#      will take and the import table (build/c/<name>/start.asm, assembled by NASM);
#   3. wlink links start.o, the start-up (user/crt/crt0.asm), the program's objects and the helper library
#      (build/crt/crt.lib: user/crt/) into one raw image of the program's segment, and writes a map of it;
#   4. tools/mkpex.py pex fills in the header from the map and writes the PEX file.
# The constants of kernel/syscall/calls.inc, errno.inc and win_format.inc (/dev/win's language) become C headers in
# build/include (tools/inc2h.py).

# Open Watcom is found in $WATCOM, else /opt/watcom; without it the build stops here, saying so.
if(DEFINED ENV{WATCOM})
    set(PERDIA_WATCOM $ENV{WATCOM})
else()
    set(PERDIA_WATCOM /opt/watcom)
endif()
foreach(tool wcc wlink wlib)
    string(TOUPPER ${tool} var)
    find_program(PERDIA_${var} ${tool} PATHS ${PERDIA_WATCOM}/binl64 ${PERDIA_WATCOM}/binl NO_DEFAULT_PATH)
    if(NOT PERDIA_${var})
        message(FATAL_ERROR "Open Watcom v2's ${tool} was not found in ${PERDIA_WATCOM}/binl64 or binl. The C programs "
                "(user/bin/*.c, docs/C.md) need Open Watcom v2: install it in /opt/watcom, or set WATCOM to where it "
                "is, and run cmake again.")
    endif()
endforeach()

# wcc's flags (docs/C.md, "The compiler's flags"):
#   -2        286 instructions (ENTER, LEAVE, PUSH of a constant, shifts by a constant); the system needs a 286
#   -ms       the small model: near code in _TEXT, near data in DGROUP, SS = DS; with crt0's group, one segment
#   -s        no stack checking: it calls __STK, a routine of Watcom's own library, at every function's start
#   -zl -zls  no reference to Watcom's library or its start-up in the objects: nothing of DOS is linked
#   -os       optimise for size (a program has 64 KB for everything)
#   -w4 -we   every warning, and a warning stops the build, as NASM's -w+error does
#   -d0       no debugging information
#   -x        Watcom's own headers are not looked at: only user/include and the made headers of build/include
set(PERDIA_WCC_FLAGS -zq -2 -ms -s -zl -zls -os -w4 -we -d0 -x
    -i=${CMAKE_SOURCE_DIR}/user/include -i=${CMAKE_BINARY_DIR}/include)
# NASM's flags for an object: as CMakeLists.txt's, the "reloc" group off (an object's references are for the linker).
set(PERDIA_NASM_OBJ_FLAGS -f obj -w+all -w-reloc -w+error)
set(PERDIA_C_STACK 2048)                # the stack a C program asks for when it does not say (crt0.inc's is 1024)
# The libraries a C program may import from: their lists of entry points (tools/mkpex.py start reads them).
set(PERDIA_C_EXPORTS ${CMAKE_SOURCE_DIR}/user/libc/exports.inc ${CMAKE_SOURCE_DIR}/user/libgfx/exports.inc
    ${CMAKE_SOURCE_DIR}/user/libwin/exports.inc ${CMAKE_SOURCE_DIR}/user/libui/exports.inc)

file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/include ${CMAKE_BINARY_DIR}/crt ${CMAKE_BINARY_DIR}/c ${CMAKE_BINARY_DIR}/c_tests)

# The kernel's constants as C headers.
set(PERDIA_C_HEADERS)
foreach(pair PERDIA_CALLS=kernel/syscall/calls.inc PERDIA_ERRNO=kernel/syscall/errno.inc
             PERDIA_WIN=kernel/syscall/win_format.inc)
    string(REGEX REPLACE "=.*" "" guard ${pair})
    string(REGEX REPLACE "^[^=]*=" "" rel ${pair})
    string(TOLOWER ${guard} header)
    add_custom_command(
        OUTPUT ${CMAKE_BINARY_DIR}/include/${header}.h
        COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/inc2h.py ${CMAKE_SOURCE_DIR}/${rel} --guard ${guard}
                --rel ${rel} --out ${CMAKE_BINARY_DIR}/include/${header}.h
        DEPENDS ${CMAKE_SOURCE_DIR}/${rel} ${CMAKE_SOURCE_DIR}/tools/inc2h.py
        COMMENT "Header build/include/${header}.h"
        VERBATIM)
    list(APPEND PERDIA_C_HEADERS ${CMAKE_BINARY_DIR}/include/${header}.h)
endforeach()

# perdia_wcc(source object): compile one C file. wcc writes the headers it read to a .d file (-ad), so changing
# one recompiles the file; -adt and -add name the object and the source in it with their whole paths (wcc's own
# choice, the source's bare name, would be looked for in build/ and never found, which rebuilt everything each time).
function(perdia_wcc source object)
    file(RELATIVE_PATH rel ${CMAKE_SOURCE_DIR} ${source})
    add_custom_command(
        OUTPUT ${object}
        COMMAND ${PERDIA_WCC} ${PERDIA_WCC_FLAGS} -ad=${object}.d -adt=${object} -add=${source} -fo=${object} ${source}
        DEPENDS ${source} ${PERDIA_C_HEADERS}
        DEPFILE ${object}.d
        COMMENT "wcc ${rel}"
        VERBATIM)
endfunction()

# perdia_nasm_obj(source object): assemble one NASM file into an OMF object, for wlink.
function(perdia_nasm_obj source object)
    add_custom_command(
        OUTPUT ${object}
        COMMAND ${NASM} ${PERDIA_NASM_OBJ_FLAGS} -o ${object} ${source}
        DEPENDS ${source}
        COMMENT "NASM ${source} (object)"
        VERBATIM)
endfunction()

# The start-up and the helper library (user/crt/): crt0.o is linked into every program; the helpers are a library,
# crt.lib, from which wlink takes only the objects a program calls.
set(PERDIA_CRT0 ${CMAKE_BINARY_DIR}/crt/crt0.o)
perdia_nasm_obj(${CMAKE_SOURCE_DIR}/user/crt/crt0.asm ${PERDIA_CRT0})
set(PERDIA_CRT_OBJECTS)
foreach(source i4.asm string.c printf.c errno.c malloc.c exit.c stdio.c lseek.c memmove.asm)
    get_filename_component(base ${source} NAME_WE)
    set(object ${CMAKE_BINARY_DIR}/crt/${base}.o)
    if(source MATCHES "[.]asm$")
        perdia_nasm_obj(${CMAKE_SOURCE_DIR}/user/crt/${source} ${object})
    else()
        perdia_wcc(${CMAKE_SOURCE_DIR}/user/crt/${source} ${object})
    endif()
    list(APPEND PERDIA_CRT_OBJECTS ${object})
endforeach()
set(PERDIA_CRT_LIB ${CMAKE_BINARY_DIR}/crt/crt.lib)
set(crt_members)
foreach(object IN LISTS PERDIA_CRT_OBJECTS)
    list(APPEND crt_members +${object})
endforeach()
add_custom_command(
    OUTPUT ${PERDIA_CRT_LIB}
    COMMAND ${CMAKE_COMMAND} -E rm -f ${PERDIA_CRT_LIB}
    COMMAND ${PERDIA_WLIB} -q -n -b ${PERDIA_CRT_LIB} ${crt_members}
    DEPENDS ${PERDIA_CRT_OBJECTS}
    COMMENT "wlib build/crt/crt.lib"
    VERBATIM)

# perdia_c_library(name SOURCES file.c ...): a static library of C objects, build/<name>/<name>.lib, built as crt.lib is,
# from which wlink takes only the objects a program calls. Sets PERDIA_C_LIBRARY (the file) in the caller's scope.
function(perdia_c_library name)
    cmake_parse_arguments(LIB "" "" "SOURCES" ${ARGN})
    file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/${name})
    set(objects)
    set(members)
    foreach(source IN LISTS LIB_SOURCES)
        get_filename_component(base ${source} NAME_WE)
        perdia_wcc(${source} ${CMAKE_BINARY_DIR}/${name}/${base}.o)
        list(APPEND objects ${CMAKE_BINARY_DIR}/${name}/${base}.o)
        list(APPEND members +${CMAKE_BINARY_DIR}/${name}/${base}.o)
    endforeach()
    set(lib ${CMAKE_BINARY_DIR}/${name}/${name}.lib)
    add_custom_command(
        OUTPUT ${lib}
        COMMAND ${CMAKE_COMMAND} -E rm -f ${lib}
        COMMAND ${PERDIA_WLIB} -q -n -b ${lib} ${members}
        DEPENDS ${objects}
        COMMENT "wlib build/${name}/${name}.lib"
        VERBATIM)
    set(PERDIA_C_LIBRARY ${lib} PARENT_SCOPE)
endfunction()

# libpfs (user/libpfs/, user/include/libpfs.h): the perdia file system's format for the programs that make and check
# it (fdisk, mkfs, fsck, install: PERDIA_LIBPFS_PROGRAMS), a static library as crt.lib is, so that each program
# carries only the objects it calls (decided 2026-12-10, step 11e: the code is shared on the disk's terms, not in
# memory; a shared library cannot yet be written in C, TD-361).
set(PERDIA_LIBPFS_PROGRAMS ${PERDIA_INSTALL_PROGRAMS})
set(sources)
foreach(base block mkfs mbr ask mounts)
    list(APPEND sources ${CMAKE_SOURCE_DIR}/user/libpfs/${base}.c)
endforeach()
perdia_c_library(libpfs SOURCES ${sources})
set(PERDIA_LIBPFS_LIB ${PERDIA_C_LIBRARY})

# libtui (user/libtui/, user/include/tui.h): the text-UI library of terminal programs (the grid of cells, the keys,
# the menu bar, the dialogs, the list), and libtext (user/libtext/, user/include/textbuf.h): a text being edited (the
# gap buffer, undo, search), shared by the terminal's editor and a windowed one. Static libraries, as libpfs is
# (decided 2026-12-10, step/edit: a shared library cannot yet be written in C, TD-361; each program carries the
# objects it calls, a few KB). PERDIA_LIBTUI_PROGRAMS are linked with both, PERDIA_LIBTEXT_PROGRAMS with libtext alone.
set(PERDIA_LIBTUI_PROGRAMS edit)
set(PERDIA_LIBTEXT_PROGRAMS notes)      # linked with libtext alone (the windowed editor: its window is libui's)
file(GLOB sources CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/user/libtui/*.c)
perdia_c_library(libtui SOURCES ${sources})
set(PERDIA_LIBTUI_LIB ${PERDIA_C_LIBRARY})
file(GLOB sources CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/user/libtext/*.c)
perdia_c_library(libtext SOURCES ${sources})
set(PERDIA_LIBTEXT_LIB ${PERDIA_C_LIBRARY})

# libgame (user/libgame/, user/include/game.h): what the windowed games share (chance, a board of cells, counters, a
# timer, the new-game face; the card library, cards.c), a static library as libpfs is (decided 2026-12-10, step
# minesweeper), for the games that PERDIA_LIBGAME_PROGRAMS names.
set(PERDIA_LIBGAME_PROGRAMS mines stack solitaire)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/libgame)
set(PERDIA_LIBGAME_OBJECTS)
foreach(base random grid draw timer cards)
    perdia_wcc(${CMAKE_SOURCE_DIR}/user/libgame/${base}.c ${CMAKE_BINARY_DIR}/libgame/${base}.o)
    list(APPEND PERDIA_LIBGAME_OBJECTS ${CMAKE_BINARY_DIR}/libgame/${base}.o)
endforeach()
set(PERDIA_LIBGAME_LIB ${CMAKE_BINARY_DIR}/libgame/libgame.lib)
set(libgame_members)
foreach(object IN LISTS PERDIA_LIBGAME_OBJECTS)
    list(APPEND libgame_members +${object})
endforeach()
add_custom_command(
    OUTPUT ${PERDIA_LIBGAME_LIB}
    COMMAND ${CMAKE_COMMAND} -E rm -f ${PERDIA_LIBGAME_LIB}
    COMMAND ${PERDIA_WLIB} -q -n -b ${PERDIA_LIBGAME_LIB} ${libgame_members}
    DEPENDS ${PERDIA_LIBGAME_OBJECTS}
    COMMENT "wlib build/libgame/libgame.lib"
    VERBATIM)

# perdia_c_program(name SOURCES file.c ... OUTPUT_DIR dir [STACK bytes] [LIBRARIES lib ...] [IMPORTING object ...]):
# build a C program into dir/name, its intermediate files in build/c/name/; LIBRARIES are static libraries searched
# before crt.lib. IMPORTING names the objects of those libraries that call shared libraries (libgame's draw with
# libgfx): mkpex start reads their imports with the program's own, since the import table is written before wlink
# chooses the objects (an import of an object left out costs its 4 bytes and nothing else).
# Sets PERDIA_C_PROGRAM (the file) in the caller's scope.
function(perdia_c_program name)
    cmake_parse_arguments(PROGRAM "" "OUTPUT_DIR;STACK" "SOURCES;LIBRARIES;IMPORTING" ${ARGN})
    if(NOT PROGRAM_STACK)
        set(PROGRAM_STACK ${PERDIA_C_STACK})
    endif()
    set(dir ${CMAKE_BINARY_DIR}/c/${name})
    file(MAKE_DIRECTORY ${dir})
    set(objects)
    foreach(source IN LISTS PROGRAM_SOURCES)
        get_filename_component(base ${source} NAME_WE)
        perdia_wcc(${source} ${dir}/${base}.o)
        list(APPEND objects ${dir}/${base}.o)
    endforeach()
    set(exports_args)
    foreach(exports IN LISTS PERDIA_C_EXPORTS)
        list(APPEND exports_args --exports ${exports})
    endforeach()
    add_custom_command(
        OUTPUT ${dir}/start.asm
        COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkpex.py start --out ${dir}/start.asm ${exports_args}
                ${objects} ${PROGRAM_IMPORTING}
        DEPENDS ${objects} ${PROGRAM_IMPORTING} ${PERDIA_C_EXPORTS} ${CMAKE_SOURCE_DIR}/tools/mkpex.py
        COMMENT "mkpex start: ${name}'s header room and imports"
        VERBATIM)
    perdia_nasm_obj(${dir}/start.asm ${dir}/start.o)
    string(REPLACE ";" "," object_list "${objects}")
    set(library_list ${PROGRAM_LIBRARIES} ${PERDIA_CRT_LIB})
    string(REPLACE ";" "," library_list "${library_list}")
    add_custom_command(
        OUTPUT ${dir}/${name}.raw ${dir}/${name}.map
        COMMAND ${PERDIA_WLINK} format raw bin option quiet,offset=0,start=_start,map=${dir}/${name}.map
                disable 1014 name ${dir}/${name}.raw file ${dir}/start.o,${PERDIA_CRT0},${object_list}
                library ${library_list}
        DEPENDS ${dir}/start.o ${PERDIA_CRT0} ${objects} ${PROGRAM_LIBRARIES} ${PERDIA_CRT_LIB}
        COMMENT "wlink ${name}"
        VERBATIM)
    set(out ${PROGRAM_OUTPUT_DIR}/${name})
    add_custom_command(
        OUTPUT ${out}
        COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkpex.py pex --map ${dir}/${name}.map
                --image ${dir}/${name}.raw --stack ${PROGRAM_STACK} --out ${out}
        DEPENDS ${dir}/${name}.raw ${dir}/${name}.map ${CMAKE_SOURCE_DIR}/tools/mkpex.py
        COMMENT "mkpex: ${name}"
        VERBATIM)
    set(PERDIA_C_PROGRAM ${out} PARENT_SCOPE)
endfunction()

# The programs: each user/bin/<name>.c is one, put on the floppy as /bin/<name> (8.3 names as CMakeLists.txt's); a
# program too long for one file has its other files in user/<name>/ (fsck: user/fsck/), linked with it.
file(GLOB PERDIA_C_PROGRAM_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/user/bin/*.c)
foreach(source IN LISTS PERDIA_C_PROGRAM_SOURCES)
    get_filename_component(program ${source} NAME_WE)
    set(libraries)
    set(importing)
    if(${program} IN_LIST PERDIA_LIBPFS_PROGRAMS)
        set(libraries ${PERDIA_LIBPFS_LIB})
    endif()
    if(${program} IN_LIST PERDIA_LIBGAME_PROGRAMS)
        list(APPEND libraries ${PERDIA_LIBGAME_LIB})
        set(importing ${PERDIA_LIBGAME_OBJECTS})
    endif()
    set(stack)
    if(${program} IN_LIST PERDIA_LIBTUI_PROGRAMS)
        list(APPEND libraries ${PERDIA_LIBTUI_LIB} ${PERDIA_LIBTEXT_LIB})
        set(stack STACK 3072)           # a dialog over the screen: the line drawn (512 bytes) under the dialog's frames
    endif()
    if(${program} STREQUAL paint)
        set(stack STACK 3072)           # the fill and the file dialogs: a stat_t (64 bytes), a message's table (150) and printf
    endif()
    if(${program} IN_LIST PERDIA_LIBTEXT_PROGRAMS)
        list(APPEND libraries ${PERDIA_LIBTEXT_LIB})
    endif()
    file(GLOB others CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/user/${program}/*.c)    # a program's other files: user/fsck/
    perdia_c_program(${program} SOURCES ${source} ${others} OUTPUT_DIR ${CMAKE_BINARY_DIR}/bin LIBRARIES ${libraries}
                     IMPORTING ${importing} ${stack})
    perdia_add_program(${program} ${PERDIA_C_PROGRAM})
endforeach()

# The C test program of repo.c_pex (tests/c_pex_test.py): built as a program is, kept off the floppy.
perdia_c_program(pextest SOURCES ${CMAKE_SOURCE_DIR}/tests/c/pextest.c OUTPUT_DIR ${CMAKE_BINARY_DIR}/c_tests
                 STACK 1536)
set(PERDIA_C_PEXTEST ${PERDIA_C_PROGRAM})
# The test of the C headers of libgfx and libui (tests/c/cuitest.c, the test c.ui_headers): a program for the tests, on
# the test copy of the applications disk (CMakeLists.txt, PERDIA_APPS_TESTS_IMAGE), since the test floppy is full.
perdia_c_program(cuitest SOURCES ${CMAKE_SOURCE_DIR}/tests/c/cuitest.c OUTPUT_DIR ${CMAKE_BINARY_DIR}/c_tests)
set(PERDIA_C_CUITEST ${PERDIA_C_PROGRAM})
file(GLOB_RECURSE PERDIA_C_SOURCE_FILES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/user/*.c ${CMAKE_SOURCE_DIR}/user/*.h
     ${CMAKE_SOURCE_DIR}/tests/c/*.c ${CMAKE_SOURCE_DIR}/user/crt/*.asm ${CMAKE_SOURCE_DIR}/cmake/*.cmake)
add_custom_target(c_tests ALL DEPENDS ${PERDIA_C_PEXTEST} ${PERDIA_C_CUITEST} SOURCES ${PERDIA_C_SOURCE_FILES})
