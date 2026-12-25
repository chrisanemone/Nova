# Nova - a distraction-free Markdown writer for the classic Mac (System 7, 68K).
#
# Build:
#   mkdir build && cd build
#   cmake .. -DCMAKE_TOOLCHAIN_FILE=<Retro68-build>/toolchain/m68k-apple-macos/cmake/retro68.toolchain.cmake
#   make
#
# Produces Nova.bin (MacBinary), Nova.dsk (an 800K-style disk image) and Nova.APPL.

cmake_minimum_required(VERSION 3.10)
project(Nova C)

set(CMAKE_C_STANDARD 99)

# the dictionary's data (tools/mkdict.py), read by dict.r
set(NOVA_DATA ${CMAKE_SOURCE_DIR}/data)
configure_file(src/dict.r.in ${CMAKE_BINARY_DIR}/dict.r @ONLY)
# Nova's guide (Help > Nova Help), made into a resource whenever it changes
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/help.r
    COMMAND python3 ${CMAKE_SOURCE_DIR}/tools/mkhelp.py ${CMAKE_SOURCE_DIR}/src/help.md > ${CMAKE_BINARY_DIR}/help.r
    DEPENDS ${CMAKE_SOURCE_DIR}/src/help.md ${CMAKE_SOURCE_DIR}/tools/mkhelp.py)

add_application(Nova
    src/main.c
    src/buffer.c
    src/markdown.c
    src/layout.c
    src/view.c
    src/edit.c
    src/doc.c
    src/letters.c
    src/books.c
    src/chapters.c
    src/sidebar.c
    src/darlings.c
    src/journal.c
    src/notes.c
    src/pages.c
    src/import.c
    src/neo.c
    src/neoout.c
    src/word.c
    src/docx.c
    src/todocx.c
    src/bone.c
    src/fdx.c
    src/speak.c
    src/sprint.c src/backup.c src/print.c src/manuscript.c
    src/export.c
    src/cards.c
    src/ride.c
    src/loose.c
    src/library.c
    src/covers.c
    src/settings.c src/setfile.c
    src/full.c
    src/progress.c
    src/history.c
    src/omnibus.c
    src/spell.c
    src/script.c src/scriptprint.c
    src/nova.r
    src/icons.r
    src/swatches.r
    ${CMAKE_BINARY_DIR}/dict.r
    ${CMAKE_BINARY_DIR}/help.r
    TYPE "APPL"
    CREATOR "NOVa"
)

target_compile_options(Nova PRIVATE -O2 -Wall -Wno-multichar -Wno-pointer-sign -ffunction-sections)
set_target_properties(Nova PROPERTIES LINK_FLAGS "-Wl,-gc-sections")

# Nova.bin: show Nova's icons on a Mac that has never seen it
add_custom_command(TARGET Nova_APPL POST_BUILD
    COMMAND python3 ${CMAKE_SOURCE_DIR}/tools/bundle.py ${CMAKE_BINARY_DIR}/Nova.bin)
