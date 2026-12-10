# CMakeLists.txt: build the perdiaOS floppy image and its tests.
#
# NASM turns each assembly file straight into a flat binary (-f bin); the programs written in C are compiled and
# linked by Open Watcom (cmake/c.cmake, docs/C.md); tools/mkimage.py puts the binaries on a FAT12 floppy image. ctest runs the short check (CLAUDE.md).
cmake_minimum_required(VERSION 3.25)
project(perdiaOS VERSION 0.77.1 LANGUAGES NONE)

find_program(NASM nasm REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(QEMU qemu-system-i386)
find_program(MDIR mdir)

# NASM flags: every warning on, and a warning is an error (a change is done with zero warnings). The "reloc" group
# warns about absolute addresses meant for a linker; a flat binary (-f bin) is never linked, so it is turned off.
set(PERDIA_NASM_FLAGS -f bin -w+all -w-reloc -w+error)

# The boot sector. The listing (boot.lst) shows each instruction's address and bytes, for reading or debugging.
set(BOOT_BIN ${CMAKE_BINARY_DIR}/boot.bin)
add_custom_command(
    OUTPUT ${BOOT_BIN}
    COMMAND ${NASM} ${PERDIA_NASM_FLAGS} -o ${BOOT_BIN} -l ${CMAKE_BINARY_DIR}/boot.lst
            ${CMAKE_SOURCE_DIR}/boot/boot.asm
    DEPENDS ${CMAKE_SOURCE_DIR}/boot/boot.asm
    COMMENT "NASM boot/boot.asm"
    VERBATIM)

# The hard disk's loaders (docs/BOOT.md): the MBR's 446 bytes of code, and a pfs partition's boot block with the
# second stage after it (one binary: tools/mkpfs.py --boot-code splits it between block 0 and the boot area).
set(MBR_BIN ${CMAKE_BINARY_DIR}/mbr.bin)
set(PFSBOOT_BIN ${CMAKE_BINARY_DIR}/pfsboot.bin)
foreach(loader mbr pfsboot)
    add_custom_command(
        OUTPUT ${CMAKE_BINARY_DIR}/${loader}.bin
        COMMAND ${NASM} ${PERDIA_NASM_FLAGS} -I ${CMAKE_SOURCE_DIR}/ -MD ${CMAKE_BINARY_DIR}/${loader}.d
                -o ${CMAKE_BINARY_DIR}/${loader}.bin -l ${CMAKE_BINARY_DIR}/${loader}.lst
                ${CMAKE_SOURCE_DIR}/boot/${loader}.asm
        DEPENDS ${CMAKE_SOURCE_DIR}/boot/${loader}.asm
        DEPFILE ${CMAKE_BINARY_DIR}/${loader}.d
        COMMENT "NASM boot/${loader}.asm"
        VERBATIM)
endforeach()
# A stand-in kernel for the loaders' tests (tests/hdboot_test.py): it checks that every block of a long file came.
set(HDLOAD_BIN ${CMAKE_BINARY_DIR}/hdload.bin)
add_custom_command(
    OUTPUT ${HDLOAD_BIN}
    COMMAND ${NASM} ${PERDIA_NASM_FLAGS} -o ${HDLOAD_BIN} ${CMAKE_SOURCE_DIR}/tests/hdload.asm
    DEPENDS ${CMAKE_SOURCE_DIR}/tests/hdload.asm
    COMMENT "NASM tests/hdload.asm"
    VERBATIM)
add_custom_target(loaders ALL DEPENDS ${MBR_BIN} ${PFSBOOT_BIN} ${HDLOAD_BIN})

# The font: tools/mkfont.py turns the text-drawn fonts/perdia8x16.txt into the 4096-byte table the kernel includes.
set(FONT_SOURCE ${CMAKE_SOURCE_DIR}/fonts/perdia8x16.txt)
set(FONT_BIN ${CMAKE_BINARY_DIR}/font.bin)
add_custom_command(
    OUTPUT ${FONT_BIN}
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkfont.py ${FONT_SOURCE} --out ${FONT_BIN}
    DEPENDS ${FONT_SOURCE} ${CMAKE_SOURCE_DIR}/tools/mkfont.py
    COMMENT "Font fonts/perdia8x16.txt"
    VERBATIM)

# The kernel: kernel/kernel.asm and the files it %includes (and the font, found in the build folder). NASM writes the
# list of included files to a .d file (-MD), so changing any of them rebuilds the kernel, and a map of the kernel's
# symbols (<name>.map), which the kernel.layout test reads. Two kernels are built: the
# normal one draws its terminal in graphics; the other (-DPERDIA_TEXT_CONSOLE) keeps VGA text mode, the fallback.
# PERDIA_TEXT_CONSOLE=ON puts the text one on the floppy.
option(PERDIA_TEXT_CONSOLE "Put the text-mode kernel (VGA mode 3) on build/perdia.img instead of the drawn terminal" OFF)
function(perdia_kernel name)
    set(out ${CMAKE_BINARY_DIR}/${name}.bin)
    add_custom_command(
        OUTPUT ${out}
        BYPRODUCTS ${CMAKE_BINARY_DIR}/${name}.map
        COMMAND ${NASM} ${PERDIA_NASM_FLAGS} -I ${CMAKE_SOURCE_DIR}/ -I ${CMAKE_BINARY_DIR}/
                -DPERDIA_VERSION=${PROJECT_VERSION} ${ARGN}
                --before "[map symbols ${CMAKE_BINARY_DIR}/${name}.map]"
                -MD ${CMAKE_BINARY_DIR}/${name}.d -o ${out} -l ${CMAKE_BINARY_DIR}/${name}.lst
                ${CMAKE_SOURCE_DIR}/kernel/kernel.asm
        DEPENDS ${CMAKE_SOURCE_DIR}/kernel/kernel.asm ${FONT_BIN}
        DEPFILE ${CMAKE_BINARY_DIR}/${name}.d
        COMMENT "NASM kernel/kernel.asm (${name})"
        VERBATIM)
endfunction()
perdia_kernel(kernel_gfx)
perdia_kernel(kernel_text -DPERDIA_TEXT_CONSOLE)
perdia_kernel(kernel_ps2cmos -DPERDIA_PS2_CMOS)      # the PS/2's CMOS layout on any machine, for tests/cmos_crc_test.py
perdia_kernel(kernel_rtcbin -DPERDIA_TEST_RTC_BINARY)  # the clock in binary, 12-hour mode, for the rtc.binary12 tests (kernel/drivers/cmos.inc)
perdia_kernel(kernel_nofpu -DPERDIA_NO_FPU)          # a machine with no FPU, for the fpu.none tests (kernel/proc/fpu.inc)
set(KERNEL_TEXT_BIN ${CMAKE_BINARY_DIR}/kernel_text.bin)
if(PERDIA_TEXT_CONSOLE)
    set(KERNEL_BIN ${KERNEL_TEXT_BIN})
    set(KERNEL_MAP ${CMAKE_BINARY_DIR}/kernel_text.map)
else()
    set(KERNEL_BIN ${CMAKE_BINARY_DIR}/kernel_gfx.bin)
    set(KERNEL_MAP ${CMAKE_BINARY_DIR}/kernel_gfx.map)
endif()

# The programs: each user/bin/<name>.asm is a flat binary in perdiaOS's executable format (docs/EXECUTABLE.md),
# built into build/bin/<name> and put on the floppy as /bin/<name> (BIN/<NAME> on the disk: FAT's 8.3 names).
#
# Programs that exist only for the tests (decided 2026-12-10, PLAN.md, "Manual pages") are not on the floppy a person
# gets: PERDIA_TEST_PROGRAMS names them, and PERDIA_TESTS_IMAGE (build/perdia_tests.img), like every other image
# made for a test, has them in /bin. The tests that run one boot that image.
set(PERDIA_TEST_PROGRAMS badcalls badord chello cmem desktest fbtest filetest forktest libbad libtest nolib polltest ptrtest
    ptytest readtest segv sigtest spin splittest ttytest uitest winflood wintest)
set(PERDIA_TEST_PROGRAM_ARGS)           # --file arguments of mkimage.py for them (and for the test libraries)
# The installer (step 11e, docs/INSTALL.md): its programs and the loaders it writes are on the system floppy and
# on the measuring floppy (below), not, not on the images made for the tests, which hold the tests' data and have no room for them (decided 2026-12-10); the
# tests of the installer boot build/perdia.img.
set(PERDIA_INSTALL_PROGRAMS fdisk mkfs fsck install)
# The desktop session's /bin/desk (step/desk, user/bin/desk.c) is with them: on the system floppy and the measuring
# floppy, not on the images made for the tests. There the desktop session starts a terminal window, as it does with no
# desk, so that /bin/desktest (the tests' stand-in for the desk) drives the server's half alone (desk.session,
# desk.pointer, desk.requests); the tests of the desk itself boot build/perdia.img (desk.bar ...).
set(PERDIA_SYSTEM_ONLY_PROGRAMS desk)
set(PERDIA_INSTALL_FILES)               # NAME=PATH, as PERDIA_PROGRAM_FILES: the installer's and the desk
# The applications (decided 2026-12-10, PLAN.md, "The system disk and the applications disk"): the games, the demos and
# the graphical extras are not on the system floppy; they are on the 1.44 MB pfs disk for drive B: (build/perdia_apps.img,
# tools/mkapps.py), which the system mounts on /apps. PERDIA_APPS_FILES lists them as NAME=PATH for that tool.
set(PERDIA_APPS_PROGRAMS snake life mandel demo fetch calc fcalc clock mines stack solitaire notes paint)
set(PERDIA_APPS_FILES)
set(PERDIA_PROF_PROGRAMS wmstat)        # measuring tools: on build/perdia_prof.img alone, not tests' and not the floppy's
set(PERDIA_TEST_DEPENDS)                # the files those arguments name, for the images' DEPENDS

# perdia_add_program(program path): put the program built at PATH in /bin (BIN/NAME on the disk: FAT's 8.3 names, or a
# long name that keeps its case when the name is longer than 8 characters), on the floppy or among the test programs.
macro(perdia_add_program program path)
    string(TOUPPER ${program} name)
    string(LENGTH ${program} name_length)
    if(name_length GREATER 8)           # too long for an 8.3 entry: a long name, which keeps its case (docs/DISK.md)
        set(name ${program})
    endif()
    if(${program} IN_LIST PERDIA_TEST_PROGRAMS)
        list(APPEND PERDIA_TEST_PROGRAM_ARGS --file BIN/${name}=${path})
        list(APPEND PERDIA_TEST_DEPENDS ${path})
    elseif(${program} IN_LIST PERDIA_APPS_PROGRAMS)
        list(APPEND PERDIA_APPS_FILES bin/${program}=${path})
    elseif(${program} IN_LIST PERDIA_INSTALL_PROGRAMS OR ${program} IN_LIST PERDIA_SYSTEM_ONLY_PROGRAMS)
        list(APPEND PERDIA_INSTALL_FILES BIN/${name}=${path})
    else()
        list(APPEND PERDIA_PROGRAM_FILES BIN/${name}=${path})
    endif()
endmacro()

file(GLOB PERDIA_PROGRAM_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/user/bin/*.asm)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(PERDIA_PROGRAM_FILES)
foreach(source IN LISTS PERDIA_PROGRAM_SOURCES)
    get_filename_component(program ${source} NAME_WE)
    set(program_bin ${CMAKE_BINARY_DIR}/bin/${program})
    add_custom_command(
        OUTPUT ${program_bin}
        COMMAND ${NASM} ${PERDIA_NASM_FLAGS} -I ${CMAKE_SOURCE_DIR}/ -I ${CMAKE_BINARY_DIR}/
                -MD ${program_bin}.d -o ${program_bin} -l ${program_bin}.lst ${source}
        DEPENDS ${source} ${FONT_BIN}
        DEPFILE ${program_bin}.d
        COMMENT "NASM user/bin/${program}.asm"
        VERBATIM)
    if(program IN_LIST PERDIA_PROF_PROGRAMS)    # the measuring floppy's alone (below, build/perdia_prof.img)
        set(WMSTAT_BIN ${program_bin})
        continue()
    endif()
    perdia_add_program(${program} ${program_bin})
endforeach()

# The measuring window server (user/wm/prof.inc; docs/SPEED.md): /bin/wm assembled with -DPERDIA_PROFILE. It and
# /bin/wmstat, which asks it for its numbers, are on the measuring floppy only, build/perdia_prof.img (below).
set(WM_PROF_BIN ${CMAKE_BINARY_DIR}/bin/wm_prof)
add_custom_command(
    OUTPUT ${WM_PROF_BIN}
    COMMAND ${NASM} ${PERDIA_NASM_FLAGS} -I ${CMAKE_SOURCE_DIR}/ -I ${CMAKE_BINARY_DIR}/ -DPERDIA_PROFILE
            -MD ${WM_PROF_BIN}.d -o ${WM_PROF_BIN} -l ${WM_PROF_BIN}.lst ${CMAKE_SOURCE_DIR}/user/bin/wm.asm
    DEPENDS ${CMAKE_SOURCE_DIR}/user/bin/wm.asm ${FONT_BIN}
    DEPFILE ${WM_PROF_BIN}.d
    COMMENT "NASM user/bin/wm.asm (measuring)"
    VERBATIM)

# The shared libraries: each user/lib/<name>.asm is a library in the same format (docs/LIBRARIES.md), built into
# build/lib/<name>.so and put on the floppy as /lib/<name>.so, where execve looks for the libraries programs import.
file(GLOB PERDIA_LIBRARY_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/user/lib/*.asm)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
foreach(source IN LISTS PERDIA_LIBRARY_SOURCES)
    get_filename_component(library ${source} NAME_WE)
    set(library_bin ${CMAKE_BINARY_DIR}/lib/${library}.so)
    add_custom_command(
        OUTPUT ${library_bin}
        COMMAND ${NASM} ${PERDIA_NASM_FLAGS} -I ${CMAKE_SOURCE_DIR}/
                -MD ${library_bin}.d -o ${library_bin} -l ${library_bin}.lst ${source}
        DEPENDS ${source}
        DEPFILE ${library_bin}.d
        COMMENT "NASM user/lib/${library}.asm"
        VERBATIM)
    string(TOUPPER ${library} name)
    # The two libraries that only the tests use (user/lib/libtest.asm, libbad.asm) are not on the floppy a person
    # gets: PERDIA_TESTS_IMAGE has them, and the tests that need them boot that image.
    if(library STREQUAL "libtest" OR library STREQUAL "libbad")
        list(APPEND PERDIA_TEST_PROGRAM_ARGS --file LIB/${name}.SO=${library_bin})
        list(APPEND PERDIA_TEST_DEPENDS ${library_bin})
    else()
        list(APPEND PERDIA_PROGRAM_FILES LIB/${name}.SO=${library_bin})
    endif()
endforeach()

# The programs written in C (user/bin/*.c), built with Open Watcom v2: the rules are in cmake/c.cmake (docs/C.md).
include(cmake/c.cmake)

# The sampled sounds (docs/SOUND.md): tools/mksound.py works each out from a formula, so no binary sound is kept in
# the repository. The system's own (/usr/share/sounds/system: what /bin/beep and the window server play) are on the
# floppy with the programs; ding.wav, a sample to play, is on the applications disk (/apps/share/sounds); the sounds
# only the tests play (usr/share/sounds/tests) are on the test images. Each spec is NAME=PATH, PATH being the sound's
# place on the disk it goes on.
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/sounds)
set(PERDIA_SOUNDS_SYSTEM sys_beep=usr/share/sounds/system/beep.wav sys_error=usr/share/sounds/system/error.wav
    sys_notify=usr/share/sounds/system/notify.wav)
set(PERDIA_SOUNDS_APPS ding=share/sounds/ding.wav)
set(PERDIA_SOUNDS_TESTS chirp=usr/share/sounds/tests/chirp.wav wide=usr/share/sounds/tests/wide.wav
    pair=usr/share/sounds/tests/pair.wav fast=usr/share/sounds/tests/fast.wav odd=usr/share/sounds/tests/odd.wav)
foreach(sound IN LISTS PERDIA_SOUNDS_SYSTEM PERDIA_SOUNDS_APPS PERDIA_SOUNDS_TESTS)
    string(REGEX REPLACE "=.*" "" sound_name ${sound})
    string(REGEX REPLACE "^[^=]*=" "" sound_path ${sound})
    set(sound_file ${CMAKE_BINARY_DIR}/sounds/${sound_name}.wav)
    add_custom_command(
        OUTPUT ${sound_file}
        COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mksound.py ${sound_name} ${sound_file}
        DEPENDS ${CMAKE_SOURCE_DIR}/tools/mksound.py
        COMMENT "Sound ${sound_name}.wav"
        VERBATIM)
    if(sound IN_LIST PERDIA_SOUNDS_APPS)
        list(APPEND PERDIA_APPS_FILES ${sound_path}=${sound_file})
    elseif(sound IN_LIST PERDIA_SOUNDS_TESTS)
        list(APPEND PERDIA_TEST_PROGRAM_ARGS --file ${sound_path}=${sound_file})
        list(APPEND PERDIA_TEST_DEPENDS ${sound_file})
    else()
        list(APPEND PERDIA_PROGRAM_FILES ${sound_path}=${sound_file})
    endif()
endforeach()

# The desktop's icons (docs/ICONS.md): tools/mkicon.py turns each text-drawn icons/NAME.txt into NAME.icn, which goes to
# /usr/share/icons on the floppy; NAME16.txt is the 16 x 16 version for the taskbar and the menu. build/icons.png is a
# contact sheet of them all on the dark background, to look at (the target icons_sheet, part of ALL). The icons are
# on the system floppy (PERDIA_ICON_ARGS, below) and on the test images (0.68.0: the window server draws them, and
# the files' tests' 129 empty files made the room).
file(GLOB PERDIA_ICON_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/icons/*.txt)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/icons)
set(PERDIA_ICON_FILES)
set(PERDIA_ICON_SPECS)
foreach(icon_source IN LISTS PERDIA_ICON_SOURCES)
    get_filename_component(icon_name ${icon_source} NAME_WE)
    set(icon_file ${CMAKE_BINARY_DIR}/icons/${icon_name}.icn)
    add_custom_command(
        OUTPUT ${icon_file}
        COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkicon.py ${icon_source} --out ${icon_file}
        DEPENDS ${icon_source} ${CMAKE_SOURCE_DIR}/tools/mkicon.py
        COMMENT "Icon ${icon_name}.icn"
        VERBATIM)
    list(APPEND PERDIA_ICON_FILES ${icon_file})
    list(APPEND PERDIA_ICON_SPECS usr/share/icons/${icon_name}.icn=${icon_file})
endforeach()
add_custom_command(
    OUTPUT ${CMAKE_BINARY_DIR}/icons.png
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkicon.py --sheet ${CMAKE_BINARY_DIR}/icons.png ${PERDIA_ICON_FILES}
    DEPENDS ${PERDIA_ICON_FILES} ${CMAKE_SOURCE_DIR}/tools/mkicon.py ${CMAKE_SOURCE_DIR}/lib/palette.inc
    COMMENT "Contact sheet build/icons.png"
    VERBATIM)
add_custom_target(icons_sheet ALL DEPENDS ${CMAKE_BINARY_DIR}/icons.png)

# A directory for /bin/files' tests (user/bin/files.asm shows up to 160 entries, names of up to 63 characters): 130
# files and one whose name is 57 characters, written here so that the repository holds none of them. They are on the
# test images (usr/share/files-tests). Decided 2026-12-10 (step/edit): the items are empty but item-99, the one files.many
# opens: an empty file takes no cluster on FAT, so the fixture costs the test images 3 KB, not 132 (they were full).
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/files-tests)
foreach(n RANGE 1 130)
    if(n EQUAL 99)
        file(WRITE ${CMAKE_BINARY_DIR}/files-tests/item-${n} "item ${n}\n")
    else()
        file(WRITE ${CMAKE_BINARY_DIR}/files-tests/item-${n} "")
    endif()
    list(APPEND PERDIA_TEST_PROGRAM_ARGS --file usr/share/files-tests/item-${n}=${CMAKE_BINARY_DIR}/files-tests/item-${n})
    list(APPEND PERDIA_TEST_DEPENDS ${CMAKE_BINARY_DIR}/files-tests/item-${n})
endforeach()
set(files_long_name a-file-whose-name-is-much-longer-than-thirty-one-chars.txt)
file(WRITE ${CMAKE_BINARY_DIR}/files-tests/${files_long_name} "a long name\n")
list(APPEND PERDIA_TEST_PROGRAM_ARGS --file usr/share/files-tests/${files_long_name}=${CMAKE_BINARY_DIR}/files-tests/${files_long_name})
list(APPEND PERDIA_TEST_DEPENDS ${CMAKE_BINARY_DIR}/files-tests/${files_long_name})

# The data of the tests that is no program (disk-tests/: the window server's test configurations, the network's, the
# launcher's manifests, the sound tests' tunes): on the test images, not on the floppy a person gets.
file(GLOB_RECURSE PERDIA_TEST_TREE_FILES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/disk-tests/*)
list(APPEND PERDIA_TEST_PROGRAM_ARGS --tree ${CMAKE_SOURCE_DIR}/disk-tests)
list(APPEND PERDIA_TEST_DEPENDS ${PERDIA_TEST_TREE_FILES})

# The files on the floppy: KERNEL.BIN, the programs, then everything under disk/ with its directories (mkimage
# --tree); disk/dev/ is the empty mount point for /dev. PERDIA_DISK_FILES lists them as NAME=PATH for the tests (names
# as in disk/).
file(GLOB_RECURSE PERDIA_TREE_FILES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/disk/*)
# The hard disk's loaders, the installer's data (/bin/install writes them: docs/INSTALL.md): /boot/mbr.bin, the MBR's
# code, and /boot/pfsboot.bin, the partition's boot block and second stage (docs/BOOT.md).
list(APPEND PERDIA_INSTALL_FILES BOOT/MBR.BIN=${MBR_BIN} BOOT/PFSBOOT.BIN=${PFSBOOT_BIN})
set(PERDIA_DISK_FILES KERNEL.BIN=${KERNEL_BIN} ${PERDIA_PROGRAM_FILES})
set(PERDIA_DISK_DEPENDS ${KERNEL_BIN})
set(PERDIA_PROGRAM_ARGS)
foreach(spec IN LISTS PERDIA_PROGRAM_FILES)
    string(REGEX REPLACE "^[^=]*=" "" program_bin ${spec})
    list(APPEND PERDIA_DISK_DEPENDS ${program_bin})
    list(APPEND PERDIA_PROGRAM_ARGS --file ${spec})
endforeach()
set(PERDIA_INSTALL_ARGS)
foreach(spec IN LISTS PERDIA_INSTALL_FILES)
    string(REGEX REPLACE "^[^=]*=" "" install_file ${spec})
    list(APPEND PERDIA_DISK_FILES ${spec})
    list(APPEND PERDIA_DISK_DEPENDS ${install_file})
    list(APPEND PERDIA_INSTALL_ARGS --file ${spec})
endforeach()
foreach(path IN LISTS PERDIA_TREE_FILES)
    file(RELATIVE_PATH rel ${CMAKE_SOURCE_DIR}/disk ${path})
    if(rel MATCHES "(^|/)[.]")
        continue()
    endif()
    list(APPEND PERDIA_DISK_FILES ${rel}=${path})
    list(APPEND PERDIA_DISK_DEPENDS ${path})
endforeach()
set(PERDIA_ICON_ARGS)
foreach(spec IN LISTS PERDIA_ICON_SPECS)
    list(APPEND PERDIA_DISK_FILES ${spec})
    list(APPEND PERDIA_ICON_ARGS --file ${spec})
endforeach()
list(APPEND PERDIA_TEST_PROGRAM_ARGS ${PERDIA_ICON_ARGS})
list(APPEND PERDIA_DISK_DEPENDS ${PERDIA_ICON_FILES})
set(PERDIA_DISK_ARGS)
foreach(spec IN LISTS PERDIA_DISK_FILES)
    list(APPEND PERDIA_DISK_ARGS --file ${spec})
endforeach()

# The floppy image: one 720 KB FAT12 disk for every machine (PLAN.md, "Disks"; docs/DISK.md).
set(PERDIA_IMAGE ${CMAKE_BINARY_DIR}/perdia.img)
add_custom_command(
    OUTPUT ${PERDIA_IMAGE}
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkimage.py --boot ${BOOT_BIN} --out ${PERDIA_IMAGE}
            --file KERNEL.BIN=${KERNEL_BIN} ${PERDIA_PROGRAM_ARGS} ${PERDIA_INSTALL_ARGS} ${PERDIA_ICON_ARGS}
            --tree ${CMAKE_SOURCE_DIR}/disk
    DEPENDS ${BOOT_BIN} ${CMAKE_SOURCE_DIR}/tools/mkimage.py ${PERDIA_DISK_DEPENDS}
    COMMENT "Image build/perdia.img"
    VERBATIM)
# The same floppy with the text-mode kernel, for the test that keeps the fallback working.
set(PERDIA_TEXT_IMAGE ${CMAKE_BINARY_DIR}/perdia_text.img)
add_custom_command(
    OUTPUT ${PERDIA_TEXT_IMAGE}
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkimage.py --boot ${BOOT_BIN} --out ${PERDIA_TEXT_IMAGE}
            --file KERNEL.BIN=${KERNEL_TEXT_BIN} ${PERDIA_PROGRAM_ARGS} ${PERDIA_TEST_PROGRAM_ARGS} --tree ${CMAKE_SOURCE_DIR}/disk
    DEPENDS ${BOOT_BIN} ${CMAKE_SOURCE_DIR}/tools/mkimage.py ${KERNEL_TEXT_BIN} ${PERDIA_DISK_DEPENDS} ${PERDIA_TEST_DEPENDS}
    COMMENT "Image build/perdia_text.img"
    VERBATIM)
# The same floppy with a kernel that takes the PS/2's CMOS layout (its CRC at 32h-33h) on QEMU too.
set(PERDIA_PS2CMOS_IMAGE ${CMAKE_BINARY_DIR}/perdia_ps2cmos.img)
add_custom_command(
    OUTPUT ${PERDIA_PS2CMOS_IMAGE}
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkimage.py --boot ${BOOT_BIN} --out ${PERDIA_PS2CMOS_IMAGE}
            --file KERNEL.BIN=${CMAKE_BINARY_DIR}/kernel_ps2cmos.bin ${PERDIA_PROGRAM_ARGS} ${PERDIA_TEST_PROGRAM_ARGS} --tree ${CMAKE_SOURCE_DIR}/disk
    DEPENDS ${BOOT_BIN} ${CMAKE_SOURCE_DIR}/tools/mkimage.py ${CMAKE_BINARY_DIR}/kernel_ps2cmos.bin ${PERDIA_DISK_DEPENDS} ${PERDIA_TEST_DEPENDS}
    COMMENT "Image build/perdia_ps2cmos.img"
    VERBATIM)
# The same floppy with a kernel that sets the clock to binary and 12-hour mode at start (the rtc.binary12 test).
set(PERDIA_RTCBIN_IMAGE ${CMAKE_BINARY_DIR}/perdia_rtcbin.img)
add_custom_command(
    OUTPUT ${PERDIA_RTCBIN_IMAGE}
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkimage.py --boot ${BOOT_BIN} --out ${PERDIA_RTCBIN_IMAGE}
            --file KERNEL.BIN=${CMAKE_BINARY_DIR}/kernel_rtcbin.bin ${PERDIA_PROGRAM_ARGS} ${PERDIA_TEST_PROGRAM_ARGS} --tree ${CMAKE_SOURCE_DIR}/disk
    DEPENDS ${BOOT_BIN} ${CMAKE_SOURCE_DIR}/tools/mkimage.py ${CMAKE_BINARY_DIR}/kernel_rtcbin.bin ${PERDIA_DISK_DEPENDS} ${PERDIA_TEST_DEPENDS}
    COMMENT "Image build/perdia_rtcbin.img"
    VERBATIM)
# The same floppy with the programs that exist only for the tests in /bin and the test libraries in /lib (libtest.so,
# libbad.so: docs/LIBRARIES.md): the image the tests that run those programs boot. Every other image made for a test
# has them too; only perdia.img, the floppy a person gets, has not.
set(PERDIA_TESTS_IMAGE ${CMAKE_BINARY_DIR}/perdia_tests.img)
add_custom_command(
    OUTPUT ${PERDIA_TESTS_IMAGE}
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkimage.py --boot ${BOOT_BIN} --out ${PERDIA_TESTS_IMAGE}
            --file KERNEL.BIN=${KERNEL_BIN} ${PERDIA_PROGRAM_ARGS} ${PERDIA_TEST_PROGRAM_ARGS} --tree ${CMAKE_SOURCE_DIR}/disk
    DEPENDS ${BOOT_BIN} ${CMAKE_SOURCE_DIR}/tools/mkimage.py ${PERDIA_DISK_DEPENDS} ${PERDIA_TEST_DEPENDS}
    COMMENT "Image build/perdia_tests.img"
    VERBATIM)
# The same floppy with a kernel that does not look for the FPU and behaves as on a machine without one (QEMU's CPU
# always has an FPU; with the EM bit set its FPU instructions trap as an empty socket's would).
set(PERDIA_NOFPU_IMAGE ${CMAKE_BINARY_DIR}/perdia_nofpu.img)
add_custom_command(
    OUTPUT ${PERDIA_NOFPU_IMAGE}
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkimage.py --boot ${BOOT_BIN} --out ${PERDIA_NOFPU_IMAGE}
            --file KERNEL.BIN=${CMAKE_BINARY_DIR}/kernel_nofpu.bin ${PERDIA_PROGRAM_ARGS} ${PERDIA_TEST_PROGRAM_ARGS} --tree ${CMAKE_SOURCE_DIR}/disk
    DEPENDS ${BOOT_BIN} ${CMAKE_SOURCE_DIR}/tools/mkimage.py ${CMAKE_BINARY_DIR}/kernel_nofpu.bin ${PERDIA_DISK_DEPENDS} ${PERDIA_TEST_DEPENDS}
    COMMENT "Image build/perdia_nofpu.img"
    VERBATIM)
# The measuring floppy (docs/SPEED.md): the same with the measuring window server as /bin/wm, and /bin/wmstat. It has
# the installer too (decided 2026-12-10), so the measuring system can be installed on a hard disk and measured there.
set(PERDIA_PROF_IMAGE ${CMAKE_BINARY_DIR}/perdia_prof.img)
set(PERDIA_PROF_ARGS ${PERDIA_PROGRAM_ARGS})
list(TRANSFORM PERDIA_PROF_ARGS REPLACE "^BIN/WM=.*$" "BIN/WM=${WM_PROF_BIN}")
add_custom_command(
    OUTPUT ${PERDIA_PROF_IMAGE}
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkimage.py --boot ${BOOT_BIN} --out ${PERDIA_PROF_IMAGE}
            --file KERNEL.BIN=${KERNEL_BIN} ${PERDIA_PROF_ARGS} ${PERDIA_INSTALL_ARGS} --file BIN/WMSTAT=${WMSTAT_BIN}
            --tree ${CMAKE_SOURCE_DIR}/disk
    DEPENDS ${BOOT_BIN} ${CMAKE_SOURCE_DIR}/tools/mkimage.py ${PERDIA_DISK_DEPENDS} ${WM_PROF_BIN} ${WMSTAT_BIN}
    COMMENT "Image build/perdia_prof.img"
    VERBATIM)
# The same floppy with a time zone (lib/tz.inc: /etc/TZ), for the tests of date, the bar and the clock: Central
# European Time with its daylight saving time, and Australian Eastern Time, whose summer is the year's turn.
foreach(zone cet aest julian west)
    set(PERDIA_TZ_${zone}_IMAGE ${CMAKE_BINARY_DIR}/perdia_tz_${zone}.img)
    add_custom_command(
        OUTPUT ${PERDIA_TZ_${zone}_IMAGE}
        COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkimage.py --boot ${BOOT_BIN} --out ${PERDIA_TZ_${zone}_IMAGE}
                --file KERNEL.BIN=${KERNEL_BIN} ${PERDIA_PROGRAM_ARGS} ${PERDIA_TEST_PROGRAM_ARGS} --file etc/TZ=${CMAKE_SOURCE_DIR}/tests/tz/${zone}
                --tree ${CMAKE_SOURCE_DIR}/disk
        DEPENDS ${BOOT_BIN} ${CMAKE_SOURCE_DIR}/tools/mkimage.py ${CMAKE_SOURCE_DIR}/tests/tz/${zone} ${PERDIA_DISK_DEPENDS} ${PERDIA_TEST_DEPENDS}
        COMMENT "Image build/perdia_tz_${zone}.img"
        VERBATIM)
endforeach()
# Every source file belongs to the image target, so an IDE (CLion) knows which target each file is part of. The
# build itself needs no list: NASM's depfiles say what each binary includes.
file(GLOB_RECURSE PERDIA_SOURCE_FILES CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/boot/*.asm
    ${CMAKE_SOURCE_DIR}/kernel/*.asm ${CMAKE_SOURCE_DIR}/kernel/*.inc
    ${CMAKE_SOURCE_DIR}/lib/*.inc
    ${CMAKE_SOURCE_DIR}/user/*.asm ${CMAKE_SOURCE_DIR}/user/*.inc
    ${CMAKE_SOURCE_DIR}/tools/*.py ${CMAKE_SOURCE_DIR}/tools/*.sh
    ${CMAKE_SOURCE_DIR}/tests/*.py
    ${CMAKE_SOURCE_DIR}/disk/* ${CMAKE_SOURCE_DIR}/disk-apps/* ${CMAKE_SOURCE_DIR}/disk-tests/* ${CMAKE_SOURCE_DIR}/fonts/*
    ${CMAKE_SOURCE_DIR}/machines/*.cfg ${CMAKE_SOURCE_DIR}/machines/*.md
    ${CMAKE_SOURCE_DIR}/docs/*.md)
# The top level's documents by a plain GLOB: GLOB_RECURSE on the top level would walk .claude/worktrees, the working
# copies of other branches, and make CMake configure again whenever one of them changed.
file(GLOB PERDIA_TOP_DOCS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/*.md)
list(APPEND PERDIA_SOURCE_FILES ${PERDIA_TOP_DOCS})
# The pfs floppies for the tests of the kernel's pfs driver (tests/pfs_floppy.py): a 1.44 MB pfs volume with no MBR,
# made from a tree of hard cases, for drive B:, and two copies whose superblocks the kernel must refuse.
set(PFS_FLOPPY ${CMAKE_BINARY_DIR}/pfs_floppy.img)
set(PFS_FLOPPY_BAD ${CMAKE_BINARY_DIR}/pfs_floppy_bad.img)
set(PFS_FLOPPY_BAD_MAGIC ${CMAKE_BINARY_DIR}/pfs_floppy_bad_magic.img)
add_custom_command(
    OUTPUT ${PFS_FLOPPY} ${PFS_FLOPPY_BAD} ${PFS_FLOPPY_BAD_MAGIC}
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/pfs_floppy.py --out ${PFS_FLOPPY} --bad ${PFS_FLOPPY_BAD}
            --bad-magic ${PFS_FLOPPY_BAD_MAGIC}
    DEPENDS ${CMAKE_SOURCE_DIR}/tests/pfs_floppy.py ${CMAKE_SOURCE_DIR}/tools/mkpfs.py ${CMAKE_SOURCE_DIR}/tools/pfs.py
    COMMENT "Image build/pfs_floppy.img"
    VERBATIM)
# The applications disk (docs/DISK.md): the 1.44 MB pfs floppy for drive B:, which /etc/rc mounts on /apps. Its tree
# (disk-apps/: manifests, manual pages, fcalc's files, a tune) and the programs and the sample sound listed in
# PERDIA_APPS_FILES. The tests that run an application boot with it in drive B: (BOOT_TEST below).
set(PERDIA_APPS_IMAGE ${CMAKE_BINARY_DIR}/perdia_apps.img)
file(GLOB_RECURSE PERDIA_APPS_TREE_FILES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/disk-apps/*)
set(PERDIA_APPS_ARGS)
set(PERDIA_APPS_DEPENDS)
foreach(spec IN LISTS PERDIA_APPS_FILES)
    string(REGEX REPLACE "^[^=]*=" "" apps_file ${spec})
    list(APPEND PERDIA_APPS_ARGS --file ${spec})
    list(APPEND PERDIA_APPS_DEPENDS ${apps_file})
endforeach()
add_custom_command(
    OUTPUT ${PERDIA_APPS_IMAGE}
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkapps.py --out ${PERDIA_APPS_IMAGE}
            --tree ${CMAKE_SOURCE_DIR}/disk-apps ${PERDIA_APPS_ARGS}
    DEPENDS ${CMAKE_SOURCE_DIR}/tools/mkapps.py ${CMAKE_SOURCE_DIR}/tools/mkpfs.py ${CMAKE_SOURCE_DIR}/tools/pfs.py
            ${PERDIA_APPS_TREE_FILES} ${PERDIA_APPS_DEPENDS}
    COMMENT "Image build/perdia_apps.img"
    VERBATIM)
# The test copy of the applications disk: the same, with the programs for the tests that the test floppy has no room
# for (decided 2026-12-10, step minesweeper: build/perdia_tests.img had 1 KB free): /apps/bin/cuitest, the test of
# the C headers (tests/c/cuitest.c). A test boots it in drive B: in place of the applications disk.
set(PERDIA_APPS_TESTS_IMAGE ${CMAKE_BINARY_DIR}/perdia_apps_tests.img)
add_custom_command(
    OUTPUT ${PERDIA_APPS_TESTS_IMAGE}
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkapps.py --out ${PERDIA_APPS_TESTS_IMAGE}
            --tree ${CMAKE_SOURCE_DIR}/disk-apps ${PERDIA_APPS_ARGS} --file bin/cuitest=${PERDIA_C_CUITEST}
    DEPENDS ${CMAKE_SOURCE_DIR}/tools/mkapps.py ${CMAKE_SOURCE_DIR}/tools/mkpfs.py ${CMAKE_SOURCE_DIR}/tools/pfs.py
            ${PERDIA_APPS_TREE_FILES} ${PERDIA_APPS_DEPENDS} ${PERDIA_C_CUITEST}
    COMMENT "Image build/perdia_apps_tests.img"
    VERBATIM)
add_custom_target(image ALL DEPENDS ${PERDIA_APPS_TESTS_IMAGE} ${PERDIA_APPS_IMAGE} ${PERDIA_IMAGE} ${PERDIA_PROF_IMAGE} ${PERDIA_TZ_cet_IMAGE} ${PERDIA_TZ_aest_IMAGE} ${PERDIA_TZ_julian_IMAGE} ${PERDIA_TZ_west_IMAGE} ${PERDIA_TESTS_IMAGE} ${PERDIA_TEXT_IMAGE} ${PERDIA_PS2CMOS_IMAGE} ${PERDIA_RTCBIN_IMAGE} ${PERDIA_NOFPU_IMAGE} ${PFS_FLOPPY} SOURCES ${PERDIA_SOURCE_FILES})

# The short check.
enable_testing()
add_test(NAME repo.sizes COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/check_sizes.py ${CMAKE_SOURCE_DIR})
add_test(NAME repo.asm_conventions COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/check_asm.py ${CMAKE_SOURCE_DIR})
# Every copy_from_user in the kernel tests its failure or is marked as safe with zeros (REVIEW.md, F-01).
add_test(NAME repo.user_copy COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/check_user_copy.py ${CMAKE_SOURCE_DIR})
# The kernel's .bss ends at least STACK_SIZE bytes below STACK_TOP, from NASM's map of the built kernel.
add_test(NAME kernel.layout COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/check_layout.py ${KERNEL_MAP})
# The manual's pages and the rule that every program, and every file of /etc that a person edits, has one (CLAUDE.md).
# The system floppy keeps at least 64 KB free (PLAN.md, "The system disk and the applications disk"; docs/DISK.md).
add_test(NAME disk.system_room COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/check_room.py ${PERDIA_IMAGE} 65536)
add_test(NAME repo.manpages COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/man_test.py ${CMAKE_SOURCE_DIR})
add_test(NAME repo.font COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/font_test.py)
add_test(NAME repo.icons COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/icons_test.py ${CMAKE_SOURCE_DIR})
# The key names of configuration files (lib/conf_keys.inc) are the keyboard driver's key codes.
add_test(NAME repo.cmos_crc COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/cmos_crc_test.py)
add_test(NAME repo.shots COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/capture_media.py --check
         ${CMAKE_SOURCE_DIR}/docs/media/shots.cfg)
# A C program's PEX header against the linker's map (tests/c/pextest.c, built by cmake/c.cmake; docs/C.md).
add_test(NAME repo.c_pex COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/c_pex_test.py --pex ${PERDIA_C_PEXTEST}
         --map ${CMAKE_BINARY_DIR}/c/pextest/pextest.map --exports ${CMAKE_SOURCE_DIR}/user/libc/exports.inc --stack 1536)
add_test(NAME repo.conf_keys COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/conf_keys_test.py)
# Every built program and library is exactly the text and data its header says (tests/pex_sizes_test.py).
add_test(NAME repo.pex_sizes COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/pex_sizes_test.py ${CMAKE_BINARY_DIR})
# libtext's gap buffer and history, built with the host's C compiler and checked against a plain array
# (tests/textbuf_test.py, tests/c/textbuf_host.c).
add_test(NAME repo.textbuf COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/textbuf_test.py ${CMAKE_SOURCE_DIR})
if(MDIR)
    add_test(NAME image.fat12 COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/image_test.py
             --image ${PERDIA_IMAGE} --label PERDIAOS ${PERDIA_DISK_ARGS})
else()
    message(WARNING "mdir (mtools) not found: the image.fat12 test is skipped")
endif()
# The perdia file system's host tools (docs/PFS.md): mkpfs makes the PS/2's 112 MB disk, and images from disk/ and
# from a tree of hard cases, which pfs_ls reads back whole; fsck_pfs finds images broken on purpose, one way at a
# time, and repairs what it can.
foreach(pfs_test mkfs roundtrip fsck backup)
    add_test(NAME pfs.${pfs_test} COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/pfs_test.py ${pfs_test}
             --tree ${CMAKE_SOURCE_DIR}/disk)
endforeach()
# The test floppy of the kernel's pfs tests (below) is a whole-device volume with no MBR: fsck finds it clean, and
# all of the 1.44 MB disk's 2880 sectors in it (1440 blocks).
add_test(NAME pfs.floppy_image COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/fsck_pfs.py ${PFS_FLOPPY}
         --partition 0)
set_tests_properties(pfs.floppy_image PROPERTIES PASS_REGULAR_EXPRESSION ": clean, [0-9]+/[0-9]+ inodes, [0-9]+/1440 blocks")
if(QEMU)
    # The boot tests start with the applications disk in drive B: (mounted on /apps by /etc/rc), as a person's machine
    # has it; a test that wants another disk there gives its own --floppy-b after these arguments (and /etc/rc has
    # mounted it on /apps: the tests of pfs unmount it first), and one that wants none uses BOOT_TEST_NO_B.
    set(BOOT_TEST_NO_B Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/boot_test.py --qemu ${QEMU} --image ${PERDIA_IMAGE}
        --kernel-map ${KERNEL_MAP})
    set(BOOT_TEST ${BOOT_TEST_NO_B} --floppy-b ${PERDIA_APPS_IMAGE})
    # The login screen (/bin/login, decided 2026-12-10): the first Alt+F7 shows it; these steps wait for its card's
    # border (colour 8 at 300,104) and log in with Enter (the floppy's user has no password). The shell's "wm" starts
    # the window server with no login screen.
    set(LOGIN_ENTER --pixel "300,104=8" --keys "{ret}")
    if(PERDIA_TEXT_CONSOLE)
        list(APPEND BOOT_TEST --text-mode)
        list(APPEND BOOT_TEST_NO_B --text-mode)
    endif()
    # The tests that read the data of the tests (disk-tests/: wm-tests, net-tests, launch-tests, files-tests, the sound
    # tests' tunes) boot the test image, which has it; the floppy a person gets has not (PLAN.md, "The system disk and
    # the applications disk").
    set(BOOT_TEST_DATA ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE})
    add_test(NAME boot.kernel COMMAND ${BOOT_TEST}
             --expect "perdiaOS boot" --expect "kernel loaded" --expect "perdiaOS kernel ${PROJECT_VERSION}"
             --expect "$ " --screen "perdiaOS kernel ${PROJECT_VERSION}")
    add_test(NAME boot.chain COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/chain_test.py
             --qemu ${QEMU} --boot ${BOOT_BIN} --kernel ${KERNEL_BIN} --expect "perdiaOS kernel ${PROJECT_VERSION}")
    # A KERNEL.BIN whose FAT chain never ends, or leads to cluster 0 or past the volume's end: the boot sector stops
    # with its message instead of loading on into the video memory and the ROMs (boot/boot.asm; tests/chain_test.py).
    foreach(chain_case loop zero past_end)
        add_test(NAME boot.chain_${chain_case} COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/chain_test.py
                 --case ${chain_case} --qemu ${QEMU} --boot ${BOOT_BIN} --kernel ${KERNEL_BIN}
                 --expect "perdiaOS boot" --expect "bad KERNEL.BIN")
    endforeach()
    # The hard disk's boot (docs/BOOT.md): a disk made on the host, no floppy, booted through the MBR, the boot block
    # and the second stage to the kernel's banner ("boot drive 80h"), and each loader's message on a damaged disk.
    foreach(hd_case kernel ps2_geometry load no_active not_bootable read_error no_stage2 not_pfs no_kernel not_file
            bad_inode bad_pointer bad_indirect bad_dir)
        add_test(NAME boot.hd_${hd_case} COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/hdboot_test.py ${hd_case}
                 --qemu ${QEMU} --mbr ${MBR_BIN} --pfsboot ${PFSBOOT_BIN} --kernel ${KERNEL_BIN} --hdload ${HDLOAD_BIN}
                 --image ${PERDIA_IMAGE})
    endforeach()
    # The shell, typed on COM1. help lists every command, or explains one; case does not matter; mistakes are reported
    # as a UNIX shell reports them.
    add_test(NAME shell.help COMMAND ${BOOT_TEST}
             --expect "$ " --send "help\\r" --expect "Commands:" --expect "help" --expect "clear" --expect "echo"
             --expect "uname" --expect "free" --expect "reboot" --expect "Keys:"
             --expect "$ " --send "HELP free\\r" --expect "  free      show the memory"
             --expect "$ " --send "help nope\\r" --expect "sh: nope: not a shell command; see: man nope"
             --screen "sh: nope: not a shell command; see: man nope"
             --expect "$ " --send "help\\r" --expect "man NAME explains a program, man -k WORD finds one")
    # The manual (PLAN.md, "Manual pages"; /bin/man, user/bin/man.c): a page by name or by section, piped whole; a
    # name in two sections is found in section 1 first; a page that is not there; the search of the NAME lines.
    add_test(NAME man.page COMMAND ${BOOT_TEST}
             --expect "$ " --send "man man | cat\\r" --expect "NAME\\r\\n    man - show a manual page, or search the pages' descriptions\\r\\n"
             --expect "    man -k WORD\\r\\n" --expect "SEE ALSO\\r\\n    intro(7), sh(1)\\r\\n$ "
             --send "man 5 rc | cat\\r" --expect "    rc - the commands that run when the system starts\\r\\n" --expect "$ "
             --send "man rc | cat\\r" --expect "    rc - the commands that run when the system starts\\r\\n" --expect "$ "
             --send "man wm.conf | cat\\r" --expect "    wm.conf - the desktop's settings and key bindings\\r\\n" --expect "$ "
             --send "man TZ | head\\r" --expect "    TZ - the time zone\\r\\n" --expect "$ ")
    add_test(NAME man.missing COMMAND ${BOOT_TEST}
             --expect "$ " --send "man nope\\r" --expect "man: no page for nope\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n1\\r\\n$ "
             --send "man 1 rc\\r" --expect "man: no page for rc\\r\\n$ "
             --send "man ls\\r" --expect "ls is a command of the shell: see sh(1)\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ "
             --send "man 7 man\\r" --expect "man: no page for man\\r\\n$ "
             --send "man ../etc/rc\\r" --expect "man: no page for ../etc/rc\\r\\n$ "
             --send "man\\r" --expect "usage: man [SECTION] NAME  or  man -k WORD\\r\\n$ "
             --send "man man | cat\\r" --expect "SEE ALSO" --expect "$ " --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ ")
    add_test(NAME man.search COMMAND ${BOOT_TEST}
             --expect "$ " --send "man -k MANUAL\\r" --expect "man(1) - show a manual page, or search the pages' descriptions\\r\\n$ "
             --send "man -k CHART\\r" --expect "colours(5) - a chart of the terminal's sixteen colours\\r\\n$ "
             --send "man -k perdiaos\\r" --expect "intro(7) - perdiaOS in a page, and where to start\\r\\n"
             --expect "demo(1) - a guided tour of perdiaOS\\r\\n$ "
             --send "man -k zzzqq\\r" --expect "man: nothing appropriate for zzzqq\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n1\\r\\n$ ")
    # On a terminal a page comes a screen at a time: the first screen, the prompt, Space for the next screen, q to
    # stop (the keys are read with the terminal's echo off, and it is put back before the prompt).
    add_test(NAME man.pager COMMAND ${BOOT_TEST}
             --expect "$ " --send "man sh\\r" --expect "    sh - the command shell and its built-in commands\\r\\n" --expect "-- more (Space, Enter, q) --"
             --no-screen "SEE ALSO" --send " " --expect "SEE ALSO\\r\\n    man(1), keys(7), rc(5), intro(7), apps(7)\\r\\n$ "
             --send "man sh\\r" --expect "-- more (Space, Enter, q) --" --send "q" --expect "$ "
             --send "echo typed\\r" --expect "\\r\\ntyped\\r\\n$ ")
    add_test(NAME shell.errors COMMAND ${BOOT_TEST}
             --expect "$ " --send "nope now\\r" --expect "sh: nope: command not found"
             --expect "$ " --send "/help\\r" --expect "sh: /help: command not found"
             --expect "$ " --send "   \\r" --expect "$ " --send "  echo  hi  there\\r" --expect "hi  there")
    # uname reports the system and, from the FLAGS register, the CPU (QEMU's is a 486: i386 and later look alike).
    add_test(NAME shell.uname COMMAND ${BOOT_TEST}
             --expect "$ " --send "uname\\r" --expect "perdiaOS"
             --expect "$ " --send "uname -r\\r" --expect "${PROJECT_VERSION}"
             --expect "$ " --send "uname -a\\r" --expect "perdiaOS perdia ${PROJECT_VERSION} #1 i386"
             --expect "$ " --send "uname -x\\r" --expect "uname: unknown option")
    # free, from sysinfo: QEMU's 1 MB has 639 KB below 640 KB (its BIOS keeps 1 KB) and none above 1 MB; the free
    # memory below 1 MB is the 384 KB from 20000h to the process area less the shell's block (a few KB: its exact size
    # is not checked, so a change to the shell does not break the test); no shared library is loaded. The PS/2's
    # 2 MB have 1024 KB above 1 MB, all free but the storage segment and the block cache (docs/STORAGE.md: about 330 KB).
    add_test(NAME shell.free COMMAND ${BOOT_TEST} --memory 1
             --expect "$ " --send "free\\r" --expect "total" --expect "Mem:             639         3"
             --expect "High:              0           0\\r\\nShared:            0")
    add_test(NAME shell.free_2mb COMMAND ${BOOT_TEST}
             --expect "$ " --send "free\\r" --same "high=(High: +1024 +6[0-9][0-9])\\r\\n")
    # clear writes ESC [2J ESC [H: the kernel's ANSI reader clears the screen; the bytes also reach COM1.
    add_test(NAME shell.clear COMMAND ${BOOT_TEST}
             --expect "$ " --screen "perdiaOS kernel" --send "clear\\r" --expect "\\x1b[2J\\x1b[H" --expect "$ "
             --no-screen "perdiaOS kernel")
    # ANSI colours reach the screen: the banner's ESC [1m makes it bright white (0Fh) in the cell grid's attribute
    # bytes, ESC [0m sets the next line back to grey (07h), and the sequences themselves never show as text.
    add_test(NAME tty.ansi COMMAND ${BOOT_TEST}
             --expect "$ " --screen-attr "perdiaOS kernel=0F" --screen-attr "boot drive=07"
             --no-screen "[1m" --no-screen "[0m")
    # /bin/fetch (docs/PROGRAMS.md): the logo and the system's lines beside it, the values from uname, sysinfo and
    # /lib (every library there: docs/LIBRARIES.md); the labels bright cyan (0Eh), the values grey (07h), the palette's swatches in their colours (a block of
    # bright red, 09h, and the logo's top in bright cyan).
    add_test(NAME fetch.run COMMAND ${BOOT_TEST}
             --expect "$ " --send "fetch\\r" --expect "perdiaOS ${PROJECT_VERSION}" --expect "${PROJECT_VERSION} #1, 286 protected mode"
             --expect "Intel 80386 or later, run as a 286" --expect " KB / 639 KB" --expect "/bin/sh"
             --expect "tiling, Hyprland-style" --expect "VGA 640x480, 16 colours"
             --expect "libc libgfx libui libwin"
             --expect "$ " --screen-attr "root=0E" --screen-attr "Kernel:=0E" --screen-attr "perdiaOS ${PROJECT_VERSION}=07"
             --screen-attr "Processes:=0E" --screen "Processes: 2")
    # The keyboard: typing, Backspace, Esc and Up (the last line again).
    add_test(NAME shell.keyboard COMMAND ${BOOT_TEST}
             --expect "$ " --keys "unamx\\be -r\\r" --expect "${PROJECT_VERSION}"
             --expect "$ " --keys "junk{esc}echo one\\r" --expect "one"
             --expect "$ " --keys "{up}\\r" --expect "one" --screen "$ echo one")
    # The keyboard driver (kernel/drivers/kbd.inc): Shift; Caps Lock, which swaps the case of letters only; Ctrl+C
    # abandons the line (^C), Ctrl+U clears it; Ctrl+Alt+F2 (a terminal-switch key, step 12) types nothing.
    add_test(NAME kbd.modifiers COMMAND ${BOOT_TEST}
             --expect "$ " --keys "echo Shift!\\r" --expect "\\r\\nShift!\\r\\n"
             --expect "$ " --keys "{caps_lock}echo caps 1 Up\\r{caps_lock}" --expect "\\r\\nCAPS 1 uP\\r\\n"
             --expect "$ " --keys "echo no{ctrl+c}" --expect "no^C\\r\\n$ "
             --keys "junk{ctrl+u}echo a{ctrl+alt+f2}b\\r" --expect "\\r\\nab\\r\\n"
             --screen "CAPS 1 uP")
    # Num Lock (QEMU's BIOS leaves it off): the keypad gives digits while it is on and cursor keys while it is off
    # (keypad 4 is Left), Shift turns it round for a key (Shift+keypad 4 with Num Lock on is Left), keypad . is "."
    # or Delete; Scroll Lock types nothing.
    add_test(NAME kbd.num_lock COMMAND ${BOOT_TEST}
             --expect "$ " --keys "echo 1{kp_2}{num_lock}{kp_2}{kp_3}{num_lock}x{kp_4}y\\r" --expect "\\r\\n123yx\\r\\n"
             --expect "$ " --keys "echo {num_lock}{kp_0}z{shift+kp_4}{kp_decimal}{scroll_lock}{kp_9}\\r"
             --expect "\\r\\n0.9z\\r\\n"
             --expect "$ " --keys "{num_lock}echo ab{kp_4}{kp_decimal}\\r" --expect "\\r\\na\\r\\n")
    # Ctrl+Alt+Delete restarts the machine, warm, and perdiaOS comes back.
    add_test(NAME kbd.ctrl_alt_delete COMMAND ${BOOT_TEST} --allow-reboot
             --expect "$ " --keys "{ctrl+alt+delete}" --expect "perdiaOS boot" --expect "perdiaOS kernel" --expect "$ ")
    # Line editing from the keyboard: Left, Home, End, Delete and Backspace in the middle of the line; the screen
    # shows the edited line; Up then edits the history.
    add_test(NAME console.editing COMMAND ${BOOT_TEST}
             --expect "$ " --keys "echo ac{left}b\\r" --expect "\\r\\nabc\\r\\n"
             --expect "$ " --keys "cho 2{home}e{end}3\\r" --expect "\\r\\n23\\r\\n"
             --expect "$ " --keys "echo abXc{left}{left}{delete}{end}d\\r" --expect "\\r\\nabcd\\r\\n"
             --expect "$ " --keys "echo 1y3{left}\\b2\\r" --expect "\\r\\n123\\r\\n" --screen "$ echo 123"
             --expect "$ " --keys "{up}{left}{left}{delete}\\r" --expect "\\r\\n13\\r\\n")
    # A serial terminal's keys: ESC [ A (Up), ESC [ D and ESC O D (Left), ESC [ C (Right), ESC [ H (Home),
    # ESC [ 3 ~ (Delete), ESC [ F (End); an unknown sequence is dropped whole; a lone ESC is the Esc key (after a
    # short wait: it rubs out the line), and so is an ESC followed by a plain character; Ctrl+C and Ctrl+U as bytes
    # (Ctrl+C once the line is shown: it throws away what was typed and not yet read, as a UNIX terminal's INTR does).
    add_test(NAME console.serial_keys COMMAND ${BOOT_TEST}
             --expect "$ " --send "echo one\\r" --expect "\\r\\none\\r\\n"
             --expect "$ " --send "\\x1b[A\\r" --expect "\\r\\none\\r\\n"
             --expect "$ " --send "echo ad\\x1bOD\\x1b[D\\x1b[Cc\\r" --expect "\\r\\nacd\\r\\n"
             --expect "$ " --send "echo ac\\x1b[Db\\x1b[H\\x1b[3~e\\x1b[F!\\r" --expect "\\r\\nabc!\\r\\n"
             --expect "$ " --send "echo four\\x1b[1;5A\\r" --expect "\\r\\nfour\\r\\n"
             --expect "$ " --send "junk\\x1b" --expect "junk\\b \\b\\b \\b\\b \\b\\b \\b"
             --send "echo two\\r" --expect "\\r\\ntwo\\r\\n"
             --expect "$ " --send "junk\\x1becho three\\r" --expect "\\r\\nthree\\r\\n"
             --expect "$ " --send "echo no" --expect "echo no" --send "\\x03" --expect "^C\\r\\n$ "
             --screen "$ echo no^C"
             --send "junk\\x15echo five\\r" --expect "\\r\\nfive\\r\\n")
    # The timer (kernel/drivers/pit.inc): uptime counts seconds from the kernel's jiffies; sleep waits through
    # nanosleep, and the uptime after it has grown by at least that much. (The first prompt follows the mount of the
    # applications disk in drive B:, which takes about a second: the first uptime is not 0.)
    add_test(NAME shell.uptime COMMAND ${BOOT_TEST}
             --expect "$ " --send "uptime\\r" --expect "up "
             --expect "$ " --send "sleep x\\r" --expect "sleep: usage"
             --expect "$ " --send "sleep 2\\r" --expect "$ " --send "clear\\r" --expect "$ " --send "uptime\\r"
             --expect "up " --expect " seconds" --screen " seconds" --no-screen "up 0 " --no-screen "up 1 ")
    # Ctrl+C, the terminal's INTR character, from the keyboard or COM1, while something runs (kernel/console.inc,
    # kernel/syscall/sys_proc.inc): cat of a long file stops (its last line never comes), ^C is shown and the shell
    # prompts again; a sleep ends at once; /bin/yes, which prints for ever, is ended as SIGINT ends a program ($? is
    # 130). Ctrl+C while a line is typed is kbd.modifiers' and console.serial_keys' (it abandons the line).
    set(long_file "/Documents/Counting-Clusters.txt")
    set(long_file_end "cluster 16, line 16")
    add_test(NAME intr.cat_keyboard COMMAND ${BOOT_TEST}
             --expect "$ " --keys "cat ${long_file}\\r" --expect "cluster 01, line 01" --keys "{ctrl+c}"
             --expect "^C\\r\\n$ " --no-screen "${long_file_end}" --keys "echo next\\r" --expect "\\r\\nnext\\r\\n$ ")
    add_test(NAME intr.cat_serial COMMAND ${BOOT_TEST}
             --expect "$ " --send "cat ${long_file}\\r" --expect "cluster 01, line 01" --send "\\x03"
             --expect "^C\\r\\n$ " --no-screen "${long_file_end}" --send "echo next\\r" --expect "\\r\\nnext\\r\\n$ ")
    # A sleep of 30 seconds ended by Ctrl+C: the whole test, boot included, has 4 seconds.
    add_test(NAME intr.sleep COMMAND ${BOOT_TEST} --timeout 4
             --expect "$ " --send "sleep 30\\r" --expect "sleep 30\\r\\n" --send "\\x03" --expect "^C\\r\\n$ "
             --send "echo awake\\r" --expect "\\r\\nawake\\r\\n")
    add_test(NAME intr.program COMMAND ${BOOT_TEST}
             --expect "$ " --send "yes\\r" --expect "y\\r\\ny\\r\\ny\\r\\n" --keys "{ctrl+c}" --expect "^C\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n130\\r\\n$ "
             --send "yes no thanks\\r" --expect "no thanks\\r\\nno thanks\\r\\n" --send "\\x03" --expect "^C\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n130\\r\\n$ " --send "true\\r" --expect "$ " --send "echo $?\\r"
             --expect "\\r\\n0\\r\\n$ ")
    # Files: ls lists directories (FAT's, and /dev mounted over the disk's empty DEV directory); ls -l shows kinds,
    # permissions and sizes from stat; cat shows files, follows paths through subdirectories and "..", and reports
    # failures as a UNIX program does. The message of the day (/etc/motd) is shown when the shell starts.
    file(SIZE ${CMAKE_SOURCE_DIR}/disk/readme.txt readme_size)
    add_test(NAME fs.ls COMMAND ${BOOT_TEST}
             --expect "Welcome to perdiaOS." --expect "$ " --send "ls\\r"
             --expect "dev" --expect "etc" --expect "kernel.bin" --expect "readme.txt" --expect "$ "
             --send "ls /etc\\r" --expect "motd" --expect "$ "
             --send "ls /dev\\r" --expect "tty" --expect "rtc" --expect "nvram" --expect "$ "
             --screen "tty8            rtc\\nnvram           procs"
             --send "ls /nope\\r" --expect "ls: /nope: No such file or directory"
             --screen "readme.txt")
    add_test(NAME fs.ls_long COMMAND ${BOOT_TEST}
             --expect "$ " --send "ls -l\\r" --expect "drwxr-xr-x        0 Dec  7 00:00 " --expect=-rw-r--r--
             --expect " ${readme_size} Dec  7 00:00 readme.txt" --expect "$ "
             --send "ls -l /dev/tty\\r" --expect "crw-rw-rw-        0 Jan  1  1970 \\x1b[1;33m/dev/tty\\x1b[0m")
    add_test(NAME fs.cat COMMAND ${BOOT_TEST}
             --expect "$ " --send "cat /readme.txt\\r" --expect "This floppy disk is a perdiaOS boot disk."
             --expect "Model 30-286 with VGA." --expect "$ "
             --send "cat etc/motd /etc/../readme.txt\\r" --expect "Welcome to perdiaOS." --expect "perdiaOS"
             --expect "$ " --send "cat nope\\r" --expect "cat: nope: No such file or directory"
             --expect "$ " --send "cat /etc\\r" --expect "cat: /etc: Is a directory"
             --expect "$ " --send "cat /readme.txt/x\\r" --expect "cat: /readme.txt/x: Not a directory"
             --expect "$ " --send "cat /toolongname.text\\r" --expect "cat: /toolongname.text: No such file or directory"
             --expect "$ " --send "cat /too.long\\r" --expect "cat: /too.long: No such file or directory")
    # Long names (VFAT): ls shows them in full and in their case, also in a directory with a long name; a name over a
    # column (16 characters) takes two and the next name starts on the next column. cat finds a file by its long name
    # or its 8.3 name, in any case, as FAT compares names. In /etc the long name takes the second and third of the row's
    # five columns, and the name after it starts the fourth.
    add_test(NAME fs.long_names COMMAND ${BOOT_TEST}
             --expect "$ " --send "ls /etc\\r" --expect "a-long-file-name.txt            colours         desktop" --expect "$ "
             --screen "themes          a-long-file-name.txt            colours         desktop\\nmotd            net.conf        passwd          rc"
             --send "ls\\r" --expect "Documents" --expect "$ " --send "ls /Documents\\r"
             --expect "Counting-Clusters.txt" --expect "$ " --screen "Counting-Clusters.txt"
             --send "ls /docume~1\\r" --expect "Counting-Clusters.txt" --expect "$ "
             --send "cat /etc/a-long-file-name.txt\\r" --expect "This file has a long name" --expect "$ "
             --send "cat /etc/A-LONG~1.TXT\\r" --expect "This file has a long name" --expect "$ "
             --send "cat /ETC/A-Long-File-Name.TXT\\r" --expect "This file has a long name" --expect "$ "
             --send "cat /etc/a-long-file-name.tx\\r"
             --expect "cat: /etc/a-long-file-name.tx: No such file or directory")
    # A file of 16 clusters, read from start to end: every cluster comes in its order (the walk along the FAT chain
    # goes on from where the last read left it).
    set(cluster_steps)
    foreach(n RANGE 1 16)
        string(LENGTH "${n}" digits)
        if(digits EQUAL 1)
            set(n "0${n}")
        endif()
        list(APPEND cluster_steps --expect "cluster ${n}, line 01:" --expect "cluster ${n}, line 16:")
    endforeach()
    add_test(NAME fs.clusters COMMAND ${BOOT_TEST}
             --expect "$ " --send "cat /Documents/Counting-Clusters.txt\\r" ${cluster_steps} --expect "$ ")
    # The colours of ls: a directory in bold blue (attribute 0Ch: the palette is in ANSI's order), a device in bold yellow (0Bh); and a file
    # with UNIX line ends (LF only) still starts each line at the left (the terminal turns LF into CR LF).
    add_test(NAME fs.screen COMMAND ${BOOT_TEST}
             --expect "$ " --send "clear\\r" --expect "$ " --send "ls / /dev\\r" --expect "$ "
             --screen-attr "etc=0C" --send "ls /dev\\r" --expect "$ " --screen-attr "tty=0B"
             --send "cat /etc/motd\\r" --expect "$ " --screen "Welcome to perdiaOS.")
    # The current directory (kernel/fs/vfs_cwd.inc): cd and pwd; relative paths, "." and ".." start from it, for the
    # shell's commands and for programs; the prompt names it when it is not the root; cd with nothing goes to "/";
    # failures are reported as a UNIX shell reports them.
    add_test(NAME shell.cd COMMAND ${BOOT_TEST}
             --expect "$ " --send "pwd\\r" --expect "\\r\\n/\\r\\n$ "
             --send "cd /etc\\r" --expect "\\r\\n/etc$ " --send "pwd\\r" --expect "\\r\\n/etc\\r\\n/etc$ "
             --send "cat motd\\r" --expect "Welcome to perdiaOS." --expect "/etc$ "
             --send "ls\\r" --expect "a-long-file-name.txt" --expect "/etc$ "
             --send "cat ./../readme.txt\\r" --expect "This floppy disk is a perdiaOS boot disk." --expect "/etc$ "
             --send "cd ../Documents/\\r" --expect "\\r\\n/Documents$ "
             --send "../bin/hello x\\r" --expect "argv[0] = ../bin/hello" --expect "/Documents$ "
             --send "cd ..\\r" --expect "\\r\\n$ " --send "cd dev\\r" --expect "\\r\\n/dev$ "
             --send "ls -l tty\\r" --expect "crw-rw-rw-" --expect "/dev$ "
             --send "cd /nope\\r" --expect "cd: /nope: No such file or directory\\r\\n/dev$ "
             --send "cd /readme.txt\\r" --expect "cd: /readme.txt: Not a directory"
             --send "cd /etc x\\r" --expect "cd: too many arguments"
             --send "cd /etc/./../etc/\\r" --expect "\\r\\n/etc$ " --send "cd ../..\\r" --expect "\\r\\n$ "
             --send "cd etc\\r" --expect "/etc$ " --send "cd\\r" --expect "\\r\\n$ "
             --send "cd /ETC/../DOCUMENTS\\r" --expect "\\r\\n/Documents$ " --send "cd /tmp\\r" --expect "\\r\\n/tmp$ "
             --send "cd /\\r" --expect "\\r\\n$ "
             --send "pwd\\r" --expect "\\r\\n/\\r\\n"
             --screen "cd: /nope: No such file or directory")
    # Programs: a name that is not built in runs /bin/<name> (vfork, execve, wait4), with the line's words as argv; a
    # name with a "/" is a path. The shell keeps the exit status for $?; files that are not programs, and names that
    # are not there, are reported as other shells report them (statuses 126 and 127).
    add_test(NAME exec.hello COMMAND ${BOOT_TEST}
             --expect "$ " --send "hello one two\\r" --expect "Hello from /bin/hello" --expect "argv[0] = hello"
             --expect "argv[1] = one" --expect "argv[2] = two\\r\\n$ "
             --send "/bin/hello  x\\r" --expect "argv[0] = /bin/hello" --expect "argv[1] = x\\r\\n$ "
             --send "ls /bin\\r" --expect "hello" --expect "$ "
             --screen "Hello from /bin/hello")
    # A program written in C (user/bin/chello.c; docs/C.md): its arguments, a call into /lib/libc.so, 32-bit
    # division and multiplication through the compiler's helpers, and its exit status.
    add_test(NAME exec.c_hello COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE}
             --expect "$ " --send "chello one two\\r" --expect "Hello from /bin/chello, written in C\\r\\n"
             --expect "argv[0] = chello\\r\\nargv[1] = one\\r\\nargv[2] = two\\r\\n"
             --expect "libc.so: 4000000000 has 10 digits\\r\\n"
             --expect "u32: 4000000003 / 1000 = 4000000 r 3; x 3 = 12000000009 mod 2^32 = 3410065417\\r\\n"
             --expect "i32: -2000000003 / 7 = -285714286 r -1\\r\\n"
             --expect "wide: 4000000003 / 100000 = 40000 r 3; -2000000003 / -70000 = 28571 r -30003\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n43\\r\\n$ " --send "chello\\r" --expect "argv[0] = chello\\r\\nlibc.so"
             --expect "u32: 4000000001 / 1000 = 4000000 r 1; x 3" --send "echo $?\\r" --expect "\\r\\n41\\r\\n$ "
             --screen "Hello from /bin/chello, written in C")
    add_test(NAME exec.status COMMAND ${BOOT_TEST}
             --expect "$ " --send "false\\r" --expect "$ " --send "echo $?\\r" --expect "\\r\\n1\\r\\n$ "
             --send "true\\r" --expect "$ " --send "echo $? $?\\r" --expect "\\r\\n0 0\\r\\n$ "
             --send "nope\\r" --expect "sh: nope: command not found" --send "echo $?\\r" --expect "\\r\\n127\\r\\n"
             --send "/etc/motd\\r" --expect "sh: /etc/motd: Exec format error"
             --send "echo $?\\r" --expect "\\r\\n126\\r\\n"
             --send "/bin\\r" --expect "sh: /bin: Permission denied"
             --send "/bin/nope\\r" --expect "sh: /bin/nope: command not found")
    # A program of two segments (docs/EXECUTABLE.md, "Two segments"; the window server is one): /bin/splittest, code
    # and data of more than 64 KB together, checks its segments' limits, fork, brk and the refused signal handler.
    add_test(NAME exec.split COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE}
             --expect "$ " --send "splittest\\r" --expect "splittest: code "
             --expect "splittest: ok\\r\\n$ " --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ ")
    # System calls' errors, as a program sees them: /bin/badcalls makes calls that must fail and prints the -errno
    # each returned, with its message from the C library's strerror (user/libc/errors.inc); bad pointers give -14
    # (EFAULT) and change nothing (REVIEW.md, F-01, F-02, F-11); then it runs /bin/hello in its own place with execve.
    add_test(NAME exec.badcalls COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE}
             --expect "$ " --send "badcalls\\r"
             --expect "syscall 999 = -38 (Function not implemented)" --expect "write(7) = -9 (Bad file descriptor)"
             --expect "read(7) = -9" --expect "close(7) = -9"
             --expect "open(/nope) = -2 (No such file or directory)" --expect "open(/readme.txt/x) = -20"
             --expect "open(/readme.txt, O_WRONLY) = -30 (Read-only file system)" --expect "read(/etc) = -21"
             --expect "getdents(1) = -20 (Not a directory)"
             --expect "open(/dev/rtc, O_WRONLY) = -13" --expect "settimeofday(1000000 us) = -22"
             --expect "execve(/etc/motd) = -8" --expect "execve(/bin) = -13" --expect "execve(/bin/nope) = -2"
             --expect "wait4(-1) = -10" --expect "kill(999) = -3 (No such process)"
             --expect "signal(SIGKILL, SIG_IGN) = -22" --expect "open(300 characters) = -36 (File name too long)"
             --expect "open(/a/a/... 300 characters) = -36"
             --expect "write(/tmp file, bad pointer) = -14 (Bad address)" --expect "its size after = 3"
             --expect "stime(bad pointer) = -14" --expect "settimeofday(bad pointer) = -14" --expect "clock kept = 1"
             --expect "ioctl(TIOCSPGRP, bad pointer) = -14" --expect "pgrp kept = 1"
             --expect "nanosleep(bad pointer) = -14" --expect "execve(argv past the segment) = -14"
             --expect "getpid() = 2"
             --expect "Hello from /bin/hello" --expect "argv[1] = from-badcalls" --expect "$ "
             --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ ")
    # Open files shared and counted (kernel/fs/files.inc), pipes (kernel/fs/pipe.inc), lseek, /tmp's unlink and rename
    # (kernel/fs/ramfs_names.inc), /dev/fd0 read as a block device, fchdir: /bin/filetest tries each from a program.
    add_test(NAME fs.open_files COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE}
             --expect "$ " --send "filetest\\r"
             --expect "filetest: dup ok" --expect "filetest: fork ok" --expect "filetest: lseek ok"
             --expect "filetest: append ok" --expect "filetest: unlink ok" --expect "filetest: rename ok"
             --expect "filetest: pipe ok" --expect "filetest: sigpipe ok" --expect "filetest: fd0 ok"
             --expect "filetest: fchdir ok" --expect "filetest: fatend ok" --expect "filetest: slash ok"
             --expect "$ " --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ ")
    # Pipelines (user/sh/pipe.inc): two programs, three programs, a built-in command in one, one whose output is
    # redirected; wc, grep and head (docs/PROGRAMS.md). The counts are of /bin/hello's fixed lines.
    add_test(NAME shell.pipes COMMAND ${BOOT_TEST}
             --expect "$ " --send "hello | wc\\r" --expect "\\r\\n2 6 40\\r\\n$ "
             --send "hello one two | grep argv | wc\\r" --expect "\\r\\n3 9 47\\r\\n$ "
             --send "hello one two | grep argv | head -n 2 | wc\\r" --expect "\\r\\n2 6 32\\r\\n$ "
             --send "echo hello world | wc\\r" --expect "\\r\\n1 2 14\\r\\n$ "
             --send "hello x | grep nothing-like-it\\r" --expect "$ " --send "echo $?\\r" --expect "\\r\\n1\\r\\n$ "
             --send "hello | wc > /tmp/count\\r" --expect "$ " --send "cat /tmp/count\\r" --expect "\\r\\n2 6 40\\r\\n$ "
             --send "ls | | wc\\r" --expect "sh: syntax error: an empty command in a pipeline")
    # The C runtime (user/crt/: malloc, errno, fprintf, fputs; user/include/sys.h: lseek's 32-bit offset, stat_t made from
    # calls.inc, SYS_CALL16): /bin/cmem checks each and prints "cmem: NAME ok", exiting with the number that failed; its
    # standard error, which "2>" takes to a file, has the failures and one line of its own.
    add_test(NAME c.runtime COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE}
             --expect "$ " --send "cmem 2> /tmp/cmem.err\\r"
             --expect "cmem: malloc ok" --expect "cmem: blocks apart ok" --expect "cmem: reuse ok" --expect "cmem: realloc ok"
             --expect "cmem: calloc ok" --expect "cmem: free and again ok" --expect "cmem: too much ok"
             --expect "cmem: strerror ok" --expect "cmem: perdia_errno ok" --expect "cmem: stat_t ok"
             --expect "cmem: lseek end ok" --expect "cmem: lseek set ok" --expect "cmem: lseek error ok" --expect "cmem: lseek past 64 KB ok"
             --expect "cmem: SYS_CALL16 ok" --expect "cmem: fputs ok" --expect "cmem: puts ok" --expect "$ "
             --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ " --send "cat /tmp/cmem.err\\r"
             --expect "\\r\\ncmem: to the error stream\\r\\n$ ")
    # Redirections (user/sh/pipe.inc) into and out of /tmp: ">" makes or empties a file, ">>" adds to its end, "<"
    # reads it; files that cannot be opened are reported ($? 1); rm and mv (unlink and rename: kernel/fs/ramfs_names.inc).
    add_test(NAME shell.redirect COMMAND ${BOOT_TEST}
             --expect "$ " --send "echo one > /tmp/note\\r" --expect "$ " --send "echo two >>/tmp/note\\r" --expect "$ "
             --send "wc < /tmp/note\\r" --expect "\\r\\n2 2 10\\r\\n$ "
             --send "echo three > /tmp/note four\\r" --expect "$ " --send "cat /tmp/note\\r"
             --expect "\\r\\nthree four\\r\\n$ "
             --send "cat < /tmp/nope\\r" --expect "sh: /tmp/nope: No such file or directory" --expect "$ "
             --send "echo $?\\r" --expect "\\r\\n1\\r\\n$ "
             --send "echo x > /etc/x\\r" --expect "sh: /etc/x: Read-only file system" --expect "$ "
             --send "echo x >\\r" --expect "sh: syntax error: a redirection without a file"
             --send "mv /tmp/note /tmp/kept\\r" --expect "$ " --send "cat /tmp/kept\\r" --expect "three four"
             --send "mv /tmp/kept /etc/kept\\r" --expect "mv: /tmp/kept: Invalid cross-device link"
             --send "rm /tmp/kept\\r" --expect "$ " --send "cat /tmp/kept\\r"
             --expect "cat: /tmp/kept: No such file or directory"
             --send "rm /readme.txt\\r" --expect "rm: /readme.txt: Read-only file system")
    # Quotes, the error stream, long pipelines and here-documents (user/sh/quote.inc, pipe.inc): a quoted sign is text
    # ("x | y" and 'a>b' reach echo whole; "$?" is replaced in "..." and not in '...'); 2> sends a built-in's and a
    # program's error to a file, and 2>&1 joins it to the output (through a pipe, to grep); eight commands make a
    # pipeline and nine do not; "wc << END" reads the lines typed up to END.
    add_test(NAME shell.syntax COMMAND ${BOOT_TEST}
             --expect "$ " --send "echo 'x | y' > /tmp/q\\r" --expect "$ " --send "cat /tmp/q\\r" --expect "\\r\\nx | y\\r\\n$ "
             --send "echo \"a  >  b\"\\r" --expect "\\r\\na  >  b\\r\\n$ "
             --send "false\\r" --expect "$ " --send "echo \"s=$?\" 's=$?'\\r" --expect "\\r\\ns=1 s=$?\\r\\n$ "
             --send "echo 'open\\r" --expect "sh: syntax error: unterminated quote" --expect "$ "
             --send "cat /tmp/nope 2> /tmp/err\\r" --expect "\\r\\n$ " --send "cat /tmp/err\\r"
             --expect "cat: /tmp/nope: No such file or directory" --expect "$ "
             --send "cat /tmp/nope 2>&1 | wc\\r" --expect "\\r\\n1 7 4"
             --send "echo a | head | head | head | head | head | head | wc\\r" --expect "\\r\\n1 1 4\\r\\n$ "
             --send "echo a | head | head | head | head | head | head | head | wc\\r"
             --expect "sh: a pipeline of more than 8 commands" --expect "$ "
             --send "wc << END\\r" --expect "> " --send "one two\\r" --expect "> " --send "three\\r" --expect "> "
             --send "END\\r" --expect "\\r\\n2 3 14\\r\\n$ ")
    # The shell's small script language (user/sh/rc.inc): "rc FILE" runs a file's lines, again as often as typed, and
    # not from inside a script; "ifexists FILE COMMAND" runs the command only when the file exists. The typed text of
    # the command that must print nothing differs from its output (no"" -text), so only a run can match.
    add_test(NAME shell.rc_script COMMAND ${BOOT_TEST}
             --expect "$ " --send "echo 'echo ran-first' > /tmp/s.rc\\r" --expect "$ "
             --send "echo 'ifexists /tmp/s.rc echo there' >> /tmp/s.rc\\r" --expect "$ "
             --send "rc /tmp/s.rc\\r" --expect "\\r\\nran-first\\r\\nthere\\r\\n$ "
             --send "rc /tmp/s.rc\\r" --expect "\\r\\nran-first\\r\\nthere\\r\\n$ "
             --send "ifexists /tmp/s.rc echo yes\\r" --expect "\\r\\nyes\\r\\n$ "
             --send "ifexists /tmp/absent echo no\"\"-text\\r" --expect "\\r\\n$ " --no-expect "no-text"
             --send "ifexists /tmp/s.rc\\r" --expect "ifexists: usage: ifexists <file> <command>"
             --send "echo rc > /tmp/s3.rc\\r" --expect "$ " --send "rc /tmp/s3.rc\\r"
             --expect "sh: rc: a script is running already" --expect "$ "
             --send "rc /tmp/absent\\r" --expect "$ " --send "echo ok\\r" --expect "\\r\\nok\\r\\n$ ")
    # /bin/wmconf reads a window manager configuration in Hyprland's style (lib/conf.inc; docs/CONFIG.md) and prints
    # each setting and key binding in one plain form, then a count; its exit status is 1 when the file has errors and
    # 2 when it cannot be read. The default /etc/wm.conf: every setting and binding, in the file's order (typed on the
    # keyboard, as a person would).
    set(wmconf_default_steps)
    foreach(line "general:gaps_in = 4" "general:gaps_out = 8" "general:border_size = 2"
            "general:col.active_border = rgb(22d3ee)" "general:col.inactive_border = rgb(343e5c)"
            "general:layout = dwindle" "decoration:rounding = 3" "animations:enabled = true"
            "wallpaper:kind = gradient" "wallpaper:color = rgb(343e5c)" "wallpaper:top = 32" "wallpaper:bottom = 8"
            "bar:modules = cpu, memory, date, clock"
            "bind ALT+RETURN -> exec terminal" "bind ALT+R -> exec [float; size 336 324; notitle] launch"
            "bind ALT+Q -> killactive" "bind ALT+F -> fullscreen" "bind ALT+E -> showconfig"
            "bind ALT+V -> togglefloating" "bind ALT+C -> centerwindow" "bind ALT+N -> cyclenext"
            "bind CTRL+ALT+LEFT -> moveactive -16 0" "bind CTRL+ALT+RIGHT -> moveactive 16 0"
            "bind CTRL+ALT+UP -> moveactive 0 -16" "bind CTRL+ALT+DOWN -> moveactive 0 16"
            "bind CTRL+ALT+SHIFT+LEFT -> resizeactive -16 0" "bind CTRL+ALT+SHIFT+RIGHT -> resizeactive 16 0"
            "bind CTRL+ALT+SHIFT+UP -> resizeactive 0 -16" "bind CTRL+ALT+SHIFT+DOWN -> resizeactive 0 16"
            "bind ALT+mouse:272 -> movewindow" "bind ALT+mouse:273 -> resizewindow"
            "bind ALT+LEFT -> movefocus l" "bind ALT+RIGHT -> movefocus r" "bind ALT+UP -> movefocus u"
            "bind ALT+DOWN -> movefocus d" "bind ALT+SHIFT+LEFT -> swapwindow l" "bind ALT+SHIFT+RIGHT -> swapwindow r"
            "bind ALT+SHIFT+UP -> swapwindow u" "bind ALT+SHIFT+DOWN -> swapwindow d")
        list(APPEND wmconf_default_steps --expect "${line}\\r\\n")
    endforeach()
    foreach(n RANGE 1 9)
        list(APPEND wmconf_default_steps --expect "bind ALT+${n} -> workspace ${n}\\r\\n")
    endforeach()
    foreach(n RANGE 1 9)
        list(APPEND wmconf_default_steps --expect "bind ALT+SHIFT+${n} -> movetoworkspace ${n}\\r\\n")
    endforeach()
    add_test(NAME wmconf.default COMMAND ${BOOT_TEST}
             --expect "$ " --keys "wmconf\\r" ${wmconf_default_steps}
             --expect "/etc/wm.conf: 13 settings, 45 binds, 0 errors\\r\\n$ "
             --screen "/etc/wm.conf: 13 settings, 45 binds, 0 errors"
             --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ ")
    # A theme (disk/etc/themes/paper.conf): the palette's sixteen colours are settings like any other; and a
    # configuration's "source" line (disk-tests/etc/wm-tests/theme.conf) is printed, not followed.
    add_test(NAME wmconf.theme COMMAND ${BOOT_TEST_DATA}
             --expect "$ " --send "wmconf /etc/themes/paper.conf\\r" --expect "palette:color0 = rgb(f2efe6)\\r\\n"
             --expect "palette:color10 = rgb(5a9e1a)\\r\\n" --expect "palette:color15 = rgb(14171f)\\r\\n"
             --expect "/etc/themes/paper.conf: 16 settings, 0 binds, 0 errors\\r\\n$ "
             --send "wmconf /etc/wm-tests/theme.conf\\r" --expect "source = /etc/themes/classic.conf\\r\\n"
             --expect "palette:color4 = rgb(0000aa)\\r\\n" --expect "palette:color15 = rgb(ffffff)\\r\\n"
             --expect "/etc/wm-tests/theme.conf: 18 settings, 0 binds, 0 errors\\r\\n$ ")
    # "source" is followed (disk-tests/etc/wm-tests/source.conf, inner.conf, depth.conf): a file that is missing is an error
    # of the line that names it; a mistake in a sourced file is named with that file and its own line; a file that
    # sources itself stops at the nesting limit; -e shows only the mistakes.
    add_test(NAME wmconf.source COMMAND ${BOOT_TEST_DATA}
             --expect "$ " --send "wmconf /etc/wm-tests/source.conf\\r" --expect "general:gaps_in = 5\\r\\n"
             --expect "/etc/wm-tests/source.conf:4: cannot read the file: /etc/wm-tests/nope.conf\\r\\n"
             --expect "/etc/wm-tests/inner.conf:1: no such setting: general:nope\\r\\n"
             --expect "/etc/wm-tests/source.conf: 3 settings, 0 binds, 2 errors\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n1\\r\\n$ "
             --send "wmconf -e /etc/wm-tests/depth.conf\\r"
             --expect "/etc/wm-tests/depth.conf:1: sourced files nested too deep\\r\\n"
             --expect "/etc/wm-tests/depth.conf: 3 settings, 0 binds, 1 errors\\r\\n$ ")
    # Settings that are a choice of words (disk-tests/etc/wm-tests/badwords.conf): a wallpaper's kind and the bar's modules;
    # a word that is not one of them is a mistake, named with its line.
    add_test(NAME wmconf.words COMMAND ${BOOT_TEST_DATA}
             --expect "$ " --send "wmconf /etc/wm-tests/badwords.conf\\r"
             --expect "/etc/wm-tests/badwords.conf:2: not a wallpaper (solid, gradient, pattern): stripes\\r\\n"
             --expect "/etc/wm-tests/badwords.conf:3: unknown module: tea\\r\\n"
             --expect "bar:modules = clock date\\r\\nwallpaper:kind = Pattern\\r\\n"
             --expect "/etc/wm-tests/badwords.conf: 2 settings, 0 binds, 2 errors\\r\\n$ ")
    # Every form of line (disk-tests/etc/wm-tests/forms.conf): sections, a section on one line, sections inside sections,
    # full names outside a section, variables (and a variable made of variables), hexadecimal, colours in each form,
    # booleans in several words, bindings with no modifier, aliases (SUPER, CONTROL), "_" and "+" between modifiers,
    # an argument with commas, "##", and a setting set twice.
    set(wmconf_forms_steps)
    foreach(line "general:gaps_in = 6" "general:gaps_out = 16" "general:col.active_border = rgb(33ccff)"
            "general:col.inactive_border = rgb(102030)" "general:layout = master" "general:border_size = 3"
            "decoration:rounding = 10" "animations:enabled = false" "animations:enabled = true"
            "decoration:dim_inactive = true" "input:repeat_rate = 25" "input:touchpad:natural_scroll = true"
            "input:repeat_delay = 600" "bind CTRL+SHIFT+PAGE_UP -> exec terminal" "bind ALT+SHIFT+RETURN -> workspace 2"
            "bind CTRL+ALT+F12 -> exec a, b, c" "bind F1 -> exec echo #1" "bind ALT+SPACE -> fullscreen"
            "general:col.active_border = rgb(00ff00)" "/etc/wm-tests/forms.conf: 14 settings, 5 binds, 0 errors")
        list(APPEND wmconf_forms_steps --expect "${line}\\r\\n")
    endforeach()
    add_test(NAME wmconf.forms COMMAND ${BOOT_TEST_DATA}
             --expect "$ " --send "wmconf /etc/wm-tests/forms.conf\\r" ${wmconf_forms_steps} --expect "$ "
             --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ ")
    # Warnings (disk-tests/etc/wm-tests/warnings.conf): a number outside what the window manager draws (held to it), the
    # other layout, dimming and the keyboard's settings are read all the same, and each is said, with its line; they
    # are not errors (the count and the status say 0); the dwindle layout and a number in range say nothing.
    add_test(NAME wmconf.warnings COMMAND ${BOOT_TEST_DATA}
             --expect "$ " --send "wmconf /etc/wm-tests/warnings.conf\\r"
             --expect "general:gaps_in = 40\\r\\n"
             --expect "warnings.conf:3: warning: out of range, held to the nearest the window manager draws: general:gaps_in\\r\\n"
             --expect "warnings.conf:4: warning: out of range, held to the nearest the window manager draws: decoration:rounding\\r\\n"
             --expect "warnings.conf:5: warning: only the dwindle layout exists, it is used: general:layout\\r\\n"
             --expect "warnings.conf:6: warning: windows are not dimmed: decoration:dim_inactive\\r\\n"
             --expect "warnings.conf:7: warning: read and ignored: input:repeat_rate\\r\\n"
             --expect "warnings.conf:8: warning: read and ignored: input:kb_layout\\r\\n"
             --expect "general:layout = dwindle\\r\\n"
             --expect "/etc/wm-tests/warnings.conf: 8 settings, 0 binds, 0 errors\\r\\n"
             --expect "/etc/wm-tests/warnings.conf: 6 warnings\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ ")
    # Window rules (disk-tests/etc/wm-tests/rules.conf, badrules.conf) also match a title: "title:TEXT" is printed as written.
    add_test(NAME wmconf.rule_title COMMAND ${BOOT_TEST_DATA}
             --expect "$ " --send "wmconf /etc/wm-tests/termtitle.conf\\r"
             --expect "windowrule = workspace 4 silent, title:launch /etc\\r\\n"
             --expect "source = /etc/wm-tests/exec.conf\\r\\n"
             --expect "bind ALT+A -> exec launch /etc/wm-tests/apps\\r\\n"
             --expect "/etc/wm-tests/termtitle.conf: 2 settings, 10 binds, 0 errors\\r\\n$ ")
    # Formats of the bar's date and clock (disk-tests/etc/wm-tests/badformat.conf): strftime's letters; one that is none, and
    # one that gives more than 14 characters, are errors that show the format, and the one that fits is taken.
    add_test(NAME wmconf.format COMMAND ${BOOT_TEST_DATA}
             --expect "$ " --send "wmconf /etc/wm-tests/badformat.conf\\r"
             --expect "badformat.conf:3: not a format (%a %b %d %e %H %I %M %S %m %p %y %Y %%; 14 characters at most): %q\\r\\n"
             --expect "badformat.conf:4: not a format (%a %b %d %e %H %I %M %S %m %p %y %Y %%; 14 characters at most): %Y%Y%Y%Y\\r\\n"
             --expect "bar:date_format = %d/%m\\r\\n"
             --expect "/etc/wm-tests/badformat.conf: 1 settings, 0 binds, 2 errors\\r\\n$ ")
    # Gradients (disk-tests/etc/wm-tests/gradient.conf): Hyprland's colours with several stops and an angle are read as their
    # first colour; a word that is not a colour or an angle, or anything after the angle, is a mistake.
    add_test(NAME wmconf.gradient COMMAND ${BOOT_TEST_DATA}
             --expect "$ " --send "wmconf /etc/wm-tests/gradient.conf\\r"
             --expect "general:col.active_border = rgb(33ccff)\\r\\n" --expect "general:col.inactive_border = rgb(102030)\\r\\n"
             --expect "general:col.active_border = rgb(ffffff)\\r\\n"
             --expect "/etc/wm-tests/gradient.conf:8: not a colour (rgb(rrggbb), rgba(rrggbbaa), 0xAARRGGBB): rgb(ffffff) sideways\\r\\n"
             --expect "/etc/wm-tests/gradient.conf:9: not a colour (rgb(rrggbb), rgba(rrggbbaa), 0xAARRGGBB): rgb(ffffff) 45deg rgb(000000)\\r\\n"
             --expect "general:col.active_border = rgb(ff0000)\\r\\n"
             --expect "/etc/wm-tests/gradient.conf: 4 settings, 0 binds, 2 errors\\r\\n$ ")
    # Hyprland's keywords with no use here (disk-tests/etc/wm-tests/keywords.conf) are errors that name them; exec-once, which
    # is used, is printed as written; the lines round them are read.
    add_test(NAME wmconf.keywords COMMAND ${BOOT_TEST_DATA}
             --expect "$ " --send "wmconf /etc/wm-tests/keywords.conf\\r"
             --expect "general:gaps_in = 3\\r\\n"
             --expect "keywords.conf:4: keyword not supported by this window manager: monitor\\r\\n"
             --expect "keywords.conf:5: keyword not supported by this window manager: binde\\r\\n"
             --expect "keywords.conf:6: keyword not supported by this window manager: bindl\\r\\n"
             --expect "keywords.conf:7: keyword not supported by this window manager: env\\r\\n"
             --expect "keywords.conf:8: keyword not supported by this window manager: exec\\r\\n"
             --expect "exec-once = [workspace 3] clock\\r\\n"
             --expect "keywords.conf:10: keyword not supported by this window manager: workspace\\r\\n"
             --expect "bind ALT+Q -> killactive\\r\\n"
             --expect "keywords.conf: 2 settings, 1 binds, 6 errors\\r\\n$ ")
    # Mistakes (disk-tests/etc/wm-tests/errors.conf): each is reported with its line's number and the reading goes on, so the
    # good lines between and after them are still read; the status is 1. A file that cannot be read gives status 2.
    set(wmconf_errors_steps --expect "general:gaps_in = 5\\r\\n")
    foreach(line "5: expected 'name = value', 'name {' or '}': gaps_in 7" "6: no such setting: general:no_such"
            "7: not an integer: big" "8: not a colour (rgb(rrggbb), rgba(rrggbbaa), 0xAARRGGBB): rgb(12345)"
            "9: no such variable: $nope" "11: not a boolean (true, false, yes, no, on, off, 1, 0): maybe"
            "12: '}' with no section open" "13: nothing before '='" "14: bad variable name: $"
            "15: unknown key: NOPE" "16: unknown modifier: HYPER" "17: bind needs MODS, KEY, dispatcher[, argument]"
            "18: unknown dispatcher: explode" "19: not a direction (l, r, u, d): sideways"
            "20: not an integer: 70000" "21: line too long" "22: bad section name: bad name"
            "24: text too long: abcdefghijklmnopq")
        list(APPEND wmconf_errors_steps --expect "/etc/wm-tests/errors.conf:${line}\\r\\n")
    endforeach()
    add_test(NAME wmconf.errors COMMAND ${BOOT_TEST_DATA}
             --expect "$ " --send "wmconf /etc/wm-tests/errors.conf\\r" ${wmconf_errors_steps}
             --expect "decoration:rounding = 2\\r\\n"
             --expect "/etc/wm-tests/errors.conf:25: section not closed with '}': decoration\\r\\n"
             --expect "/etc/wm-tests/errors.conf: 2 settings, 0 binds, 19 errors\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n1\\r\\n$ "
             --send "wmconf /nope\\r" --expect "wmconf: /nope: No such file or directory\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n2\\r\\n$ ")
    # The application launcher, /bin/launch (docs/APPLICATIONS.md), typed in the console's shell: the manifests of
    # /usr/share/apps by name, the first marked (the background's colour on the accent, cyan: attribute E0h); Down and Up move the mark; typed
    # letters filter the names in any case ("SH": Shell alone), Backspace takes them back; Enter runs the one marked in
    # the launcher's process (date), and the shell's terminal reads lines again. Ctrl+C leaves the launcher.
    add_test(NAME launch.console COMMAND ${BOOT_TEST}
             --expect "$ " --keys "launch\\r" --screen "Run: _" --screen-attr "Calculator=E0"
             --screen "Calculator   Sums, with buttons" --screen "Clock        The time, on a face"
             --screen "CMOS         The CMOS settings" --screen "Mandelbrot   The Mandelbrot set..."
             --screen "FPU calc     Real numbers, a li..." --screen "Notes        Write and edit tex..."
             --screen "Paint        Draw pictures and ..." --screen-attr "Clock=0F" --screen "Enter run   Esc leave"
             --keys "{down}{down}{down}" --screen-attr "Date=E0" --screen-attr "CMOS=0F" --keys "{up}" --screen-attr "CMOS=E0"
             --keys "SH" --screen "Run: SH_" --screen-attr "Shell=E0" --no-screen "Date"
             --keys "\\b\\b" --screen "Run: _" --screen "Date"
             --keys "da" --screen "Run: da_" --no-screen "Shell" --keys "\\r" --expect "UTC 2026\\r\\n$ "
             --keys "echo lines\\r" --expect "echo lines\\r\\nlines\\r\\n$ "
             --keys "launch\\r" --screen "Run: _" --keys "{ctrl+c}" --expect "^C\\r\\n"
             --expect "$ " --keys "echo back\\r" --expect "echo back\\r\\nback\\r\\n$ ")
    # The filter matches a comment and a category too, in any case: "graphics" is only Mandelbrot's category, "UTC" only
    # Date's comment and "conway" only Life's; Ctrl+U clears the field.
    add_test(NAME launch.match COMMAND ${BOOT_TEST}
             --expect "$ " --keys "launch\\r" --screen "Run: _" --keys "GRAPHICS" --screen "Run: GRAPHICS_"
             --screen "Mandelbrot" --no-screen "Calculator" --no-screen "Date"
             --keys "{ctrl+u}utc" --screen "Run: utc_" --screen "Date" --no-screen "Mandelbrot"
             --keys "{ctrl+u}conway" --screen "Run: conway_" --screen "Life" --no-screen "Date"
             --keys "x" --screen "(none matches)")
    # Manifests with mistakes (disk-tests/usr/share/launch-tests): one with a setting manifests do not have and one with no
    # command are skipped, each with a note under the list; the two right ones are listed by their names (the second
    # file's first); Enter runs the marked one with its arguments. A directory that is not there gives a note and an
    # empty list, and Esc leaves.
    add_test(NAME launch.manifests COMMAND ${BOOT_TEST_DATA}
             --expect "$ " --send "launch /usr/share/launch-tests\\r" --screen "Run: _"
             --screen-attr "Again=E0" --screen "Again        Hello again" --screen "Hello        Prints its arguments"
             --screen "launch: /usr/share/launch-tests/broken.app:5: no such setting: colour" --no-screen "Broken"
             --screen "launch: /usr/share/launch-tests/noexec.app: no exec" --no-screen "Nothing to run"
             --keys "{down}\\r" --expect "argv[0] = /bin/hello\\r\\nargv[1] = one\\r\\nargv[2] = two\\r\\n$ "
             --send "launch /nope\\r" --screen "launch: /nope: No such file or directory"
             --screen "(no applications)" --keys "{esc}" --expect "$ " --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ ")
    # The floppy controller driver (kernel/storage/fdc.inc): the kernel names the disk and the data rate its own
    # driver read it at. int 13h is closed to floppies (a call is a panic), so every test that reads a file also shows
    # that the driver, not the BIOS, read it. A cluster past the disk's end gives EIO after the driver's retries, and
    # the next file reads again; the motor is switched off after three seconds without a read.
    set(FDC_TEST Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/fdc_test.py --qemu ${QEMU} --image ${PERDIA_IMAGE})
    add_test(NAME fdc.media COMMAND ${BOOT_TEST} --expect "fdc: 720 KB, 250 kbit/s\\r\\n" --expect "$ ")
    add_test(NAME fdc.read_error COMMAND ${FDC_TEST} --bad-cluster README.TXT
             --expect "$ " --send "cat /readme.txt\\r" --expect "This floppy disk is a perdiaOS boot disk."
             --expect "cat: /readme.txt: Input/output error" --expect "$ "
             --send "cat /etc/a-long-file-name.txt\\r" --expect "This file has a long name")
    add_test(NAME fdc.motor_off COMMAND ${FDC_TEST} --motor-off --expect "$ " --send "sleep 4\\r" --expect "$ ")
    # The storage segment (kernel/storage/; docs/STORAGE.md): the block cache and the floppy's whole-track reads,
    # measured by their counts (/dev/blkstat, /bin/blkstat; tests/storage_test.py). A program read twice reads the
    # disk only the first time; the whole disk read through the cache, the rest of a cylinder a read, has the image's
    # checksum (/bin/sum) and takes about one read a cylinder. A file read from the cache is fast (fix/read-speed):
    # /bin/readtest under /bin/time, QEMU counting instructions, within a bound the old read path does not meet.
    set(STORAGE_TEST Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/storage_test.py --qemu ${QEMU} --image ${PERDIA_IMAGE})
    add_test(NAME storage.counts COMMAND ${STORAGE_TEST} counts)
    add_test(NAME storage.track COMMAND ${STORAGE_TEST} track)
    add_test(NAME storage.read_speed COMMAND ${STORAGE_TEST} speed --image ${PERDIA_TESTS_IMAGE})
    # The hard disk (step 11b: kernel/storage/hd.inc and ata.inc, kernel/fs/blk.inc; docs/STORAGE.md), on QEMU's ATA
    # channel with the PS/2's geometry: an image tests/hd_test.py makes with pfs on /dev/hda1 and a pattern on
    # /dev/hda2. The MBR and the partitions read and sized; /dev/hda1 mounted; partition 2 written through the cache
    # and read back by the host; pfs on /dev/hda1 written (step 11c) and checked by the host's fsck_pfs.py; an empty
    # partition and a missing disk give ENXIO. The XTA driver runs on the PS/2 only (tools/ps2_check.py's hda row).
    set(HD_TEST Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/hd_test.py --qemu ${QEMU} --image ${PERDIA_IMAGE})
    foreach(hd_test read mount write pfs_write errors none)
        add_test(NAME hd.${hd_test} COMMAND ${HD_TEST} ${hd_test})
    endforeach()
    # The installer (step 11e; docs/INSTALL.md; tests/install_test.py): "install -y" on a blank disk, the disk checked by
    # the host's fsck_pfs.py and started alone (the prompt, the applications in /apps, a file kept across a restart);
    # /bin/fsck finding and fixing a disk damaged on the host; fdisk and mkfs asking, and refusing a mounted volume.
    foreach(install_test run fsck ask)
        add_test(NAME install.${install_test} COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/install_test.py
                 ${install_test} --qemu ${QEMU} --image ${PERDIA_IMAGE} --apps ${PERDIA_APPS_IMAGE}
                 --kernel ${KERNEL_BIN} --bin ${CMAKE_BINARY_DIR}/bin)
    endforeach()
    # The cache's size is chosen at boot from the memory above 1 MB (a third, in steps of 64 buffers, at most 1 MB):
    # 32 buffers in conventional memory on 1 MB, 320 on 2 MB, 1024 on 4 MB; /bin/memmap shows its block and the
    # storage segment's, above 1 MB when there is memory there.
    add_test(NAME storage.size_1mb COMMAND ${BOOT_TEST} --memory 1
             --expect "$ " --send "blkstat\\r" --expect "cache:   32 buffers of 1024 bytes" --expect "$ "
             --send "memmap\\r" --expect "010000  01FFFF      64K  kernel\\r\\n020000  "
             --expect "K  storage segment\\r\\n" --expect "K  block cache\\r\\n" --expect "$ ")
    add_test(NAME storage.size_2mb COMMAND ${BOOT_TEST} --memory 2
             --expect "$ " --send "blkstat\\r" --expect "cache:   320 buffers of 1024 bytes" --expect "$ "
             --send "memmap\\r" --expect "100000  " --expect "K  storage segment\\r\\n" --expect "  326K  block cache\\r\\n"
             --expect "$ ")
    add_test(NAME storage.size_4mb COMMAND ${BOOT_TEST} --memory 4
             --expect "$ " --send "blkstat\\r" --expect "cache:   1024 buffers of 1024 bytes" --expect "$ "
             --send "memmap\\r" --expect "100000  " --expect "K  storage segment\\r\\n" --expect " 1041K  block cache\\r\\n"
             --expect "$ ")
    # Sound (docs/SOUND.md). tests/sound_test.py gives QEMU a PC speaker, a Sound Blaster 16 and an AdLib card that
    # play into a .wav file (never the host's loudspeakers), and listens to the file. The speaker: /bin/beep's
    # tones and system sounds, and the terminal's bell (BEL, written by cat), each ended by the kernel's timer.
    # The sound tests boot the test image (the tunes of /usr/share/sounds/tests) with the applications disk in drive B:
    # (ding.wav and perdia.tune, in /apps/share/sounds).
    set(SOUND_TEST Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/sound_test.py --qemu ${QEMU} --image ${PERDIA_TESTS_IMAGE}
        --floppy-b ${PERDIA_APPS_IMAGE})
    set(sounds /usr/share/sounds)
    set(apps_sounds /apps/share/sounds)
    add_test(NAME sound.speaker COMMAND ${SOUND_TEST}
             --expect "$ " --send "beep\\r" --expect "$ " --send "beep 440 500\\r" --expect "$ "
             --send "cat ${sounds}/tests/bell.txt\\r" --expect "this line.\\x07" --expect "$ "
             --send "beep error\\r" --expect "$ " --send "beep notify\\r" --expect "$ "
             --tones "750 440 750 220 165 880 1320" --seconds 1.3-1.7)
    add_test(NAME sound.beep_usage COMMAND ${BOOT_TEST}
             --expect "$ " --send "beep 5\\r" --expect "beep: usage: beep [HZ [MS]]"
             --expect "$ " --send "beep 440 0\\r" --expect "beep: usage" --expect "$ " --send "beep la\\r"
             --expect "beep: usage" --expect "$ " --send "play\\r" --expect "play: usage: play [-s | -n] FILE..."
             --expect "$ " --send "mixer loud\\r" --expect "mixer: usage: mixer [master|pcm|fm PERCENT]")
    # The system starts silent; with the "#" taken off /etc/rc's line (in a copy of the image), the first shell
    # plays the start-up chime before its first prompt: on a machine without the card, on the speaker.
    add_test(NAME sound.silent_start COMMAND ${SOUND_TEST} --expect "$ " --wait 0.5 --silent)
    add_test(NAME sound.chime COMMAND ${SOUND_TEST} --no-card
             --patch "#play ${sounds}/startup.tune= play ${sounds}/startup.tune"
             --expect "Welcome to perdiaOS." --expect "$ " --tones "523 659 784 1047 784 1047" --seconds 1.6-2.3)
    # A machine with no sound card: tunes play on the speaker (each note the right pitch, the rest silent, a chord
    # as its first note); a word that is no note is reported; every path to the card fails with ENODEV.
    add_test(NAME sound.no_card COMMAND ${SOUND_TEST} --no-card
             --expect "$ " --send "play ${sounds}/tests/scale.tune ${sounds}/tests/chord.tune\\r"
             --expect "$ " --send "play ${sounds}/tests/bad.tune\\r"
             --expect "play: ${sounds}/tests/bad.tune: bad note: h4/8"
             --expect "$ " --send "echo $?\\r" --expect "\\r\\n1\\r\\n"
             --expect "$ " --send "play ${apps_sounds}/ding.wav\\r" --expect "play: ${apps_sounds}/ding.wav: No such device"
             --expect "$ " --send "mixer\\r" --expect "mixer: /dev/mixer: No such device"
             --expect "$ " --send "dsptest\\r" --expect "dsptest: /dev/dsp: No such device"
             --expect "$ " --tones "262 330 392 523 440 262")
    # The FM chip (OPL2): the tune's notes on an instrument, a chord's three notes together (A4, C#5 and E5 repeat
    # together 110 times a second: the pitch heard is A2; the speaker would give A4); "-s" plays on the speaker
    # though the chip is there; "-n" only checks tunes (the shipped ones have no mistakes) and plays nothing.
    add_test(NAME sound.fm COMMAND ${SOUND_TEST}
             --expect "$ " --send "play ${sounds}/tests/scale.tune\\r" --expect "$ "
             --send "play ${sounds}/tests/chord.tune\\r" --expect "$ " --notes "C4 E4 G4 C5 A2")
    add_test(NAME sound.fm_speaker COMMAND ${SOUND_TEST}
             --expect "$ " --send "play -s ${sounds}/tests/scale.tune\\r" --expect "$ " --tones "262 330 392 523")
    add_test(NAME sound.tune_check COMMAND ${SOUND_TEST}
             --expect "$ " --send "play -n ${apps_sounds}/perdia.tune ${sounds}/startup.tune ${apps_sounds}/ding.wav\\r"
             --expect "$ " --send "echo $?\\r" --expect "\\r\\n0\\r\\n"
             --expect "$ " --send "play -n ${sounds}/tests/bad.tune\\r" --expect "bad note: h4/8"
             --expect "$ " --send "play ${sounds}/tests/odd.wav /nope\\r"
             --expect "odd.wav: not a .wav file this machine's sound card plays"
             --expect "play: /nope: No such file or directory"
             --expect "$ " --silent)
    # Sampled sound through the Sound Blaster's DSP and DMA: ding.wav comes out sample for sample; chirp.wav, longer
    # than the kernel's ring (the writer sleeps and is woken by the card's interrupt), rises unbroken from 300 to
    # 1200 Hz in its one second, also at a 286's speed.
    add_test(NAME sound.pcm COMMAND ${SOUND_TEST}
             --expect "$ " --send "play ${apps_sounds}/ding.wav\\r" --expect "$ " --pcm ding --seconds 0.3-0.6)
    add_test(NAME sound.pcm_long COMMAND ${SOUND_TEST}
             --expect "$ " --send "play ${sounds}/tests/chirp.wav\\r" --expect "$ " --rising 300-1200 --seconds 0.9-1.2)
    add_test(NAME sound.pcm_slow COMMAND ${SOUND_TEST} --slow --timeout 60
             --expect "$ " --send "play ${sounds}/tests/chirp.wav\\r" --expect "$ " --rising 300-1200 --seconds 0.9-1.2)
    # What a Sound Blaster 16 adds, through its own commands: 16-bit samples (by the second DMA controller's
    # channel 5), sample for sample; two channels, a tone on each side; a rate above the Sound Blaster 2.0's.
    add_test(NAME sound.pcm16 COMMAND ${SOUND_TEST}
             --expect "$ " --send "play ${sounds}/tests/wide.wav\\r" --expect "$ " --pcm wide --seconds 0.15-0.35)
    add_test(NAME sound.stereo COMMAND ${SOUND_TEST}
             --expect "$ " --send "play ${sounds}/tests/pair.wav\\r" --expect "$ " --stereo "440 660"
             --seconds 0.25-0.4)
    # The same files on an older card (a Sound Blaster 2.0: DSP 2.00 takes 8-bit mono only): play converts them, the
    # 16-bit ding to 8 bits and the two tones of pair.wav to one channel with both.
    add_test(NAME sound.convert16 COMMAND ${SOUND_TEST} --old-card
             --expect "$ " --send "play ${sounds}/tests/wide.wav\\r" --expect "$ " --pcm wide --seconds 0.15-0.35)
    add_test(NAME sound.convert_stereo COMMAND ${SOUND_TEST} --old-card
             --expect "$ " --send "play ${sounds}/tests/pair.wav\\r" --expect "$ " --pcm pair --seconds 0.25-0.4)
    # The system sounds (user/libsnd/system.inc): with a card, "beep error" plays the recording of
    # /usr/share/sounds/system (0.5 s: it matches tools/mksound.py's sys_error); with "system tones" in
    # /etc/sound.conf, or with no card, the speaker's two tones (0.4 s, 220 and 165 Hz).
    add_test(NAME sound.system_card COMMAND ${SOUND_TEST}
             --expect "$ " --send "beep error\\r" --expect "$ " --pcm sys_error --seconds 0.4-0.6)
    add_test(NAME sound.system_tones COMMAND ${SOUND_TEST} --patch "system samples=system tones  "
             --expect "$ " --send "beep error\\r" --expect "$ " --tones "220 165" --seconds 0.35-0.46)
    add_test(NAME sound.system_no_card COMMAND ${SOUND_TEST} --no-card
             --expect "$ " --send "beep error\\r" --expect "$ " --tones "220 165" --seconds 0.35-0.46)
    add_test(NAME sound.fast COMMAND ${SOUND_TEST}
             --expect "$ " --send "play ${sounds}/tests/fast.wav\\r" --expect "$ " --tones "1000" --seconds 0.08-0.14)
    # /bin/dsptest walks the driver's harder paths: samples that arrive while the card plays its last block join on
    # with no gap (one 500 Hz tone, 0.64 s), samples written just before a close are played out (1000 Hz), samples
    # dropped by a reset are not (no 2000 Hz).
    add_test(NAME sound.dsp_paths COMMAND ${SOUND_TEST}
             --expect "$ " --send "dsptest\\r" --expect "dsptest: rate 8000" --expect "dsptest: done" --expect "$ "
             --wait 0.5 --tones "500 1000" --seconds 0.66-0.76)
    # One program at a time plays (EBUSY for the second). Ctrl+C ends a playing program, and a program ended by a
    # signal is silenced at once: "dsptest kill" queues half a second of sound and sends itself SIGTERM, and next to
    # nothing of it is heard.
    add_test(NAME sound.busy COMMAND ${SOUND_TEST}
             --expect "$ " --send "play ${sounds}/tests/chirp.wav &\\r" --expect "$ " --wait 0.3
             --send "play ${apps_sounds}/ding.wav\\r" --expect "Device or resource busy" --expect "$ ")
    add_test(NAME sound.interrupt COMMAND ${SOUND_TEST}
             --expect "$ " --send "play ${apps_sounds}/perdia.tune\\r" --wait 0.5 --send "\\x03" --expect "^C"
             --expect "$ " --send "dsptest kill\\r" --expect "$ " --send "echo $?\\r" --expect "\\r\\n143\\r\\n"
             --expect "$ " --wait 0.7 --seconds 0-1.0)
    add_test(NAME sound.killed COMMAND ${SOUND_TEST}
             --expect "$ " --send "dsptest kill\\r" --expect "$ " --wait 0.7 --seconds 0-0.15)
    # The mixer: /bin/mixer sets and shows the card's volumes (32 steps each: 50 % reads back as 52 %), and the
    # devices are in /dev with Linux's numbers' kinds.
    add_test(NAME sound.mixer COMMAND ${BOOT_TEST}
             --expect "$ " --send "ls -l /dev/dsp\\r" --expect "crw-rw-rw-" --expect "/dev/dsp"
             --expect "$ " --send "ls /dev\\r" --expect "dsp" --expect "mixer" --expect "dmfm0"
             --expect "$ " --send "mixer\\r" --expect "mixer: /dev/mixer: No such device")
    add_test(NAME sound.mixer_card COMMAND ${SOUND_TEST}
             --expect "$ " --send "mixer master 50\\r" --expect "$ " --send "mixer pcm 100\\r" --expect "$ "
             --send "mixer fm 0\\r" --expect "$ " --send "mixer\\r" --expect "Sound Blaster DSP 4."
             --expect "master   52%  52%" --expect "pcm     100% 100%" --expect "fm        0%   0%" --expect "$ "
             --send "cat /dev/mixer\\r" --expect "$ " --silent)
    foreach(sound_test speaker silent_start chime no_card fm fm_speaker tune_check pcm pcm_long pcm_slow pcm16 stereo
            fast dsp_paths
            busy interrupt killed mixer_card)
        set_tests_properties(sound.${sound_test} PROPERTIES TIMEOUT 90)
    endforeach()
    # The perdia file system in the kernel (kernel/storage/pfs.inc, pfs_cache.inc; the VFS's side: vfs_mount.inc), read from
    # a 1.44 MB pfs floppy in drive B: (tests/pfs_floppy.py says what is on it), mounted on /mnt by the shell's mount.
    # ls -l shows each file's kind, permissions, size and time from its own inode (big.txt is from 2025: the year in
    # place of the time); a file is read whole, through its indirect block (big.txt's lines from 116 on), and through
    # the double indirect block and holes (sparse.bin, 300 000 bytes, read whole by tail); names of any length; ".."
    # from the volume's root goes back over the mount point to the boot floppy.
    set(PFS_TEST ${BOOT_TEST} --floppy-b ${PFS_FLOPPY})
    # (/etc/rc has mounted the disk in B: on /apps already: it is unmounted first.)
    set(PFS_MOUNT --expect "$ " --send "umount /apps\\r" --expect "umount /apps\\r\\n$ "
        --send "mount /dev/fd1 /mnt pfs\\r" --expect "pfs\\r\\n$ ")
    add_test(NAME pfs.ls_long COMMAND ${PFS_TEST} ${PFS_MOUNT}
             --send "ls -l /mnt\\r" "--expect=-rw-------     9300 Jun  1  2025 big.txt\\r\\n"
             --expect "lrwxrwxrwx       15 Nov 30 08:30 \\x1b[1;36mdeep\\x1b[0m -> docs/notes/deep\\r\\n"
             --expect "drwxr-xr-x     1024 Nov 30 08:30 \\x1b[1;34mdocs\\x1b[0m\\r\\n"
             "--expect=-rw-r--r--       35 Nov 30 08:30 hello.txt\\r\\n"
             "--expect=-rw-r--r--   300000 Nov 30 08:30 sparse.bin\\r\\n"
             "--expect=-rw-r--r--       13 Nov 30 08:30 this-is-a-rather-long-file-name-on-the-perdia-file-system.txt"
             --expect "$ " --send "ls -l /mnt/docs\\r" --expect "drwxr-x---     1024 Nov 30 08:30 \\x1b[1;34mnotes"
             --expect "$ " --screen "35 Nov 30 08:30 hello.txt")
    set(pfs_long_name "a-name-of-255-bytes-")
    string(REPEAT "x" 231 pfs_long_x)
    string(APPEND pfs_long_name "${pfs_long_x}.txt")
    add_test(NAME pfs.cat COMMAND ${PFS_TEST} ${PFS_MOUNT}
             --send "cat /mnt/hello.txt\\r" --expect "\\r\\nHello from the perdia file system.\\r\\n$ "
             --send "cat /mnt/big.txt\\r" --expect "\\r\\nbig.txt line 001: the quick" --expect "big.txt line 116: the"
             --expect "big.txt line 150: the quick brown fox jumps over the lazy dog\\r\\n$ "
             --send "tail -c 25 /mnt/sparse.bin\\r" --expect "\\r\\nthe end of a sparse file\\r\\n$ "
             --send "cat /mnt/this-is-a-rather-long-file-name-on-the-perdia-file-system.txt\\r"
             --expect "\\r\\nA long name.\\r\\n$ "
             --send "cd /mnt/long\\r" --expect "/mnt/long$ " --send "ls\\r" --expect "\\r\\n${pfs_long_name}"
             --expect "/mnt/long$ " --send "cat ../../readme.txt\\r" --expect "This floppy disk is a perdiaOS boot disk."
             --expect "/mnt/long$ " --send "cd ../..\\r" --expect "\\r\\n$ " --screen "It runs on an IBM PS/2")
    # Links: symbolic links followed in a path (relative, to a directory, a long one kept in a block of its own, an
    # absolute one out of the volume to the boot floppy's /etc/motd; a loop is stopped); a hard link is one inode
    # with two names (stat: the same inode, 2 links); stat of a directory and of a link itself, and through it (-L);
    # big.txt's 22 blocks of 512 bytes are its 10 data blocks and its indirect block.
    add_test(NAME pfs.links COMMAND ${PFS_TEST} ${PFS_MOUNT}
             --send "cat /mnt/docs/link-to-hello /mnt/deep/file.txt /mnt/docs/far\\r"
             --expect "\\r\\nHello from the perdia file system.\\r\\nA file three directories down.\\r\\nA file three directories down.\\r\\n$ "
             --send "cat /mnt/motd-link\\r" --expect "\\r\\nWelcome to perdiaOS." --expect "$ "
             --send "cat /mnt/loop\\r" --expect "cat: /mnt/loop: Too many levels of symbolic links\\r\\n$ "
             --send "stat /mnt/hello.txt /mnt/docs/hello-again.txt\\r" --expect "File: /mnt/hello.txt\\r\\n"
             --expect "Inode: 7           Links: 2" --expect "File: /mnt/docs/hello-again.txt\\r\\n"
             --expect "Inode: 7           Links: 2" --expect "$ "
             --send "cd /mnt/deep\\r" --expect "/mnt/deep$ " --send "ls\\r" --expect "file.txt" --expect "/mnt/deep$ "
             --send "cd /\\r" --expect "\\r\\n$ " --screen "Too many levels of symbolic links")
    # Through the block cache (kernel/storage/bcache.inc; on 1 MB, 32 buffers): big.txt's 11 blocks, then what was read
    # before them (a long link's block, hello.txt, the docs directory) again, and right; the holes of sparse.bin read
    # as zeros (pfs_zeros, in the kernel's tables); big.txt again from its start.
    add_test(NAME pfs.cache COMMAND ${PFS_TEST} --memory 1 ${PFS_MOUNT}
             --send "cat /mnt/docs/far /mnt/hello.txt\\r"
             --expect "\\r\\nA file three directories down.\\r\\nHello from the perdia file system.\\r\\n$ "
             --send "cat /mnt/big.txt\\r" --expect "big.txt line 150: the quick brown fox jumps over the lazy dog\\r\\n$ "
             --send "ls /mnt/docs\\r" --expect "hello-again.txt" --expect "$ "
             --send "cat /mnt/docs/far /mnt/docs/hello-again.txt\\r"
             --expect "\\r\\nA file three directories down.\\r\\nHello from the perdia file system.\\r\\n$ "
             --send "tail -c 25 /mnt/sparse.bin\\r" --expect "\\r\\nthe end of a sparse file\\r\\n$ "
             --send "cat /mnt/big.txt\\r" --expect "\\r\\nbig.txt line 001: the quick brown fox jumps over the lazy dog\\r\\n"
             --expect "big.txt line 150: the quick brown fox jumps over the lazy dog\\r\\n$ ")
    add_test(NAME pfs.stat COMMAND ${PFS_TEST} ${PFS_MOUNT}
             --send "stat /mnt/docs\\r" --expect "Size: 1024       Blocks: 2" --expect "directory\\r\\n"
             --expect "Device: 2,1    Inode: 5           Links: 3" --expect "Access: (0755/drwxr-xr-x)  Uid: 0  Gid: 0"
             --expect "Access: 2026-11-30 08:30:00\\r\\nModify: 2026-11-30 08:30:00\\r\\n" --expect "$ "
             --send "stat /mnt/deep\\r" --expect "File: /mnt/deep -> docs/notes/deep\\r\\n" --expect "symbolic link"
             --expect "(0777/lrwxrwxrwx)" --expect "$ "
             --send "stat -L /mnt/deep /mnt/big.txt\\r" --expect "File: /mnt/deep\\r\\n" --expect "directory"
             --expect "Inode: 10          Links: 2" --expect "Size: 9300       Blocks: 22" --expect "(0600/-rw-------)"
             --expect "Modify: 2025-06-01 12:00:00" --expect "$ " --screen "Modify: 2025-06-01 12:00:00")
    # Mistakes, as UNIX reports them; umount refuses while the volume is in use; after it /mnt is the boot floppy's
    # empty directory again; mounting again (on /etc, hiding the floppy's /etc) works; FAT reads on throughout.
    # The mount table as /dev/mounts gives it (kernel/fs/dev.inc), which "mount" alone shows.
    add_test(NAME pfs.mounts COMMAND ${PFS_TEST} ${PFS_MOUNT}
             --send "mount\\r" --expect "\\r\\n/dev/fd0 / vfat ro 0 0\\r\\ndevfs /dev devfs rw 0 0\\r\\n"
             --expect "tmpfs /tmp tmpfs rw 0 0\\r\\n/dev/fd1 /mnt pfs rw 0 0\\r\\n$ ")
    add_test(NAME pfs.errors COMMAND ${PFS_TEST} ${PFS_MOUNT}
             --send "cat /mnt/nope\\r" --expect "cat: /mnt/nope: No such file or directory"
             --send "cat /mnt/Hello.txt\\r" --expect "cat: /mnt/Hello.txt: No such file or directory"
             --send "cat /mnt/hello.txt/x\\r" --expect "cat: /mnt/hello.txt/x: Not a directory"
             --send "cat /mnt/docs\\r" --expect "cat: /mnt/docs: Is a directory"
             --send "mount /dev/fd1 /mnt pfs\\r" --expect "mount: /dev/fd1 on /mnt: Device or resource busy"
             --send "mount /dev/tty /etc pfs\\r" --expect "mount: /dev/tty on /etc: Block device required"
             --send "mount /dev/fd1 /etc vfat\\r" --expect "mount: /dev/fd1 on /etc: No such device"
             --send "mount /dev/fd1 /readme.txt pfs\\r" --expect "mount: /dev/fd1 on /readme.txt: Not a directory"
             --send "mount /dev/fd1\\r" --expect "mount: usage"
             --send "umount /etc\\r" --expect "umount: /etc: Invalid argument"
             --send "cd /mnt/docs\\r" --expect "/mnt/docs$ " --send "umount /mnt\\r"
             --expect "umount: /mnt: Device or resource busy" --send "cd /\\r" --expect "\\r\\n$ "
             --send "umount /mnt\\r" --expect "umount /mnt\\r\\n$ " --send "ls /mnt\\r" --expect "ls /mnt\\r\\n$ "
             --send "cat /mnt/hello.txt\\r" --expect "cat: /mnt/hello.txt: No such file or directory"
             --send "mount /dev/fd1 /etc pfs\\r" --expect "pfs\\r\\n$ " --send "cat /etc/hello.txt\\r"
             --expect "Hello from the perdia file system." --send "umount /etc\\r" --expect "umount /etc\\r\\n$ "
             --send "cat /etc/motd /readme.txt\\r" --expect "Welcome to perdiaOS."
             --expect "This floppy disk is a perdiaOS boot disk." --expect "$ " --screen "It runs on an IBM PS/2")
    # pfs written by the kernel (step 11c: kernel/storage/pfs_ops.inc and the files beside it; tests/pfs_write_test.py):
    # files of each size class written to a copy of the pfs floppy and read back on the host after umount (fsck_pfs.py
    # "clean"; on 1 MB too, where the cache's 32 buffers make it write dirty blocks back to make room); the order of
    # writes seen on the disk right after each change; QEMU killed at random points of a run of changes (fsck finds
    # only what it repairs without guessing); the timer's write-back; reboot writing everything and marking the volume
    # clean; an unclean volume mounted read-only.
    set(PFS_WRITE_TEST Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/pfs_write_test.py --qemu ${QEMU}
        --image ${PERDIA_IMAGE} --floppy ${PFS_FLOPPY})
    add_test(NAME pfs.write_sizes COMMAND ${PFS_WRITE_TEST} sizes)
    add_test(NAME pfs.write_sizes_1mb COMMAND ${PFS_WRITE_TEST} sizes --memory 1)
    add_test(NAME pfs.write_order COMMAND ${PFS_WRITE_TEST} order)
    add_test(NAME pfs.write_crash COMMAND ${PFS_WRITE_TEST} crash)
    add_test(NAME pfs.write_timer COMMAND ${PFS_WRITE_TEST} timer)
    add_test(NAME pfs.write_reboot COMMAND ${PFS_WRITE_TEST} reboot)
    add_test(NAME pfs.write_unclean COMMAND ${PFS_WRITE_TEST} unclean)
    # The mistakes, as UNIX reports them (the floppy's copy is a snapshot: nothing reaches the file).
    add_test(NAME pfs.write_errors COMMAND ${PFS_TEST} ${PFS_MOUNT}
             --send "mkdir /mnt/docs\\r" --expect "mkdir: /mnt/docs: File exists"
             --send "rmdir /mnt/docs\\r" --expect "rmdir: /mnt/docs: Directory not empty"
             --send "rmdir /mnt/hello.txt\\r" --expect "rmdir: /mnt/hello.txt: Not a directory"
             --send "rmdir /mnt\\r" --expect "rmdir: /mnt: Device or resource busy"
             --send "rm /mnt/docs\\r" --expect "rm: /mnt/docs: Is a directory"
             --send "ln /mnt/docs /mnt/docs2\\r" --expect "ln: /mnt/docs2: Operation not permitted"
             --send "ln /mnt/hello.txt /mnt/big.txt\\r" --expect "ln: /mnt/big.txt: File exists"
             --send "mv /mnt/hello.txt /tmp/x\\r" --expect "Invalid cross-device link"
             --send "mv /mnt/docs /mnt/docs/notes/inside\\r" --expect "Invalid argument"
             --send "cp /mnt/hello.txt /etc/x\\r" --expect "cp: /etc/x: Read-only file system"
             --send "mkdir /mnt/nope/x\\r" --expect "mkdir: /mnt/nope/x: No such file or directory"
             --send "echo x > /mnt/hello.txt/y\\r" --expect "Not a directory"
             --send "cd /mnt/docs\\r" --expect "/mnt/docs$ " --send "mkdir made\\r" --expect "/mnt/docs$ "
             --send "ls\\r" --expect "made" --expect "/mnt/docs$ " --send "rmdir made\\r" --expect "/mnt/docs$ "
             --send "cd /\\r" --expect "\\r\\n$ " --send "sync\\r" --expect "$ "
             --send "blkstat\\r" --expect " in use, 0 dirty")
    foreach(pfs_write_test sizes sizes_1mb order crash timer reboot unclean)
        set_tests_properties(pfs.write_${pfs_write_test} PROPERTIES TIMEOUT 180)
    endforeach()
    # What is not a pfs volume is refused with EINVAL: a FAT floppy in B: (the boot floppy's image), the boot floppy
    # in A: itself (which reads on), a pfs floppy whose superblock says version 2, one whose magic number is wrong; with no disk in B:, EIO.
    add_test(NAME pfs.not_pfs COMMAND ${BOOT_TEST} --floppy-b ${PERDIA_IMAGE}
             --expect "$ " --send "umount /apps\\r" --expect "$ " --send "mount /dev/fd1 /mnt pfs\\r" --expect "mount: /dev/fd1 on /mnt: Invalid argument"
             --send "mount /dev/fd0 /mnt pfs\\r" --expect "mount: /dev/fd0 on /mnt: Invalid argument"
             --send "ls /mnt\\r" --expect "ls /mnt\\r\\n$ "
             --send "cat /readme.txt\\r" --expect "This floppy disk is a perdiaOS boot disk.")
    add_test(NAME pfs.bad_superblock COMMAND ${BOOT_TEST} --floppy-b ${PFS_FLOPPY_BAD}
             --expect "$ " --send "umount /apps\\r" --expect "$ " --send "mount /dev/fd1 /mnt pfs\\r" --expect "mount: /dev/fd1 on /mnt: Invalid argument"
             --send "cat /mnt/hello.txt\\r" --expect "cat: /mnt/hello.txt: No such file or directory")
    add_test(NAME pfs.bad_magic COMMAND ${BOOT_TEST} --floppy-b ${PFS_FLOPPY_BAD_MAGIC}
             --expect "$ " --send "umount /apps\\r" --expect "$ " --send "mount /dev/fd1 /mnt pfs\\r" --expect "mount: /dev/fd1 on /mnt: Invalid argument")
    add_test(NAME pfs.no_disk COMMAND ${BOOT_TEST_NO_B}
             --expect "$ " --send "mount /dev/fd1 /mnt pfs\\r" --expect "mount: /dev/fd1 on /mnt: Input/output error"
             --send "echo still here\\r" --expect "\\r\\nstill here\\r\\n$ ")
    # The applications disk (docs/DISK.md): the disk in drive B: is /apps (/etc/rc mounted it); a program of it runs by
    # its name from the shell (/apps/bin is searched after /bin) and from the launcher's list, which has the system's
    # applications and the disk's; man finds the page of a program of the disk; a program that is not there is not
    # found. disk.no_apps boots with drive B: empty: the system works the same, quietly, with only its own programs
    # and applications.
    add_test(NAME disk.apps COMMAND ${BOOT_TEST} --timeout 30
             --expect "$ " --send "mount\\r" --expect "/dev/fd1 /apps pfs rw 0 0\\r\\n$ "
             --send "ls /apps\\r" --expect "bin" --expect "share" --expect "$ "
             --send "fcalc (1 + 2) * 3\\r" --expect "\\r\\n9\\r\\n$ "
             --send "man fcalc | cat\\r" --expect "    fcalc - a calculator for real numbers, on the floating-point unit\\r\\n"
             --expect "$ " --send "man -k calculator\\r" --expect "calc(1) - " --expect "fcalc(1) - " --expect "$ "
             --send "time fcalc 1\\r" --expect "real " --expect "$ "
             --keys "launch\\r" --screen "Run: _" --screen "Mines" --screen "Calculator" --screen "Files" --screen "Settings"
             --keys "fpu" --screen "Run: fpu_" --screen "FPU calc" --no-screen "Snake" --keys "\\r"
             --send "1 + 2\\r" --expect "\\r\\n3\\r\\n" --send "quit\\r" --expect "$ ")
    add_test(NAME disk.no_apps COMMAND ${BOOT_TEST_NO_B} --timeout 30
             --expect "Welcome to perdiaOS." --expect "$ " --no-screen "mount" --no-screen "rror"
             --send "mount\\r" --expect "tmpfs /tmp tmpfs rw 0 0\\r\\n$ "
             --send "ls /apps\\r" --expect "ls /apps\\r\\n$ "
             --send "snake\\r" --expect "sh: snake: command not found" --expect "$ "
             --send "man snake\\r" --expect "man: no page for snake" --expect "$ "
             --send "man sh | cat\\r" --expect "    sh - the command shell and its built-in commands\\r\\n" --expect "$ "
             --send "echo works\\r" --expect "\\r\\nworks\\r\\n$ "
             --keys "launch\\r" --screen "Run: _" --screen "Files" --screen "Settings" --no-screen "Snake"
             --no-screen "Calculator" --no-screen "launch:" --keys "{esc}" --expect "$ "
             --send "wm\\r" --pixel "8,200=14" --keys "{alt+ret}" --pixel-text "2=tty3 - sh"
             --keys "{alt+r}" --pixel-text "2=tty4 - launch" --tty 4 --screen "Files" --no-screen "Snake" --no-screen "launch:")
    # The real-time clock (kernel/drivers/cmos.inc). QEMU's clock starts at 2026-12-07 10:15:00 UTC in every test
    # (tests/boot_test.py) and runs on. /bin/date reads it through time(), "date +%s" through gettimeofday();
    # date -s sets it (stime) and it runs on from the new time, across midnight and into a new year; a date that does
    # not exist is refused. /dev/rtc reads as a line of text.
    add_test(NAME rtc.date COMMAND ${BOOT_TEST}
             --expect "$ " --send "date\\r" --expect "Mon Dec  7 10:15:" --expect " UTC 2026\\r\\n$ "
             --send "cat /dev/rtc\\r" --expect "\\r\\n2026-12-07 10:15:" --expect "$ "
             --send "date -s \"2026-12-31 23:59:58\"\\r" --expect "Thu Dec 31 23:59:58 UTC 2026\\r\\n$ "
             --send "sleep 3\\r" --expect "$ " --send "date\\r" --expect "Fri Jan  1 00:00:0" --expect " UTC 2027\\r\\n$ "
             --send "date -s 2026-12-07 10:15:00\\r" --expect "$ " --send "date +%s\\r" --expect "\\r\\n179663850"
             --expect "$ " --send "date -s 2027-02-29 12:00:00\\r" --expect "date: invalid date '2027-02-29 12:00:00'"
             --expect "$ " --send "echo $?\\r" --expect "\\r\\n1\\r\\n" --screen "Fri Jan  1 00:00:0")
    # The clock in binary and 12-hour mode (a kernel that sets register B so at start: kernel/drivers/cmos.inc): a time
    # set in either half of the day, at noon and at midnight, reads back as set, and the clock runs across 12 PM to 1 PM.
    add_test(NAME rtc.binary12 COMMAND ${BOOT_TEST} --image ${PERDIA_RTCBIN_IMAGE}
             --expect "$ " --send "date -s \"2026-12-07 15:30:20\"\\r" --expect "Mon Dec  7 15:30:20 UTC 2026\\r\\n$ "
             --send "cat /dev/rtc\\r" --expect "\\r\\n2026-12-07 15:30:2" --expect "$ "
             --send "date -s \"2026-12-07 00:30:00\"\\r" --expect "Mon Dec  7 00:30:00 UTC 2026\\r\\n$ "
             --send "date -s \"2026-12-07 12:30:00\"\\r" --expect "Mon Dec  7 12:30:00 UTC 2026\\r\\n$ "
             --send "date -s \"2026-12-07 23:59:58\"\\r" --expect "Mon Dec  7 23:59:58 UTC 2026\\r\\n$ "
             --send "sleep 3\\r" --expect "$ " --send "date\\r" --expect "Tue Dec  8 00:00:0" --expect " UTC 2026\\r\\n$ "
             --send "date -s \"2026-12-07 11:59:58\"\\r" --expect "$ "
             --send "sleep 3\\r" --expect "$ " --send "date\\r" --expect "Mon Dec  7 12:00:0" --expect " UTC 2026\\r\\n$ "
             --send "date +%s\\r" --expect "\\r\\n17966" --expect "$ ")
    # ls -l shows the year in place of the time of day for a file written more than six months ago (182.62 days:
    # 2027-06-07 14:54:36 for the floppy's files, dated 2026-12-07 00:00), or in the future.
    add_test(NAME rtc.ls_year COMMAND ${BOOT_TEST}
             --expect "$ " --send "ls -l /readme.txt\\r" --expect " Dec  7 00:00 /readme.txt"
             --expect "$ " --send "date -s 2027-07-01 00:00:00\\r" --expect "$ "
             --send "ls -l /readme.txt\\r" --expect " Dec  7  2026 /readme.txt"
             --expect "$ " --send "date -s 2027-06-07 14:00:00\\r" --expect "$ "
             --send "ls -l /readme.txt\\r" --expect " Dec  7 00:00 /readme.txt"
             --expect "$ " --send "date -s 2027-06-07 16:00:00\\r" --expect "$ "
             --send "ls -l /readme.txt\\r" --expect " Dec  7  2026 /readme.txt"
             --expect "$ " --send "date -s 2026-12-06 00:00:00\\r" --expect "$ "
             --send "ls -l /readme.txt\\r" --expect " Dec  7  2026 /readme.txt")
    # The CMOS memory as /dev/nvram (kernel/fs/dev.inc), shown by /bin/cmos: QEMU's configuration (a 1.44 MB drive
    # A:, 640 KB) and its checksum, which QEMU leaves wrong. cmos fix writes a valid configuration, the kernel makes
    # the checksum right, and the memory still holds both after a reboot.
    add_test(NAME cmos.fix COMMAND ${BOOT_TEST} --allow-reboot
             --expect "$ " --send "cmos\\r" --expect "10h  floppy drives      44h  A: 1.44 MB 3.5\", B: 1.44 MB 3.5\""
             --expect "15h  base memory        640 KB" --expect "2Eh  checksum           " --expect "  invalid: "
             --expect "$ " --send "cmos fix\\r" --expect "cmos: configuration written"
             --expect "12h  hard disks         90h  C: type 9, D: none"
             --expect "14h  equipment          03h  1 floppy drive, EGA/VGA, coprocessor" --expect "  valid\\r\\n  32h  PS/2 CRC"
             --send "reboot\\r" --expect "perdiaOS kernel" --expect "$ " --send "cmos\\r"
             --expect "0Eh  diagnostic status  00h  no errors" --expect "90h  C: type 9" --expect "  valid\\r\\n  32h  PS/2 CRC"
             --send "cmos nope\\r" --expect "cmos: usage: cmos [fix]" --screen "  valid")
    # The PS/2's layout (docs/HARDWARE.md): on an AT-type machine (QEMU) cmos fix writes 11h but the kernel leaves
    # 32h-33h alone (32h is the century: 20h); on a kernel made to take the PS/2's layout, the kernel's CRC of 10h-31h
    # is the one tests/cmos_crc_test.py works out.
    add_test(NAME cmos.at_layout COMMAND ${BOOT_TEST}
             --expect "$ " --send "cmos fix\\r" --expect "11h  PS/2 hard disk     09h  C: type 9"
             --expect "  32h  PS/2 CRC           2000h  invalid on a PS/2: the CRC of 10h-31h is " --expect "$ ")
    add_test(NAME cmos.ps2_crc COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/cmos_crc_test.py
             --qemu ${QEMU} --image ${PERDIA_PS2CMOS_IMAGE})
    # Time zones (lib/tz.inc; the floppies of tests/tz hold /etc/TZ): date shows the zone's time and its name, the
    # clock itself staying UTC; "date -s" takes the zone's time. Central European Time, CET-1CEST,M3.5.0,M10.5.0/3: the test machine's
    # 10:15 UTC on 2026-12-07 is 11:15 CET; at 01:00 UTC on the last Sunday of March (2027-03-28) the clocks go from 02:00
    # to 03:00 and at 01:00 UTC on the last Sunday of October (2027-10-31, the 3:00 of the daylight saving time) back
    # from 03:00 to 02:00; the seconds before each (58 of the minute before) are still the old time. Australian Eastern Time,
    # AEST-10AEDT,M10.1.0,M4.1.0/3, has its summer in January (the rules' start is the later of the year's two).
    set(TZ_CET_TEST Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/boot_test.py --qemu ${QEMU} --image ${PERDIA_TZ_cet_IMAGE} --floppy-b ${PERDIA_APPS_IMAGE})
    set(TZ_AEST_TEST Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/boot_test.py --qemu ${QEMU} --image ${PERDIA_TZ_aest_IMAGE} --floppy-b ${PERDIA_APPS_IMAGE})
    add_test(NAME tz.cet COMMAND ${TZ_CET_TEST}
             --expect "$ " --send "date\\r" --expect "Mon Dec  7 11:15:" --expect " CET 2026\\r\\n$ "
             --send "date +%s\\r" --expect "\\r\\n179663850" --expect "$ "
             --send "date -s 2027-03-28 01:59:58\\r" --expect "Sun Mar 28 01:59:5" --expect " CET 2027\\r\\n$ "
             --send "date -s 2027-03-28 03:00:00\\r" --expect "Sun Mar 28 03:00:0" --expect " CEST 2027\\r\\n$ "
             --send "date -s 2027-03-28 02:30:00\\r" --expect "Sun Mar 28 03:30:0" --expect " CEST 2027\\r\\n$ "
             --send "date -s 2027-07-01 14:00:00\\r" --expect "Thu Jul  1 14:00:00 CEST 2027\\r\\n$ "
             --send "date +%s\\r" --expect "\\r\\n18144" --expect "$ "
             --send "date -s 2027-10-31 01:59:58\\r" --expect "Sun Oct 31 01:59:5" --expect " CEST 2027\\r\\n$ "
             --send "date -s 2027-10-31 02:00:00\\r" --expect "Sun Oct 31 02:00:0" --expect " CET 2027\\r\\n$ "
             --send "date -s 2027-01-02 00:30:00\\r" --expect "Sat Jan  2 00:30:0" --expect " CET 2027\\r\\n$ ")
    add_test(NAME tz.aest COMMAND ${TZ_AEST_TEST}
             --expect "$ " --send "date\\r" --expect "Mon Dec  7 21:15:" --expect " AEDT 2026\\r\\n$ "
             --send "date -s 2027-01-15 11:00:00\\r" --expect "Fri Jan 15 11:00:0" --expect " AEDT 2027\\r\\n$ "
             --send "date -s 2027-07-15 10:00:00\\r" --expect "Thu Jul 15 10:00:0" --expect " AEST 2027\\r\\n$ "
             --send "date -s 2027-04-04 01:59:58\\r" --expect "Sun Apr  4 01:59:5" --expect " AEDT 2027\\r\\n$ "
             --send "date -s 2027-04-04 02:00:00\\r" --expect "Sun Apr  4 02:00:0" --expect " AEST 2027\\r\\n$ "
             --send "date -s 2027-10-03 01:59:58\\r" --expect "Sun Oct  3 01:59:5" --expect " AEST 2027\\r\\n$ "
             --send "date -s 2027-10-03 03:00:00\\r" --expect "Sun Oct  3 03:00:0" --expect " AEDT 2027\\r\\n$ ")
    # The files' times are the zone's too (ls -l, stat, /bin/files): the floppy's files were written at 00:00 UTC on
    # 2026-12-07, which is 01:00 in CET, 10:00 in AEDT and the evening before in PST (-8: 16:00 on 2026-12-06).
    set(TZ_WEST_TEST Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/boot_test.py --qemu ${QEMU} --image ${PERDIA_TZ_west_IMAGE} --floppy-b ${PERDIA_APPS_IMAGE})
    add_test(NAME tz.files_cet COMMAND ${TZ_CET_TEST}
             --expect "$ " --send "ls -l /etc/motd\\r" --expect " Dec  7 01:00 " --expect "motd" --expect "$ "
             --send "stat /etc/motd\\r" --expect "Modify: 2026-12-07 01:00:00" --expect "$ ")
    add_test(NAME tz.files_west COMMAND ${TZ_WEST_TEST}
             --expect "$ " --send "ls -l /etc/motd\\r" --expect " Dec  6 16:00 " --expect "motd" --expect "$ "
             --send "stat /etc/motd\\r" --expect "Modify: 2026-12-06 16:00:00" --expect "$ ")
    add_test(NAME tz.files_window COMMAND ${TZ_WEST_TEST} --timeout 40 --memory 2
             --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "files &\\r" --pixel-text "2=Files"
             --pixel-text "238=readme.txt" --pixel-text "238=2026-12-06")
    # A zone with its rules as days of the year, QST-1QDT,J91/2,300/3: "J91" is 1 April in every year, and "300", which
    # counts a 29 February, is 28 October in 2027 and 27 October in 2028 (a leap year).
    set(TZ_JULIAN_TEST Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/boot_test.py --qemu ${QEMU} --image ${PERDIA_TZ_julian_IMAGE} --floppy-b ${PERDIA_APPS_IMAGE})
    add_test(NAME tz.julian COMMAND ${TZ_JULIAN_TEST}
             --expect "$ " --send "date\\r" --expect "Mon Dec  7 11:15:" --expect " QST 2026\\r\\n$ "
             --send "date -s 2027-04-01 01:59:58\\r" --expect "Thu Apr  1 01:59:5" --expect " QST 2027\\r\\n$ "
             --send "date -s 2027-04-01 03:00:00\\r" --expect "Thu Apr  1 03:00:0" --expect " QDT 2027\\r\\n$ "
             --send "date -s 2027-10-28 01:59:58\\r" --expect "Thu Oct 28 01:59:5" --expect " QDT 2027\\r\\n$ "
             --send "date -s 2027-10-29 00:00:00\\r" --expect "Fri Oct 29 00:00:0" --expect " QST 2027\\r\\n$ "
             --send "date -s 2028-03-31 12:00:00\\r" --expect "Fri Mar 31 12:00:0" --expect " QST 2028\\r\\n$ "
             --send "date -s 2028-04-01 03:00:00\\r" --expect "Sat Apr  1 03:00:0" --expect " QDT 2028\\r\\n$ "
             --send "date -s 2028-10-26 12:00:00\\r" --expect "Thu Oct 26 12:00:0" --expect " QDT 2028\\r\\n$ "
             --send "date -s 2028-10-27 12:00:00\\r" --expect "Fri Oct 27 12:00:0" --expect " QST 2028\\r\\n$ ")
    # Protected mode (step 8): the kernel says so at boot; a program that loads a kernel selector, reads past its own
    # segment or executes CLI is ended by the CPU's general protection fault as Linux ends one on SIGSEGV ($? is 139),
    # and the shell goes on; a system call given a pointer past the program's segment returns -EFAULT. ("segv limit",
    # a read past the segment's limit, is not tested here: QEMU's CPU emulation does not check data segment limits;
    # it is checked on the PS/2 in 86Box. Nor does QEMU stop a write to a code segment, so "segv lib", a write through
    # the selector of /lib/libc.so, is checked here by the CPU's VERR and VERW, and the #GP itself on the PS/2.)
    add_test(NAME pm.boot COMMAND ${BOOT_TEST}
             --expect "protected mode: 286, A20 on" --expect "$ ")
    add_test(NAME pm.segv COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE}
             --expect "$ " --send "segv selector\\r" --expect "killed: general protection fault (#GP) at 0007:"
             --expect "Segmentation fault" --expect "$ " --send "echo $?\\r" --expect "139"
             --expect "$ " --send "segv cli\\r" --expect "Segmentation fault"
             --expect "$ " --send "hello again\\r" --expect "argv[1] = again"
             --expect "$ " --send "segv efault\\r" --expect "write(past the segment) = -14"
             --expect "$ " --send "echo $?\\r" --expect "0"
             --expect "$ " --send "segv lib\\r" --expect "segv: /lib/libc.so's selector 23: readable, not writable"
             --expect "$ ")
    # Processes (step 10, docs/PROCESSES.md). The shell is /bin/sh, pid 1, at ring 3; each program it runs is a
    # process of its own. A background job ("spin &", a loop that makes no system call) runs while the shell and a
    # foreground program still answer: the timer preempts it. ps lists the processes from /dev/procs; kill ends one,
    # and the shell reports it at a later prompt, as bash does (before or after the next command's: "sleep 1" gives
    # the job the time to end). A job asleep in nanosleep ("spin sleep") is S, and leaves the CPU to the others.
    add_test(NAME proc.background COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 15
             --expect "$ " --send "spin &\\r" --expect "[1] 2\\r\\n$ "
             --send "hello both\\r" --expect "argv[1] = both\\r\\n$ "
             --send "echo still here\\r" --expect "\\r\\nstill here\\r\\n$ "
             --send "ps\\r" --expect "  PID  PPID STAT TTY  NAME\\r\\n    1     0 S    tty1 sh\\r\\n    2     1 R    tty1 spin\\r\\n"
             --expect " ps\\r\\n$ " --send "spin &\\r" --expect "[2] 5\\r\\n$ "
             --send "kill 2\\r" --send "sleep 1\\r" --expect "[1]+ Terminated\\r\\n" --expect "$ "
             --send "kill -KILL 5\\r" --send "sleep 1\\r" --expect "[2]+ Killed\\r\\n" --expect "$ "
             --send "kill 2\\r" --expect "kill: 2: No such process" --expect "$ "
             --send "spin sleep &\\r" --expect "[1] 9\\r\\n$ " --send "echo awake\\r" --expect "\\r\\nawake\\r\\n$ "
             --send "ps\\r" --expect "    9     1 S    tty1 spin\\r\\n" --expect " ps\\r\\n$ " --send "kill 9\\r" --expect "$ "
             --send "clear\\r" --expect "$ " --send "ps\\r" --expect "    1     0 S    tty1 sh" --expect " ps\\r\\n$ "
             --no-screen "spin")
    # Ctrl+C ends a foreground program that never makes a system call (the SIGINT is acted on when the timer
    # interrupts it at ring 3), from the keyboard or COM1; $? is 128 + 2.
    add_test(NAME proc.intr_spin COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE}
             --expect "$ " --send "spin\\r" --expect "spin\\r\\n" --keys "{ctrl+c}" --expect "^C\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n130\\r\\n$ "
             --send "spin\\r" --expect "spin\\r\\n" --send "\\x03" --expect "^C\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n130\\r\\n$ ")
    # A pseudo-terminal (kernel/fs/pty.inc): /bin/ptytest opens /dev/ptmx, runs /bin/sh on the terminal it gives and
    # types at it through the master: a command's output comes back, the shell's child reads the size the master
    # set (TIOCGWINSZ), Up from an escape sequence brings the history back, 03h stops yes in the terminal's
    # foreground, and closing the master hangs the terminal up (the shell ends by SIGHUP).
    add_test(NAME pty.shell COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE}
             --expect "$ " --send "ptytest\\r" --expect "ptytest: /dev/tty2\\r\\n$ "
             --expect "echo hello\\r\\nhello\\r\\n$ "
             --expect "ptytest size\\r\\nptytest: 24 rows, 60 columns\\r\\n$ "
             --expect "ptytest size\\r\\nptytest: 24 rows, 60 columns\\r\\n$ "
             --expect "^C\\r\\n$ "
             --expect "ptytest: the shell ended by signal 1\\r\\nptytest: ok\\r\\n$ "
             --send "ps\\r" --expect " ps\\r\\n$ " --no-screen " tty2 sh")
    # /dev/fb0 (kernel/fs/fb.inc): /bin/fbtest owns screen 7. It maps the planes, takes the ports (IOPL 3) and draws
    # the screen green with a yellow band itself; its keys come to it as events, not to tty1; Alt+Shift+F1 asks it to
    # release the screen, and the console comes back exactly as tty1's grid draws it; plain Alt+F7 gives the screen
    # back to fbtest, which draws again; q ends it, and its end gives the console back.
    add_test(NAME fb.owner COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE}
             --expect "$ " --send "fbtest\\r" --expect "fbtest: acquired\\r\\n"
             --pixel "320,240=2" --pixel "8,8=11" --pixel "639,479=2"
             --keys "a" --expect "fbtest: key a\\r\\n"
             --keys "{alt+shift+f1}" --expect "fbtest: released\\r\\n" --pixels ""
             --keys "{alt+f7}" --expect "fbtest: acquired\\r\\n" --pixel "320,240=2"
             --keys "q" --expect "fbtest: key q\\r\\n$ " --pixels "$ "
             --send "echo back\\r" --expect "\\r\\nback\\r\\n$ ")
    # The ring of messages to the window server fills: three programs send fills far faster than the server draws
    # them, so their writes wait for room together; every program must end, and the server must go on (0.36.1: a
    # waiting writer's message was overwritten by another's, and every graphical program stopped for good).
    add_test(NAME win.flood COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --memory 2 --timeout 60
             --expect "$ " --keys "{alt+f7}" ${LOGIN_ENTER} --pixel-text "2=tty2 - sh"
             --keys "winflood\\r" --tty 2 --screen "winflood: ok"
             --keys "echo after\\r" --screen "after\n$")
    # A program makes processes: fork and wait4 (each child's status comes back to its parent), vfork with execve,
    # wait4 with no child left (-ECHILD), and a child that ignores SIGTERM but not SIGKILL.
    add_test(NAME proc.fork COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE}
             --expect "$ " --send "forktest\\r"
             --expect "forktest: children ended with statuses 10 11 12\\r\\n"
             --expect "forktest: vfork + execve /bin/false: status 1\\r\\n"
             --expect "forktest: wait4 with no child left: -10 (No child processes)\\r\\n"
             --expect "forktest: SIGTERM ignored, then SIGKILL: signal 9\\r\\n"
             --expect "forktest: ok\\r\\n$ " --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ ")
    # Signals (kernel/syscall/sys_signal.inc, sig_deliver.inc; docs/PROCESSES.md, "Signals"), from /bin/sigtest:
    # handlers called with the signal in AX and on the stack, every register kept (from a system call and from the
    # timer's interrupt); a blocked signal pending, then delivered; a read interrupted (-EINTR) or started again
    # (SA_RESTART); nanosleep's time left; SIGCHLD; a child stopped and continued; the faults to handlers; an FPU error
    # to a handler with its status word, and thrown away under SIG_IGN; close-on-exec; sessions.
    add_test(NAME sig.handlers COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 30
             --expect "$ " --send "sigtest\\r"
             --expect "sigtest: handler ran for signal 10\\r\\n" --expect "sigtest: registers kept across the handler\\r\\n"
             --expect "sigtest: blocked SIGUSR1 pending, then delivered\\r\\n"
             --expect "sigtest: SIGUSR2 taken from the timer, loop registers kept\\r\\n"
             --expect "sigtest: read interrupted: -4\\r\\n" --expect "sigtest: read started again under SA_RESTART: late\\r\\n"
             --expect "sigtest: nanosleep cut short: -4, seconds left: 1\\r\\n"
             --expect "sigtest: SIGCHLD for a child's end\\r\\n"
             --expect "sigtest: stopped (wait4: 4991), continued, then ended by signal 15\\r\\n"
             --expect "sigtest: divide by zero to the SIGFPE handler: exit 42\\r\\n"
             --expect "sigtest: protection fault to the SIGSEGV handler: exit 43\\r\\n"
             --expect "sigtest: SIGKILL cannot be caught: -22\\r\\n"
             --expect "sigtest: FPU error to the SIGFPE handler: exit 44\\r\\n"
             --expect "sigtest: FPU error under SIG_IGN: the program goes on\\r\\n"
             --expect "sigtest: FD_CLOEXEC set and cleared; execve closed it: exit 0\\r\\n"
             --expect "sigtest: setsid made a session, a second is refused, TIOCSCTTY refused\\r\\n"
             --expect "sigtest: ok\\r\\n$ ")
    # Orphans (TECH_DEBT.md TD-177, paid): a process that ends after its parent is init's; the console's shell, at its
    # prompt, collects it on SIGCHLD at once (user/sh/jobs.inc), so ps never shows it as Z.
    add_test(NAME sig.orphan COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 15
             --expect "$ " --send "sigtest orphan\\r" --expect "$ " --expect "sigtest: orphan ends\\r\\n"
             --send "ps\\r" --expect "  PID  PPID STAT TTY  NAME\\r\\n    1     0 S    tty1 sh\\r\\n" --no-expect " Z ")
    # Job control (user/sh/jobs.inc; kernel/syscall/sys_tty.inc): Ctrl+Z stops the foreground job ($? 148), jobs lists
    # it, bg continues it in the background, fg brings it back to the terminal, where Ctrl+C ends it; Ctrl+\ ends a
    # program with SIGQUIT ("Quit", $? 131).
    add_test(NAME shell.jobs COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 15
             --expect "$ " --send "spin\\r" --expect "spin\\r\\n" --send "\\x1a" --expect "^Z\\r\\n[1]+ Stopped spin\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n148\\r\\n$ " --send "jobs\\r" --expect "\\r\\n[1]+ Stopped spin\\r\\n$ "
             --send "bg\\r" --expect "\\r\\n[1]+ spin &\\r\\n$ " --send "jobs\\r" --expect "\\r\\n[1]+ Running spin\\r\\n$ "
             --send "fg\\r" --expect "fg\\r\\nspin\\r\\n" --send "\\x03" --expect "^C\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n130\\r\\n$ "
             --send "spin\\r" --expect "spin\\r\\n" --send "\\x1c" --expect "^\\\\\\r\\nQuit\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n131\\r\\n$ ")
    # A background job that reads its terminal is stopped (SIGTTIN, TECH_DEBT.md TD-083, paid) and said to be before
    # the next prompt; fg gives it the terminal, and it reads the line typed and the end of file (Ctrl+D).
    add_test(NAME shell.job_read COMMAND ${BOOT_TEST} --timeout 15
             --expect "$ " --send "wc &\\r" --expect "[1] 2\\r\\n$ " --send "sleep 1\\r" --expect "[1]+ Stopped wc\\r\\n$ "
             --send "fg\\r" --expect "fg\\r\\nwc\\r\\n" --send "hello\\r" --expect "hello\\r\\n" --send "\\x04"
             --expect "1 1 6\\r\\n$ ")
    # The shell's history (user/sh/edit.inc): Up twice brings back the line before the last.
    add_test(NAME shell.history COMMAND ${BOOT_TEST}
             --expect "$ " --send "echo one\\r" --expect "\\r\\none\\r\\n$ " --send "echo two\\r" --expect "\\r\\ntwo\\r\\n$ "
             --send "\\x1b[A\\x1b[A\\r" --expect "\\r\\none\\r\\n$ " --send "\\x1b[A\\x1b[A\\x1b[B\\r" --expect "\\r\\none\\r\\n$ ")
    # A terminal's modes (kernel/syscall/sys_tty.inc, TECH_DEBT.md TD-120 paid, TD-230 in part), from /bin/ttytest through
    # a pseudo-terminal: a new terminal's termios, poll in the canonical mode, ECHO apart from ICANON, VMIN and VTIME,
    # ICRNL, ISIG off, TCSETSF, SIGWINCH, and the hangup (read 0, write EIO, the unit free again: TD-111).
    add_test(NAME tty.termios COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 15
             --expect "$ " --send "ttytest\\r"
             --expect "ttytest: modes ISIG ICANON ECHO ICRNL, VINTR 3 VERASE 8 VKILL 21 VEOF 4 VSUSP 26 VMIN 1\\r\\n"
             --expect "ttytest: poll: readable only at a line's end\\r\\n"
             --expect "ttytest: ECHO off: the line read, nothing echoed\\r\\n"
             --expect "ttytest: VMIN 0 VTIME 0 read nothing; VMIN 0 VTIME 3 waited; VMIN 2 read 2\\r\\n"
             --expect "ttytest: Enter read as NL with ICRNL, as CR without; Ctrl+C a byte without ISIG\\r\\n"
             --expect "ttytest: TCSETSF threw the typed keys away\\r\\n" --expect "ttytest: SIGWINCH after the size changed\\r\\n"
             --expect "ttytest: hung up: read 0, write -5; the unit free again, the old descriptor hung up\\r\\n"
             --expect "ttytest: ok\\r\\n$ ")
    # /dev/ttyS0's termios (kernel/fs/ttys.inc, TECH_DEBT.md TD-150 in part): its speed and VMIN/VTIME read and set, a
    # speed it has not refused; COM1 is the console's again after (the shell answers on it).
    add_test(NAME tty.serial_modes COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE}
             --expect "$ " --send "ttytest serial\\r" --screen "ttytest: /dev/ttyS0: B115200 VMIN 0 VTIME 10"
             --expect "ttytest: serial ok\\r\\n$ " --send "echo back\\r" --expect "\\r\\nback\\r\\n$ ")
    # A fork bomb on the PS/2's 2 MB: fork is refused at the process table's limit (16: the shell, forktest and 14
    # children) with EAGAIN, long before memory runs out (each child is a block of forktest's size); the children are
    # ended, the system goes on, and the free memory is what it was.
    add_test(NAME proc.fork_bomb COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE}
             --expect "$ " --send "free\\r" --same "free=(Mem: +639 +[0-9]+\\r\\nHigh: +1024 +[0-9]+)"
             --expect "$ " --send "forktest bomb\\r"
             --expect "forktest: 14 children, then fork = -11 (Resource temporarily unavailable)\\r\\n"
             --expect "forktest: all children ended by SIGTERM\\r\\nforktest: ok\\r\\n$ "
             --send "free\\r" --same "free=(Mem: +639 +[0-9]+\\r\\nHigh: +1024 +[0-9]+)"
             --send "hello alive\\r" --expect "argv[1] = alive\\r\\n$ ")
    # Memory (kernel/proc/mem.inc; docs/PROCESSES.md, "Memory"): a program's block is given back when it ends: many
    # programs one after another, and copies of a program grown to 60000 bytes made until memory runs out on 1 MB
    # (fork gives ENOMEM before the process table is full), leave the free memory as it was (the libraries' blocks
    # too, once no program uses them), in one piece: the memory map has one free block from after the last block in
    # use (memmap's libc) to the process area, the copies' blocks merged again.
    set(true_steps)
    foreach(n RANGE 1 20)
        list(APPEND true_steps --send "true\\r" --expect "$ ")
    endforeach()
    add_test(NAME proc.memory COMMAND ${BOOT_TEST} --timeout 20 --memory 1
             --expect "$ " --send "free\\r" --same "free=(Mem: +639 +[0-9]+\\r\\nHigh: +0 +0\\r\\nShared: +0)\\r\\n"
             --expect "$ " ${true_steps} --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ "
             --send "memtest fill\\r"
             --expect " copies, then fork = -12 (Cannot allocate memory)\\r\\n"
             --expect "memtest: ok\\r\\n$ "
             --send "hello\\r" --expect "$ " --send "free\\r"
             --same "free=(Mem: +639 +[0-9]+\\r\\nHigh: +0 +0\\r\\nShared: +0)\\r\\n"
             --send "memmap\\r" --same "merged=K  shared libraries\\r\\n[0-9A-F]+  (07FFFF)    ")
    # brk (kernel/syscall/sys_brk.inc): a program's segment grows and shrinks; what it adds reads zero; growing when
    # another block follows moves the program to a new block, its bytes kept; below the image's size, or past 65 520
    # bytes, is refused. The memory map (/dev/memmap, /bin/memmap) shows every block from 0 with its owner: the fixed
    # regions of kernel.layout, the shell's block, the storage segment and the block cache above 1 MB (docs/STORAGE.md),
    # the free memory after them.
    add_test(NAME mem.brk COMMAND ${BOOT_TEST}
             --expect "$ " --send "free\\r" --same "free=(Mem: +639 +[0-9]+)\\r\\n"
             --expect "$ " --send "memtest\\r" --expect "memtest: brk ok\\r\\n$ "
             --send "free\\r" --same "free=(Mem: +639 +[0-9]+)\\r\\n")
    add_test(NAME mem.map COMMAND ${BOOT_TEST}
             --expect "$ " --send "memmap\\r" --expect "START   END        SIZE  OWNER\\r\\n"
             --expect "000000  00FFFF      64K  vectors, BIOS data, tty1's grid\\r\\n"
             --expect "010000  01FFFF      64K  kernel\\r\\n020000  "
             --expect "K  1 sh\\r\\n"
             --expect "080000  08FFFF      64K  process area: kernel stacks, LDTs\\r\\n"
             --expect "090000  09FFFF      64K  kernel's tables, BIOS's last KB\\r\\n"
             --expect "0A0000  0FFFFF     384K  video memory, ROMs\\r\\n"
             --expect "100000  " --expect "K  storage segment\\r\\n" --expect "K  block cache\\r\\n"
             --expect "  1FFFFF  " --expect "K  free\\r\\n$ ")
    # Shared libraries (docs/LIBRARIES.md): most of /bin imports /lib/libc.so; /bin/sh and /bin/true carry their own
    # copy (both kinds run). Programs running at once share one copy: the shared libraries' memory ("Shared", free)
    # is the same with one background spin as with two, and a third program is given the same
    # selector, 17h (23: the first library's), not a second library's; the library's block is given back when the last
    # importer ends. A program reached from another by execve (badcalls runs hello) and after fork (forktest, the
    # proc.* tests) calls the library too.
    add_test(NAME lib.shared COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 20
             --expect "$ " --send "spin &\\r" --expect "[1] 2\\r\\n$ "
             --send "free\\r" --same "shared=Shared: +([1-9][0-9]*)\\r\\n" --send "spin &\\r" --expect "[2] 3\\r\\n$ "
             --send "free\\r" --same "shared=Shared: +([1-9][0-9]*)\\r\\n"
             --send "hello shared\\r" --expect "argv[1] = shared\\r\\n$ "
             --send "segv lib\\r" --expect "selector 23: readable, not writable\\r\\n"
             --send "kill 2\\r" --expect "$ " --send "kill 3\\r" --expect "$ " --send "echo done\\r" --expect "done\\r\\n"
             --send "echo again\\r" --expect "again\\r\\n" --send "free\\r" --expect "Shared:            0\\r\\n"
             --send "true\\r" --expect "$ " --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ ")
    # (These two boot the image with the test libraries in /lib; a person's floppy has only the real libraries.)
    # A program whose library is missing, or that asks for an entry point the library does not have, is refused by
    # execve before its memory is touched, and the shell says why; a library is not a program; a library whose own
    # import names an entry point libc.so has not (/lib/libbad.so, made wrong on purpose) fails the execve of the
    # program that imports it (/bin/libbad); nothing stays loaded.
    set(TESTS_TEST Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/boot_test.py --qemu ${QEMU} --image ${PERDIA_TESTS_IMAGE}
        --floppy-b ${PERDIA_APPS_IMAGE} --kernel-map ${KERNEL_MAP})
    add_test(NAME lib.errors COMMAND ${TESTS_TEST}
             --expect "$ " --send "nolib\\r" --expect "sh: nolib: /lib/libnone.so: No such file or directory\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n127\\r\\n$ "
             --send "badord\\r" --expect "sh: badord: Exec format error\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n126\\r\\n$ "
             --send "/lib/libc.so\\r" --expect "sh: /lib/libc.so: Exec format error\\r\\n$ "
             --send "libbad\\r" --expect "sh: libbad: Exec format error\\r\\n$ "
             --send "free\\r" --expect "Shared:            0\\r\\n"
             --send "hello ok\\r" --expect "argv[1] = ok\\r\\n$ ")
    # Instance data (docs/LIBRARIES.md): /bin/libtest imports libc, libui (with libgfx and libwin) and /lib/libtest.so,
    # five libraries at once (the library table had four entries until TD-131 was paid): libtest.so is the fifth,
    # selector 55 (37h, LDT entry 6) and its instance data 119 (77h). Its counter starts at its first value in each
    # program, fork gives the child a copy that goes on from the parent's, and the shared libc's stdout error
    # indicator (instance data too) is set by a failed write and cleared by clearerr_stdout. Run again, the counter
    # starts again from 100; once it ends, no library stays loaded.
    add_test(NAME lib.instance COMMAND ${TESTS_TEST}
             --expect "$ " --send "libtest\\r" --expect "libtest: count 101 102, bss 0\\r\\n"
             --expect "libtest: selectors 55 119\\r\\n" --expect "libtest: child 103, parent 103\\r\\n"
             --expect "libtest: ferror 1, after clearerr 0\\r\\nlibtest: ok\\r\\n$ "
             --send "libtest\\r" --expect "libtest: count 101 102, bss 0\\r\\n" --expect "libtest: ok\\r\\n$ "
             --send "free\\r" --expect "Shared:            0\\r\\n")
    # reboot restarts the machine and perdiaOS comes back.
    add_test(NAME shell.reboot COMMAND ${BOOT_TEST} --allow-reboot
             --expect "$ " --send "reboot\\r" --expect "Rebooting..." --expect "perdiaOS kernel" --expect "$ ")
    # Long lines wrap (Backspace goes back across the wrap); many lines scroll the screen.
    string(REPEAT "x" 85 long_line)
    string(REPEAT "x" 79 long_line_kept)        # 85 typed, 6 taken back with Backspace
    set(scroll_steps)
    foreach(n RANGE 1 30)
        list(APPEND scroll_steps --send "echo line${n}\\r" --expect "line${n}\\r\\n$ ")
    endforeach()
    add_test(NAME console.screen COMMAND ${BOOT_TEST}
             --expect "$ " --send "echo ${long_line}\\b\\b\\b\\b\\b\\b\\r" --expect "\\r\\n${long_line_kept}\\r\\n"
             ${scroll_steps} --screen "line30")
    set_tests_properties(console.screen PROPERTIES TIMEOUT 60)
    # The drawn terminal (step 6). The picture QEMU shows must be the cell grid drawn in perdiaOS's font and palette,
    # pixel for pixel, with the cursor's underline after the prompt: at boot, and after a colour chart (every
    # foreground on every background, so every way a glyph is drawn).
    if(NOT PERDIA_TEXT_CONSOLE)
        add_test(NAME vt.picture COMMAND ${BOOT_TEST}
                 --expect "$ " --pixels "$ " --screen-attr "perdiaOS kernel=0F"
                 --send "cat /etc/colours\\r" --expect "$ " --screen-attr " 34 =04" --screen-attr "43  30=07" --pixels "$ ")
        # The cursor blinks about twice a second (from the timer), and the blinking never leaves an underline behind in
        # a cell drawn while it was shown: the picture is right after lines typed and printed in any phase of it.
        add_test(NAME vt.blink COMMAND ${BOOT_TEST}
                 --expect "$ " --blink "$ " --send "echo a\\recho bc\\recho def\\r" --expect "def\\r\\n$ "
                 --pixels "$ " --keys "echo blink" --blink "echo blink" --keys "\\b\\b\\b\\b\\b\\r" --expect "$ "
                 --pixels "$ ")
        # Scrolling moves the screen's start in video memory a row at a time: still right before the 30 rows shown
        # pass the ring's end (2 scrolls), when they wrap round it by line compare (31), and once the ring has gone
        # round (61).
        set(vt_scroll_steps)
        foreach(stage 10 14 16)                 # 10, 24 and 40 lines echoed: the prompt moves 2 rows each
            set(typed "")
            foreach(n RANGE 1 ${stage})
                string(APPEND typed "echo s${stage}.${n}\\r")
            endforeach()
            list(APPEND vt_scroll_steps --send "${typed}" --expect "s${stage}.${stage}\\r\\n$ "
                 --screen "s${stage}.${stage}" --pixels "$ ")
        endforeach()
        add_test(NAME vt.scroll COMMAND ${BOOT_TEST} --timeout 40 ${vt_scroll_steps})
        set_tests_properties(vt.scroll PROPERTIES TIMEOUT 60)
    endif()
    # The window server, /bin/wm (user/wm/, docs/GUI.md), on screen 7 behind Alt+F7: the kernel starts it the first time
    # the screen is asked for, with a terminal window (tty2, a shell on a pseudo-terminal) as its first window. Its
    # picture is checked at known pixels (--pixel X,Y=colour) with the default settings: gaps_in 4, gaps_out 8,
    # border_size 2, rounding 3, the bar 20 scan lines high; colours 1 (blue) the background, 11 (light cyan) the
    # focused border, 8 (dark grey) the others, 0 a window's black inside. One window's tile is x 8-631, y 28-471. Two:
    # 8-315 and 324-631 (side by side, 8 pixels apart). Three: the second halved, y 28-245 and 254-471. The bar's text
    # is read with --pixel-text, a window terminal's grid with --tty N (in the server's memory: tests/boot_test.py).
    # The server is pid 2 and its first window's shell pid 3, so the console's next command is pid 4.
    if(NOT PERDIA_TEXT_CONSOLE)
        # --- The window server's waits and its drawing (docs/GUI.md, "Speed") ---
        # poll (kernel/syscall/sys_poll.inc), from /bin/polltest: a timeout alone, a table with a skipped and a bad
        # descriptor, /dev/procs readable once per change of the processes, and the terminal readable once a key is
        # typed.
        add_test(NAME sys.poll COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE}
                 --expect "$ " --send "polltest\\r" --expect "polltest: timeout ok\\r\\n"
                 --expect "polltest: table ok\\r\\n" --expect "polltest: procs ok\\r\\n"
                 --keys "x\\r" --expect "polltest: key ok\\r\\n$ ")
        # A terminal window under a flood of output: a long file (256 lines) scrolls by in jumps, and the picture must
        # be exactly the grid's cells afterwards (one window: its cells from 16,30, 76 x 27); then two short commands
        # scroll it by a few rows each (the pixels moved through the latches), exact again each time.
        add_test(NAME wm.jump_scroll COMMAND ${BOOT_TEST} --timeout 30
                 --expect "$ " --send "wm\\r" --tty 2 --screen "$" --tty-pixels "16,30,76x27"
                 --keys "cat /Documents/Counting-Clusters.txt\\r"
                 --screen "line 16: read by following the file's FAT chain....\\n$" --tty-pixels "16,30,76x27"
                 --keys "echo one\\r" --screen "one\\n$" --tty-pixels "16,30,76x27"
                 --keys "echo two\\r" --screen "two\\n$" --tty-pixels "16,30,76x27")
        # Damaged rectangles (docs/WINDOWS.md, "Events"): /bin/wintest's key "i" invalidates a part of its window (16,32,
        # 40 x 24): the server clears that part alone and its expose names it (wintest fills it green, 10, in the
        # magenta, 13, of its first full expose; its WIN_REQ_BITMAP picture, 16 x 4 at 200,120, colour 14 on colour 1, is
        # checked pixel by pixel first). A window opened beside it that leaves its tile as it is (Alt+Left,
        # then Alt+Enter splits the shell's window) sends it no expose at all, and its picture stays.
        add_test(NAME wm.partial_expose COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 20 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "wintest &\\r"
                 --expect "wintest: open 302x440" --pixel "479,240=13" --pixel "350,70=13"
                 --pixel "528,150=14" --pixel "543,150=14" --pixel "530,151=1" --pixel "529,152=1" --pixel "533,152=14"
                 --pixel "541,152=1" --pixel "529,153=14" --pixel "533,153=1" --pixel "527,150=13" --pixel "544,150=13"
                 --pixel "530,154=13"
                 --keys "i" --expect "wintest: expose 16,32 40x24" --pixel "350,70=10" --pixel "344,62=10"
                 --pixel "383,85=10" --pixel "343,70=13" --pixel "384,70=13" --pixel "350,61=13" --pixel "350,86=13"
                 --keys "{alt+left}{alt+ret}" --tty 3 --screen "$" --pixel "8,300=14"
                 --no-expect "wintest: expose" --pixel "350,70=10" --pixel "479,240=13")
        # A program asks for the theme's colours (libwin's win_theme: the server tells the kernel them, ioctl WIN_THEME_SET): the key "t"
        # of /bin/wintest reports colour 14's red, green and blue as 6 bits each, perdiaOS night's cyan (08h 34h 3Bh), and
        # with another theme (wm /etc/themes/classic.conf: 55ffff) that theme's (21 63 63).
        add_test(NAME wm.theme_ask COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 20 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "wintest &\\r" --expect "wintest: open 302x440"
                 --keys "t" --expect "wintest: theme 8 52 59\\r\\n"
                 --keys "{alt+f1}" --pixels "" --send "wm /etc/themes/classic.conf\\r" --pixel-rgb "8,200=575757"
                 --keys "t" --expect "wintest: theme 21 63 63\\r\\n")
        # No flicker: at a 286's speed (--slow), a pixel inside the first window (100,100: its cells) never shows
        # the wallpaper (whose second colour, 8, that pixel has) while a second and a third window open beside it
        # (until then the whole desktop was painted with the background before every window was drawn again).
        add_test(NAME wm.no_flicker COMMAND ${BOOT_TEST} --slow --timeout 90 --memory 2
                 --expect "$ " --send "wm\\r" --tty 2 --screen "$" --pixel "8,200=14" --never-pixel "100,100=8"
                 --keys "{alt+ret}" --tty 3 --screen "$" --keys "{alt+ret}" --tty 4 --screen "$")
        # --- (the end of the waits' and the drawing's tests) ---
        # Switching screens: Ctrl+Alt+F7 starts the server, which shows its first window with the bar (workspace 1,
        # the title "tty2 - sh", the clock: the real-time clock's time of day, UTC, which the tests start at 10:15);
        # Ctrl+Alt+F1 brings the console back, repainted exactly; the shell's "wm" switches again (the same server).
        add_test(NAME wm.switch COMMAND ${BOOT_TEST}
                 --expect "$ " --keys "{ctrl+alt+f7}" ${LOGIN_ENTER} --pixel "4,200=W8" --pixel "8,200=14"
                 --pixel-text "2=tty2 - sh" --pixel-text "2=10:15" --pixel "10,9=14"
                 --keys "{ctrl+alt+f1}" --pixels "$ " --send "wm\\r" --expect "wm\\r\\n$ " --pixel "8,200=14"
                 --keys "{ctrl+alt+f1}" --pixels "$ " --screen "$ wm"
                 --send "ps\\r" --expect "    2     0 S    tty1 wm\\r\\n    3     2 S    tty2 sh\\r\\n")
        # The same switch for when a host's desktop takes Ctrl+Alt+Fn: Alt+Shift+Fn, and /bin/chvt (a screen perdiaOS
        # does not have is EINVAL).
        add_test(NAME wm.switch_other_keys COMMAND ${BOOT_TEST}
                 --expect "$ " --keys "{alt+shift+f7}" ${LOGIN_ENTER} --pixel "4,200=W8" --pixel "8,200=14"
                 --keys "{alt+shift+f1}" --pixels "$ " --send "chvt 3\\r" --expect "chvt: 3: Invalid argument"
                 --send "chvt 7\\r" --pixel "8,200=14" --keys "{alt+shift+f1}" --pixels "$ ")
        # --- The login screen (/bin/login, user/login/; docs/GUI.md, "The login screen") ---
        # Alt+F7 shows it: the dot grid (colour 8 every 8 pixels on the background, 0), the card's border (8), the
        # accent circle with the initial, the name and the comment, the "Tiling" button filled with the accent (the
        # floppy's /etc/passwd offers tiling), "Desktop" dark with a line border, "Log in" in the accent. Enter logs in
        # (no password): the console says so, and the same process becomes /bin/wm (pid 2, the kernel's child).
        add_test(NAME login.screen COMMAND ${BOOT_TEST}
                 --expect "$ " --keys "{alt+f7}" --pixel "300,104=8" --pixel "8,8=8" --pixel "9,8=0" --pixel "4,4=0"
                 --pixel "302,140=14" --pixel-text "164=perdia" --pixel-text "184=perdiaOS user"
                 --pixel "276,260=14" --pixel "396,248=8" --pixel "362,252=0" --pixel "210,324=14"
                 --pixel-text "316=Log in" --pixel-text "350=Console"
                 --keys "{ret}" --pixel "8,200=14"
                 --pixel-text "2=tty2 - sh" --keys "{alt+f1}" --send "\\r" --expect "$ " --send "ps\\r"
                 --expect "    2     0 S    tty1 wm\\r\\n")
        # The session's choice: Down chooses "desktop" (its button in the accent), which /bin/wm is given ("wm -s
        # desktop"): no bar (the wallpaper at the top), and /bin/desk's icons (the first one's label) and its taskbar.
        add_test(NAME login.session COMMAND ${BOOT_TEST}
                 --expect "$ " --keys "{alt+f7}" --pixel "300,104=8" --keys "{down}" --pixel "362,252=14"
                 --pixel "276,260=0" --keys "{ret}" --pixel-text "54=Terminal" --pixel "8,200=W" --pixel "300,444=8")
        # Log off: Alt+Shift+E (the "exit" dispatcher) ends the session; the kernel starts the login screen again,
        # which logs in again (the console said both). Tab then Enter on "Console" shows the console.
        add_test(NAME login.logoff COMMAND ${BOOT_TEST}
                 --expect "$ " --keys "{alt+f7}" ${LOGIN_ENTER} --pixel "8,200=14"
                 --keys "{alt+shift+e}" --pixel "300,104=8" --pixel-text "164=perdia" --keys "{ret}"
                 --pixel "8,200=14" --keys "{alt+shift+e}"
                 --pixel "300,104=8" --keys "{tab}{tab}{tab}{ret}" --pixel "300,104=0")
        # A password (/bin/passwd) needs a root it may write: the floppy's FAT is read-only, so these tests start from a
        # hard disk with the floppy's files (tests/hdboot_test.py's "disk", made once: the fixture login.disk; booted
        # with snapshot=on, so each test starts from it unchanged). The password set, then asked for at the login: a
        # wrong one is said on the screen and the console and the field is emptied; the right one logs in. passwd asks
        # for the one in use before changing it.
        set(LOGIN_DISK ${CMAKE_BINARY_DIR}/perdia_login_hd.img)
        add_test(NAME login.disk COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/hdboot_test.py disk
                 --qemu ${QEMU} --mbr ${MBR_BIN} --pfsboot ${PFSBOOT_BIN} --kernel ${KERNEL_BIN} --hdload ${HDLOAD_BIN}
                 --image ${PERDIA_IMAGE} --out ${LOGIN_DISK})
        set_tests_properties(login.disk PROPERTIES FIXTURES_SETUP login_disk)
        set(LOGIN_HD_TEST Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/boot_test.py --qemu ${QEMU} --boot-hd
            --hda ${LOGIN_DISK} --kernel-map ${KERNEL_MAP})
        add_test(NAME login.password COMMAND ${LOGIN_HD_TEST} --timeout 30
                 --expect "$ " --send "passwd\\r" --expect "New password: " --send "secret\\r"
                 --expect "Retype new password: " --send "secret\\r" --expect "passwd: password changed for perdia\\r\\n$ "
                 --send "passwd\\r" --expect "Current password: " --send "nope\\r"
                 --expect "passwd: that is not the password\\r\\n$ "
                 --send "grep perdia /etc/passwd\\r" --expect "perdia:$f$"
                 --keys "{alt+f7}" --pixel "300,104=8" --keys "wrong{ret}"
                 --pixel-text "286=Wrong password. Try again." --keys "secret{ret}" --pixel "8,200=14")
        # The hash itself, FNV-1a of the salt's digits and the password (user/login/passwd.inc): a line written by hand
        # with salt 1a2b and the hash of "1a2bperdia95" worked out on the host (35436ab6) takes "perdia95" and no
        # other; its session field, desktop, is the one offered.
        add_test(NAME login.hash COMMAND ${LOGIN_HD_TEST} --timeout 20
                 --expect "$ " --send "echo 'perdia:$f$1a2b$35436ab6:a test:/:desktop' > /etc/passwd\\r" --expect "$ "
                 --keys "{alt+f7}" --pixel "300,104=8" --pixel "362,252=14" --pixel-text "184=a test"
                 --keys "perdia9{ret}" --pixel-text "286=Wrong password. Try again."
                 --keys "perdia95{ret}" --pixel-text "54=Terminal")
        set_tests_properties(login.password login.hash PROPERTIES FIXTURES_REQUIRED login_disk)
        # The mouse: the pointer starts at 320,420; a click on "Desktop" chooses it, a click on "Log in" logs in.
        add_test(NAME login.mouse COMMAND ${BOOT_TEST}
                 --expect "$ " --keys "{alt+f7}" --pixel "300,104=8" --mouse=76,-159 --mouse "0,0,1" --mouse "0,0,0"
                 --pixel "362,252=14" --mouse=-76,63 --mouse "0,0,1" --mouse "0,0,0" --pixel-text "54=Terminal")
        # --- The desktop session (wm -s desktop: user/wm/desk.inc, desk_look.inc, desk_req.inc; docs/GUI.md, "The
        # desktop session"; docs/WINDOWS.md, "The desktop's protocol") ---
        # Each starts as the login screen's desktop session does, with the test configuration of the pointer tests
        # (mouse.conf: a movement of n counts is n pixels): "wm FILE" on the console, then log off (Alt+Shift+E): the
        # login screen comes back with FILE, Down chooses "desktop", Enter. With no /bin/desk on the floppy the session
        # opens a terminal window (tty2), floating, 320 x 240 in the middle of the screen (x 160-479, y 120-359): its
        # one-line border in the accent, its title bar, its three dots. /bin/desktest (user/bin/desktest.c, the tests'
        # stand-in for /bin/desk, typed in that window) speaks the protocol through the C binding (user/include/win.h).
        set(DESK_LOGIN --config /etc/wm-tests/mouse.conf
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --keys "{alt+shift+e}"
                 --pixel "300,104=8" --keys "{down}" --pixel "362,252=14" --keys "{ret}" --pixel "160,200=14"
                 --tty 2 --screen "$")
        # The desk's kinds: a dock (the bar at y 444-475, filled by desktest in colour 8), icons drawn by the server
        # with their masks (terminal16 by its name at 24,452: its prompt's accent at 27,458, the dock's colour where it
        # is transparent; folder16 from its picture at 48,452), the desktop's window (the wallpaper under it, the
        # icon "folder" at 32,32 on it, and the terminal stays focused), Alt+Space's WIN_EV_MENU, a popup (focused: the
        # terminal's border in the line colour) dismissed by a click outside it and by Esc (the focus back each time);
        # desktest's end closes its windows: the wallpaper where its icon was.
        add_test(NAME desk.session COMMAND ${BOOT_TEST_DATA} --timeout 60 ${DESK_LOGIN}
                 --keys "desktest\\r" --screen "desktest: 0 1 1 tty2 - desktest" --pixel "300,460=8" --pixel
                 "8,460=8" --keys "i\\r" --pixel "27,458=14" --pixel "24,452=8" --pixel "52,460=11" --keys
                 "d\\r" --pixel "42,47=11" --pixel "160,200=14" --keys "{alt+spc}" --screen "desktest: menu"
                 --keys "p\\r" --pixel "100,300=14" --pixel "160,200=8" --mouse "0,0,1" --mouse "0,0,0" --screen
                 "desktest: dismissed" --pixel "160,200=14" --keys "p\\r" --pixel "100,300=14" --keys "{esc}"
                 --pixel "160,200=14" --screen
                 "desktest: dismissed\\ndesktest: list 1\\ndesktest: 0 1 1 tty2 - desktest" --keys "q\\r"
                 --screen "q\\n$" --pixel "42,47=W")
        # The pointer on a window: its minimise dot shows its glyph when the pointer is over it; the maximise dot fills
        # the screen (no dock: x 0-639), a double click on the title bar restores it; a drag of the title bar moves it
        # (to x 200, y 150), a drag of its right edge resizes it (its border at 551; its cells exact); the amber dot
        # minimises it (the wallpaper there), Alt+Tab shows it again focused, the rose dot closes it.
        add_test(NAME desk.pointer COMMAND ${BOOT_TEST_DATA} --timeout 60 ${DESK_LOGIN}
                 --mouse "116,-110" --pixel "436,130=0" --pixel "452,130=10" --mouse "16,0" --mouse "0,0,1"
                 --mouse "0,0,0" --pixel "0,200=14" --pixel "639,200=14" "--mouse=-252,-120" --mouse "0,0,1"
                 --mouse "0,0,0" --mouse "0,0,1" --mouse "0,0,0" --pixel "160,200=14" --pixel "100,200=W"
                 --mouse "0,120" --mouse "0,0,1" --mouse "40,30,1" --mouse "0,0,0" --pixel "200,250=14" --pixel
                 "160,250=W" --mouse "277,90" --mouse "0,0,1" --mouse "32,0,1" --mouse "0,0,0" --pixel
                 "551,250=14" --pixel "519,250=0" --tty-pixels "208,169,41x13" "--mouse=-41,-90" --pixel
                 "508,160=0" --mouse "0,0,1" --mouse "0,0,0" --pixel "200,250=W" --pixel "551,250=W" --keys
                 "{alt+tab}" --pixel "200,250=14" --pixel "551,250=14" --mouse "32,0" --pixel "540,160=0"
                 --mouse "0,0,1" --mouse "0,0,0" --pixel "200,250=W")
        # The requests by serial (WIN_REQ_ACT) and the list (WIN_EV_LIST, win_list): the dock keeps the work area
        # above y 440; a second terminal (tty3, serial 3: the dock was given 2) opens over the first; Alt+Tab focuses
        # tty2 again (desktest reads its keys); maximise (tty3 fills x 0-639, y 0-439: the gap above the dock is
        # wallpaper; flags 4), minimise (flags 6: hidden), restore (shown and focused, still maximised: 5), restore
        # again (its size before: 0), close (the list has tty2 alone).
        add_test(NAME desk.requests COMMAND ${BOOT_TEST_DATA} --timeout 60 ${DESK_LOGIN}
                 --keys "desktest\\r" --screen "desktest: 0 1 1 tty2 - desktest" --pixel "300,460=8" --keys
                 "{alt+ret}" --screen "desktest: 1 3 1 tty3 - sh" --pixel "160,300=14" --keys "{alt+tab}"
                 --screen "desktest: 0 1 1 tty2 - desktest\\ndesktest: 1 3 0 tty3 - sh" --keys "a 1 4\\r"
                 --screen "desktest: 1 3 4 tty3 - sh" --pixel "300,439=8" --pixel "300,441=W" --pixel "0,300=8"
                 --keys "a 1 2\\r" --screen "desktest: 1 3 6 tty3 - sh" --pixel "2,100=8" --keys "a 1 3\\r"
                 --screen "desktest: 1 3 5 tty3 - sh" --pixel "0,300=14" --keys "{alt+tab}" --keys "a 1 3\\r"
                 --screen "desktest: 1 3 0 tty3 - sh" --pixel "301,100=8" --pixel "2,100=8" --keys "a 1 5\\r"
                 --screen "desktest: 0 1 1 tty2 - desktest\\n" --pixel "301,100=0")
        # --- /bin/desk, the desktop session's taskbar, launcher menu and icons (user/bin/desk.c, user/desk/) ---
        # On build/perdia.img, which has /bin/desk (the test images have not: CMakeLists.txt, PERDIA_SYSTEM_ONLY_PROGRAMS),
        # with the applications disk in B:. The clock is set first (UTC: no /etc/TZ) and the desktop session chosen on the
        # login screen. desk.bar: the tray's date and time (bar.c), the icons of /etc/desktop (icons.c: Terminal first,
        # Mines from the applications disk in the first column's sixth cell). The pointer moves in steps of 4 counts,
        # which the default "adaptive" profile takes count for pixel (user/wm/pointer.inc), from the middle of the screen.
        set(DESK_DESKTOP --expect "$ " --send "date -s 2026-12-07 10:15:00\\r" --expect "$ " --keys "{alt+f7}"
                 --pixel "300,104=8" --keys "{down}" --pixel "362,252=14" --keys "{ret}" --pixel-text "452=10:15")
        add_test(NAME desk.bar COMMAND ${BOOT_TEST} --timeout 40 ${DESK_DESKTOP} --pixel-text "452=Mon 7 Dec"
                 --pixel-text "54=Terminal" --pixel-text "374=Mines" --pixel "300,444=8" --pixel "4,470=W")
        # Without the applications disk the games are left out (their cells are wallpaper), and Editor is /bin/edit.
        add_test(NAME desk.no_apps COMMAND ${BOOT_TEST_NO_B} --timeout 40 ${DESK_DESKTOP} --pixel-text "54=Terminal"
                 --pixel-text "182=Editor" --pixel "40,380=W" --pixel "20,316=W")
        # The launcher menu (menu.c): Alt+Space opens it (its foot at 414), "she" filters it to Shell, Enter starts it
        # (tty2, in the middle of the work area) and its button appears (the first, x 56-207; focused: the line colour's pill at 96,460). The
        # window's amber dot (436,110) minimises it (the wallpaper; its button no longer a pill), a click on its button
        # shows it again, focused. A double click on the Terminal icon opens tty3, whose button is the second one. Up
        # twice from the first application is Log off: the login screen comes back.
        add_test(NAME desk.launch COMMAND ${BOOT_TEST} --timeout 60 ${DESK_DESKTOP} --mouse "0,0*40"
                 --keys "{alt+spc}" --pixel-text "414=Log off" --keys "she" --pixel-text "162=Shell" --keys "{ret}"
                 --tty 2 --screen "$" --pixel-text "452=tty2 - sh" --pixel "96,460=8"
                 "--mouse=4,-4*29" "--mouse=0,-2*7" --mouse "0,0,1" --mouse "0,0,0" --pixel "300,200=W" --pixel "96,460=0"
                 "--mouse=-4,4*84" --mouse "0,4*3" --mouse "0,0,1" --mouse "0,0,0" --pixel "160,200=14" --pixel "300,200=0"
                 --pixel "96,460=8" "--mouse=-4,-4*13" "--mouse=0,-4*93" --mouse "0,0,1" --mouse "0,0,0" --mouse "0,0,1"
                 --mouse "0,0,0" --tty 3 --screen "$" --pixel-text "452=tty3 - sh" --keys "{alt+spc}"
                 --pixel-text "414=Log off" --keys "{up}{up}{ret}" --pixel-text "164=perdia")
        # The tray's time zone (clock.c, the C reading of TZ(5)), on the writable hard disk of login.disk: /etc/TZ written,
        # the clock set in that zone's time by date (lib/tz.inc), and the tray must show the same: Central European
        # Summer Time in July, and Australian Eastern Daylight Time in December (a southern zone: its summer spans the
        # year's turn).
        foreach(zone "CET-1CEST,M3.5.0,M10.5.0/3=2026-07-01=Wed 1 Jul" "AEST-10AEDT,M10.1.0,M4.1.0/3=2026-12-07=Mon 7 Dec")
            string(REPLACE "=" ";" parts "${zone}")
            list(GET parts 0 tz)
            list(GET parts 1 day)
            list(GET parts 2 shown)
            string(REGEX MATCH "^[A-Z]+" name "${tz}")
            add_test(NAME desk.zone_${name} COMMAND ${LOGIN_HD_TEST} --timeout 40
                     --expect "$ " --send "echo ${tz} > /etc/TZ\\r" --expect "$ " --send "date -s ${day} 10:15:00\\r"
                     --expect "$ " --keys "{alt+f7}" --pixel "300,104=8" --keys "{down}" --pixel "362,252=14" --keys "{ret}"
                     --pixel-text "452=10:15" --pixel-text "452=${shown}")
            set_tests_properties(desk.zone_${name} PROPERTIES FIXTURES_REQUIRED login_disk)
        endforeach()
        # Shut down (the menu's last choice: Up once from the first): the console comes back, the disks are written and
        # the kernel halts.
        add_test(NAME desk.shutdown COMMAND ${BOOT_TEST} --timeout 40 ${DESK_DESKTOP} --mouse "0,0*40" --keys "{alt+spc}"
                 --pixel-text "414=Log off" --keys "{up}{ret}" --expect "desk: writing the disks, then halting"
                 --expect "System halted.")
        # --- /bin/edit, the terminal's text editor (user/bin/edit.c, user/edit/; libtui and libtext) ---
        # On the console: a new C file typed (the type "int" in violet, 0Ch; the comment in green, 02h), saved with
        # Ctrl+O and its name, Ctrl+X back to the shell, which has the file; opened again: typing, Ctrl+Z undoes it,
        # Ctrl+Y does it again, Ctrl+W finds a word on the second line; Ctrl+X asks about the changes, N leaves them.
        add_test(NAME edit.console COMMAND ${BOOT_TEST} --timeout 40
                 --expect "$ " --send "edit /tmp/a.c\\r" --screen "New file" --send "int x; /* hi */\\rsecond line"
                 --screen "  2 second line" --screen-attr "int=0C" --screen-attr "/* hi=02" --send "\\x0f"
                 --screen "File name to write:" --send "\\r" --screen "Wrote 2 lines" --send "\\x18" --expect "$ "
                 --send "cat /tmp/a.c\\r" --expect "int x; /* hi */\\r\\nsecond line" --send "\\redit /tmp/a.c\\r"
                 --screen "  2 second line" --send "XYZ" --screen "  1 XYZint" --send "\\x1a" --screen "  1 int x;"
                 --send "\\x19" --screen "  1 XYZint" --send "\\x17" --screen "Search for:" --send "second\\r"
                 --screen "Found: second" --screen "Ln 2, Col 1" --send "\\x18" --screen "Save the changes to /tmp/a.c?"
                 --send "n" --expect "$ " --send "cat /tmp/a.c\\r" --expect "int x; /* hi */\\r\\nsecond line")
        # The menus and the other commands: Esc then S drops the Search menu, Esc closes it; ESC H (Alt+H from a
        # terminal) opens Help, Enter its first item, the list of keys; Ctrl+_ goes to line 2, Ctrl+K cuts it, Ctrl+U
        # puts it back; Ctrl+\\ replaces "t" by "T" (A: all, one step for Ctrl+Z). A file larger than edit holds is
        # refused before the screen changes; the floppy is read-only: Ctrl+S says so.
        add_test(NAME edit.commands COMMAND ${BOOT_TEST} --timeout 40
                 --expect "$ " --send "edit /tmp/b.txt\\r" --screen "New file" --send "one\\rtwo\\rthree"
                 --screen "  3 three" --send "\\x1b" --send "s" --screen "Go to line..." --send "\\x1b"
                 --no-screen "Go to line..." --send "\\x1bh" --screen "About edit" --send "\\r"
                 --screen "Ctrl+O   save, asking" --send "\\x1b" --no-screen "Ctrl+O   save, asking" --send "\\x1f"
                 --screen "Line number:" --send "2\\r" --screen "Ln 2, Col 1" --send "\\x0b" --screen "  2 three"
                 --send "\\x15" --screen "  2 two" --send "\\x1c" --screen "Search for:" --send "t\\r"
                 --screen "Replace with:" --send "T\\r" --screen "Replace this one?" --send "a" --screen "2 replacements"
                 --screen "  2 Two" --screen "  3 Three" --send "\\x1a" --screen "  2 two" --send "\\x18"
                 --screen "Save the changes" --send "\\x1b" --screen "  3 three" --send "\\x18" --send "n" --expect "$ "
                 --send "edit /bin/wm\\r" --expect "edit: /bin/wm is" --expect "bytes: edit holds files of up to"
                 --expect "$ " --send "edit /etc/motd\\r" --screen "/etc/motd" --send "\\x13"
                 --screen "Read-only file system" --send "\\r" --no-screen "Read-only" --send "\\x18" --expect "$ ")
        # In a terminal window (tty2): a shell script (its comment in green) typed on the keyboard, saved, F1's help
        # (the window server sends F1 as ESC [ P), Ctrl+X; the shell shows the file.
        add_test(NAME edit.window COMMAND ${BOOT_TEST} --timeout 60
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --tty 2 --screen "$" --keys "edit /tmp/w.sh\\r"
                 --screen "New file" --keys "{shift+3} a note\\recho hi" --screen "  2 echo hi"
                 --screen-attr "a note=02" --screen-attr "echo=07" --keys "{ctrl+o}" --screen "File name to write:"
                 --keys "\\r" --screen "Wrote 2 lines" --keys "{f1}" --screen "Ctrl+O   save, asking" --keys "{esc}"
                 --no-screen "Ctrl+O   save" --keys "{ctrl+x}" --screen "$" --keys "cat /tmp/w.sh\\r" --screen "echo hi")
        # A window made narrower by a second one (SIGWINCH): the editor draws itself again at its new size; Esc then E
        # drops the Edit menu; Esc and Ctrl+X typed at once are two keys.
        add_test(NAME edit.resize COMMAND ${BOOT_TEST} --timeout 60
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --tty 2 --screen "$" --keys "edit /tmp/w.c\\r"
                 --screen "New file" --keys "int x;\\rlong y;\\r" --screen "  2 long y;" --keys "{alt+ret}"
                 --pixel-text "2=tty3 - sh" --screen "Ln 3, Col 1" --keys "{alt+left}" --keys "{esc}e" --screen "Paste"
                 --keys "{esc}{ctrl+x}" --screen "Save the changes" --keys "n" --screen "$")
        # The mouse in a terminal window: edit asks for reports in xterm's SGR form (ESC [ ? 1000 h, ESC [ ? 1006 h),
        # the window server writes each press and release as ESC [ < b ; x ; y M or m (user/wm/term_mouse.inc). The
        # pointer is taken to the top left in small steps, then to the Edit menu's title (74,37): a click drops it (its
        # release does not close it); a click on its first item (88,65) gives Undo, which says there is nothing to
        # undo, and the menu is gone. Three lines typed; a click on the first line's sixth column (88,56; the cells
        # start at 16,32, the gutter is 4 wide) puts the cursor there; the wheel towards the user (button 65) moves it
        # down a line twice, away (64) up one. The pointer is pushed to the screen's right edge and back 20 pixels
        # (619: the scroll bar's column, 75): a click on the bar's top cell takes the cursor to the first line.
        add_test(NAME edit.mouse COMMAND ${BOOT_TEST} --timeout 60
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --tty 2 --screen "$" --keys "edit /tmp/m.txt\\r"
                 --screen "New file" "--mouse=-20,-20*40" "--mouse=2,1*37" --mouse "0,0,1" --mouse "0,0,0"
                 --screen "Paste" "--mouse=2,4*7" --mouse "0,0,1" --mouse "0,0,0" --screen "Nothing to undo"
                 --no-screen "Paste" --keys "abcdefgh\\rline two\\rthree" --screen "  3 three" "--mouse=0,-1*9"
                 --mouse "0,0,1" --mouse "0,0,0" --screen "Ln 1, Col 6" "--mouse=0,0,0,1" --screen "Ln 2, Col 6"
                 "--mouse=0,0,0,1" --screen "Ln 3, Col 6" "--mouse=0,0,0,-1" --screen "Ln 2, Col 6" "--mouse=20,0*40"
                 "--mouse=-2,0*10" --mouse "0,0,1" --mouse "0,0,0" --screen "Ln 1, Col 6")
        # The mouse's modes do not outlive the program: after edit quits (it turns them off), and after an edit killed
        # (pid 5: the boot's processes are always the same) from a second window, which cannot (the window server lets
        # them go when the terminal's foreground group changes: tm_check), a click and the wheel in the shell's window
        # write nothing to the shell, whose next line is only what is typed.
        add_test(NAME edit.mouse_reset COMMAND ${BOOT_TEST} --timeout 60
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --tty 2 --screen "$" --keys "edit /tmp/q\\r"
                 --screen "New file" --keys "{ctrl+x}" --screen "$" --mouse "0,0,1" --mouse "0,0,0" "--mouse=0,0,0,1"
                 "--mouse=0,0,0,-1" --keys "echo one\\r" --screen "$ echo one" --keys "edit /tmp/q\\r" --screen "New file"
                 --keys "{alt+ret}" --pixel-text "2=tty3 - sh" --tty 3 --screen "$" --keys "kill -9 5\\r" --tty 2
                 --screen "Killed" "--mouse=-1,0*80" --mouse "0,0,1" --mouse "0,0,0" "--mouse=0,0,0,1"
                 --keys "echo two\\r" --screen "$ echo two")
        # /bin/edit saving on a disk that can be written (the hard disk of login.disk): the file is there after Ctrl+X;
        # opened again, Ctrl+K cuts its line and Ctrl+S writes the empty file, Ctrl+Z brings the line back (modified),
        # and Ctrl+X, Y saves it again.
        add_test(NAME edit.disk COMMAND ${LOGIN_HD_TEST} --timeout 40
                 --expect "$ " --send "edit /notes.txt\\r" --screen "New file" --send "kept on the disk\\r"
                 --send "\\x0f" --screen "File name to write:" --send "\\r" --screen "Wrote 1 line" --send "\\x18"
                 --expect "$ " --send "cat /notes.txt\\r" --expect "kept on the disk\\r\\n$ " --send "edit /notes.txt\\r"
                 --screen "  1 kept on the disk" --send "\\x0b\\x13" --screen "Wrote 0 lines" --send "\\x1a"
                 --screen "  1 kept on the disk" --screen "[modified]" --send "\\x18y" --expect "$ "
                 --send "cat /notes.txt\\r" --expect "kept on the disk\\r\\n$ ")
        set_tests_properties(edit.disk PROPERTIES FIXTURES_REQUIRED login_disk)
        # /apps/bin/notes saving on the hard disk of login.disk (the applications disk in B:, mounted on /apps by /etc/rc):
        # a new file typed and written with Ctrl+S; opened again, a byte added at its end, Ctrl+Q asks and Y saves.
        add_test(NAME notes.disk COMMAND ${LOGIN_HD_TEST} --floppy-b ${PERDIA_APPS_IMAGE} --timeout 60
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "notes -v /n.txt\\r" --expect "notes: window"
                 --keys "kept on the disk{ctrl+s}" --expect "notes: wrote /n.txt, 16 bytes" --keys "{ctrl+q}" --expect "$ "
                 --send "cat /n.txt\\r" --expect "kept on the disk$ " --send "notes -v /n.txt\\r"
                 --expect "notes: Ln 1, Col 1, sel 0-0, 1 lines, 16 bytes, top 0" --expect "notes: window"
                 --keys "{end}!" --expect "17 bytes" --keys "{ctrl+q}" --expect "21 rows" --keys "y"
                 --expect "notes: wrote /n.txt, 17 bytes" --expect "$ " --send "cat /n.txt\\r" --expect "kept on the disk!$ ")
        set_tests_properties(notes.disk PROPERTIES FIXTURES_REQUIRED login_disk)
        # The console comes back with Alt+F1 while the windows keep their shells: what is typed on the console goes to
        # tty1's shell, and Alt+F7 shows the windows again as they were (the server draws them from its grids), the
        # second window's output still there and its shell answering.
        add_test(NAME wm.windows_kept COMMAND ${BOOT_TEST}
                 --expect "$ " --keys "{alt+f7}" ${LOGIN_ENTER} --pixel "8,200=14" --keys "{alt+ret}" --pixel-text "2=tty3 - sh"
                 --tty 3 --screen "$" --keys "echo kept\\r" --screen "kept\\n$" --pixel-text "46=kept"
                 --keys "{alt+f1}" --tty 1 --pixels "$ " --send "echo console\\r" --expect "\\r\\nconsole\\r\\n$ "
                 --tty 3 --no-screen "console" --keys "{alt+f7}" --pixel "324,200=14" --pixel-text "46=kept"
                 --pixel-text "2=tty3 - sh" --keys "echo again\\r" --screen "again\\n$" --pixel-text "78=again")
        # One window fills the area inside gaps_out: its 2-pixel border at the edges of x 8-631 and y 28-471, the
        # wallpaper outside it (W: the colour the dithered gradient has at that pixel; W8 where that is its second
        # colour, which a window's black inside never is), the inside black, and the corners rounded (radius 3: its
        # first row loses 3 pixels, which show the wallpaper).
        add_test(NAME wm.one_window COMMAND ${BOOT_TEST}
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --pixel "9,200=14" --pixel "10,200=0"
                 --pixel "7,200=W" --pixel "631,200=14" --pixel "632,200=W8" --pixel "300,28=14" --pixel "300,27=W"
                 --pixel "300,471=14" --pixel "300,472=W8" --pixel "8,28=W8" --pixel "10,28=W" --pixel "11,28=14"
                 --pixel "8,31=14" --pixel "631,471=W" --pixel "628,471=14")
        # Dwindle: Alt+Enter splits the focused window along its longer side, the new one focused on the right; a third
        # splits the second top and bottom. Borders: focused light cyan, others dark grey; the gaps stay background.
        add_test(NAME wm.tiling COMMAND ${BOOT_TEST} --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+ret}"
                 --pixel "315,200=8" --pixel "316,200=W8" --pixel "323,200=W" --pixel "324,200=14" --pixel "8,200=8"
                 --pixel-text "2=tty3 - sh"
                 --keys "{alt+ret}" --pixel "324,254=W" --pixel "327,254=14" --pixel "324,300=14" --pixel "324,200=8"
                 --pixel "400,245=8" --pixel "400,246=W" --pixel "400,253=W" --pixel "400,254=14"
                 --pixel-text "2=tty4 - sh" --pixel-text "256=$ ")
        # Focus by direction: Alt+Left from the third window goes to the first (on the left), Alt+Right back to the
        # right, to the upper window, Alt+Down to the lower; only the focused border is light cyan, and the title follows.
        add_test(NAME wm.focus COMMAND ${BOOT_TEST} --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+ret}{alt+ret}" --pixel "324,300=14"
                 --keys "{alt+left}" --pixel "8,200=14" --pixel "324,300=8" --pixel-text "2=tty2 - sh"
                 --keys "{alt+right}" --pixel "324,100=14" --pixel "8,200=8" --pixel-text "2=tty3 - sh"
                 --keys "{alt+down}" --pixel "324,300=14" --pixel "324,100=8" --pixel-text "2=tty4 - sh"
                 --keys "{alt+up}" --pixel "324,100=14")
        # Workspaces: Alt+2 shows an empty one (the background where the window was, the bar's pill on 2 and not on
        # 1); Alt+1 comes back; Alt+Shift+2 moves the focused window to workspace 2 and shows it there, alone.
        add_test(NAME wm.workspaces COMMAND ${BOOT_TEST}
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+2}" --pixel "8,200=W8"
                 --pixel "34,9=14" --pixel "10,9=0" --keys "{alt+1}" --pixel "8,200=14" --pixel "10,9=14"
                 --pixel "34,9=0" --keys "{alt+ret}" --pixel "324,200=14" --keys "{alt+shift+2}"
                 --pixel "34,9=14" --pixel "8,200=14" --pixel "631,200=14" --pixel-text "2=tty3 - sh"
                 --keys "{alt+1}" --pixel "631,200=14" --pixel-text "2=tty2 - sh")
        # The shell's window: what is typed goes to its shell (on tty2, a pseudo-terminal), and its output is drawn in
        # the window's tile (the first cell at x 16, y 30: one row is 16 scan lines) and kept in its grid.
        add_test(NAME wm.shell_window COMMAND ${BOOT_TEST}
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --tty 2 --screen "$" --keys "clear\\r"
                 --keys "echo in the window\\r" --screen "$ echo in the window\\nin the window\\n$"
                 --pixel-text "46=in the window" --pixel-text "30=$ echo in the window")
        # Closing: Alt+Q closes the focused window and its sibling takes its place (the second window fills the right
        # half again, the gap between them gone); the last window closed leaves its workspace empty.
        add_test(NAME wm.close COMMAND ${BOOT_TEST} --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+ret}{alt+ret}" --pixel "324,300=14"
                 --keys "{alt+q}" --pixel "400,250=0" --pixel "324,300=14" --pixel-text "2=tty3 - sh"
                 --keys "{alt+q}" --pixel "320,200=0" --pixel "631,200=14" --pixel-text "2=tty2 - sh"
                 --keys "{alt+q}" --pixel "320,200=W8" --pixel "631,200=W")
        # Alt+F: the focused window covers the whole screen (no bar, no border), and again restores the tiles;
        # Alt+Shift+arrows swap the focused window with its neighbour.
        add_test(NAME wm.fullscreen_swap COMMAND ${BOOT_TEST}
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+f}" --pixel "4,200=0" --pixel "600,10=0"
                 --keys "{alt+f}" --pixel "4,200=W8" --pixel-text "2=tty2 - sh" --keys "{alt+ret}"
                 --pixel "324,200=14" --keys "{alt+shift+left}" --pixel "8,200=14" --pixel "324,200=8"
                 --pixel-text "2=tty3 - sh" --pixel-text "30=$ ")
        # Four windows (tty2 on the left half; tty3 above, tty4 and tty5 side by side below on the right), each
        # animation given its time: the newest, tty5 (bottom right), has the focus; Alt+Left goes to its neighbour tty4
        # (bottom middle) and Alt+Left again to tty2, where what is typed reaches the shell and is drawn. Each new
        # window's shell shows its prompt on the window's first row.
        add_test(NAME wm.focus_four COMMAND ${BOOT_TEST} --memory 2
                 --expect "$ " --keys "{ctrl+alt+f7}" ${LOGIN_ENTER} --pixel "8,200=14" --keys "{alt+ret}"
                 --pixel-text "2=tty3 - sh" --keys "{alt+ret}" --pixel-text "2=tty4 - sh" --keys "{alt+ret}"
                 --pixel-text "2=tty5 - sh" --pixel "482,300=14" --pixel "324,300=8"
                 --pixel-text "256=$ "
                 --keys "{alt+left}" --pixel-text "2=tty4 - sh" --pixel "324,300=14" --pixel "482,300=8"
                 --keys "{alt+left}" --pixel-text "2=tty2 - sh" --pixel "8,200=14" --pixel "324,300=8"
                 --keys "echo hi\\r" --tty 2 --screen "$ echo hi\\nhi\\n$"
                 --pixel-text "30=$ echo hi" --pixel-text "46=hi")
        # The same keys typed at once, while the windows' opening animations run: they wait in /dev/fb0's queue and are
        # taken in order, none lost.
        add_test(NAME wm.keys_during_animation COMMAND ${BOOT_TEST} --memory 2
                 --expect "$ " --keys "{ctrl+alt+f7}" ${LOGIN_ENTER} --pixel "8,200=14"
                 --keys "{alt+ret}{alt+ret}{alt+ret}{alt+left}{alt+left}echo hi\\r"
                 --tty 2 --screen "$ echo hi\\nhi\\n$" --pixel-text "2=tty2 - sh" --pixel "8,200=14"
                 --pixel "482,300=8" --pixel-text "46=hi")
        # A configuration file (disk-tests/etc/wm-tests/alt.conf) read with the shell's "wm FILE", which the kernel gives the
        # server as its argument: its two mistakes are printed once on the console, with their lines; gaps 2 and 16, a
        # border of 4, yellow (14) and magenta (5) borders on green (2), and the rounding it does not set keeps its
        # default (3: the first row loses 3 pixels). One window's tile is x 16-623, y 36-463. Its binds replace the
        # defaults: Alt+Enter is no longer bound and reaches the shell (an empty line), Alt+T opens a window (x 322-623;
        # the first one's now 16-317), Alt+H moves the focus left. Showing the console and the windows again does not
        # read /etc/wm.conf over it.
        add_test(NAME wm.config COMMAND ${BOOT_TEST_DATA}
                 --expect "$ " --send "wm /etc/wm-tests/alt.conf\\r"
                 --expect "wm: /etc/wm-tests/alt.conf:18: unknown dispatcher: explode\\r\\n"
                 --expect "wm: /etc/wm-tests/alt.conf:19: not a direction (l, r, u, d): sideways\\r\\n"
                 --screen "alt.conf:18: unknown dispatcher: explode"
                 --pixel "15,200=2" --pixel "16,200=11" --pixel "19,200=11" --pixel "20,200=0" --pixel "623,200=11"
                 --pixel "624,200=2" --pixel "300,35=2" --pixel "300,36=11" --pixel "300,463=11" --pixel "300,464=2"
                 --pixel "18,36=2" --pixel "19,36=11" --pixel "34,9=0" --pixel "10,9=11"
                 --tty 2 --screen "$" --keys "{alt+ret}" --screen "$\\n$" --keys "{alt+t}" --pixel "322,200=11"
                 --pixel "317,200=5" --pixel "319,200=2" --pixel-text "2=tty3 - sh"
                 --keys "{alt+h}" --pixel "16,200=11" --pixel "322,200=5" --pixel-text "2=tty2 - sh"
                 --keys "{ctrl+alt+f1}" --tty 1 --pixels "" --keys "{ctrl+alt+f7}" --pixel "16,200=11" --pixel "322,200=5")
        # "wm FILE" while the server runs: the kernel passes the file on to it (a message on /dev/win), and it lays the
        # windows out again with the new settings at once (alt.conf's gaps and colours).
        add_test(NAME wm.config_running COMMAND ${BOOT_TEST_DATA}
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+f1}" --pixels "$ "
                 --send "wm /etc/wm-tests/alt.conf\\r" --expect "sideways\\r\\n" --pixel "16,200=11" --pixel "15,200=2")
        # animations:enabled = false (alt.conf): Alt+T's window appears whole, with no outline growing into it (the
        # outlines' right edges would be yellow at x 395, 470 and 545 for a moment).
        add_test(NAME wm.no_animations COMMAND ${BOOT_TEST_DATA}
                 --expect "$ " --send "wm /etc/wm-tests/alt.conf\\r" --expect "sideways\\r\\n" --pixel "16,200=11"
                 --never-pixel "395,250=11" --never-pixel "470,250=11" --never-pixel "545,250=11"
                 --keys "{alt+t}" --pixel "322,200=11" --pixel "317,200=5")
        # A file that cannot be read is reported by the shell, and the screen stays the console.
        # Themes (user/wm/theme.inc; disk/etc/themes): "wm FILE" with a theme loads its 16 colours into the DAC (the
        # focused border is palette 14, the classic theme's light cyan; a window's inside its black); the console
        # keeps the kernel's own colours (--pixels compares with lib/palette.inc); a configuration's "source = FILE"
        # reads a theme after the file, and its rgb() is matched with that theme's palette (blue is palette 4 there).
        # A source that is not there is said so and the rest of the file still counts (gaps_out 16).
        add_test(NAME wm.theme COMMAND ${BOOT_TEST_DATA}
                 --expect "$ " --send "wm /etc/themes/classic.conf\\r" --pixel-rgb "8,200=55ffff"
                 --pixel-rgb "20,200=000000" --keys "{alt+f1}" --pixels "$ "
                 --send "wm /etc/wm-tests/theme.conf\\r" --pixel-rgb "8,200=0000aa" --pixel-rgb "20,200=000000"
                 --keys "{alt+f1}" --pixels "$ " --send "wm /etc/wm.conf\\r" --pixel "8,200=14" --pixel "20,200=0")
        add_test(NAME wm.theme_missing COMMAND ${BOOT_TEST_DATA}
                 --expect "$ " --send "wm /etc/wm-tests/nosource.conf\\r"
                 --expect "wm: /etc/themes/nope.conf: No such file or directory\\r\\n" --pixel "16,200=14"
                 --pixel "15,200=W")
        # "source" is read in the line's place and nests (disk-tests/etc/wm-tests/nest.conf, nest2.conf, nest3.conf): the
        # gaps_out of the file sourced (16) replaces the first file's (30) and the first file's border (4, after the
        # line) the second's (6); the third file, sourced by the second, makes the border yellow (11).
        add_test(NAME wm.source_nested COMMAND ${BOOT_TEST_DATA}
                 --expect "$ " --send "wm /etc/wm-tests/nest.conf\\r" --pixel "16,200=11" --pixel "19,200=11"
                 --pixel "20,200=0" --pixel "15,200=W")
        # The file is read a line at a time, so it may be longer than the 6 KB it was once read whole in
        # (disk-tests/etc/wm-tests/big.conf, 11 KB): its settings at the end count, its last line has no line feed, and a
        # line too long is reported with its number (the count is of lines, not of the 128 bytes read at once).
        add_test(NAME wm.config_long COMMAND ${BOOT_TEST_DATA}
                 --expect "$ " --send "wm /etc/wm-tests/big.conf\\r"
                 --expect "wm: /etc/wm-tests/big.conf:195: line too long\\r\\n" --pixel "16,200=14" --pixel "19,200=14"
                 --pixel "20,200=0" --pixel "15,200=W")
        # The wallpaper (user/wm/wallpaper.inc). The default: a dithered gradient of the background and the line
        # colour, checked on an empty workspace against the same rule worked out in Python (tests/boot_test.py,
        # wallpaper_colour): a few pixels of each kind from the top to the bottom. Then two colours that need both
        # passes (green and magenta at 50 per cent: a chequerboard; disk-tests/etc/wm-tests/pattern.conf) round a window
        # whose corners' rows cross a byte (x 5-8 of scan line 25, then the border).
        add_test(NAME wm.wallpaper COMMAND ${BOOT_TEST_DATA}
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+2}" --pixel "8,200=W8"
                 --pixel "0,20=W" --pixel "4,24=W8" --pixel "5,24=W" --pixel "639,21=W" --pixel "320,240=W8"
                 --pixel "321,240=W" --pixel "322,241=W" --pixel "323,242=W" --pixel "100,400=W8" --pixel "102,402=W8"
                 --pixel "0,476=W8" --pixel "0,479=W" --pixel "639,479=W" --pixel "638,478=W8" --pixel "639,472=W"
                 --keys "{alt+1}" --pixel "8,200=14" --keys "{alt+f1}" --pixels "$ "
                 --send "wm /etc/wm-tests/pattern.conf\\r" --pixel "5,200=14" --pixel "0,22=5" --pixel "1,22=2"
                 --pixel "3,201=5" --pixel "2,201=2" --pixel "5,25=5" --pixel "6,25=2" --pixel "7,25=5" --pixel "8,25=2"
                 --pixel "9,25=14" --pixel "634,25=2" --pixel "631,25=5" --pixel "630,25=14" --pixel "5,26=2"
                 --pixel "6,26=5" --pixel "7,26=14" --pixel "639,479=5" --pixel "638,479=2")
        # The wallpaper and the theme of the configuration a test names (tests/boot_test.py --config reads the file, its
        # "source" too: disk-tests/etc/wm-tests/wpconf.conf, the paper theme and a gradient from 70 to 20 per cent of the accent):
        # W is the wallpaper's colour as that file makes it (the background, 0, or the second colour, 14, at the
        # pixels the dither gives each), and the other checks compare with the paper theme's colours.
        add_test(NAME wm.wallpaper_config COMMAND ${BOOT_TEST_DATA} --config /etc/wm-tests/wpconf.conf --timeout 20
                 --expect "$ " --send "wm /etc/wm-tests/wpconf.conf\\r" --pixel "8,200=14"
                 --pixel-text "2=tty2 - sh" --keys "{alt+2}"
                 --pixel "0,20=W8" --pixel "100,100=W8" --pixel "101,102=W" --pixel "5,402=W" --pixel "639,479=W"
                 --pixel "638,476=W8" --pixel "300,240=W8" --keys "{alt+1}" --pixel "8,200=14")
        # The bar (user/wm/bar.inc, modules.inc): pills on the wallpaper. The workspaces' pill (x 8-223; a pill's
        # first row loses 5 pixels at each end, which show the wallpaper), the title's pill centred on the screen
        # (x 272-359 for "tty2 - sh"), and the modules against the right end: cpu x 368-415, memory 424-479, date
        # 488-559, clock 568-631, each with its icon in its accent colour and its text; the wallpaper between the
        # pills. A busy program brings the CPU's use to 100%.
        add_test(NAME wm.bar COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --pixel-text "2=tty2 - sh" --pixel "8,2=W8"
                 --pixel "13,2=14" --pixel "10,9=14" --pixel "222,2=W8" --pixel "218,2=0" --pixel "100,18=W8"
                 --pixel "272,2=W8" --pixel "277,2=0" --pixel "240,10=W8" --pixel "364,10=W8"
                 --pixel-text "2=%" --pixel "370,6=13" --pixel "368,2=W8" --pixel "373,2=0"
                 --pixel-text "2=K" --pixel "425,6=12" --pixel-text "2= 07 Dec" --pixel "490,6=11"
                 --pixel-text "2= 10:15" --pixel "570,6=14" --pixel "628,2=W8" --pixel "626,2=0" --pixel "636,10=W8"
                 --keys "{alt+2}" --pixel "34,9=14" --pixel "10,9=0" --pixel "13,2=0" --pixel "8,2=W8"
                 --pixel "277,10=W" --pixel "276,10=W8" --pixel-text "2= 10:15" --keys "{alt+1}" --pixel "10,9=14"
                 --pixel-text "2=tty2 - sh" --send "spin &\\r" --expect "[1] 4" --pixel-text "2=100%")
        # A bar with more modules than room (disk-tests/etc/wm-tests/crowded.conf: six, 344 pixels) shows only the workspaces in
        # use: workspace 1 alone (its pill x 8-31, the number in the accent; no "2" at x 34), and with a window on
        # workspace 3 shown, 1 and 3 (the second pill, x 32-55); the title is there, between them and the modules.
        add_test(NAME wm.bar_compact COMMAND ${BOOT_TEST_DATA} --timeout 30
                 --expect "$ " --send "wm /etc/wm-tests/crowded.conf\\r" --pixel "8,200=14" --pixel "10,9=14"
                 --pixel-text "2=tty2 - sh" --pixel "44,9=W"
                 --keys "{alt+3}{alt+ret}" --pixel-text "2=tty3 - sh" --pixel "34,9=14" --pixel "10,9=0"
                 --keys "{alt+1}" --pixel "10,9=14" --pixel "34,9=0" --pixel-text "2=tty2 - sh")
        # The date's and the clock's formats (disk-tests/etc/wm-tests/formats.conf): the pills are as wide as the texts, " Mon  7 Dec"
        # (a space, the weekday, the day with a space for the zero, the month) and " 10:15 26%".
        add_test(NAME wm.bar_format COMMAND ${BOOT_TEST_DATA} --timeout 30
                 --expect "$ " --send "wm /etc/wm-tests/formats.conf\\r" --pixel "8,200=14"
                 --pixel-text "2= Mon  7 Dec" --pixel-text "2= 10:15 26%" --pixel-text "2=tty2 - sh")
        # The 12-hour clock (%I and %p, disk-tests/etc/wm-tests/formats12.conf: " 10:15 AM" and "10AM"): in the morning as it
        # is, after noon the hour less twelve ("date -s" sets 15:30), and the hour after midnight is 12.
        add_test(NAME wm.bar_format12 COMMAND ${BOOT_TEST_DATA} --timeout 30
                 --expect "$ " --send "wm /etc/wm-tests/formats12.conf\\r" --pixel "8,200=14"
                 --pixel-text "2= 10AM" --pixel-text "2= 10:15 AM" --pixel-text "2=tty2 - sh")
        add_test(NAME wm.bar_format12_pm COMMAND ${BOOT_TEST_DATA} --timeout 30
                 --expect "$ " --send "date -s 2026-12-07 15:30:20\\r" --expect "$ "
                 --send "wm /etc/wm-tests/formats12.conf\\r" --pixel "8,200=14"
                 --pixel-text "2= 03PM" --pixel-text "2= 03:30 PM" --pixel-text "2=tty2 - sh")
        add_test(NAME wm.bar_format12_midnight COMMAND ${BOOT_TEST_DATA} --timeout 30
                 --expect "$ " --send "date -s 2026-12-07 00:30:20\\r" --expect "$ "
                 --send "wm /etc/wm-tests/formats12.conf\\r" --pixel "8,200=14"
                 --pixel-text "2= 12AM" --pixel-text "2= 12:30 AM" --pixel-text "2=tty2 - sh")
        # With eight modules (crowded8.conf) the title has four characters of room: "tty2 - sh" is cut and ends with
        # dots.
        add_test(NAME wm.bar_ellipsis COMMAND ${BOOT_TEST_DATA} --timeout 30
                 --expect "$ " --send "wm /etc/wm-tests/crowded8.conf\\r" --pixel "8,200=14" --pixel-text "2=t..."
                 --no-screen "zzzz")
        # "bar:modules" chooses the modules (disk-tests/etc/wm-tests/bar.conf: the clock alone), and a configuration's
        # mistakes are counted in a notice left of them, black on the warning colour (x 528-559), until a
        # configuration without mistakes is read.
        add_test(NAME wm.bar_modules COMMAND ${BOOT_TEST_DATA}
                 --expect "$ " --send "wm /etc/wm-tests/bar.conf\\r"
                 --expect "wm: /etc/wm-tests/bar.conf:3: no such setting: general:nope\\r\\n"
                 --pixel "8,200=14" --pixel-text "2= 10:15" --pixel "570,6=14" --pixel "554,10=11" --pixel "531,6=0"
                 --pixel "529,10=11" --pixel "564,10=W8" --pixel "490,6=W" --pixel "370,6=W" --pixel "425,6=W"
                 --keys "{alt+f1}" --pixels "" --send "wm /etc/wm.conf\\r" --pixel "490,6=11" --pixel "370,6=13"
                 --pixel "554,10=0" --pixel-text "2= 07 Dec")
        # The bar's modules that read devices (user/wm/modules_dev.inc; disk-tests/etc/wm-tests/bardev.conf lists network,
        # volume, clock). On the plain test machine there is no network card (/dev/net says "down": " off", its pill
        # at x 512-559 beside the clock's) and no sound card (/dev/mixer cannot be opened: the volume's pill is left
        # out, the wallpaper where it would be). With an NE2000 and a Sound Blaster 16 (--qemu-arg), the stack started
        # and the master volume set to 50 %, the network shows the address's last part and the volume its per cent
        # (the mixer's first byte, 128 of 255).
        add_test(NAME wm.bar_devices_none COMMAND ${BOOT_TEST_DATA} --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/bardev.conf\\r" --pixel "8,200=14" --pixel-text "2= off"
                 --pixel-text "2= 10:15" --pixel "530,6=0" --pixel "480,6=W" --pixel "470,10=W")
        add_test(NAME wm.bar_devices COMMAND ${BOOT_TEST_DATA} --memory 2 --timeout 30
                 --qemu-arg=-netdev --qemu-arg=user,id=n0 --qemu-arg=-device
                 --qemu-arg=ne2k_isa,netdev=n0,iobase=0x300,irq=9 --qemu-arg=-audiodev --qemu-arg=none,id=snd
                 --qemu-arg=-device --qemu-arg=sb16,audiodev=snd
                 --expect "$ " --send "netd\\r" --expect "netd: up 10.0.2.15\\r\\n$ "
                 --send "mixer master 50\\r" --expect "$ " --send "wm /etc/wm-tests/bardev.conf\\r"
                 --pixel "8,200=14" --pixel-text "2= .15" --pixel-text "2= 50%" --pixel-text "2= 10:15")
        # The window server's bar and the clock show the zone's time (the floppy with /etc/TZ of CET-1CEST: 10:15 UTC is
        # 11:15): the bar's clock, and the text of /bin/clock's window.
        add_test(NAME tz.wm COMMAND ${TZ_CET_TEST} --timeout 40
                 --expect "$ " --send "wm /etc/wm-tests/exec.conf\\r" --pixel "8,200=14" --pixel-text "2= 11:15"
                 --keys "{alt+c}" --pixel-text "2=Clock" --pixel-text "450=Mon 2026-12-07  11:15")
        # "showconfig" (Alt+E): a window runs "wmconf -e" on the file the server read last, so the mistakes' text can be
        # read after the console is left (disk-tests/etc/wm-tests/shows.conf, one mistake on line 6): the window is tty3, floating,
        # with the mistake and the count, and none of the binds the file has.
        add_test(NAME wm.showconfig COMMAND ${BOOT_TEST_DATA} --timeout 30
                 --expect "$ " --send "wm /etc/wm-tests/shows.conf\\r"
                 --expect "wm: /etc/wm-tests/shows.conf:6: no such setting: general:nope\\r\\n" --pixel "8,200=14"
                 --keys "{alt+e}" --tty 3
                 --screen "/etc/wm-tests/shows.conf:6: no such setting: general:nope"
                 --screen "/etc/wm-tests/shows.conf: 0 settings, 3 binds, 1 errors" --no-screen "bind ALT")
        add_test(NAME wm.config_missing COMMAND ${BOOT_TEST}
                 --expect "$ " --send "wm /etc/nope.conf\\r"
                 --expect "wm: /etc/nope.conf: No such file or directory\\r\\n$ " --pixels "$ ")
        # Without a window server there are no windows: a graphical program typed on the console is told so by
        # /dev/win (ENODEV) and ends with status 1.
        add_test(NAME wm.no_server COMMAND ${BOOT_TEST}
                 --expect "$ " --send "clock\\r" --expect "clock: /dev/win: No such device\\r\\n$ "
                 --send "echo $?\\r" --expect "\\r\\n1\\r\\n$ ")
        # A shell in every window (user/wm/term.inc): Alt+Enter opens a pseudo-terminal and starts /bin/sh on it, ttyN,
        # whose grid the tests read in the server's memory (--tty N). What is typed goes to the focused window's shell
        # and its output to that window's grid only: "two" in tty4 (the lower right window, its second row at y 272),
        # "one" in tty3 (above it, y 46), neither in tty2's nor on the console (tty1).
        add_test(NAME wm.shells COMMAND ${BOOT_TEST} --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14"
                 --keys "{alt+ret}" --pixel-text "2=tty3 - sh" --tty 3 --screen "$"
                 --keys "{alt+ret}" --pixel-text "2=tty4 - sh" --tty 4 --screen "$"
                 --keys "echo two\\r" --screen "$ echo two\\ntwo\\n$" --pixel-text "272=two"
                 --keys "{alt+up}echo one\\r" --tty 3 --screen "$ echo one\\none\\n$" --no-screen "two"
                 --pixel-text "46=one" --tty 4 --no-screen "one" --tty 2 --no-screen "echo" --tty 1 --no-screen "echo")
        # On QEMU's 1 MB (TECH_DEBT.md TD-180, paid with memory given in blocks: docs/GUI.md, "Its memory"): the
        # console's shell, the server and its grids, libc and a shell in each of the seven terminal windows fit, with
        # about 190 KB left, and programs still run beside them (the memory map lists the seventh window's shell, pid 9).
        add_test(NAME wm.memory_1mb COMMAND ${BOOT_TEST} --memory 1 --timeout 30
                 --expect "$ " --send "wm\\r" --pixel "8,200=14"
                 --keys "{alt+ret}" --pixel-text "2=tty3 - sh" --keys "{alt+ret}" --pixel-text "2=tty4 - sh"
                 --keys "{alt+ret}" --pixel-text "2=tty5 - sh" --keys "{alt+ret}" --pixel-text "2=tty6 - sh"
                 --keys "{alt+ret}" --pixel-text "2=tty7 - sh" --keys "{alt+ret}" --pixel-text "2=tty8 - sh"
                 --tty 8 --screen "$" --send "memmap\\r" --expect "K  9 sh\\r\\n"
                 --send "memtest\\r" --expect "memtest: brk ok\\r\\n")
        # Each terminal has its own line history (its tty_lines_t, in the kernel's tables): Up in tty3 brings back tty3's
        # last line, edited (Backspace) before Enter; Up in tty2 brings back tty2's, and in tty3 again tty3's.
        add_test(NAME wm.history COMMAND ${BOOT_TEST}
                 --expect "$ " --send "wm\\r" --pixel "8,200=14"
                 --keys "{alt+ret}" --pixel-text "2=tty3 - sh" --tty 3 --screen "$"
                 --keys "echo two\\r" --screen "$ echo two\\ntwo\\n$"
                 --keys "{up}\\b\\b\\bthree\\r" --screen "$ echo three\\nthree\\n$"
                 --keys "{alt+left}echo uno\\r" --tty 2 --screen "$ echo uno\\nuno\\n$"
                 --keys "{alt+right}{up}\\r" --tty 3 --screen "three\\n$ echo three\\nthree\\n$"
                 --keys "{alt+left}{up}\\r" --tty 2 --screen "uno\\n$ echo uno\\nuno\\n$" --tty 3 --no-screen "uno")
        # Jobs in windows: "spin &" runs in tty3 while what is typed in the other windows is answered; Ctrl+C goes to
        # the focused window's terminal and stops only its foreground job (tty3's spin: $? is 130), not tty4's nor the
        # background one; the bar's title names the program in the focused terminal's foreground; ps (on tty1, from
        # COM1) shows a shell per window with its terminal, the window server as their parent.
        add_test(NAME wm.window_jobs COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 20 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14"
                 --keys "{alt+ret}" --tty 3 --screen "$" --keys "spin &\\r" --screen "[1] 5" --keys "spin\\r"
                 --pixel-text "2=tty3 - spin"
                 --keys "{alt+ret}" --tty 4 --screen "$" --keys "spin\\r" --pixel-text "2=tty4 - spin"
                 --keys "{alt+up}{ctrl+c}" --tty 3 --screen "spin\\n^C\\n$" --pixel-text "2=tty3 - sh"
                 --keys "echo $?\\r" --screen "130" --tty 4 --no-screen "^C"
                 --keys "{alt+left}echo typing\\r" --tty 2 --screen "typing\\n$"
                 --send "ps\\r" --expect "    2     0 " --expect "tty1 wm\\r\\n    3     2 " --expect "tty2 sh\\r\\n"
                 --expect "    4     2 " --expect "tty3 sh\\r\\n    5     4 R    tty3 spin\\r\\n    9     1 R    tty1 ps\\r\\n"
                 --expect "    7     2 " --expect "tty4 sh\\r\\n    8     7 R    tty4 spin\\r\\n")
        # A window's shell ends: "exit" closes its window (tty4: tty3 fills the right half again and has the focus);
        # Alt+Q closes tty3's window and its terminal hangs up: its shell and both its jobs end (SIGHUP); then ps lists
        # init, the server, its first window's shell and ps, and the next window is tty3 again, with an empty grid. The
        # first shell refuses "exit".
        add_test(NAME wm.window_close COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 20 --memory 2
                 --expect "$ " --send "exit\\r" --expect "exit: this is the first shell (init, pid 1): it cannot end"
                 --send "wm\\r" --pixel "8,200=14"
                 --keys "{alt+ret}" --tty 3 --screen "$" --keys "spin &\\r" --screen "[1] 5" --keys "spin\\r"
                 --pixel-text "2=tty3 - spin" --keys "{alt+ret}" --tty 4 --screen "$"
                 --keys "exit\\r" --pixel "324,300=14" --pixel "400,250=0" --pixel-text "2=tty3 - spin"
                 --keys "{alt+q}" --pixel "631,200=14" --pixel-text "2=tty2 - sh"
                 --send "sleep 1\\r" --expect "$ " --send "ps\\r"
                 --expect "  PID  PPID STAT TTY  NAME\\r\\n    1     0 S    tty1 sh\\r\\n    2     0 S    tty1 wm\\r\\n"
                 --expect "    3     2 S    tty2 sh\\r\\n    8     1 R    tty1 ps\\r\\n$ "
                 --keys "{alt+ret}" --pixel-text "2=tty3 - sh" --tty 3 --screen "$" --no-screen "spin")
        # The end of a window shell's input (TECH_DEBT.md TD-111, paid): Ctrl+D on an empty line ends the shell, as
        # UNIX shells end, and its window closes (the console's shell, init, only prompts again).
        add_test(NAME wm.shell_eof COMMAND ${BOOT_TEST} --timeout 20
                 --expect "$ " --send "\\x04" --expect "$ " --send "echo still\\r" --expect "\\r\\nstill\\r\\n$ "
                 --send "wm\\r" --pixel "8,200=14" --keys "{alt+ret}" --pixel-text "2=tty3 - sh" --tty 3 --screen "$"
                 --keys "{ctrl+d}" --pixel-text "2=tty2 - sh" --pixel "631,200=14")
        # The window server's keys work while a program runs on the console: with spin in tty1's foreground,
        # Ctrl+Alt+F7 starts the server and shows its window, Alt+Enter opens a window whose shell answers, Ctrl+Alt+F1
        # shows the console again, and Ctrl+C there still ends spin.
        add_test(NAME wm.keys_while_running COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --memory 2
                 --expect "$ " --send "spin\\r" --expect "spin\\r\\n" --keys "{ctrl+alt+f7}" ${LOGIN_ENTER} --pixel "8,200=14"
                 --pixel-text "2=tty2 - sh" --keys "{alt+ret}" --pixel-text "2=tty3 - sh" --tty 3 --screen "$"
                 --keys "echo hi\\r" --screen "hi\\n$" --keys "{ctrl+alt+f1}" --pixel "8,200=0"
                 --keys "{ctrl+c}" --expect "^C\\r\\n$ ")
        # Floating windows (docs/GUI.md, "Floating windows"; disk-tests/etc/wm-tests/float.conf). Alt+T opens a floating
        # terminal ("[float; size 320 200] terminal"): in the middle (x 160-479, y 150-349), focused, over the tile,
        # whose border turns to the unfocused colour; its title bar (18 scan lines under the top border: its text on
        # scan line 153) names it and its program in the accent, and in the line colour, with the program still, once it loses the focus (each
        # terminal keeps the name of its own program). Alt+N (cyclenext) gives the tile the focus; a long file scrolls by
        # in it, UNDER the floating window, whose picture stays exactly its grid's cells. Alt+N again, then
        # Alt+Ctrl+Right and Down move the floating window 16 pixels each way, Alt+C centres it again, and Alt+Q closes
        # it: the tile's picture is then exactly its grid's cells (what the floating window covered was drawn again).
        add_test(NAME wm.float COMMAND ${BOOT_TEST_DATA} --timeout 40 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/float.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --keys "{alt+t}" --pixel "160,200=14" --pixel "479,200=14" --pixel "300,150=14" --pixel "300,349=14"
                 --pixel "8,200=8" --pixel-text "2=tty3 - sh" --pixel-text "153=tty3 - sh" --pixel "300,160=14"
                 --tty 3 --screen "$"
                 --keys "{alt+n}" --pixel "8,200=14" --pixel "160,200=8" --pixel-text "2=tty2 - sh"
                 --pixel-text "153=tty3 - sh" --pixel "300,160=8"
                 --tty 2 --keys "cat /Documents/Counting-Clusters.txt\\r"
                 --screen "line 16: read by following the file's FAT chain....\\n$"
                 --tty 3 --tty-pixels "168,170,38x11"
                 --keys "{alt+n}" --pixel "160,200=14" --keys "{alt+ctrl+right}{alt+ctrl+down}"
                 --pixel "176,216=14" --pixel "495,300=14" --tty-pixels "184,186,38x11"
                 --keys "{alt+c}" --pixel "160,200=14" --tty-pixels "168,170,38x11"
                 --keys "{alt+q}" --pixel-text "2=tty2 - sh" --tty 2 --tty-pixels "16,30,76x27")
        # Each terminal keeps its own program's name (TD-264): a floating window running the launcher names it in its
        # title bar (scan line 153) while it has the focus and after it has lost it, when the bar's title is the tile's.
        add_test(NAME wm.title_program COMMAND ${BOOT_TEST_DATA} --timeout 40 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/floatprog.conf\\r" --pixel "8,200=14"
                 --keys "{alt+t}" --pixel-text "153=tty3 - launch" --pixel-text "2=tty3 - launch"
                 --keys "{alt+n}" --pixel-text "2=tty2 - sh" --pixel-text "153=tty3 - launch")
        # togglefloating (Alt+V): the second tile floats (320 x 240 in the middle: x 160-479, y 130-369) and the first
        # fills the workspace again; Alt+V once more and it is tiled again, in the right half.
        add_test(NAME wm.float_toggle COMMAND ${BOOT_TEST_DATA} --timeout 20 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/float.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --keys "{alt+ret}" --pixel "324,200=14" --tty 3 --screen "$"
                 --keys "{alt+v}" --pixel "160,200=14" --pixel "631,200=8" --pixel "300,130=14" --pixel "300,369=14"
                 --tty-pixels "168,150,38x13" --tty 2 --tty-pixels "16,30,18x27"
                 --keys "{alt+v}" --pixel "324,200=14" --pixel "315,200=8" --tty 3 --tty-pixels "328,30,37x27"
                 --tty 2 --tty-pixels "16,30,37x27")
        # A window rule makes a class float ("windowrule = float, class:wintest" and "size 240 160"): /bin/wintest,
        # started from the console, opens in the middle (x 200-439, y 170-329; its inside 230 x 138, under its title
        # bar), over the tile,
        # which keeps its place; killed after it ignores Alt+Q, what it covered is the tile's again.
        add_test(NAME wm.float_rule COMMAND ${BOOT_TEST_DATA} --image ${PERDIA_TESTS_IMAGE} --timeout 20 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/float.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "wintest &\\r" --expect "wintest: open 230x138" --pixel "300,250=13" --pixel "200,250=14"
                 --pixel "439,250=14" --pixel "8,200=8" --pixel "631,200=8" --pixel "190,250=0"
                 --keys "{alt+q}" --expect "wintest: close ignored" --pixel "300,250=0" --pixel "8,200=14"
                 --tty-pixels "16,30,76x27")
        # The pointer (docs/GUI.md, "The pointer"; disk-tests/etc/wm-tests/mouse.conf: the default configuration with
        # "input:accel_profile = flat", so a movement of n counts is n pixels). No arrow until the mouse first moves;
        # then it is drawn at the pointer (from the middle of the screen: its bright fill's first pixel is 1 right and 2
        # under its tip) and what it covered is put back when it moves on. A click in the other tile gives it the focus;
        # a long file scrolls by under the arrow, and with the arrow moved away the terminal's picture is exactly its
        # grid's cells (the arrow was neither drawn over nor scrolled along); a click on the bar's "3" shows workspace
        # 3, and the wheel over the bar the next workspace and back.
        add_test(NAME wm.pointer COMMAND ${BOOT_TEST_DATA} --timeout 40 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --pixel "321,242=0" --mouse "10,10" --pixel "331,252=15" --mouse "100,50" --pixel "431,302=15"
                 --pixel "331,252=0" --keys "{alt+ret}" --tty 3 --screen "$" --pixel "324,200=14"
                 "--mouse=-300,0" --mouse "0,0,1" --mouse "0,0,0" --pixel "8,200=14" --pixel "324,200=8"
                 --pixel-text "2=tty2 - sh" --pixel "131,302=15"
                 --tty 2 --keys "cat /Documents/Counting-Clusters.txt\\r"
                 --screen "cluster 16, line 16: read by followin\\ng the file's FAT chain....\\n$"
                 "--mouse=-62,-290" --pixel "69,12=15" --tty-pixels "16,30,37x27"
                 --mouse "0,0,1" --mouse "0,0,0" --pixel "57,10=14" --mouse "0,0,0,1" --pixel "81,10=14"
                 --mouse "0,0,0,-1" --pixel "57,10=14")
        # input:follow_mouse (disk-tests/etc/wm-tests/follow.conf): the window the pointer comes over gets the focus, with no
        # click; without the setting (the test above) moving the pointer changes no focus.
        add_test(NAME wm.pointer_follow COMMAND ${BOOT_TEST_DATA} --timeout 20 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/follow.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --keys "{alt+ret}" --tty 3 --screen "$" --pixel "324,200=14" "--mouse=-200,0" --pixel "8,200=14"
                 --pixel "324,200=8" --pixel-text "2=tty2 - sh" --mouse "300,0" --pixel "324,200=14"
                 --pixel-text "2=tty3 - sh")
        # The pointer and floating windows. The second terminal floats (Alt+V: x 160-479, y 130-369). A drag by its
        # title bar shows its outline XORed into the picture (the accent on the terminal's black at 400,160) and moves
        # it when the button is released (to x 200, y 160; its cells exact with the arrow moved away); a drag of its
        # bottom-right corner resizes it (32 wider: its right border at 551); the middle button, bound by the test's
        # "bindm = , mouse:274, movewindow", drags it from its inside (to x 96); a click on its close mark closes it.
        add_test(NAME wm.pointer_float COMMAND ${BOOT_TEST_DATA} --timeout 40 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --keys "{alt+ret}" --tty 3 --screen "$" --keys "{alt+v}" --pixel "160,200=14"
                 "--mouse=-20,-100" --mouse "0,0,1" --mouse "40,30,1" --pixel "400,160=14" --mouse "0,0,0"
                 --pixel "200,250=14" --pixel "160,250=0" --mouse "200,200" --tty-pixels "208,180,38x13"
                 "--mouse=-22,28" --mouse "0,0,1" --mouse "32,16,1" --mouse "0,0,0" --pixel "551,250=14"
                 "--mouse=-150,-150" --mouse "0,0,4" "--mouse=-100,-50,4" --mouse "0,0,0" --pixel "96,250=14"
                 --mouse "136,-94" --mouse "0,0,1" --mouse "0,0,0" --pixel "96,250=0" --pixel-text "2=tty2 - sh"
                 --mouse "0,-200" --tty 2 --tty-pixels "16,30,76x27")
        # Pointer events to a graphical window's program (docs/MOUSE.md): /bin/wintest, whose inside starts at 328,30,
        # is told where the pointer is over it (100,100), the press there (and gets the focus), the pointer dragged
        # out of its window with the button held (a grab: x is 100 - 200, which wintest prints unsigned), and the
        # release; after that the pointer moves over the shell's window and wintest hears nothing more.
        add_test(NAME wm.pointer_events COMMAND ${BOOT_TEST_DATA} --image ${PERDIA_TESTS_IMAGE} --timeout 20 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "wintest &\\r" --expect "wintest: open 302x440" --keys "{alt+left}" --pixel "8,200=14"
                 --mouse "108,-110" --expect "wintest: pointer 100,100 0" --mouse "0,0,1"
                 --expect "wintest: pointer 100,100 1" --pixel "324,200=14" --pixel "8,200=8"
                 "--mouse=-200,0,1" --expect "wintest: pointer 65436,100 1" --mouse "0,0,0"
                 --expect "wintest: pointer 65436,100 0" --mouse "0,50" --no-expect "wintest: pointer 65436,150")
        # The mouse in the applications, end to end. A click on the launcher's first line (its terminal reports the
        # click: the launcher asked) starts the calculator, which floats; clicks on its buttons 7, +, 5 and = give 12.
        add_test(NAME calc.pointer COMMAND ${BOOT_TEST_DATA} --timeout 30 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --keys "{alt+r}" --tty 3 --screen "Run: _" "--mouse=-20,-94" --mouse "0,0,1" --mouse "0,0,0"
                 --pixel-text "2=Calculator" --pixel-text "142=0"
                 "--mouse=-72,99" --mouse "0,0,1" --mouse "0,0,0" --pixel-text "142=7"
                 --mouse "168,90" --mouse "0,0,1" --mouse "0,0,0" "--mouse=-112,-45" --mouse "0,0,1" --mouse "0,0,0"
                 --pixel-text "142=5" --mouse "98,90" --mouse "0,0,1" --mouse "0,0,0" --pixel-text "142=12")
        # A click on Settings' "Gaps between windows" switch (at 590,230) turns it off: its knob goes left.
        add_test(NAME settings.pointer COMMAND ${BOOT_TEST_DATA} --timeout 30 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "settings &\\r" --pixel-text "2=Settings" --pixel-text "38=About this machine"
                 --pixel "584,230=14" --mouse "270,-10" --mouse "0,0,1" --mouse "0,0,0" --pixel "584,230=7"
                 --pixel "600,230=8")
        # A click on a line of Files' list (calc, at y 165) chooses it; the wheel, towards the user, the line after.
        add_test(NAME files.pointer COMMAND ${BOOT_TEST_DATA} --timeout 30 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "files /bin &\\r" --pixel-text "2=Files" --pixel-text "42=/bin" --pixel "340,85=14"
                 --mouse "80,-75" --mouse "0,0,1" --mouse "0,0,0" --pixel "340,165=14" --pixel "340,85=0"
                 --mouse "0,0,0,1" --pixel "340,181=14" --pixel "340,165=0")
        # Animations (docs/GUI.md, "Animation within a 286's budget"; disk-tests/etc/wm-tests/anim.conf: half a second each,
        # so that a test can see a frame). Outlines are XORed into the picture in the accent colour (14). Alt+Enter: the
        # first window's outline glides from the whole workspace to its left half, its top edge over the window's own
        # border for a moment (14 XOR 14: 0 at 100,28), then the picture is painted: its border in the unfocused colour.
        # Alt+Q: the window glides back (over the unfocused border: 8 XOR 14 is 6) and is the focused one again.
        add_test(NAME wm.animations COMMAND ${BOOT_TEST_DATA} --timeout 20 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/anim.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --pixel "100,28=14" --keys "{alt+ret}" --pixel "100,28=0" --pixel "100,28=8" --pixel "324,200=14"
                 --tty 3 --screen "$" --keys "{alt+q}" --pixel "100,28=6" --pixel "100,28=14" --pixel "631,200=14"
                 --tty 2 --tty-pixels "16,30,76x27")
        # decoration:drop_shadow and decoration:titlebar switched off (disk-tests/etc/wm-tests/plain.conf): the floating
        # terminal's cells start right under its border (12 rows), and closing it leaves the tile's picture exact.
        add_test(NAME wm.float_plain COMMAND ${BOOT_TEST_DATA} --timeout 20 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/plain.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --keys "{alt+t}" --pixel "160,200=14" --tty 3 --screen "$" --tty-pixels "168,152,38x12"
                 --keys "{alt+q}" --pixel "8,200=14" --tty 2 --tty-pixels "16,30,76x27")
        # Alt+R is a floating launcher (the default bind's rule: 336 x 324 in the middle, x 152-487, y 88-411), over
        # the tiles, here a shell's and /bin/wintest's, with no title bar ("notitle") and a shadow: every other pixel
        # of two strips 4 pixels right of it and under it is the background's colour, wintest's pink between them.
        # Esc closes it and what it covered is put back from the save-under copy: the shell's cells exactly, and
        # wintest's picture, the shadow gone, with NO expose sent to its program.
        add_test(NAME launch.float COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 20 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --tty 2 --screen "$" --send "wintest &\\r"
                 --expect "wintest: open 302x440" --pixel "479,240=13"
                 --keys "{alt+r}" --pixel "152,200=14" --pixel "487,200=14" --pixel "300,88=14" --pixel "300,411=14"
                 --pixel-text "2=tty3 - launch" --tty 3 --screen "Run: _" --pixel "479,240=0"
                 --pixel "488,200=0" --pixel "489,200=13" --pixel "488,201=13" --pixel "489,201=0" --pixel "492,200=13"
                 --pixel "400,412=0" --pixel "401,412=13" --pixel "400,416=13"
                 --keys "{esc}" --pixel "479,240=13" --pixel "152,200=0" --pixel "488,200=13" --pixel "489,201=13"
                 --pixel "400,412=13" --no-expect "wintest: expose"
                 --tty 2 --tty-pixels "16,30,37x27")
        # Alt+R ("exec, launch"): a window running /bin/launch (tty2, the title names it), its list read from the
        # window's grid; typing filters, Enter runs date in that window; date has ended as another program than the
        # window's, so the window holds its output until a key closes it, and tty1's window fills the screen again.
        add_test(NAME launch.window COMMAND ${BOOT_TEST}
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+r}" --pixel-text "2=tty3 - launch"
                 --tty 3 --screen "Run: _" --screen-attr "Calculator=E0" --screen "FPU calc"
                 --keys "da" --screen "Run: da_" --no-screen "Shell" --keys "\\r" --screen "UTC 2026"
                 --screen "[press a key to close]" --pixel "324,200=14" --pixel-text "2=tty3 - date"
                 --keys "x" --pixel "320,200=0" --pixel-text "2=tty2 - sh" --tty 1 --no-screen "UTC")
        # Leaving: Esc closes the launcher's window at once (it ended as itself), and so does Ctrl+C. Shell, chosen in
        # it, takes the window over and reads lines; its "exit" holds the window until a key.
        add_test(NAME launch.window_leave COMMAND ${BOOT_TEST}
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+r}" --tty 3 --screen "Run: _"
                 --keys "{esc}" --pixel "320,200=0" --pixel-text "2=tty2 - sh"
                 --keys "{alt+r}" --pixel-text "2=tty3 - launch" --keys "{ctrl+c}" --pixel "320,200=0"
                 --pixel-text "2=tty2 - sh"
                 --keys "{alt+r}" --pixel-text "2=tty3 - launch" --keys "sh\\r" --pixel-text "2=tty3 - sh"
                 --keys "echo typed\\r" --screen "echo typed\\ntyped\\n$" --keys "exit\\r"
                 --screen "[press a key to close]" --keys "x" --pixel "320,200=0" --pixel-text "2=tty2 - sh")
        # A program that leaves its terminal reading keys (the launcher, ended by kill from another window before it
        # could set the terminal back) does not break the shell: it sets canonical mode again before its prompt.
        add_test(NAME launch.terminal_reset COMMAND ${BOOT_TEST} --memory 2
                 --expect "$ " --send "launch\\r" --screen "Run: _" --keys "{ctrl+alt+f7}" ${LOGIN_ENTER} --pixel "8,200=14"
                 --tty 2 --screen "$" --keys "kill 2\\r" --expect "$ "
                 --send "echo back\\r" --expect "echo back\\r\\nback\\r\\n$ ")
        # Graphical windows (docs/WINDOWS.md) and the clock (/bin/clock), with exec rules (disk-tests/etc/wm-tests/exec.conf):
        # Alt+C runs "[workspace 3] clock": workspace 3 is shown (its pill, x 56-79) and the clock takes the window opened
        # for it, the whole tile: its face (the circle's top at 323,36), the hands at the test's 10:15 (the minute hand on
        # 3, the hour hand between 10 and 11, pixels on them), the date under it; the second hand at 8 seconds (398,172),
        # then rubbed out and at 10 (410,190). The window is drawn again when its workspace is shown again (an expose),
        # and Alt+Q closes it: its workspace is empty (the background, blue).
        add_test(NAME clock.bind COMMAND ${BOOT_TEST_DATA} --timeout 40
                 --expect "$ " --send "wm /etc/wm-tests/exec.conf\\r" --pixel "8,200=14"
                 --keys "{alt+c}" --pixel-text "2=Clock" --pixel "57,10=14" --pixel "323,36=14" --pixel "415,240=15"
                 --pixel "274,205=15" --pixel-text "450=Mon 2026-12-07  10:15"
                 --pixel "398,172=9" --pixel "398,172=0" --pixel "410,190=9"
                 --keys "{alt+1}" --pixel "631,200=14" --pixel-text "2=tty2 - sh"
                 --keys "{alt+3}" --pixel "415,240=15" --pixel-text "2=Clock"
                 --keys "{alt+q}" --pixel "322,240=W8" --pixel "57,10=14")
        # "[workspace 4 silent] clock" (Alt+S): the window opens on workspace 4 and the screen stays: tty1's window, its
        # title, workspace 4's number white in the bar (a pixel of its "4"); Alt+4 shows the clock.
        # Twelve long exec commands before the clock's (disk-tests/etc/wm-tests/many.conf, 780 bytes of commands: the table once
        # held 192): the clock's bind is still taken, and Alt+C opens the clock.
        add_test(NAME wm.exec_many COMMAND ${BOOT_TEST_DATA} --timeout 40
                 --expect "$ " --send "wm /etc/wm-tests/many.conf\\r" --pixel "8,200=14"
                 --keys "{alt+c}" --pixel-text "2=Clock" --pixel "323,36=14")
        # "exec-once" (disk-tests/etc/wm-tests/once.conf) names the windows the server opens when it starts, in place of its
        # shell: tty2 runs the launcher (a command of eight words), tty3 is a shell on workspace 2 that leaves the
        # screen as it is.
        add_test(NAME wm.exec_once COMMAND ${BOOT_TEST_DATA} --timeout 30
                 --expect "$ " --send "wm /etc/wm-tests/once.conf\\r" --pixel "8,200=14"
                 --pixel-text "2=tty2 - launch" --tty 2 --screen "Run: _" --tty 3 --screen "$")
        # A window rule matches a terminal window by its program's name (class:launch: disk-tests/etc/wm-tests/termclass.conf,
        # the rule before the "source" of the binds: Alt+R opens "launch" on workspace 3, which is shown, as a graphical
        # window of that class would), and by the start of its command as written (title:; termtitle.conf: Alt+R's
        # "launch" stays on workspace 1, Alt+A's "launch /etc/wm-tests/apps" opens on workspace 4, silent).
        add_test(NAME wm.rule_terminal_class COMMAND ${BOOT_TEST_DATA} --timeout 30
                 --expect "$ " --send "wm /etc/wm-tests/termclass.conf\\r" --pixel "8,200=14"
                 --keys "{alt+r}" --pixel-text "2=tty3 - launch" --pixel "57,10=14" --tty 3 --screen "Run: _")
        add_test(NAME wm.rule_terminal_title COMMAND ${BOOT_TEST_DATA} --timeout 30
                 --expect "$ " --send "wm /etc/wm-tests/termtitle.conf\\r" --pixel "8,200=14"
                 --keys "{alt+r}" --pixel-text "2=tty3 - launch" --pixel "10,9=14" --tty 3 --screen "Run: _"
                 --keys "{alt+q}" --pixel-text "2=tty2 - sh" --keys "{alt+a}" --pixel "88,9=15" --pixel-text "2=tty2 - sh"
                 --keys "{alt+4}" --tty 3 --screen "Run: _" --pixel-text "2=tty3 - launch")
        add_test(NAME clock.silent COMMAND ${BOOT_TEST_DATA} --timeout 20
                 --expect "$ " --send "wm /etc/wm-tests/exec.conf\\r" --pixel "8,200=14" --pixel "88,9=8"
                 --keys "{alt+s}" --pixel "88,9=15" --pixel "631,200=14" --pixel-text "2=tty2 - sh"
                 --keys "{alt+4}" --pixel "415,240=15" --pixel-text "2=Clock")
        # The launcher starts a graphical application (terminal = false: disk-apps/share/apps/clock.app): the clock takes
        # the launcher's window (the right half: its face's top at 479,93, its hands), q ends it and the window closes
        # (tty1 fills the screen again); the terminal it took over is free again for the next window.
        add_test(NAME clock.launcher COMMAND ${BOOT_TEST} --timeout 20
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+r}" --pixel-text "2=tty3 - launch"
                 --tty 3 --screen "Run: _" --keys "clo" --screen "Run: clo_" --keys "\\r" --pixel-text "2=Clock"
                 --pixel "479,93=14" --pixel "546,240=15" --pixel "443,214=15"
                 --keys "q" --pixel "631,200=14" --pixel-text "2=tty2 - sh"
                 --keys "{alt+ret}" --pixel-text "2=tty3 - sh")
        # A manifest's "workspace = 3" (disk-tests/etc/wm-tests/apps/clock3.app): the launcher moves its window to workspace 3,
        # which is shown, and the clock opens there, alone (the whole tile).
        add_test(NAME clock.manifest COMMAND ${BOOT_TEST_DATA} --timeout 20
                 --expect "$ " --send "wm /etc/wm-tests/exec.conf\\r" --pixel "8,200=14" --keys "{alt+a}"
                 --tty 3 --screen "Clock 3" --keys "\\r" --pixel "57,10=14" --pixel-text "2=Clock" --pixel "415,240=15")
        # Window rules (disk-tests/etc/wm-tests/rules.conf): /bin/wintest's window (class wintest) opens on workspace 5,
        # silently: the screen stays, workspace 5's number turns white; shown with Alt+5, it is exposed and drawn: a fill
        # far larger than the window turns its inside magenta and nothing else (its border, the gap, the bar). A clock's
        # window (class clock) opens on workspace 2, which is shown.
        add_test(NAME clock.windowrule COMMAND ${BOOT_TEST_DATA} --image ${PERDIA_TESTS_IMAGE} --timeout 20 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/rules.conf\\r" --pixel "8,200=14" --pixel "112,4=8"
                 --send "wintest &\\r" --expect "[1] 4" --pixel "112,4=15" --pixel "631,200=14"
                 --pixel-text "2=tty2 - sh" --keys "{alt+5}" --expect "wintest: open 614x440" --pixel "323,240=13"
                 --pixel "16,30=13" --pixel "9,200=14" --pixel "4,200=W8" --pixel "323,24=W" --pixel "300,10=0"
                 --keys "{alt+1}" --pixel "631,200=14" --send "clock &\\r" --expect "[2] 5" --pixel "33,10=14"
                 --pixel-text "2=Clock" --pixel "415,240=15")
        # A program that ignores the close event (/bin/wintest) is killed (SIGKILL) about two seconds after Alt+Q, and
        # its window goes then, not before; the shell reports the job killed.
        add_test(NAME clock.kill COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 20
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "wintest &\\r"
                 --expect "wintest: open 302x440" --pixel "479,240=13" --keys "{alt+q}"
                 --expect "wintest: close ignored" --pixel "479,240=13" --pixel "479,240=0"
                 --send "echo after\\r" --expect "after\\r\\n[1]+ Killed\\r\\n$ ")
        # The libraries are shared: two clocks started from the console beside the window server (which imports libc
        # too) take a block each, and libgfx and libwin are loaded once for both (the shared memory is the same with
        # one clock as with two); the memory comes back when they end.
        add_test(NAME clock.shared COMMAND ${BOOT_TEST} --timeout 20 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "free\\r"
                 --same "free=(Mem: +639 +[0-9]+\\r\\nHigh: +1024 +[0-9]+\\r\\nShared: +[0-9]+)\\r\\n"
                 --send "clock &\\r" --expect "[1] 4" --pixel-text "2=Clock" --send "free\\r"
                 --same "shared=Shared: +([0-9]+)\\r\\n"
                 --send "clock &\\r" --expect "[2] 5" --send "free\\r" --same "shared=Shared: +([0-9]+)\\r\\n"
                 --send "kill 4\\r" --expect "$ " --send "kill 5\\r" --expect "$ " --send "sleep 1\\r" --expect "$ "
                 --send "free\\r" --same "free=(Mem: +639 +[0-9]+\\r\\nHigh: +1024 +[0-9]+\\r\\nShared: +[0-9]+)\\r\\n")
        # /bin/mandel (docs/PROGRAMS.md): the Mandelbrot set beside the shell (the right half, its inside from 328,30,
        # 302 x 440), drawn progressively; the pixels were worked out by the same fixed-point sums in Python. Black in the
        # main cardioid (526,250: c = -0.2), dark blue far outside (338,40), the status text when finished; Right moves
        # the view (the cardioid's pixel turns bright cyan, as on the FPU: fpu.mandel), r resets it, + zooms in (592,250 turns black; "Zoom x2"), i adds
        # steps ("Iter 96"), q ends it and the shell's window fills the screen again (black where the set was blue).
        add_test(NAME mandel.draw COMMAND ${BOOT_TEST} --timeout 40
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "mandel &\\r" --expect "[1] 4"
                 --pixel-text "2=Mandelbrot" --pixel "526,250=0" --pixel "338,40=4"
                 --pixel-text "454=Zoom x1  Iter 64" --keys "{right}" --pixel "526,250=14" --keys "r" --pixel "526,250=0"
                 --pixel-text "454=Zoom x1  Iter 64" --keys "+" --pixel "592,250=0" --pixel-text "454=Zoom x2  Iter 64"
                 --keys "i" --pixel-text "454=Zoom x2  Iter 96"
                 --keys "q" --pixel "338,40=0" --pixel-text "2=tty2 - sh"
                 --send "echo after\\r" --expect "after\\r\\n[1]+ Done\\r\\n$ ")
        # "mandel 1" ends by itself a second after the drawing is finished; a bad argument gets the usage line.
        add_test(NAME mandel.auto COMMAND ${BOOT_TEST} --timeout 30
                 --expect "$ " --send "mandel x\\r" --expect "usage: mandel [SECONDS]"
                 --send "wm\\r" --pixel "8,200=14" --send "mandel 1 &\\r" --expect "[1] 5"
                 --pixel-text "454=Zoom x1  Iter 64" --pixel "338,40=0" --pixel-text "2=tty2 - sh"
                 --send "echo after\\r" --expect "after\\r\\n[1]+ Done\\r\\n$ ")
        # It answers events while it draws: Alt+Q as soon as the window is there ends it at once (Done, not Killed after
        # the two seconds' grace); SIGTERM (kill's default) ends it with its window.
        add_test(NAME mandel.close COMMAND ${BOOT_TEST} --timeout 30 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "mandel &\\r" --expect "[1] 4"
                 --pixel-text "2=Mandelbrot" --keys "{alt+q}" --pixel "338,40=0" --pixel-text "2=tty2 - sh"
                 --send "echo after\\r" --expect "after\\r\\n[1]+ Done\\r\\n$ "
                 --send "mandel &\\r" --expect "[1] 5" --pixel-text "454=Zoom x1  Iter 64"
                 --send "kill 5\\r" --pixel "338,40=0" --pixel-text "2=tty2 - sh" --send "sleep 1\\r"
                 --expect "[1]+ Terminated\\r\\n$ ")
        # /bin/snake (docs/PROGRAMS.md): typed in tty1's shell, its window is the right half (inside at 328,30; 302 x 440:
        # cells of 14 pixels, 21 x 29, the field at 4,27 in the window). The start screen: the text line, the frame (the
        # accent), the snake in the middle row (columns 5-7, the head yellow) and the food (column 15); Up starts it
        # upwards and it dies on the top wall: its head stays at column 7, row 0, and "Game over" shows; Space plays
        # again (the field drawn again, the old snake gone); Esc ends it and tty1's window fills the screen again.
        add_test(NAME snake.wall COMMAND ${BOOT_TEST} --timeout 30
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "snake\\r" --pixel-text "2=Snake"
                 --pixel-text "30=Score 0  Best 0  Arrows: play" --pixel "330,200=14" --pixel "440,55=14"
                 --pixel "334,200=0" --pixel "408,259=10" --pixel "436,259=11" --pixel "548,259=9"
                 --keys "{up}" --pixel-text "30=Game over" --pixel "436,63=11" --pixel "436,77=10" --pixel "436,259=0"
                 --keys " " --pixel "436,63=0" --keys "{esc}" --pixel "631,200=14" --pixel-text "2=tty2 - sh"
                 --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ ")
        # It moves and turns: S (as Down) turns it down at once, and it runs down column 7 to the bottom wall (row 28).
        # Right starts it the way it faces; P pauses it ("Paused (P)") and goes on; it eats the food (column 15), so it
        # is a cell longer when it dies on the right wall: column 17 is still under it (columns 17-20). q ends it.
        add_test(NAME snake.turn COMMAND ${BOOT_TEST} --timeout 30
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "snake\\r" --pixel-text "30=Arrows: play"
                 --keys "s" --pixel-text "30=Game over" --pixel "436,455=11" --pixel "436,441=10" --pixel "408,259=0"
                 --keys "\\r" --pixel "436,455=0" --keys "p" --pixel-text "30=Paused (P)" --keys "p"
                 --pixel-text "30=Game over" --pixel "618,259=11" --pixel "576,259=10"
                 --keys "q" --pixel "631,200=14" --pixel-text "2=tty2 - sh")
        # The demo: "snake -d 3" plays by itself ("Demo" on its text line) and ends after three seconds, its window
        # closed; another asked for with -d alone ignores a key and ends on Alt+Q (the close event). A wrong argument
        # gets the usage.
        add_test(NAME snake.demo COMMAND ${BOOT_TEST} --timeout 30
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "snake -d 3\\r"
                 --expect "snake -d 3\\r\\n" --pixel-text "30=Score 0  Best 0  Demo" --pixel "330,200=14" --expect "$ "
                 --pixel "631,200=14" --pixel-text "2=tty2 - sh" --send "snake -d\\r" --pixel-text "30=Demo"
                 --keys "x" --pixel-text "30=Demo" --keys "{alt+q}" --pixel "631,200=14" --expect "$ "
                 --send "snake -x\\r" --expect "usage: snake [-d [SECONDS]]")
        # Ten seconds on the start screen with no key: the demo plays; a key gives the start screen back. SIGTERM (kill)
        # ends it, and its window closes.
        add_test(NAME snake.idle COMMAND ${BOOT_TEST} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "snake &\\r" --expect "[1] 4"
                 --pixel-text "30=Arrows: play" --pixel-text "30=Demo" --keys "x" --pixel-text "30=Arrows: play"
                 --send "kill 4\\r" --pixel "631,200=14" --pixel-text "2=tty2 - sh")
        # /bin/btop (docs/PROGRAMS.md), a system monitor in btop's look, beside a busy loop: its window (the right
        # half, inside from 328,30) has the cpu box (its green border at y 38, the top-left corner rounded: the corner's
        # pixel is the background, the arc's is green), the titles in the borders, the proc box's header and spin first
        # (the busiest), its bar in the graph at 100 % (green at the foot, red at the top); three processes, spin
        # selected (its row in the accent colour); Down and Up move the selection; k sends spin SIGTERM and it leaves
        # the list (two processes); q ends btop and its window closes.
        add_test(NAME btop.monitor COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 30 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "spin &\\r" --expect "[1] 4"
                 --send "btop &\\r" --expect "[2] 5" --pixel-text "2=btop" --pixel "400,38=2" --pixel "328,38=0"
                 --pixel "329,40=2" --pixel-text "30= cpu " --pixel-text "158= mem " --pixel-text "242= proc "
                 --pixel-text "259=  PID NAME       S TTY  CPU%  MEM" --pixel-text "275=    4 spin       R tty1 "
                 --pixel-text "140= CPU 100% " --pixel "619,135=10" --pixel "619,50=9"
                 --pixel-text "242=  5 procs " --pixel "336,275=14" --keys "{down}" --pixel "336,275=0"
                 --keys "{up}" --pixel "336,275=14" --keys "k" --pixel-text "242=  4 procs "
                 --send "echo gone\\r" --expect "[1]+ Terminated"
                 --keys "q" --pixel "631,200=14" --pixel-text "2=tty2 - sh" --send "echo done\\r" --expect "[2]+ Done")
        # btop in a smaller tile (a third window: 302 x 214, inside from 328,256) leaves out the mem box and lists the
        # processes under the cpu box; Alt+Q closes it. "btop 2" ends by itself after two seconds; SIGTERM (kill) ends it and closes its window.
        add_test(NAME btop.tile COMMAND ${BOOT_TEST} --timeout 30 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+ret}" --pixel-text "2=tty3 - sh"
                 --tty 3 --screen "$" --keys "btop &\\r" --pixel-text "2=btop" --pixel-text "256= cpu "
                 --pixel "400,264=2" --pixel-text "327= proc " --pixel-text "344=  PID NAME" --keys "{alt+q}"
                 --pixel-text "2=tty3 - sh" --pixel "400,264=0"
                 --send "btop 2\\r" --pixel "400,264=2" --expect "btop 2\\r\\n$ " --pixel "400,264=0"
                 --send "btop &\\r" --expect "[1] 7" --pixel "400,264=2" --send "kill 7\\r" --expect "$ "
                 --pixel "400,264=0" --send "echo x\\r" --expect "[1]+ Terminated")
        # The launcher starts btop (disk/usr/share/apps/btop.app, terminal = false) in its own window; Esc ends it.
        add_test(NAME btop.launcher COMMAND ${BOOT_TEST} --timeout 20
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+r}" --tty 3 --screen "Run: _"
                 --keys "monitor" --screen-attr "Sys monitor=E0" --keys "\\r" --pixel-text "2=btop"
                 --pixel-text "30= cpu " --keys "{esc}" --pixel "631,200=14" --pixel-text "2=tty2 - sh")
        # /bin/demo, the tour (docs/PROGRAMS.md), in its fast form (disk-tests/etc/wm-tests/apps/tourfast.app, "demo -f"),
        # started from the launcher (Alt+A: the test manifests) on a 2 MB machine. Each scene's workspace is shown (its
        # pill in the bar, x 8 + 24 per workspace) with the tour's narration (tty2) and its application beside it, the
        # bar naming the focused one: fetch in the tour's own terminal on workspace 2; life on 3, with the free memory
        # before, while it runs and after (all back: the tour itself compares them); mandel on 4; snake playing by
        # itself on 5; btop, life and mandel together on 6 (three windows: btop's cpu box, life's counter, mandel's
        # status text); the end on workspace 1 with the free memory at the start and at the end the same. The tour's
        # window then holds until a key, and the console's window fills the screen again.
        add_test(NAME demo.tour COMMAND ${BOOT_TEST_DATA} --timeout 60 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/exec.conf\\r" --pixel "8,200=14" --keys "{alt+a}" --tty 3
                 --screen "Run: _" --keys "fast" --screen-attr "Tour fast=E0" --keys "\\r"
                 --pixel "33,10=14" --pixel-text "2=tty3 - demo" --screen "perdiaOS tour" --screen "root@perdia"
                 --pixel "57,10=14" --pixel-text "2=Life" --screen "Scene 2: the Game of Life"
                 --screen "Free memory before:" --screen "  while they run:" --screen "  after they end:"
                 --pixel "81,10=14" --pixel-text "2=Mandelbrot" --screen "Scene 3: the Mandelbrot set"
                 --pixel "105,10=14" --pixel-text "2=Snake" --pixel-text "30=Score 0  Best 0  Demo"
                 --screen "Scene 4: Snake"
                 --pixel "129,10=14" --screen "Scene 5: multitasking" --pixel-text "30= cpu " --pixel-text "256=Gen"
                 --pixel-text "2=Mandelbrot" --pixel-text "454=Zoom x1  Iter 64" --screen "while they run:"
                 --pixel "9,10=14" --screen "The end"
                 --screen "Free at the start:" --screen "All of it was given back." --screen "[press a key to close]"
                 --keys "x" --pixel "631,200=14" --pixel-text "2=tty2 - sh")
        # Ctrl+C ends the tour and the programs of its scene, which are in its process group: the tour started with its
        # own manifest (Alt+R, Tour: paced, on workspace 2) is stopped before fetch runs, and its window holds until a
        # key; the fast tour is stopped during the life scene (Alt+Left gives the tour's window the keys): life's window
        # closes with it, and ps on the console lists only the shell and itself.
        add_test(NAME demo.interrupt COMMAND ${BOOT_TEST_DATA} --timeout 40 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/exec.conf\\r" --pixel "8,200=14" --keys "{alt+r}" --tty 3
                 --screen "Run: _" --keys "tour" --screen-attr "Tour=E0" --keys "\\r"
                 --pixel "33,10=14" --pixel-text "2=tty3 - demo" --screen "perdiaOS tour" --keys "{ctrl+c}"
                 --screen "[press a key to close]" --no-screen "root@perdia" --keys "x" --pixel "322,240=W8"
                 --keys "{alt+1}" --pixel-text "2=tty2 - sh" --keys "{alt+a}" --screen "Run: _" --keys "fast"
                 --screen-attr "Tour fast=E0" --keys "\\r" --pixel-text "2=Life" --keys "{alt+left}"
                 --pixel-text "2=tty3 - demo" --keys "{ctrl+c}" --screen "[press a key to close]" --pixel "631,200=14"
                 --send "sleep 1\\r" --expect "$ " --send "ps\\r"
                 --expect "  PID  PPID STAT TTY  NAME\\r\\n    1     0 S    tty1 sh\\r\\n    2     0 " --expect "tty1 wm\\r\\n    3     2 "
                 --expect "tty2 sh\\r\\n" --expect "     1 R    tty1 ps\\r\\n$ ")
        # A wrong argument gets the usage line (typed in the console's shell, where the tour would stay put).
        add_test(NAME demo.usage COMMAND ${BOOT_TEST}
                 --expect "$ " --send "demo -x\\r" --expect "usage: demo [-f]\\r\\n$ "
                 --send "echo $?\\r" --expect "\\r\\n2\\r\\n$ ")
        # The widget library, /lib/libui.so (docs/APPLICATIONS.md, "Writing a libui program"), and the first library
        # that imports others (docs/LIBRARIES.md, "A library's imports"). On the console, with no window server,
        # /bin/uitest reaches libwin THROUGH libui (ui_open calls win_open: a far call between two libraries, linked
        # when libui was loaded), and its error comes back; the libraries' blocks are free again after it.
        add_test(NAME lib.imports COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE}
                 --expect "$ " --send "free\\r" --same "free=(Mem: +639 +[0-9]+)\\r\\n"
                 --send "uitest\\r" --expect "uitest: /dev/win: No such device\\r\\n$ "
                 --send "free\\r" --same "free=(Mem: +639 +[0-9]+)\\r\\n" --expect "Shared:            0\\r\\n")
        # Libraries loaded and let go again and again give their memory back: beside the window server (which keeps
        # libc loaded) "uitest -q" loads libui, libgfx and libwin and lets them go, twenty times, and the free memory
        # is then what it was.
        add_test(NAME lib.reuse COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 60 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14"
                 --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ "
                 --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ "
                 --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ "
                 --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "uitest -q\\r" --expect "opened and closed\\r\\n$ "
                 --send "uitest -q\\r" --expect "opened and closed\\r\\n$ " --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ "
                 --send "free\\r" --same "free=(Mem: +639 +[0-9]+)\\r\\n" --send "uitest -q\\r" --expect "opened and closed\\r\\n$ "
                 --send "free\\r" --same "free=(Mem: +639 +[0-9]+)\\r\\n")
        # Every widget, by keyboard (/bin/uitest beside tty1's window: its inside 302 x 440 from 328,30; it prints each
        # event). The first button has the focus (its pill in the accent, 14; the others dim, 8); Tab moves it: the
        # second button, then the toggle (the disabled button is passed over), which gets a ring and switches with
        # Space (the track in the accent, the knob at the right); the field takes characters, the cursor keys, Delete,
        # Backspace, Ctrl+U and Enter; the list moves its bar a row, a page, to the end (it scrolls: row 15 is the first
        # shown) and back, Enter chooses; Tab goes round to the first button, Space presses it, and the program moves
        # the meter (3 to 4 tenths: one more stretch in the accent) and writes the status line. Down and Up move the
        # focus to the nearest widget that way. q ends it.
        add_test(NAME ui.widgets COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "uitest &\\r" --expect "paint 302x440"
                 --pixel-text "2=UI test" --pixel-text "38=libui: every widget" --pixel-text "66=One"
                 --pixel "340,73=14" --pixel "436,73=8" --pixel "532,73=8" --pixel "583,105=7" --pixel "400,186=8"
                 --pixel "340,165=14" --pixel "440,165=8" --pixel-text "198=row 0" --pixel "600,206=8"
                 --keys "{tab}" --pixel "436,73=14" --pixel "340,73=8"
                 --keys "{tab}" --pixel "436,73=8" --pixel "400,94=14" --pixel "400,96=0"
                 --keys " " --expect "change toggle 1" --pixel "583,105=14" --pixel "600,105=15"
                 --keys "{tab}" --pixel "400,94=0" --pixel "400,126=14" --keys "abc" --expect "change field abc"
                 --pixel-text "130=abc" --keys "{left}{left}X" --expect "change field aXbc"
                 --keys "{home}{delete}" --expect "change field Xbc" --keys "{end}\\b" --expect "change field Xb\\r\\n"
                 --keys "{ctrl+u}" --expect "change field \\r\\n" --keys "hello\\r" --expect "activate field hello"
                 --keys "{tab}" --pixel "400,126=8" --pixel "600,206=14" --keys "{down}{down}"
                 --expect "change list 2" --pixel "600,206=0" --pixel "600,238=14" --pixel-text "230=row 2"
                 --keys "{pgdn}" --expect "change list 17" --keys "{end}" --expect "change list 29"
                 --pixel-text "198=row 15" --pixel-text "422=row 29" --keys "{home}" --expect "change list 0"
                 --pixel-text "198=row 0" --keys "{down}\\r" --expect "activate list 1"
                 --keys "{tab} " --expect "activate one" --pixel "340,73=14" --pixel "440,165=14" --pixel "450,165=8"
                 --pixel-text "446=4" --keys "{down}" --pixel "400,94=14" --keys "{up}" --pixel "436,73=14"
                 --keys "q" --expect "key q" --pixel "631,200=14" --pixel-text "2=tty2 - sh")
        # The pointer, played by /bin/uitest's function keys through ui_pointer (no mouse yet: step 13); the library
        # finds the widget under each point. A press on a button gives it the focus and holds it down (bright, 15); the
        # release on it presses it; a release elsewhere takes the press back. A press on the toggle switches it; on the
        # list's fourth row it selects it, and again chooses it; in the field it puts the cursor (the third cell: X goes
        # in after "ab"). A move, or a release with nothing held, is the program's ("pointer").
        add_test(NAME ui.pointer COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "uitest &\\r" --expect "paint 302x440"
                 --pixel "340,73=14" --keys "{f2}" --pixel "436,73=15" --pixel "340,73=8"
                 --keys "{f3}" --expect "activate two" --pixel "436,73=14"
                 --keys "{f4}" --pixel "436,73=15" --keys "{f5}" --pixel "436,73=14"
                 --keys "{f6}" --expect "change toggle 1" --pixel "600,105=15" --pixel "400,94=14"
                 --keys "{f5}" --expect "pointer" --keys "{f7}" --expect "change list 3" --pixel "600,254=14"
                 --keys "{f5}" --expect "pointer" --keys "{f7}" --expect "activate list 3"
                 --keys "{f5}{tab}{tab}{tab}{tab}abcd" --expect "change field abcd" --keys "{tab}" --pixel "400,126=8"
                 --keys "{f8}" --pixel "400,126=14" --keys "X" --expect "change field abXcd"
                 --keys "{tab}{esc}" --expect "key " --pixel "631,200=14")
        # A hidden widget (UI_HIDDEN) takes no room: h hides uitest's meter and the list moves up by its row and gap
        # (24 pixels); h again shows it and the list goes down.
        add_test(NAME ui.hidden COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "uitest &\\r" --expect "paint 302x440"
                 --pixel-text "198=row 0" --keys "h" --expect "meter flag toggled" --pixel-text "174=row 0"
                 --keys "h" --expect "meter flag toggled" --pixel-text "198=row 0")
        # A message box (ui_message, user/libui/message.inc): m shows "Something to read" and an OK button in place of the
        # window's widgets; Enter dismisses it ("message closed") and the list is there again, with its first row selected;
        # shown again, a press of Esc dismisses it too; the program then ends with q.
        add_test(NAME ui.message COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "uitest &\\r" --expect "paint 302x440"
                 --pixel-text "198=row 0" --keys "m" --pixel-text "226=Something to read" --pixel-text "434=OK"
                 --keys "\\r" --expect "message closed\\r\\n" --pixel-text "198=row 0"
                 --pixel-text "38=libui: every widget" --keys "m" --pixel-text "226=Something to read" --keys "{esc}"
                 --expect "message closed\\r\\n" --pixel-text "198=row 0" --keys "q" --expect "key q")
        # A list's scroll bar is dragged with the mouse (the real pointer, as wm.pointer_events): a press on the bar (right
        # of the list: x 611) at its top, the pointer moved down with the button held, takes the rows with it and the
        # selection too (row 13 at 400, the last page at the bottom); the release chooses nothing and the rows stay.
        add_test(NAME ui.drag COMMAND ${BOOT_TEST_DATA} --image ${PERDIA_TESTS_IMAGE} --timeout 40 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "uitest &\\r" --pixel-text "2=UI test" --pixel-text "198=row 0"
                 --mouse "291,-30" --mouse "0,0,1" --mouse "0,190,1" --pixel-text "198=row 13"
                 --mouse "0,60,1" --pixel-text "198=row 15" --pixel-text "422=row 29"
                 --mouse "0,0,0" --pixel-text "198=row 15" "--mouse=-100,-100,0" --pixel-text "198=row 15")
        # Another widget table (ui_set: F9): the window is cleared and drawn with the second table, whose button has the
        # focus; Enter brings the first back. Alt+Q closes the window: the program is told, and ends.
        add_test(NAME ui.tables COMMAND ${BOOT_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "uitest &\\r" --expect "paint 302x440"
                 --pixel-text "38=libui: every widget" --keys "{f9}" --expect "paint 302x440"
                 --pixel-text "46=A second table" --pixel-text "434=Back" --pixel "600,206=0" --pixel "350,442=14"
                 --keys "\\r" --expect "activate back" --expect "paint 302x440" --pixel-text "38=libui: every widget"
                 --pixel-text "198=row 0" --keys "{alt+q}" --expect "close" --pixel "631,200=14")
        # /bin/calc (docs/PROGRAMS.md) from the keyboard: the number typed, the pending operation above it, the result;
        # an operator after an operator replaces it; Backspace takes a digit off (123, Backspace, + 1 is 13); division
        # by zero and a product past 32 bits say so, and the next key starts again; the remainder; the sign; Enter is
        # "=" (the focus is on that button). q ends it.
        add_test(NAME calc.keys COMMAND ${BOOT_TEST} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "calc &\\r" --pixel-text "2=Calculator"
                 --pixel-text "62=0" --pixel "540,426=14" --keys "12+30" --pixel-text "38=12 +" --pixel-text "62=30"
                 --keys "=" --pixel-text "62=42" --keys "{shift+8}-5\\r" --pixel-text "62=37"
                 --keys "{shift+8}6=" --pixel-text "62=222" --keys "/0=" --pixel-text "62=Cannot divide by zero"
                 --keys "7" --pixel-text "62=7" --keys "c99999{shift+8}99999=" --pixel-text "62=Overflow"
                 --keys "c123\\b+1=" --pixel-text "62=13" --keys "c17{shift+5}5=n" --pixel-text "62=-2"
                 --keys "{shift+8}1000000=" --pixel-text "62=-2000000" --keys "/7=" --pixel-text "62=-285714"
                 --keys "q" --pixel "631,200=14" --pixel-text "2=tty2 - sh")
        # /bin/calc by its buttons: the arrows walk them (from "=": Left twice to "0", Up to "1"), Enter or Space press
        # the focused one: 1, 2, +, 3, then "=" again: 15. The focused button is in the accent, the others dim.
        add_test(NAME calc.buttons COMMAND ${BOOT_TEST} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "calc &\\r" --pixel-text "2=Calculator"
                 --pixel "540,426=14" --pixel "440,426=8" --keys "{left}" --pixel "440,426=14" --pixel "540,426=8"
                 --keys "{left}{up}\\r" --pixel-text "62=1" --pixel "345,353=14" --keys "{right} " --pixel-text "62=12"
                 --keys "{right}{right}\\r" --pixel-text "38=12 +" --keys "{left}\\r" --pixel-text "62=3"
                 --keys "{down}{right}\\r" --pixel-text "62=15" --pixel "540,426=14" --keys "{esc}" --pixel "631,200=14")
        # The launcher starts the calculator in its own window, which FLOATS, as its manifest asks ("float = true",
        # "size = 256x320": disk-apps/share/apps/calc.app): in the middle (x 192-447, y 90-409), its title in its
        # title bar, over the shell's tile, which keeps the whole workspace; Esc ends it.
        add_test(NAME calc.launcher COMMAND ${BOOT_TEST} --timeout 20
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+r}" --tty 3 --screen "Run: _"
                 --keys "calc" --screen-attr "Calculator=E0" --keys "\\r" --pixel-text "2=Calculator"
                 --pixel-text "93=Calculator" --pixel "192,200=14" --pixel "447,200=14" --pixel "631,200=8"
                 --pixel-text "142=0" --keys "2+2=" --pixel-text "142=4" --keys "{esc}" --pixel-text "2=tty2 - sh"
                 --pixel "631,200=14" --tty 2 --tty-pixels "16,30,76x27")
        # /bin/mines (on the applications disk; user/bin/mines.c) by the pointer, with a fixed seed (-s 7) and its moves on
        # the serial line (-v): the board's cells are 30 pixels from 341,123 on the screen (inside the window at 328,30:
        # 13,93), so cell (c, r)'s middle is at 356 + 30c, 138 + 30r. The first click, on (4, 4), opens a region of 39
        # cells (no mine is laid near it) and starts the time (the last figure's lower left segment, lit for 0, goes dim
        # at 1); a right click flags the mine at (2, 4) (its rose cloth; the counter's 10 becomes 9: that segment dims);
        # a click on the 1 at (3, 4), whose one mine is flagged, opens the neighbour left (a chord); a click on the mine
        # at (1, 3) loses (that cell red, the other mines shown); a click on the face starts again. A terminal opened
        # beside it shrinks the window (cells of 13 pixels), its closing gives the room back; the Large button gives
        # 30 x 16 with 99 mines in cells of 9.
        add_test(NAME mines.pointer COMMAND ${BOOT_TEST_DATA} --timeout 60 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "mines -v -s 7\\r" --expect "mines: window 302x440, board at 13,93, cell 30"
                 --pixel "599,62=14" --pixel "356,138=8" --mouse "156,18" --mouse "0,0,1" --mouse "0,0,0"
                 --expect "mines: 39 open, 0 flagged" --pixel "506,258=0" --pixel "356,138=8" --pixel "599,62=8"
                 "--mouse=-60,0" --mouse "0,0,2" --mouse "0,0,0" --expect "mines: 39 open, 1 flagged"
                 --pixel "410,251=9" --pixel "372,62=8"
                 --mouse "30,0" --mouse "0,0,1" --mouse "0,0,0" --expect "mines: 40 open, 1 flagged"
                 "--mouse=-60,-30" --mouse "0,0,1" --mouse "0,0,0" --expect "mines: lost at 1,3" --pixel "373,215=1"
                 --pixel "595,137=7" --mouse "90,-170" --mouse "0,0,1" --mouse "0,0,0" --expect "mines: new 9x9, 10 mines"
                 --pixel "373,215=8" --keys "{alt+ret}" --expect "mines: window 302x214" --keys "{alt+q}"
                 --expect "mines: window 302x440, board at 13,93, cell 30" --mouse "95,391" --mouse "0,0,1"
                 --mouse "0,0,0" --expect "mines: new 30x16, 99 mines" --expect "cell 9")
        # /bin/mines by the keys, on a board of the player's own: 9 x 9 with 72 mines, so the first cell opened, in the
        # middle, and its eight neighbours are the only cells without one, and opening it wins. The first arrow shows
        # the cursor (a ring in the accent) on the top left cell; f flags it and takes the flag off; four Rights and four
        # Downs reach the middle; Space opens it: won, every mine flagged. 2 is the medium board; q leaves.
        add_test(NAME mines.keys COMMAND ${BOOT_TEST_DATA} --timeout 60 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "mines -v 9x9,72\\r" --expect "mines: window 302x440, board at 13,93, cell 30"
                 --pixel "350,123=8" --keys "{right}" --pixel "350,123=14" --keys "f" --expect "mines: 0 open, 1 flagged"
                 --pixel "350,131=9" --keys "f" --expect "mines: 0 open, 0 flagged"
                 --keys "{right}{right}{right}{right}{down}{down}{down}{down}" --pixel "350,123=8" --keys " "
                 --expect "mines: won in 0 s" --pixel "350,131=9" --keys "2" --expect "mines: new 16x16, 40 mines"
                 --keys "q" --expect "$ ")
        # The launcher starts Mines in a floating window (its manifest: disk-apps/share/apps/mines.app), titled in the
        # bar; Esc ends it.
        add_test(NAME mines.launcher COMMAND ${BOOT_TEST} --timeout 30
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+r}" --tty 3 --screen "Run: _"
                 --keys "mines" --screen-attr "Mines=E0" --keys "\\r" --pixel-text "2=Mines" --pixel "631,200=8"
                 --keys "{esc}" --pixel-text "2=tty2 - sh" --pixel "631,200=14")
        # /bin/stack (on the applications disk; user/bin/stack.c) by the keys, with the order of the pieces fixed (-s 1: Z, I, O, L,
        # S, T, J, Z ...) and no clock (-t: a piece falls only when told to), its moves on the serial line (-v). In the
        # tile the window is 302x440 at 328,30 on the screen, the well's cells 16 pixels from 344,90: cell (c, r) is at
        # 344 + 16c, 90 + 16r (a pixel 3 in from its corner is the cell's colour; its middle holds the empty cell's dot).
        # The Z at the top (cells 3 and 4 of row 0) is rose (9); three Lefts and Space put it at the bottom left (its
        # lower cells 1 and 2 of row 19) and the I (cyan, 14) comes. The plan then fills the bottom row with the I, the O,
        # the L and the S, which clears a row (100 points and the drops: 270) and the level is still 1. C holds the T that
        # comes next (the J is the piece then; a second C does nothing: no line is told); P pauses (the well shows
        # empty, a Left does nothing, the J is gone from the picture), P goes on. N starts again; q leaves.
        add_test(NAME stack.keys COMMAND ${BOOT_TEST_DATA} --timeout 60 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "stack -v -t -s 1\\r" --expect "stack: window 302x440, well at 16,60, cell 16"
                 --pixel "395,93=9" --pixel "411,109=9"
                 --pixel "347,93=0" --keys "{left}{left}{left} " --expect "stack: locked, 0 lines"
                 --expect "stack: I 3,-1 turn 0 next O hold - score 36 lines 0 level 1" --pixel "363,397=9"
                 --pixel "395,93=14" --keys "{left} " --expect "stack: O 4,0 turn 0 next L hold - score 72"
                 --keys "{left}{left}{left}{left} " --expect "stack: L 3,0 turn 0 next S hold - score 104"
                 --keys "{up}{up}{right}{right}{right} " --expect "stack: S 3,0 turn 0 next T hold - score 138"
                 --keys "{up}{right}{right}{right}{right} " --expect "stack: locked, 1 lines"
                 --expect "stack: T 3,0 turn 0 next J hold - score 270 lines 1 level 1" --pixel "363,397=9"
                 --pixel "347,365=11" --pixel "443,397=6" --keys "c"
                 --expect "stack: J 3,0 turn 0 next Z hold T score 270 lines 1 level 1" --keys "c" --keys "p"
                 --expect "stack: paused" --pixel "395,93=0" --keys "{left}" --keys "p"
                 --expect "stack: J 3,0 turn 0 next Z hold T score 270" --pixel "395,93=12"
                 --keys "n" --expect "stack: new game" --keys "q" --expect "$ ")
        # /bin/stack ends when the well is full: twelve pieces dropped at once from where they start (Space) leave no
        # room for the thirteenth; the game says so, and Space starts a new one (the counters back at 0).
        add_test(NAME stack.over COMMAND ${BOOT_TEST_DATA} --timeout 60 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "stack -v -t -s 1\\r" --expect "stack: window 302x440, well at 16,60, cell 16"
                 --keys "            " --expect "stack: game over, score" --keys " " --expect "stack: new game"
                 --expect "score 0 lines 0 level 1" --keys "q" --expect "$ ")
        # /bin/stack's clock: with no -t the piece falls a row each 0.8 second at the first level (the window's timer, no
        # polling); a Down moves it a row and a point; q leaves.
        add_test(NAME stack.clock COMMAND ${BOOT_TEST_DATA} --timeout 60 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "stack -v -s 1\\r" --expect "stack: window 302x440, well at 16,60, cell 16"
                 --expect "stack: Z 3,1 turn 0 next I hold - score 0" --expect "stack: Z 3,2 turn 0 next I hold - score 0"
                 --keys "{down}" --expect "stack: Z 3,3 turn 0 next I hold - score 1" --keys "q" --expect "$ ")
        # /bin/stack in a tile of another size: a terminal opened beside it halves its height (302x214) and the well's cells
        # shrink to 9 pixels (the piece is again at the top: 328 + 51 + 9 * 3 + 2 across, 30 + 17 + 2 down); closing the
        # terminal gives the room back.
        add_test(NAME stack.tiles COMMAND ${BOOT_TEST_DATA} --timeout 60 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "stack -v -t -s 1\\r" --expect "stack: window 302x440, well at 16,60, cell 16"
                 --keys "{alt+ret}" --expect "stack: window 302x214, well at 51,17, cell 9" --pixel "408,49=9"
                 --keys "{alt+q}" --expect "stack: window 302x440, well at 16,60, cell 16" --pixel "395,93=9"
                 --keys "q" --expect "$ ")
        # The launcher starts Stack in a floating window (its manifest: disk-apps/share/apps/stack.app), titled in the
        # bar; Esc ends it.
        add_test(NAME stack.launcher COMMAND ${BOOT_TEST} --timeout 30
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+r}" --tty 3 --screen "Run: _"
                 --keys "stack" --screen-attr "Stack=E0" --keys "\\r" --pixel-text "2=Stack" --pixel "631,200=8"
                 --keys "{esc}" --pixel-text "2=tty2 - sh" --pixel "631,200=14")
        # /bin/notes (on the applications disk; user/bin/notes.c, user/notes/), the windowed text editor, by the keys, with
        # its state on the serial line (-v). A file larger than notes holds is refused before the window opens. In the
        # window (inside at 328,30; its text from 368,66 on the screen: column c, row r at 368 + 8c, 66 + 16r) a shell
        # script is typed: the comment in green (2) and "if" in the accent (14), a tab taking "echo" to column 9;
        # Shift+Home selects the line (the accent behind it), Ctrl+X cuts it, Ctrl+V puts it back, Ctrl+Z and Ctrl+Y
        # undo and redo that; Ctrl+S writes the file, which the shell shows. Opened again, a byte typed at its end,
        # Ctrl+Q asks to save the changes and N leaves them.
        add_test(NAME notes.keys COMMAND ${BOOT_TEST_DATA} --timeout 60 --memory 2
                 --expect "$ " --send "cat /bin/wm /bin/sh > /tmp/big\\r" --expect "$ " --send "notes /tmp/big\\r"
                 --expect "notes: /tmp/big is" --expect "bytes: notes holds files of up to" --expect "$ "
                 --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "notes -v /tmp/k.sh\\r" --expect "notes: window 302x440, text at 40,36, 23 rows of 30"
                 --keys "{shift+3} note\\rif x\\r{tab}echo" --expect "notes: Ln 3, Col 13, sel 17-17, 3 lines, 17 bytes"
                 --pixel "371,72=2" --pixel "371,90=14" --pixel "435,105=7" --keys "{shift+home}" --pixel "368,98=14"
                 --keys "{ctrl+x}" --expect "sel 12-12, 3 lines, 12 bytes" --pixel "435,105=0" --keys "{ctrl+v}"
                 --expect "sel 17-17, 3 lines, 17 bytes" --pixel "435,105=7" --keys "{ctrl+z}" --expect "12 bytes"
                 --keys "{ctrl+y}" --expect "17 bytes" --keys "{ctrl+s}" --expect "notes: wrote /tmp/k.sh, 17 bytes"
                 --keys "{ctrl+q}" --expect "$ " --send "cat /tmp/k.sh\\r" --expect "# note\\r\\nif x\\r\\n\\techo$ "
                 --send "notes -v /tmp/k.sh\\r" --expect "notes: Ln 1, Col 1, sel 0-0, 3 lines, 17 bytes, top 0"
                 --expect "notes: window" --keys "{ctrl+end}!" --expect "Ln 3, Col 14, sel 18-18, 3 lines, 18 bytes"
                 --keys "{ctrl+q}" --expect "notes: window 302x440, text at 40,36, 21 rows of 30" --keys "n"
                 --expect "$ " --send "cat /tmp/k.sh\\r" --expect "\\techo$ ")
        # Find and replace (Ctrl+H): "two" found (Enter: the first place, selected), Down to the replacement's field,
        # "2" and Enter replace that place and find the next; Tab, Tab and Enter press All (the one left). Esc closes the
        # bar; Ctrl+Z undoes All, then the first replacement; F3 finds again from the start. Ctrl+O opens /etc/motd (asking
        # first: N leaves the changes), Ctrl+N starts a new text (nothing to ask); Ctrl+Q asks; Tab, Enter: No.
        add_test(NAME notes.find COMMAND ${BOOT_TEST_DATA} --timeout 60 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "notes -v\\r" --expect "notes: window 302x440" --keys "one two three\\rtwo" --expect "17 bytes"
                 --keys "{ctrl+h}" --expect "notes: window 302x440, text at 40,36, 20 rows of 30" --keys "two\\r"
                 --expect "sel 4-7" --keys "{down}2\\r" --expect "sel 12-15, 2 lines, 15 bytes" --keys "{tab}{tab}\\r"
                 --expect "sel 13-13, 2 lines, 13 bytes" --keys "{esc}" --expect "23 rows" --keys "{ctrl+z}"
                 --expect "15 bytes" --keys "{ctrl+z}" --expect "17 bytes" --keys "{ctrl+home}{f3}" --expect "sel 4-7"
                 --keys "{f3}" --expect "sel 14-17" --keys "{ctrl+o}" --expect "21 rows" --keys "/etc/motd\\r"
                 --expect "21 rows" --keys "n" --expect "notes: read /etc/motd" --keys "{ctrl+n}" --expect "1 lines, 0 bytes"
                 --keys "x{ctrl+q}" --expect "21 rows" --keys "{tab}\\r" --expect "$ ")
        # The pointer (QEMU's mouse, from 320,240 on the screen): a click at row 2, column 5 of /etc/wm.conf puts the caret
        # there; a drag of two rows and five columns selects (the accent behind the text); a click on the scroll bar
        # under its thumb shows the next page; the wheel (the key Down) moves the caret, which brings it back in sight.
        # A terminal opened beside it halves the window (302x214), its closing gives the room back.
        add_test(NAME notes.pointer COMMAND ${BOOT_TEST_DATA} --timeout 60 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "notes -v /etc/wm.conf\\r" --expect "notes: window 302x440, text at 40,36, 23 rows of 30"
                 --mouse "90,-134" --mouse "0,0,1" --mouse "0,0,0" --expect "notes: Ln 3, Col 6, sel 99-99"
                 --mouse "0,0,1" --mouse "20,16" --mouse "20,16" --mouse "0,0,0" --expect "notes: Ln 5, Col 11, sel 99-317"
                 --pixel "420,122=14" --mouse "161,262" --mouse "0,0,1" --mouse "0,0,0" --expect "sel 99-317, 119 lines, 5780 bytes, top 23"
                 --mouse "0,0,0,1" --expect "notes: Ln 6, Col 11, sel 364-364, 119 lines, 5780 bytes, top 5"
                 --keys "{alt+ret}" --expect "notes: window 302x214" --keys "{alt+q}"
                 --expect "notes: window 302x440, text at 40,36, 23 rows of 30" --keys "{ctrl+q}" --expect "$ ")
        # /bin/solitaire (on the applications disk; user/bin/solitaire.c) by the pointer, dealt from a fixed seed (-s 7: the deal is on
        # the serial line with every move, -v). The window's inside is at 328,30 and the table's columns 40 pixels apart from
        # 336 on the screen; the tableau starts at y 104, 6 rows a face-down card. The pointer starts at 320,240. The ten of
        # hearts (T6, its big heart at 556,164) is dragged onto the jack of spades (T4): an outline follows the pointer
        # (cyan at 456,170) and the card moves at the release, turning up the ten of spades (white there now). Two clicks on
        # the stock deal the 3 and the queen of diamonds, which is dragged onto the king of spades (T7); two more deal the
        # ace of spades, which a double click sends to the first foundation (its spade at 476,75). The Undo button takes it
        # back, a right click sends it again, and a double click on the queen of clubs, which fits no foundation, does
        # nothing. A terminal opened under it gives the table 166 rows, its closing the room back; Draw 1 becomes Draw 3, New
        # deals again.
        add_test(NAME solitaire.pointer COMMAND ${BOOT_TEST_DATA} --timeout 60 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "solitaire -v -s 7\\r" --expect "solitaire: window 302x440, pitch 40, cards at 8,8"
                 --pixel "556,164=9" --mouse "236,-90" --mouse "0,0,1" "--mouse=-80,10,1" --pixel "456,170=14"
                 --mouse "0,0,0" --expect "solitaire: T6>T4 TH, 1 moves" --pixel "556,164=15" --pixel "456,170=0"
                 "--mouse=-120,-110" --mouse "0,0,1" --mouse "0,0,0" --expect "solitaire: S>W 3D, 2 moves"
                 --mouse "0,0,1" --mouse "0,0,0" --expect "solitaire: S>W QD, 3 moves"
                 --mouse "40,0" --mouse "0,0,1" --mouse "200,140,1" --mouse "0,0,0" --expect "solitaire: W>T7 QD, 4 moves"
                 "--mouse=-240,-140" --mouse "0,0,1" --mouse "0,0,0" --expect "solitaire: S>W QC, 5 moves"
                 --mouse "0,0,1" --mouse "0,0,0" --expect "solitaire: S>W AS, 6 moves"
                 --mouse "40,0" --mouse "0,0,1" --mouse "0,0,0" --mouse "0,0,1" --mouse "0,0,0"
                 --expect "solitaire: W>F1 AS, 7 moves" --pixel "476,75=15"
                 --mouse "20,390" --mouse "0,0,1" --mouse "0,0,0" --expect "solitaire: undo, 8 moves" --pixel "476,75=0"
                 "--mouse=-20,-390" --mouse "0,0,2" --mouse "0,0,0" --expect "solitaire: W>F1 AS, 9 moves"
                 --mouse "0,0,1" --mouse "0,0,0" --mouse "0,0,1" --mouse "0,0,0" --expect "solitaire: no move"
                 --keys "{alt+ret}" --expect "solitaire: window 302x214, pitch 40" --keys "{alt+q}"
                 --expect "solitaire: window 302x440, pitch 40" --pixel "476,75=15"
                 --mouse "84,390" --mouse "0,0,1" --mouse "0,0,0" --expect "solitaire: draw 3"
                 "--mouse=-120,0" --mouse "0,0,1" --mouse "0,0,0" --expect "solitaire: new game, draw 3")
        # /bin/solitaire by the keys, the same deal: the first arrow shows the cursor (a cyan frame) on T1; Space on T6 picks
        # the ten of hearts up (a violet frame) and Space on T4 puts it down; D deals; Up, Up, Left reach the waste, whose
        # queen goes onto T7; U takes that back; F on T7 finds no foundation for its king, on the waste it sends the ace of
        # spades home; 3 draws three. Then -t, a game four kings from its end: F on each of the four piles wins it, and the
        # cards leap from the foundations, leaving their trail (a card's slate at 345,250) until a key draws the table again.
        add_test(NAME solitaire.keys COMMAND ${BOOT_TEST_DATA} --timeout 60 --memory 2
                 --expect "$ " --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "solitaire -v -s 7\\r" --expect "solitaire: window 302x440, pitch 40, cards at 8,8"
                 --pixel "336,120=0" --keys "{right}" --pixel "336,120=14" --keys "{right}{right}{right}{right}{right} "
                 --keys "{left}" --pixel "536,150=12" --pixel "496,150=14" --keys "{left} "
                 --expect "solitaire: T6>T4 TH, 1 moves" --pixel "536,150=0"
                 --keys "d" --expect "solitaire: S>W 3D, 2 moves" --keys "d" --expect "solitaire: S>W QD, 3 moves"
                 --keys "{up}{up}{left} " --keys "{down}{right}{right}{right}{right}{right} "
                 --expect "solitaire: W>T7 QD, 4 moves" --keys "u" --expect "solitaire: undo, 5 moves"
                 --keys "dd" --expect "solitaire: S>W AS, 7 moves" --keys "f" --expect "solitaire: no move"
                 --keys "{up}{left}{left}{left}{left}f" --expect "solitaire: W>F1 AS, 8 moves"
                 --keys "3d" --expect "solitaire: S>W AC, 9 moves" --keys "q" --expect "$ "
                 --send "solitaire -v -t -s 1\\r" --expect "solitaire: window 302x440"
                 --keys "{right}f{right}f{right}f{right}f" --expect "solitaire: won in 4 moves" --pixel "345,250=8"
                 --keys " " --pixel "345,250=0" --keys "q" --expect "$ ")
        # The launcher starts Solitaire in a floating window (its manifest: disk-apps/share/apps/solitaire.app), titled in
        # the bar; Esc ends it.
        add_test(NAME solitaire.launcher COMMAND ${BOOT_TEST} --timeout 30
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+r}" --tty 3 --screen "Run: _"
                 --keys "solitaire" --screen-attr "Solitaire=E0" --keys "\\r" --pixel-text "2=Solitaire" --pixel "631,200=8"
                 --keys "{esc}" --pixel-text "2=tty2 - sh" --pixel "631,200=14")
        # /bin/paint (on the applications disk; user/bin/paint.c, user/paint/) with the keys, in a picture larger than its
        # view (64 x 64 at zoom 8 shows 24 x 41 pixels of it in the tile) and with its moves on the serial line (-v).
        # Bad arguments say so and give status 2, a file that is no picture 1. The first arrow shows the keyboard's pixel
        # (a ring in the accent at the window's 92,42: 420,72 on the screen); Space starts a stroke with the pencil, the
        # cursor's moves draw (fg 15: a pixel at 424,76), the next Space ends it (3 pixels); the line tool draws from the
        # cursor, and only the 3 pixels not already drawn count; u takes each stroke back, newest first; three Shift+Right
        # (8 pixels each) move the cursor, at 5, past the view (24 wide), which scrolls to 6; - is zoom 4, which shows 48 x 64. A
        # picture changed asks twice to leave (the status line says so, at 446), and a window of another size (a tile
        # beside it) gives the view another shape.
        add_test(NAME paint.keys COMMAND ${BOOT_TEST_DATA} --timeout 60 --memory 2
                 --expect "$ " --send "paint -z 3\\r" --expect "usage: paint" --send "echo $?\\r" --expect "\\r\\n2\\r\\n"
                 --send "paint /etc/motd\\r" --expect "not a PIC1 picture" --send "echo $?\\r" --expect "\\r\\n1\\r\\n"
                 --send "wm /etc/wm-tests/mouse.conf\\r" --pixel "8,200=14" --tty 2 --screen "$"
                 --send "paint -v -n 64x64 -z 8\\r"
                 --expect "paint: window 302x440, picture 64x64 at 92,42, zoom 8, view 24x41 at 0,0, tools 8,36, palette 8,380"
                 --keys "{right}" --pixel "420,72=14" --keys " " --pixel "424,76=15" --keys "{right}{right}" --keys " "
                 --expect "paint: pencil 3 pixels" --keys "l " --keys "{right}{right}{right}{down}{down}{down} "
                 --expect "paint: line 3 pixels" --keys "u" --expect "paint: undo 3 pixels" --keys "u"
                 --expect "paint: undo 3 pixels" --keys "{bracket_right}" --expect "paint: fg 0 bg 0" --keys "x"
                 --expect "paint: fg 0 bg 0" --keys "{shift+right}{shift+right}{shift+right}"
                 --expect "view 24x41 at 6,0" --keys "-" --expect "zoom 4, view 48x64 at 6,0" --keys "{alt+ret}"
                 --expect "window 302x214, picture 64x64 at 92,41, zoom 4, view 48x26" --keys "{alt+q}"
                 --expect "window 302x440" --keys "q" --pixel-text "446=unsaved changes" --keys "q" --expect "$ ")
        # /bin/paint by the pointer in a picture of 32 x 32 with a mask, on a hard disk the guest may write: every tool
        # (pencil with both buttons, line, rectangle and filled, ellipse and filled, eraser, picker, fill, an undo) draws
        # its strokes, each told with the number of pixels it changed; the palette's two colours; the picture saved by
        # s and by the Save dialog; the host (tests/paint_test.py) compares both files with the picture it worked out
        # itself, byte for byte (646 each); then the files and a system icon are opened again, the New dialog makes a
        # 16 x 24 picture, and a file that is not there is refused.
        add_test(NAME paint.draw COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/paint_test.py --qemu ${QEMU}
                 --hd ${LOGIN_DISK} --apps ${PERDIA_APPS_IMAGE} --kernel-map ${KERNEL_MAP})
        set_tests_properties(paint.draw PROPERTIES FIXTURES_REQUIRED login_disk)
        # The launcher starts Paint in a floating window (its manifest: disk-apps/share/apps/paint.app), titled in the
        # bar; Esc ends it.
        add_test(NAME paint.launcher COMMAND ${BOOT_TEST} --timeout 30
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --keys "{alt+r}" --tty 3 --screen "Run: _"
                 --keys "paint" --screen-attr "Paint=E0" --keys "\\r" --pixel-text "2=Paint" --pixel "631,200=8"
                 --keys "{esc}" --pixel-text "2=tty2 - sh" --pixel "631,200=14")
        # The C headers of libgfx and libui (user/include/gfx.h, ui.h; docs/C.md), by /bin/cuitest (tests/c/cuitest.c) on
        # the test copy of the applications disk: every entry point called from C. Its space starts at 336,94 on the
        # screen: a lime fill, a yellow line, a cyan disc, and a pink fill of 64 pixels clipped to 16 (pink inside the
        # clip, nothing beside it). ui_pointer presses its button; the timer ticks once; an invalidated part comes back
        # as a paint of that part; the arrows reach it while no widget has the focus; Enter shows a message, which a
        # second Enter dismisses; s shows a second table; q closes the window.
        add_test(NAME c.ui_headers COMMAND ${BOOT_TEST_NO_B} --floppy-b ${PERDIA_APPS_TESTS_IMAGE} --timeout 60
                 --memory 2 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "cuitest\\r"
                 --expect "cuitest: width 32, number 4000000000" --expect "cuitest: window 302x440"
                 --expect "cuitest: flush 0" --expect "cuitest: space at 8,64" --expect "cuitest: pointer 1 1"
                 --expect "cuitest: timer 0" --expect "cuitest: tick" --expect "cuitest: paint 8,200 32x16"
                 --pixel "346,100=10" --pixel "340,124=11" --pixel "456,114=14" --pixel "340,168=13" --pixel "360,168=0"
                 --pixel-text "38=C headers" --keys "{up}" --expect "cuitest: key 0 72 0" --keys "\\r"
                 --expect "cuitest: key 13 28 0" --keys "\\r" --expect "cuitest: message 0" --keys "s"
                 --pixel-text "38=second table" --keys "q" --expect "cuitest: close 0, ticks 1" --expect "$ ")
        # /bin/settings (docs/PROGRAMS.md): the machine's lines (the version, the CPU QEMU is, the memory used of 2 MB,
        # 1663 KB, with its meter: filled near its start, empty near its end; how much is used depends on the programs'
        # sizes, so it is not checked), and the uptime counting (its tens of seconds change).
        add_test(NAME settings.about COMMAND ${BOOT_TEST} --timeout 60 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "settings &\\r" --pixel-text "2=Settings"
                 --pixel-text "38=About this machine" --pixel-text "58=System    perdiaOS ${PROJECT_VERSION}"
                 --pixel-text "78=CPU       Intel 80386+ (as a 286)" --pixel-text "98=Memory    "
                 --pixel-text "98=of 1663 KB used" --pixel "356,125=14" --pixel "586,125=8" --pixel-text "138=Uptime    0:00:0"
                 --pixel-text "162=Live figures" --pixel-text "198=Window manager" --pixel-text "322=Cyan"
                 --pixel-text "138=Uptime    0:00:1" --keys "q" --pixel "631,200=14")
        # Settings applied: the gaps switched off, Pink chosen, Apply: /tmp/wm.conf holds the choices and the window
        # server has read it (no gaps: the window's inside starts 8 pixels higher, and so does every line); the gaps
        # switched on again and applied, the lines are back.
        add_test(NAME settings.apply COMMAND ${BOOT_TEST} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "settings &\\r" --pixel-text "2=Settings"
                 --pixel-text "38=About this machine" --keys "{tab} {tab}{tab}{tab}{down}{down}{tab}\\r"
                 --pixel-text "370=Applied: /tmp/wm.conf" --pixel-text "30=About this machine"
                 --send "cat /tmp/wm.conf\\r" --expect "    gaps_in = 0\\r\\n    gaps_out = 0\\r\\n    border_size = 2\\r\\n"
                 --expect "    col.active_border = rgb(e879f9)\\r\\n    col.inactive_border = rgba(343e5cff)    # the others"
                 --expect "    rounding = 3\\r\\n" --expect "    enabled = true\\r\\n"
                 --expect "bind = \$mod, R, exec, [float; size 336 324; notitle] launch\\r\\n"
                 --expect "bind = \$mod SHIFT, 9, movetoworkspace, 9\\r\\n$ "
                 --keys "{shift+tab}{shift+tab}{shift+tab}{shift+tab} {tab}{tab}{tab}{tab}\\r"
                 --pixel-text "38=About this machine" --pixel-text "378=Applied: /tmp/wm.conf"
                 --send "cat /tmp/wm.conf\\r" --expect "    gaps_in = 4\\r\\n    gaps_out = 8\\r\\n")
        # Settings opens with what the configuration file in use says: after the gaps are switched off and applied
        # (/tmp/wm.conf is then the file in use), a second Settings shows the gaps switch off (the track dark, 8) and the
        # corners' on (cyan, 14; the layout has moved up 8 pixels with the gaps gone); and the wm.conf copy keeps the binds, so Alt+Enter still opens a shell's window.
        add_test(NAME settings.read COMMAND ${BOOT_TEST} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "settings &\\r" --pixel-text "2=Settings"
                 --pixel-text "38=About this machine" --pixel "584,230=14" --pixel "584,258=14"
                 --keys "{tab} {tab}{tab}{tab}{down}{down}{tab}\\r" --pixel-text "370=Applied: /tmp/wm.conf" --keys "q"
                 --send "settings &\\r" --pixel-text "2=Settings" --pixel-text "30=About this machine"
                 --pixel "612,222=8" --pixel "588,250=14" --keys "q" --keys "{alt+ret}" --pixel-text "2=tty3 - sh")
        # /bin/files (docs/PROGRAMS.md): the root directory, directories first; Enter goes into /Documents, where a long
        # name is cut to its room; Enter on the text file shows it in the viewer, whose rows are wrapped at the width
        # (its 128 lines of 64 characters are 256 rows) and which reads the file a window of 8 KB at a time: a page down,
        # then End twice (at the last row, the next window: byte 8192, whose first row is line 1 of cluster 9), End twice
        # again (the file ends there: the same window), Home and Up (the window before); Esc is the browser again,
        # Backspace the directory above; Esc ends it.
        add_test(NAME files.browse COMMAND ${BOOT_TEST} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "files &\\r" --pixel-text "2=Files"
                 --pixel-text "446=12 items" --pixel-text "78=apps/" --pixel-text "94=bin/" --pixel-text "110=boot/"
                 --pixel-text "126=dev/" --pixel-text "238=kernel.bin"
                 --pixel-text "254=readme.txt" --pixel-text "254=2026-12-07" --pixel "604,86=14" --pixel "604,102=0"
                 --keys "{down}{down}{down}{down}\\r" --pixel-text "42=/Documents" --pixel-text "78=../"
                 --pixel-text "94=Counting-Clus   16384 2026-12-07" --pixel-text "446=2 items"
                 --keys "{down}\\r" --pixel-text "38=Counting-Clusters.txt" --pixel-text "70=cluster 01, line 01"
                 --pixel-text "446=256 lines at byte 0 (more)" --keys "{pgdn}" --pixel-text "70=owing the file"
                 --keys "{end}{end}" --pixel-text "446=256 lines at byte 8192" --pixel-text "70=cluster 09, line 01"
                 --pixel-text "38=Counting-Clusters.txt" --keys "{end}{end}" --pixel-text "446=256 lines at byte 8192"
                 --keys "{home}{up}" --pixel-text "446=256 lines at byte 0 (more)"
                 --keys "{esc}" --pixel-text "42=/Documents"
                 --pixel-text "446=2 items" --keys "\\b" --pixel-text "446=12 items" --pixel-text "78=apps/"
                 --keys "{esc}" --pixel "631,200=14" --pixel-text "2=tty2 - sh")
        # More than 96 entries and a long name: /usr/share/files-tests has 130 files and one named with 57 characters (132
        # items with ".."); a name typed finds the last of them (item-99: past the old limit of 96); the long name, the
        # first after "..", opens (its first 31 characters were all there was room for): the viewer shows its text.
        add_test(NAME files.many COMMAND ${BOOT_TEST_DATA} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "files /usr/share/files-tests &\\r"
                 --pixel-text "2=Files" --pixel-text "446=132 items" --keys "item-99" --pixel-text "446=Find: item-99"
                 --keys "\\r" --pixel-text "70=item 99" --keys "q" --pixel-text "446=132 items"
                 --keys "{home}{down}\\r" --pixel-text "38=a-file-whose-name-is-much-longer" --pixel-text "70=a long name")
        # A program started with arguments: F2 shows the Arguments field (the keys go to it), "one two" and Enter give the
        # keys back to the list; hello, found by typing, is started with them (/bin/hello prints its argv); F2 again hides
        # the field, and the next start has none: its argv has the name alone.
        add_test(NAME files.args COMMAND ${BOOT_TEST} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "files /bin &\\r" --expect "[1] 4"
                 --pixel-text "2=Files" --pixel-text "42=/bin" --keys "{f2}one two\\r" --keys "hello" --keys "\\r"
                 --expect "argv[0] = hello\\r\\nargv[1] = one\\r\\nargv[2] = two\\r\\n"
                 --keys "{f2}" --keys "hello" --keys "\\r" --expect "Hello from /bin/hello\\r\\nargv[0] = hello\\r\\n")
        # Files copies, renames and deletes (user/files/ops.inc): in /etc, F5 copies motd into /tmp; in /tmp, F2 shows the
        # name field, "moved" and Enter, F6 renames the file selected (motd) to it, Delete removes it, and the status
        # line says each.
        add_test(NAME files.ops COMMAND ${BOOT_TEST} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "files /etc &\\r" --pixel-text "2=Files"
                 --keys "motd" --pixel-text "446=Find: motd" --keys "{f5}" --pixel-text "446=motd: copied to /tmp"
                 --keys "{shift+tab}{ctrl+u}/tmp\\r" --pixel-text "42=/tmp" --pixel-text "78=motd"
                 --keys "{f2}moved\\r" --keys "motd" --keys "{f6}" --pixel-text "446=motd: renamed" --pixel-text "78=moved"
                 --keys "moved" --keys "{delete}" --pixel-text "446=moved: deleted")
        # What Files makes of each kind: letters typed find a name ("re": readme.txt, a text, shown; "k": kernel.bin, no
        # text); a device is not opened; a shared library is named as one. The path's field (Shift+Tab from the list):
        # a path that is no directory is said so; /etc typed and Enter go there, and the list has the keys again.
        add_test(NAME files.kinds COMMAND ${BOOT_TEST_DATA} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "files &\\r" --pixel-text "2=Files"
                 --pixel-text "446=11 items" --keys "re" --pixel-text "446=Find: re" --pixel "604,246=14"
                 --keys "\\r" --pixel-text "38=readme.txt" --pixel-text "70=perdiaOS" --keys "q"
                 --pixel-text "446=11 items" --keys "k" --pixel "604,230=14" --keys "\\r"
                 --pixel-text "446=kernel.bin: not a text file" --keys "dev\\r" --pixel-text "42=/dev"
                 --keys "tty1\\r" --pixel-text "446=tty1: a device" --keys "\\blib\\r" --pixel-text "42=/lib"
                 --keys "libui\\r" --pixel-text "446=libui.so: a shared library"
                 --keys "{shift+tab}{ctrl+u}/nope\\r" --pixel-text "446=/nope: cannot be opened" --pixel "400,38=14"
                 --keys "{ctrl+u}/etc\\r" --pixel-text "42=/etc" --pixel-text "94=net-tests/" --pixel-text "110=themes/" --pixel "400,38=8"
                 --keys "{esc}" --pixel "631,200=14")
        # Files starts programs: "files /bin" shows /bin; hello, found by typing, writes on the console Files was started
        # from, and is collected when it has ended (ps lists no zombie between files and itself); settings opens its own
        # window under Files' (the bar names it), and Files says so in its smaller window.
        add_test(NAME files.run COMMAND ${BOOT_TEST} --timeout 40 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "files /bin &\\r" --expect "[1] 4"
                 --pixel-text "2=Files" --pixel-text "42=/bin" --pixel-text "78=../" --keys "hello"
                 --pixel-text "446=Find: hello" --keys "\\r" --expect "Hello from /bin/hello"
                 --pixel-text "446=hello: started" --send "sleep 2\\r" --expect "$ " --send "ps\\r"
                 --expect "    4     1 S    tty1 files\\r\\n    6     1 R    tty1 ps\\r\\n$ "
                 --keys "settings\\r" --pixel-text "2=Settings" --pixel-text "42=/bin" --pixel-text "220=settings: started")
        # /bin/wmconf reads window rules and exec rules as the window manager does (lib/conf_wm.inc), and says what is
        # wrong with a bad one (disk-tests/etc/wm-tests/badrules.conf).
        add_test(NAME wmconf.rules COMMAND ${BOOT_TEST_DATA}
                 --expect "$ " --send "wmconf /etc/wm-tests/badrules.conf\\r"
                 --expect "windowrule = workspace 3, class:clock\\r\\n"
                 --expect "badrules.conf:3: not a window rule (RULE, class:NAME or title:TEXT): workspace 0, class:clock"
                 --expect "badrules.conf:4: not a window rule" --expect "badrules.conf:5: not a window rule"
                 --expect "bind ALT+C -> exec [workspace 4 silent] clock\\r\\n"
                 --expect "badrules.conf:7: not a rule (workspace N [silent], float, size W H, center, notitle): [workspace] clock"
                 --expect "bind ALT+E -> exec [workspace 2] terminal\\r\\n"
                 --expect "badrules.conf:9: unknown animation: wobble"
                 --expect "animations:animation = windows, 1, 1.5\\r\\n"
                 --expect "/etc/wm-tests/badrules.conf: 2 settings, 2 binds, 5 errors\\r\\n$ "
                 --send "echo $?\\r" --expect "\\r\\n1\\r\\n$ ")
        # /bin/life (docs/PROGRAMS.md), started from the console's shell: its window beside tty1's (inside 302 x 440 from
        # 328,30: 50 x 70 cells of 6 pixels, the first at 329,48). The patterns: a block of the glider gun (column 2, row
        # 6) is drawn in light green. Space pauses ("paused" by the counter), c puts the patterns back at generation 0,
        # n runs one generation: the R-pentomino (column 12, row 64) gains the cell at its top left and loses its centre;
        # space goes on and the counter climbs; q ends it and tty1's window fills the screen again.
        add_test(NAME life.keys COMMAND ${BOOT_TEST} --timeout 30
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "life &\\r" --expect "[1] 4"
                 --pixel-text "2=Life" --pixel "337,80=10" --keys " " --pixel-text "30=paused"
                 --keys "c" --pixel-text "30=Gen 0     paused" --pixel "397,428=0" --pixel "403,434=10"
                 --keys "n" --pixel-text "30=Gen 1     paused" --pixel "397,428=10" --pixel "403,434=0"
                 --keys " " --pixel-text "30=Gen 2" --keys "q" --pixel "631,200=14" --pixel-text "2=tty2 - sh")
        # A new window splits life's tile: life is exposed at its new size and draws again (the counter, the gun's block
        # kept); Alt+Q (focus back on life with Alt+Up) sends the close event and it ends.
        add_test(NAME life.resize COMMAND ${BOOT_TEST} --timeout 20 --memory 2
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "life &\\r" --expect "[1] 4"
                 --pixel-text "2=Life" --pixel "337,80=10" --keys "{alt+ret}" --pixel-text "2=tty3 - sh"
                 --pixel-text "30=Gen" --pixel "337,80=10" --keys "{alt+up}" --pixel-text "2=Life"
                 --keys "{alt+q}" --pixel-text "2=tty3 - sh" --pixel "479,100=0")
        # "life 8" ends by itself after eight generations (two seconds of the timer) and its window closes; SIGTERM
        # (kill's default) ends another and closes its window too; a bad argument gives the usage.
        add_test(NAME life.end COMMAND ${BOOT_TEST} --timeout 20 --memory 2
                 --expect "$ " --send "life x\\r" --expect "usage: life [generations]\\r\\n$ "
                 --send "wm\\r" --pixel "8,200=14" --send "life 8 &\\r" --expect "[1] 5" --pixel-text "2=Life"
                 --pixel "631,200=14" --pixel-text "2=tty2 - sh" --send "\\r" --expect "[1]+ Done"
                 --send "life &\\r" --expect "[1] 6" --pixel-text "2=Life" --send "kill 6\\r"
                 --pixel "631,200=14" --pixel-text "2=tty2 - sh" --send "\\r" --expect "[1]+ Terminated")
    endif()
    # The fine clock (kernel/drivers/pit.inc, "THE FINE CLOCK"; clock_gettime in kernel/syscall/sys_clock.inc):
    # /bin/clocktest checks that another clock is refused, that the clock never goes back and moves within a jiffy,
    # and that its rate is the jiffies' (docs/SPEED.md). /bin/time runs a command and prints the time it took; a
    # command it cannot run is said so, with the status 127.
    add_test(NAME clock.fine COMMAND ${BOOT_TEST} --timeout 20
             --expect "$ " --send "clocktest\\r" --expect "clocktest: ok\\r\\n$ ")
    add_test(NAME clock.time COMMAND ${BOOT_TEST}
             --expect "$ " --send "time hello\\r" --expect "Hello" --expect "real " --expect " ms\\r\\n$ "
             --send "time nosuch\\r" --expect "time: nosuch: No such file or directory\\r\\nreal "
             --send "echo $?\\r" --expect "127\\r\\n$ ")
    # The serial link (docs/LINK.md, tests/link_test.py): COM1 on a Unix socket, driven by tools/perdia_link.py as a
    # script on the host would: commands and their status; files to /tmp and back by YMODEM (/bin/rx, /bin/tx over
    # /dev/ttyS0), byte for byte; a damaged block sent again; a cancelled transfer and Ctrl+C on rx leave the console
    # working; the programs' errors reach the host.
    foreach(scenario run files retry batch split cancel interrupt errors exec)
        add_test(NAME link.${scenario} COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/link_test.py
                 --qemu ${QEMU} --image ${PERDIA_IMAGE} --floppy-b ${PERDIA_APPS_IMAGE} ${scenario})
    endforeach()
    # tools/ps2_check.py, the end-of-batch tool for the PS/2 in 86Box, run against QEMU over the same link: every
    # check that needs no hands (uname, fetch, fptest, fcalc, mixer, play -n, mousetest, netd and ping, put and get,
    # and the window server's timed workloads) is ok, and the two that QEMU cannot make (segment limits, writes to
    # a code segment) are skipped.
    add_test(NAME link.ps2_check COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/ps2_check_test.py
             --qemu ${QEMU} --image ${PERDIA_TESTS_IMAGE} --floppy-b ${PERDIA_APPS_IMAGE})
    set_tests_properties(link.ps2_check PROPERTIES TIMEOUT 600)
    # tools/ps2_check.py --speed (tools/ps2_speed.py; docs/SPEED.md) on the measuring floppy: every workload measured
    # (programs' starts by /bin/time, the measuring window server's counters by /bin/wmstat, the CPU's shares of idle
    # programs) and the table and its CSV in their form; QEMU's numbers are not checked (they are not the PS/2's).
    add_test(NAME link.speed COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/speed_test.py
             --qemu ${QEMU} --image ${PERDIA_PROF_IMAGE} --floppy-b ${PERDIA_APPS_IMAGE})
    set_tests_properties(link.speed PROPERTIES TIMEOUT 900)
    # The floating-point unit (kernel/proc/fpu.inc, user/libm/, docs/PROCESSES.md). QEMU's 486 always has one, and
    # reports its errors through IRQ 13 as an AT's 287 does. /bin/fptest prints numbers the mathematics library
    # worked out and wrote (the digits are checked here), then checks that two processes computing at once each keep
    # their own eight registers and control word, that fork copies the state, that execve starts with a fresh FPU and
    # that an unmasked division by zero is SIGFPE (8), also when the error is still unreported at a switch and is
    # found in the state saved for another process. From the shell, the same division ends the program with
    # the kernel's line and the shell's "Floating point exception" (status 128 + 8).
    set(FPTEST_NUMBERS
        --expect "fptest: pi sqrt2 e ln10: 3.1415926536 1.4142135624 2.7182818285 2.3025850930 \\r\\n"
        --expect "fptest: sin1 cos1 sin10 cos10 sin-2: 0.8414709848 0.5403023059 -0.5440211109 -0.8390715291 -0.9092974268 \\r\\n"
        --expect "fptest: 2^10 (-2)^3 2^0.5 10^-2 exp(ln 5): 1024 -8 1.4142135624 0.01 5 \\r\\n"
        --expect "fptest: text: 0.3333 0.6667 0.00 123456789.125 6.02e23 1.5e-6 1e301 inf -inf nan \\r\\n")
    set(FPTEST_STEPS
        --expect "fptest: two processes: ok\\r\\n" --expect "fptest: fork: ok\\r\\n" --expect "fptest: execve: ok\\r\\n"
        --expect "killed: coprocessor error (#MF) at 0007:" --expect "fptest: divide by zero: signal 8\\r\\n"
        --expect "fptest: an error left in the FPU at a switch: signal 8\\r\\n" --expect "fptest: ok\\r\\n$ ")
    add_test(NAME fpu.fptest COMMAND ${BOOT_TEST} --timeout 30
             --expect "fpu: present\\r\\n" --expect "$ " --send "fptest\\r" --expect "fptest: FPU present\\r\\n"
             ${FPTEST_NUMBERS} ${FPTEST_STEPS} --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ "
             --send "fptest divide\\r" --expect "killed: coprocessor error (#MF) at 0007:"
             --expect "Floating point exception\\r\\n$ " --send "echo $?\\r" --expect "\\r\\n136\\r\\n$ "
             --send "fetch\\r" --expect "Intel 80386 or later, run as a 286, FPU" --expect "$ ")
    # The same at about a 286's speed: fewer steps between two switches, and the FPU's interrupt arriving while
    # other code runs.
    add_test(NAME fpu.fptest_slow COMMAND ${BOOT_TEST} --slow --timeout 180
             --expect "$ " --send "fptest\\r" ${FPTEST_NUMBERS} ${FPTEST_STEPS})
    # Three programs use the FPU at once: two fptest in the background count in their registers while fcalc
    # computes in the foreground; each must end right.
    add_test(NAME fpu.shared COMMAND ${BOOT_TEST} --timeout 40 --memory 2
             --expect "$ " --send "fptest &\\r" --expect "[1] 2" --send "fptest &\\r" --expect "[2] "
             --send "fcalc sqrt(2)^2 + sin(1)^2 + cos(1)^2\\r" --expect "\\r\\n3\\r\\n"
             --send "fcalc exp(1)\\r" --expect "\\r\\n2.71828182846\\r\\n"
             --expect "fptest: ok" --expect "fptest: ok" --send "\\r" --expect "Done")
    # /bin/fcalc (docs/PROGRAMS.md): lines of arithmetic from the terminal, each answered: precedence, powers from
    # the right, a sign, parentheses (twenty deep), the functions and constants, numbers with a point and an
    # exponent; the FPU's own answers for 1/0 and sqrt(-1); what is not arithmetic gets a message and the next line
    # is read; "quit" ends it. With arguments it answers them and gives status 1 for a mistake.
    add_test(NAME fpu.fcalc COMMAND ${BOOT_TEST} --timeout 20
             --expect "$ " --send "fcalc\\r" --send "(1 + 2) * 3\\r" --expect "\\r\\n9\\r\\n"
             --send "sqrt(2) ^ 2 - 2 * sin(pi / 6)\\r" --expect "\\r\\n1\\r\\n"
             --send "1/3\\r" --expect "\\r\\n0.333333333333\\r\\n" --send "2^3^2\\r" --expect "\\r\\n512\\r\\n"
             "--send=-2^2\\r" --expect "\\r\\n-4\\r\\n" --send "2*-3\\r" --expect "\\r\\n-6\\r\\n"
             --send "0.1+0.2\\r" --expect "\\r\\n0.3\\r\\n" --send "123456789*1000\\r" --expect "\\r\\n123456789000\\r\\n"
             --send "1e20*10\\r" --expect "\\r\\n1e21\\r\\n" --send "1/80000000\\r" --expect "\\r\\n1.25e-8\\r\\n"
             --send ".5+1.5e3\\r" --expect "\\r\\n1500.5\\r\\n"
             --send "((((((((((((((((((((1+1))))))))))))))))))))\\r" --expect "\\r\\n2\\r\\n"
             --send "1+(2*(3+(4*(5+(6*(7+(8*(9+10))))))))\\r" --expect "\\r\\n7679\\r\\n"
             --send "e\\r" --expect "\\r\\n2.71828182846\\r\\n" --send "tan(pi/4) + abs(-2)\\r" --expect "\\r\\n3\\r\\n"
             --send "exp(ln(10)) + cos(0)\\r" --expect "\\r\\n11\\r\\n" --send "ln(e^2)\\r" --expect "\\r\\n2\\r\\n"
             --send "(-8)^3 + 2^-1\\r" --expect "\\r\\n-511.5\\r\\n"
             --send "1/0\\r" --expect "\\r\\ninf\\r\\n" --send "sqrt(-1)\\r" --expect "\\r\\nnan\\r\\n"
             --send "2 +\\r" --expect "fcalc: syntax error\\r\\n" --send "foo(1)\\r" --expect "fcalc: unknown name: foo\\r\\n"
             --send "3 4\\r" --expect "fcalc: syntax error\\r\\n" --send "2+2\\r" --expect "\\r\\n4\\r\\n"
             --send "quit\\r" --expect "$ " --send "fcalc 2 ^ 0.5\\r" --expect "\\r\\n1.41421356237\\r\\n$ "
             --send "fcalc 2 +\\r" --expect "fcalc: syntax error\\r\\n$ " --send "echo $?\\r" --expect "\\r\\n1\\r\\n$ ")
    # fcalc's names and forms (docs/PROGRAMS.md): ans (0 at the start, then each line's value, a variable's setting
    # too); variables set with "=", which print nothing, in either case; fcalc's own names cannot be set; a name not
    # set is reported; hexadecimal read ("0x1F", all 64 bits) and written ("hex"); the inverse trigonometric
    # functions (FPATAN, user/libm) and 0^0 = 1; "-f FILE" reads a file in reads of 128 characters: a line ended
    # by CR LF, an empty one, one too long (161 characters, thrown away with a message), and a last line without a
    # newline.
    add_test(NAME fpu.fcalc_names COMMAND ${BOOT_TEST} --timeout 30
             --expect "$ " --send "fcalc\\r" --send "ans\\r" --expect "\\r\\n0\\r\\n"
             --send "x = 3\\r" --expect "x = 3\\r\\n" --no-expect "3" --send "ans\\r" --expect "\\r\\n3\\r\\n"
             --send "x_2 = X * 2\\r" --send "x_2 + ans + x\\r" --expect "\\r\\n15\\r\\n"
             --send "y\\r" --expect "fcalc: unknown name: y\\r\\n" --send "pi = 3\\r" --expect "fcalc: cannot be set: pi\\r\\n"
             --send "hex 255\\r" --expect "\\r\\n0xFF\\r\\n" --send "hex(-16.2)\\r" --expect "\\r\\n-0x10\\r\\n"
             --send "hex 0\\r" --expect "\\r\\n0x0\\r\\n"
             --send "hex 0x7fffffffffffffff\\r" --expect "\\r\\n0x7FFFFFFFFFFFFFFF\\r\\n"
             --send "hex 2^63\\r" --expect "fcalc: out of range for hexadecimal\\r\\n"
             --send "hex sqrt(-1)\\r" --expect "fcalc: out of range for hexadecimal\\r\\n"
             --send "0x1F + 1\\r" --expect "\\r\\n32\\r\\n" --send "0x\\r" --expect "fcalc: syntax error\\r\\n"
             --send "hex\\r" --expect "fcalc: syntax error\\r\\n" --send "2 * hex\\r" --expect "fcalc: syntax error\\r\\n"
             --send "atan(1) * 4\\r" --expect "\\r\\n3.14159265359\\r\\n" --send "asin(0.5) * 6\\r" --expect "\\r\\n3.14159265359\\r\\n"
             --send "acos(-1)\\r" --expect "\\r\\n3.14159265359\\r\\n" --send "acos(0.5) * 3\\r" --expect "\\r\\n3.14159265359\\r\\n"
             --send "atan(-1e300)\\r" --expect "\\r\\n-1.57079632679\\r\\n" --send "asin(-1)\\r" --expect "\\r\\n-1.57079632679\\r\\n"
             --send "atan(-0.5) + atan(2)\\r" --expect "\\r\\n0.643501108793\\r\\n"
             --send "acos(1) + atan(0)\\r" --expect "\\r\\n0\\r\\n" --send "asin(2)\\r" --expect "\\r\\nnan\\r\\n"
             --send "0^0 + 0^2\\r" --expect "\\r\\n1\\r\\n" --send "0^-1\\r" --expect "\\r\\ninf\\r\\n"
             --send "quit\\r" --expect "$ "
             --send "fcalc -f /apps/share/fcalc/test.fc\\r"
             --expect "\\r\\n12.5663706144\\r\\nfcalc: line too long\\r\\n0x100\\r\\n512\\r\\n$ "
             --send "fcalc -f /nope\\r" --expect "fcalc: /nope: No such file or directory\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n1\\r\\n$ ")
    # A machine with no FPU (the kernel built with PERDIA_NO_FPU sets the EM bit, as it does when it finds none):
    # the boot line; fptest reports it and checks that an FPU instruction ends a child with SIGILL (4), with the
    # kernel's line; from the shell the same is "Illegal instruction" (128 + 4); fcalc says why it cannot run; cmos
    # and fetch report no coprocessor; programs that do not compute are untouched.
    set(NOFPU_TEST Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/boot_test.py --qemu ${QEMU} --image ${PERDIA_NOFPU_IMAGE}
        --floppy-b ${PERDIA_APPS_IMAGE})
    add_test(NAME fpu.none COMMAND ${NOFPU_TEST} --timeout 30
             --expect "fpu: none\\r\\n" --expect "$ " --send "fptest\\r" --expect "fptest: no FPU\\r\\n"
             --expect "[pid 3] killed: no coprocessor (#NM) at 0007:"
             --expect "fptest: an FPU instruction with no FPU: signal 4\\r\\n" --expect "fptest: ok\\r\\n$ "
             --send "fptest touch\\r" --expect "[pid 4] killed: no coprocessor (#NM) at 0007:"
             --expect "Illegal instruction\\r\\n$ " --send "echo $?\\r" --expect "\\r\\n132\\r\\n$ "
             --send "fcalc 1+1\\r" --expect "fcalc: this machine has no floating-point unit (FPU)\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n1\\r\\n$ "
             --send "cmos fix\\r" --expect "$ " --send "cmos\\r" --expect "14h  equipment          01h  1 floppy drive, EGA/VGA\\r\\n"
             --expect "$ " --send "fetch\\r" --expect "Intel 80386 or later, run as a 286\\x1b" --expect "$ "
             --send "forktest\\r" --expect "forktest: ok\\r\\n$ ")
    if(NOT PERDIA_TEXT_CONSOLE)
        # /bin/mandel with an FPU (docs/PROGRAMS.md): fixed point draws the first view ("fixed" in the status text);
        # f draws the same view on the FPU ("FPU"), with the same black in the cardioid and indigo far outside; Right
        # moves the view (the cardioid's pixel turns bright cyan, the band fixed point gives it too: fpu.mandel_none,
        # mandel.draw); r resets it and f gives it back to fixed point. Two Rights put
        # c = 0.99 at the window's centre (479,250), outside the set, so the zooms that follow draw fast. Six zooms
        # (z) reach what 13 bits can show (x64 in this window); the seventh picture is the FPU's by itself ("Zoom
        # x128"), cyan at the centre, and so on to "x2^17" (the keys six at most at a time: a window's queue holds
        # seven events while the program computes). Zooming out (x) gives x64 back to fixed point. Each status
        # text waited for costs the test about half a second of looking, so only the pictures that prove something
        # are waited for; tools/mandel_bench.py times the drawing itself.
        add_test(NAME fpu.mandel COMMAND ${BOOT_TEST} --timeout 60
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "mandel &\\r" --expect "[1] 4"
                 --pixel-text "454=Zoom x1  Iter 64  fixed" --pixel "526,250=0" --pixel "338,40=4"
                 --keys "f" --pixel-text "454=Zoom x1  Iter 64  FPU" --pixel "526,250=0" --pixel "338,40=4"
                 --keys "{right}" --pixel "526,250=14" --keys "r" --pixel "526,250=0"
                 --keys "f" --pixel-text "454=Zoom x1  Iter 64  fixed"
                 --keys "{right}{right}" --pixel "526,250=12"
                 --keys "zzzzzz" --pixel-text "454=Zoom x64  Iter 64  fixed"
                 --keys "z" --pixel-text "454=Zoom x128  Iter 64  FPU" --pixel "479,250=6"
                 --keys "zzzzzz" --pixel-text "454=Zoom x8192  Iter 64  FPU"
                 --keys "zzzz" --pixel-text "454=Zoom x2^17  Iter 64  FPU" --pixel "479,250=6"
                 --keys "xxxxxx" --pixel-text "454=Zoom x2048  Iter 64  FPU"
                 --keys "xxxxx" --pixel-text "454=Zoom x64  Iter 64  fixed"
                 --keys "q" --pixel "338,40=0" --pixel-text "2=tty2 - sh")
        # Without an FPU it is as it was: fixed point, f does nothing, and the zoom stops at 13 bits (x64 here); the
        # moved view's pixel has the FPU's band (bright cyan: fpu.mandel), escapes being counted the same way.
        add_test(NAME fpu.mandel_none COMMAND ${NOFPU_TEST} --timeout 60
                 --expect "$ " --send "wm\\r" --pixel "8,200=14" --send "mandel &\\r" --expect "[1] 4"
                 --pixel-text "454=Zoom x1  Iter 64  fixed" --pixel "526,250=0" --pixel "338,40=4"
                 --keys "f{right}" --pixel "526,250=14" --pixel-text "454=Zoom x1  Iter 64  fixed"
                 --keys "rzzzzzzzz" --pixel-text "454=Zoom x64  Iter 64  fixed"
                 --keys "q" --pixel "338,40=0" --pixel-text "2=tty2 - sh"
                 --send "echo after\\r" --expect "after\\r\\n[1]+ Done\\r\\n$ ")
    endif()
    # The text-mode fallback (PERDIA_TEXT_CONSOLE) still works: the grid is VGA text memory, and what the boot
    # sector printed stays on the screen.
    add_test(NAME vt.text_console COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/boot_test.py --qemu ${QEMU}
             --image ${PERDIA_TEXT_IMAGE} --text-mode
             --expect "$ " --screen "perdiaOS boot" --screen-attr "perdiaOS kernel ${PROJECT_VERSION}=0F"
             --send "ls /\\r" --expect "$ " --screen-attr "etc=09")
    # The network (docs/NETWORK.md; tests/net_test.py): QEMU with an NE2000 card on its user-mode network, which has a
    # DHCP server (it lends 10.0.2.15), a gateway that answers ping (10.0.2.2) and the host's loopback at 10.0.2.2,
    # where the test starts its own HTTP, echo and name servers ({http}, {echo}, {dns}: their ports). Nothing here
    # needs a real network. /bin/netd is the stack (pid 3: the command that starts it is pid 2).
    set(NET_TEST Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/net_test.py --qemu ${QEMU} --image ${PERDIA_TESTS_IMAGE})
    set(NET_UP --expect "$ " --send "netd\\r" --expect "netd: up 10.0.2.15\\r\\n$ ")
    # No card: the driver finds none, /dev/eth0 cannot be opened and nothing else changes; /dev/net says "down".
    add_test(NAME net.no_card COMMAND ${NET_TEST} --no-card
             --expect "$ " --send "netd\\r" --expect "netd: /dev/eth0: No such device" --expect "$ " --send "echo $?\\r"
             --expect "\\r\\n1\\r\\n$ " --send "cat /dev/net\\r" --expect "\\r\\ndown\\r\\n$ "
             --send "ifconfig\\r" --expect "ifconfig: /dev/net: Network is down" --expect "$ "
             --send "ping -c 1 10.0.2.2\\r" --expect "ping: 10.0.2.2: Network is down" --expect "$ "
             --send "ls /dev\\r" --expect "eth0" --expect "net" --expect "$ ")
    # DHCP: the stack gets its address, mask, gateway and name server; ifconfig shows them, the card's address and
    # its counters; /dev/net's state line; a second stack is refused; the frames recorded are DHCP's.
    add_test(NAME net.dhcp COMMAND ${NET_TEST} --timeout 30 --pcap ${CMAKE_BINARY_DIR}/net_dhcp.pcap --pcap-has dhcp
             --expect "$ " --send "cat /etc/net.conf\\r" --expect "address = dhcp" ${NET_UP}
             --send "ifconfig\\r" --expect "eth0: flags=<UP,DHCP>"
             --expect "inet 10.0.2.15  netmask 255.255.255.0  gateway 10.0.2.2  dns 10.0.2.3"
             --expect "ether 52:54:00:12:34:56" --expect "RX packets 2  errors 0  dropped 0" --expect "TX packets 2  errors 0"
             --expect "$ " --send "cat /dev/net\\r" --expect "\\r\\nup 10.0.2.15\\r\\n$ "
             --send "netd\\r" --expect "netd: /dev/eth0: Device or resource busy" --expect "$ "
             --send "ps\\r" --expect "    3     1 S    tty1 netd" --expect "$ ")
    # ARP and ICMP: QEMU's gateway answers ping; an address nobody has gets no ARP answer ("No route to host", after
    # three requests).
    add_test(NAME net.ping COMMAND ${NET_TEST} --timeout 40 --pcap ${CMAKE_BINARY_DIR}/net_ping.pcap --pcap-has arp
             --pcap-has icmp ${NET_UP}
             --send "ping -c 2 10.0.2.2\\r" --expect "PING 10.0.2.2 (10.0.2.2): 56 data bytes"
             --expect "64 bytes from 10.0.2.2: icmp_seq=1 ttl=255 time=" --expect "64 bytes from 10.0.2.2: icmp_seq=2 ttl=255 time="
             "--expect=--- 10.0.2.2 ping statistics ---" --expect "2 packets transmitted, 2 received" --expect "$ "
             --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ "
             --send "ping -c 1 10.0.2.77\\r" --expect "ping: 10.0.2.77: No route to host" --expect "$ "
             --send "echo $?\\r" --expect "\\r\\n1\\r\\n$ " --send "ping\\r" --expect "ping: usage" --expect "$ ")
    # A fixed address from a configuration file (spaces, a comment after a value, a line that is not understood): no
    # DHCP frame is needed for the stack to work.
    add_test(NAME net.static COMMAND ${NET_TEST} --timeout 30
             --expect "$ " --send "netd -c /etc/net-tests/static.conf\\r"
             --expect "netd: /etc/net-tests/static.conf:7: not understood" --expect "netd: up 10.0.2.99" --expect "$ "
             --send "ifconfig\\r" --expect "eth0: flags=<UP>"
             --expect "inet 10.0.2.99  netmask 255.255.255.0  gateway 10.0.2.2  dns 10.0.2.3" --expect "$ "
             --send "ping -c 1 10.0.2.2\\r" --expect "1 packets transmitted, 1 received" --expect "$ "
             --send "netd -c /etc/nope.conf -f\\r" --expect "netd: /dev/eth0: Device or resource busy" --expect "$ ")
    # UDP and the resolver, against the test's own name server on the host's loopback: an A record, a CNAME followed
    # to its address, a name that does not exist. The last question goes to QEMU's name server (10.0.2.3), which
    # asks the host's resolver: whatever that says (or nothing, with no network), host reports it and the shell goes on.
    add_test(NAME net.dns COMMAND ${NET_TEST} --timeout 60 --pcap ${CMAKE_BINARY_DIR}/net_dns.pcap --pcap-has udp ${NET_UP}
             --send "host perdia.test 10.0.2.2 {dns}\\r" --expect "perdia.test has address 10.1.2.3" --expect "$ "
             --send "host www.perdia.test 10.0.2.2 {dns}\\r" --expect "www.perdia.test has address 10.1.2.3" --expect "$ "
             --send "host nope.test 10.0.2.2 {dns}\\r" --expect "host: nope.test: not found" --expect "$ "
             --send "echo $?\\r" --expect "\\r\\n1\\r\\n$ " --send "host a..b 10.0.2.2 {dns}\\r" --expect "host: a..b: Invalid argument"
             --expect "$ " --send "host\\r" --expect "host: usage" --expect "$ "
             --send "host no-such-host.invalid\\r" --expect "host: no-such-host.invalid: " --expect "$ ")
    # TCP, an active open: an HTTP GET to the test's server: the page on standard output, saved in /tmp under the
    # URL's name, a 404, a port nothing listens on (the RST: "Connection refused"), and a page sent in pieces.
    add_test(NAME net.tcp COMMAND ${NET_TEST} --timeout 60 --pcap ${CMAKE_BINARY_DIR}/net_tcp.pcap --pcap-has tcp ${NET_UP}
             --send "wget -O - 10.0.2.2:{http}/hello.txt\\r" --expect "\\r\\nHello from the host, over TCP.\\r\\n$ "
             --send "wget http://10.0.2.2:{http}/hello.txt\\r" --expect "wget: saved 31 bytes to /tmp/hello.txt" --expect "$ "
             --send "cat /tmp/hello.txt\\r" --expect "Hello from the host, over TCP." --expect "$ "
             --send "wget http://10.0.2.2:{http}/nope\\r" --expect "wget: server said: HTTP/1.0 404 Not Found\\r\\n$ "
             --send "echo $?\\r" --expect "\\r\\n1\\r\\n$ "
             --send "wget 10.0.2.2:{closed}/x\\r" --expect "wget: 10.0.2.2: Connection refused" --expect "$ "
             --send "wget http://10.0.2.2:{http}/slow.txt\\r" --expect "wget: saved 248 bytes to /tmp/slow.txt" --expect "$ "
             --send "wget\\r" --expect "wget: usage" --expect "$ ")
    # A page of 30 000 bytes of numbered lines (many segments, the window opening and closing as wget reads): its end
    # is the right line; then seven more connections in a row: the stack's six sockets are given back each time.
    set(net_again)
    foreach(n RANGE 1 7)
        list(APPEND net_again --send "wget -O /tmp/1 10.0.2.2:{http}/hello.txt\\r" --expect "saved 31" --expect "$ ")
    endforeach()
    add_test(NAME net.tcp_big COMMAND ${NET_TEST} --timeout 90 --big 30000 ${NET_UP}
             --send "wget http://10.0.2.2:{http}/big.bin\\r" --expect "wget: saved 30000 bytes to /tmp/big.bin" --expect "$ "
             --send "tail -c 48 /tmp/big.bin\\r" --expect "\\n0936 the quick brown fox jumps." --expect "0937 the quick b$ "
             ${net_again})
    # The same page at a 286's speed in real time (QEMU counting instructions: -icount shift=8,sleep=on): the host
    # sends faster than the stack takes frames out of the card's ring; every byte still comes (TCP's window holds the
    # server back), the card reports no error, and ping answers.
    add_test(NAME net.slow_cpu COMMAND ${NET_TEST} --timeout 240 --icount 8 --real-time --big 30000 ${NET_UP}
             --send "wget http://10.0.2.2:{http}/big.bin\\r" --expect "wget: saved 30000 bytes to /tmp/big.bin" --expect "$ "
             --send "tail -c 48 /tmp/big.bin\\r" --expect "\\n0936 the quick brown fox jumps." --expect "0937 the quick b$ "
             --send "ifconfig\\r" --expect "errors 0  dropped 0" --expect "errors 0" --expect "$ "
             --send "ping -c 1 10.0.2.2\\r" --expect "1 packets transmitted, 1 received" --expect "$ ")
    # Both directions on one connection: nc sends typed lines to the test's echo server and prints them coming back;
    # a dot ends the sending side (a FIN), the server closes, nc ends. The server received every line.
    add_test(NAME net.echo COMMAND ${NET_TEST} --timeout 40 --echo-has "first line" --echo-has "second line" ${NET_UP}
             --send "nc 10.0.2.2 {echo}\\r" --send "first line\\r" --expect "first line\\r\\nfirst line\\r\\n"
             --send "second line\\r" --expect "second line\\r\\nsecond line\\r\\n" --send ".\\r" --expect "$ "
             --send "echo $?\\r" --expect "\\r\\n0\\r\\n$ " --send "nc nowhere\\r" --expect "nc: usage" --expect "$ ")
    # TCP, a passive open: nc listens on port 7777; the test connects from the host (QEMU forwards a host port to
    # the guest's), sends a line, and gets the line typed in answer (the stack answered ARP on the way). Then Ctrl+C
    # on a listener that waits: the program ends, and the stack goes on.
    add_test(NAME net.listen COMMAND ${NET_TEST} --timeout 60 --connect-to 7777 --connect-send "ping from host\\n"
             --connect-expect "pong" ${NET_UP}
             --send "nc -l 7777\\r" --expect "nc: connection from 10.0.2.2" --expect "ping from host" --send "pong\\r"
             --expect "$ " --send "nc -l 7778\\r" --expect "nc -l 7778" --send "\\x03" --expect "$ "
             --send "ping -c 1 10.0.2.2\\r" --expect "1 packets transmitted, 1 received" --expect "$ ")
    # The stack ends ("kill"): sockets give ENETDOWN, the state line says down, and a new stack starts and works.
    # Before that: Ctrl+C on a program waiting in the stack (a ping to an address that does not answer) ends the
    # program, not the stack.
    add_test(NAME net.stop COMMAND ${NET_TEST} --timeout 60 ${NET_UP}
             --send "ping 10.0.2.77\\r" --expect "PING" --send "\\x03" --expect "$ "
             --send "ping -c 1 10.0.2.2\\r" --expect "1 packets transmitted, 1 received" --expect "$ "
             --send "kill 3\\r" --expect "$ " --send "ping -c 1 10.0.2.2\\r" --expect "ping: 10.0.2.2: Network is down"
             --expect "$ " --send "cat /dev/net\\r" --expect "\\r\\ndown\\r\\n$ "
             --send "netd\\r" --expect "netd: up 10.0.2.15" --expect "$ "
             --send "ping -c 1 10.0.2.2\\r" --expect "1 packets transmitted, 1 received" --expect "$ ")
else()
    message(WARNING "qemu-system-i386 not found: the boot tests are skipped")
endif()

# The mouse (step 13; docs/MOUSE.md): the 8042's second port (kernel/drivers/mouse.inc), /dev/mouse
# (kernel/fs/mouse.inc) read by /bin/mousetest, and pointer events through /dev/win (/bin/ptrtest). QEMU's isapc has
# a PS/2 mouse with a wheel on the 8042, which the tests move through QMP (boot_test.py --mouse DX,DY,BUTTONS,WHEEL:
# DY counts down the screen, the packets' dy up). The mouse cannot be taken out of that machine, so two more kernels
# are built for the paths it never takes: one that finds no mouse, one that does not ask for the wheel.
perdia_kernel(kernel_nomouse -DPERDIA_TEST_NO_MOUSE)
perdia_kernel(kernel_nowheel -DPERDIA_TEST_NO_WHEEL)
set(PERDIA_MOUSE_IMAGES)
foreach(mouse_kernel nomouse nowheel)
    set(mouse_image ${CMAKE_BINARY_DIR}/perdia_${mouse_kernel}.img)
    add_custom_command(
        OUTPUT ${mouse_image}
        COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkimage.py --boot ${BOOT_BIN} --out ${mouse_image}
                --file KERNEL.BIN=${CMAKE_BINARY_DIR}/kernel_${mouse_kernel}.bin ${PERDIA_PROGRAM_ARGS} ${PERDIA_TEST_PROGRAM_ARGS}
                --tree ${CMAKE_SOURCE_DIR}/disk
        DEPENDS ${BOOT_BIN} ${CMAKE_SOURCE_DIR}/tools/mkimage.py ${CMAKE_BINARY_DIR}/kernel_${mouse_kernel}.bin
                ${PERDIA_DISK_DEPENDS} ${PERDIA_TEST_DEPENDS}
        COMMENT "Image build/perdia_${mouse_kernel}.img"
        VERBATIM)
    list(APPEND PERDIA_MOUSE_IMAGES ${mouse_image})
endforeach()
add_custom_target(mouse_images ALL DEPENDS ${PERDIA_MOUSE_IMAGES})
if(QEMU)
    set(MOUSE_TEST Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/boot_test.py --qemu ${QEMU})
    # The device and its packets: /dev/mouse is a character device; a movement is a packet (dy counts up); one too
    # long for a byte comes as several; each button, and the wheel both ways. /bin/mousetest waits in poll, then
    # (-b) in read. While one process has the device another's open is refused (EBUSY), and it is free again when the
    # first has ended.
    add_test(NAME mouse.device COMMAND ${MOUSE_TEST} --image ${PERDIA_IMAGE} --timeout 30
             --expect "$ " --send "ls -l /dev/mouse\\r" --expect "crw-rw----" --expect "$ "
             --send "mousetest\\r" --expect "mousetest: ready\\r\\n"
             --mouse "5,3" --expect "mouse: b=0 dx=5 dy=-3 dz=0\\r\\n"
             "--mouse=-7,-2" --expect "mouse: b=0 dx=-7 dy=2 dz=0\\r\\n"
             --mouse "300,-200" --expect "mouse: b=0 dx=127 dy=127 dz=0\\r\\nmouse: b=0 dx=127 dy=73 dz=0\\r\\n"
             --expect "mouse: b=0 dx=46 dy=0 dz=0\\r\\n"
             --mouse "0,0,1" --expect "mouse: b=1 dx=0 dy=0 dz=0\\r\\n" --mouse "0,0,0" --expect "mouse: b=0 dx=0 dy=0 dz=0\\r\\n"
             --mouse "0,0,2" --expect "mouse: b=2 dx=0 dy=0 dz=0\\r\\n" --mouse "0,0,6" --expect "mouse: b=6 dx=0 dy=0 dz=0\\r\\n"
             --mouse "2,2,0" --expect "mouse: b=0 dx=2 dy=-2 dz=0\\r\\n"
             --mouse "0,0,0,1" --expect "mouse: b=0 dx=0 dy=0 dz=1\\r\\n"
             --mouse "0,0,0,-2" --expect "mouse: b=0 dx=0 dy=0 dz=-2\\r\\n" --send "\\x03" --expect "$ "
             --send "mousetest -b &\\r" --expect "[1] 3" --expect "mousetest: ready\\r\\n"
             --mouse "1,-1" --expect "mouse: b=0 dx=1 dy=1 dz=0\\r\\n"
             --send "mousetest\\r" --expect "mousetest: /dev/mouse: Device or resource busy" --expect "$ "
             --send "kill 3\\r" --expect "$ " --send "mousetest\\r" --expect "mousetest: ready\\r\\n"
             "--mouse=-4,0" --expect "mouse: b=0 dx=-4 dy=0 dz=0\\r\\n")
    # What a slow reader finds (mousetest -k reads only when Enter is typed): three movements are ONE packet with
    # their sum; a press and its release between two reads are both there; a press, a drag, a release and a
    # movement come apart at the changes of buttons, each with its own movement; 400 to the right is four packets;
    # nothing gives none; and ten changes of buttons unread fill the ring (eight packets), the last of which ends
    # with the buttons as they are now (none held).
    add_test(NAME mouse.sums COMMAND ${MOUSE_TEST} --image ${PERDIA_IMAGE} --timeout 30
             --expect "$ " --send "mousetest -k\\r" --expect "mousetest: ready\\r\\n"
             --mouse "5,3" --mouse "7,-2" "--mouse=-2,10" --send "\\r"
             --expect "mouse: b=0 dx=10 dy=-11 dz=0\\r\\nmousetest: read 1\\r\\n"
             --mouse "0,0,1" --mouse "0,0,0" --send "\\r"
             --expect "mouse: b=1 dx=0 dy=0 dz=0\\r\\nmouse: b=0 dx=0 dy=0 dz=0\\r\\nmousetest: read 2\\r\\n"
             --mouse "3,0" --mouse "0,0,1" --mouse "4,4" --mouse "0,0,0" --mouse "1,1" --send "\\r"
             --expect "mouse: b=0 dx=3 dy=0 dz=0\\r\\nmouse: b=1 dx=4 dy=-4 dz=0\\r\\nmouse: b=0 dx=1 dy=-1 dz=0\\r\\n"
             --expect "mousetest: read 3\\r\\n"
             --mouse "100,0*4" --send "\\r" --expect "dx=127 dy=0 dz=0\\r\\nmouse: b=0 dx=127 dy=0 dz=0\\r\\n"
             --expect "mouse: b=0 dx=127 dy=0 dz=0\\r\\nmouse: b=0 dx=19 dy=0 dz=0\\r\\nmousetest: read 4\\r\\n"
             --send "\\r" --expect "mousetest: read 0\\r\\n"
             --mouse "0,0,1" --mouse "0,0,0" --mouse "0,0,1" --mouse "0,0,0" --mouse "0,0,1" --mouse "0,0,0"
             --mouse "0,0,1" --mouse "0,0,0" --mouse "0,0,1" --mouse "0,0,0" --send "\\r"
             --expect "mouse: b=1 dx=0 dy=0 dz=0\\r\\nmouse: b=0 dx=0 dy=0 dz=0\\r\\nmouse: b=1"
             --expect "mouse: b=0 dx=0 dy=0 dz=0\\r\\nmousetest: read 8\\r\\n" --send "q\\r" --expect "$ ")
    # No mouse (a kernel that takes it for absent): the open gives ENODEV, and the keyboard, which shares the 8042,
    # works as before, also after the machine's mouse has been moved (its port is switched off: nothing fills the
    # controller's buffer).
    add_test(NAME mouse.none COMMAND ${MOUSE_TEST} --image ${CMAKE_BINARY_DIR}/perdia_nomouse.img --timeout 30
             --expect "$ " --keys "mousetest\\r" --expect "mousetest: /dev/mouse: No such device" --expect "$ "
             --mouse "9,9,1*20" --mouse "0,0,0" --keys "echo keys work\\r" --expect "keys work\\r\\n$ "
             --keys "{caps_lock}echo caps{caps_lock}\\r" --expect "\\r\\nCAPS\\r\\n$ ")
    # A mouse without a wheel (a kernel that does not knock for it): packets of three bytes from the mouse, four
    # from the device, the wheel's always 0; turning the wheel sends nothing.
    add_test(NAME mouse.no_wheel COMMAND ${MOUSE_TEST} --image ${CMAKE_BINARY_DIR}/perdia_nowheel.img --timeout 30
             --expect "$ " --send "mousetest\\r" --expect "mousetest: ready\\r\\n"
             --mouse "5,3" --expect "mouse: b=0 dx=5 dy=-3 dz=0\\r\\n" --mouse "0,0,0,1" --mouse "0,0,4"
             --expect "mouse: b=4 dx=0 dy=0 dz=0\\r\\n" "--mouse=-300,2,0" --expect "mouse: b=0 dx=-127 dy=-2 dz=0\\r\\n"
             --expect "mouse: b=0 dx=-127 dy=0 dz=0\\r\\nmouse: b=0 dx=-46 dy=0 dz=0\\r\\n" --no-expect "mouse:")
    # The text-mode kernel has the mouse too.
    add_test(NAME mouse.text_console COMMAND ${MOUSE_TEST} --image ${PERDIA_TEXT_IMAGE} --text-mode --timeout 30
             --expect "$ " --send "mousetest\\r" --expect "mousetest: ready\\r\\n"
             --mouse "5,3,1" --expect "mouse: b=1 dx=5 dy=-3 dz=0\\r\\n")
    # Pointer events through /dev/win's relay (/bin/ptrtest is the server and the window's program): movements
    # unread become one, a press and a release are kept where they happened, a key keeps its place among them.
    add_test(NAME mouse.relay COMMAND ${MOUSE_TEST} --image ${PERDIA_TESTS_IMAGE} --timeout 30
             --expect "$ " --send "ptrtest\\r" --expect "ptrtest: event 8 30,20 0\\r\\nptrtest: event 8 30,20 1\\r\\n"
             --expect "ptrtest: event 8 50,35 1\\r\\nptrtest: event 8 60,40 0\\r\\nptrtest: event 5 107,0 0\\r\\n"
             --expect "ptrtest: event 8 80,80 0\\r\\nptrtest: event 6 0,0 0\\r\\nptrtest: done\\r\\n$ ")
    # At a 286's speed (--slow): the mouse is moved hard while the console scrolls a long listing and keys are typed
    # on the keyboard, which shares the 8042 with it: every key arrives (the lines typed are run; the lights'
    # commands are answered: Caps Lock works), and every movement is in the reader's sums when a button is pressed
    # at the end, once nothing else prints (mousetest -q in the background).
    add_test(NAME mouse.slow_cpu COMMAND ${MOUSE_TEST} --image ${PERDIA_IMAGE} --slow --timeout 240
             --expect "$ " --keys "mousetest -q &\\r" --expect "mousetest: ready\\r\\n"
             --keys "ls -l /bin\\r" --mouse "150,-90*30" --keys "echo one\\r" "--mouse=-9,4*30" --expect "\\r\\none\\r\\n"
             --keys "ls -l /bin\\r" --mouse "7,7*20" --keys "{caps_lock}echo two{caps_lock}\\r" "--mouse=-3,-1*20"
             --expect "\\r\\nTWO\\r\\n" --keys "ls -l /bin\\r" --mouse "1,0*40" --keys "echo three\\r"
             --expect "\\r\\nthree\\r\\n$ " --mouse "0,0,1" --expect "mousetest: total x=4350 y=2460 z=0 b=1"
             --mouse "0,0,0" --expect "mousetest: total x=4350 y=2460 z=0 b=0" --keys "echo end\\r"
             --expect "\\r\\nend\\r\\n$ ")
    foreach(mouse_test device sums none no_wheel text_console relay slow_cpu)
        set_tests_properties(mouse.${mouse_test} PROPERTIES TIMEOUT 300)
    endforeach()
endif()
