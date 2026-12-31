cmake_minimum_required(VERSION 3.24)
project(libharu_cpp LANGUAGES C CXX)

include(FetchContent)
include(GNUInstallDirs)
FetchContent_Declare(libharu
    GIT_REPOSITORY https://github.com/libharu/libharu.git
    GIT_TAG        v2.4.6 # .github/upstream-check.sh reads and bumps this line
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  none # only downloads: its CMake wants a system zlib and libpng, and some files are fixed below
)
FetchContent_Declare(zlib
    GIT_REPOSITORY https://github.com/madler/zlib.git
    GIT_TAG        v1.3.2 # the tag of zlib-cpp
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  none
)
FetchContent_Declare(libpng
    GIT_REPOSITORY https://github.com/pnggroup/libpng.git
    GIT_TAG        v1.6.59 # the tag of libpng-cpp
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  none
)
FetchContent_MakeAvailable(libharu zlib libpng)

set(CMAKE_POSITION_INDEPENDENT_CODE ON) # for a program's shared library
# zlib and libpng as in libpng-cpp: static libraries only, no tools, no tests. EXCLUDE_FROM_ALL also drops the install
# rules.
set(ZLIB_BUILD_SHARED OFF)
set(ZLIB_BUILD_TESTING OFF)
set(ZLIB_INSTALL OFF)
if(NOT TARGET zlibstatic) # zlib-cpp in the same project adds the same one
    add_subdirectory(${zlib_SOURCE_DIR} ${zlib_BINARY_DIR} EXCLUDE_FROM_ALL)
endif()
set(PNG_SHARED OFF)
set(PNG_FRAMEWORK OFF)
set(PNG_TESTS OFF)
set(PNG_TOOLS OFF)
# The default configuration as a ready file: else libpng makes the same one with awk, when there is an awk.
set(PNG_LIBCONF_HEADER ${libpng_SOURCE_DIR}/scripts/pnglibconf.h.prebuilt)
# Answers libpng's find_package(ZLIB), so it needs no system zlib. It only compiles against zlib here, never links.
set(ZLIB_INCLUDE_DIR ${zlib_SOURCE_DIR})
set(ZLIB_LIBRARY zlibstatic)
if(NOT TARGET png_static) # libpng-cpp in the same project adds the same one
    add_subdirectory(${libpng_SOURCE_DIR} ${libpng_BINARY_DIR} EXCLUDE_FROM_ALL)
endif()
# First, so these win when the user's project has already found a system zlib.
target_include_directories(png_static BEFORE PRIVATE ${zlib_BINARY_DIR} ${zlib_SOURCE_DIR})

# The same files and settings as in libharu's own CMake, with zlib and libpng, as one library of our own.
set(c ${libharu_SOURCE_DIR})
file(GLOB sources ${c}/src/*.c)
set(LIBHPDF_HAVE_LIBPNG ON)
set(LIBHPDF_HAVE_ZLIB ON)
configure_file(${c}/include/hpdf_config.h.cmake ${CMAKE_CURRENT_BINARY_DIR}/config/hpdf_config.h)

# Fixes bugs of C in a copy of the file: pairs of old and new text. Stops when a new release has other code there: look
# if the fix is still needed.
function(fix_source file)
    file(READ ${c}/${file} text)
    math(EXPR last "${ARGC} - 2")
    foreach(i RANGE 1 ${last} 2) # not ARGN: it would be split at every semicolon of the C code
        math(EXPR next "${i} + 1")
        string(REPLACE "${ARGV${i}}" "${ARGV${next}}" fixed "${text}")
        if("${fixed}" STREQUAL "${text}")
            message(FATAL_ERROR "${file}: the code to fix was not found:\n${ARGV${i}}")
        endif()
        set(text "${fixed}")
    endforeach()
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/fixed/${file} "${text}")
    list(REMOVE_ITEM sources ${c}/${file})
    set(sources ${sources} ${CMAKE_CURRENT_BINARY_DIR}/fixed/${file} PARENT_SCOPE)
endfunction()

# PNG. libpng must not get control back after an error: C's handler returns, and libpng ends the program with abort().
# A file that is cut: C goes on with whatever was in the buffer.
set(try "if (setjmp (png_jmpbuf (png_ptr)) == 0) ")
fix_source(src/hpdf_image_png.c
    "png_uint_32   length)" "png_size_t   length)"
    "    HPDF_UINT len = length;" "    HPDF_UINT len = (HPDF_UINT)length;"
    "    HPDF_Stream_Read (stream, data, &len);" "    if (HPDF_Stream_Read (stream, data, &len) != HPDF_OK || len != length)
        png_error (png_ptr, \"Read Error\");"
    "if (*(msg + i + 1) == ' ')" "if (*(msg + i + 1) == ' ' || *(msg + i + 1) == 0)"
    "HPDF_SetError (error, HPDF_LIBPNG_ERROR, detail_no);" "HPDF_SetError (error, HPDF_LIBPNG_ERROR, detail_no);
     png_longjmp (png_ptr, 1);"
    "png_read_info(png_ptr, info_ptr);" "${try}png_read_info(png_ptr, info_ptr);"
    "png_read_update_info(png_ptr, info_ptr);" "${try}png_read_update_info(png_ptr, info_ptr);"
    # C counts the bytes of an image in 32 bits, and writes behind a buffer that got too small.
    "&bit_depth, &color_type, NULL, NULL, NULL);" "&bit_depth, &color_type, NULL, NULL, NULL);
	if ((double) width * height > 268435456.0) {
		HPDF_SetError (image->error, HPDF_INVALID_IMAGE, 0);
		goto Exit;
	}"
    "png_read_image(png_ptr," "${try}png_read_image(png_ptr,"
    "for (i = 0; i < (HPDF_UINT)height; i++) {
            png_read_rows" "${try}for (i = 0; i < (HPDF_UINT)height; i++) {
            png_read_rows"
    "HPDF_Dict_Free(smask);" "/* freed with the document, which has it in its list */;"
    # Transparent colors of a palette with 1, 2 or 4 bits a pixel: C reads 8 bits a pixel, behind the end of the row.
    # Of an RGB image: C takes it for a palette and reads from NULL. Of a gray one: C draws them.
    "	/* 16bit images are not supported. */" "	if (png_get_valid (png_ptr, info_ptr, PNG_INFO_tRNS)) {
		if (color_type == PNG_COLOR_TYPE_PALETTE)
			png_set_packing (png_ptr);
		else {
			png_set_tRNS_to_alpha (png_ptr);
			color_type |= PNG_COLOR_MASK_ALPHA;
		}
		if (bit_depth < 8)
			bit_depth = 8;
	}

	/* 16bit images are not supported. */"
    "PNG_COLOR_TYPE_PALETTE & color_type)" "color_type == PNG_COLOR_TYPE_PALETTE)")
# A damaged TrueType font. At the end of the file C returns "the error in the document", but there is none, so it goes on
# with a list of tables that is not there. It writes behind the end of an empty array, reads one behind the end of the
# character table, reads a byte of a name that it never wrote, and goes as deep into glyphs made of glyphs as the font says,
# until the stack is full. A glyph with an error in it must not count as used, or the next text gets it without the error.
fix_source(src/hpdf_fontdef_tt.c
    "return HPDF_Error_GetCode (fontdef->error);" "return HPDF_Error_GetCode (fontdef->error)
            ? HPDF_Error_GetCode (fontdef->error) : HPDF_SetError (fontdef->error, HPDF_TTF_INVALID_FOMAT, 0);"
    "attr->glyph_tbl.flgs[0] = 1;" "if (attr->num_glyphs) attr->glyph_tbl.flgs[0] = 1;"
    "if (idx > attr->cmap.glyph_id_array_count)" "if (idx >= attr->cmap.glyph_id_array_count)"
    "CheckCompositGlyph  (HPDF_FontDef   fontdef,
                     HPDF_UINT16    gid)" "CheckCompositGlyph  (HPDF_FontDef   fontdef,
                     HPDF_UINT16    gid,
                     HPDF_UINT      depth)"
    "HPDF_PTRACE ((\" CheckCompositGlyph\\n\"));" "if (attr->glyph_tbl.offsets[gid + 1] == attr->glyph_tbl.offsets[gid])
        return HPDF_OK;"
    "CheckCompositGlyph (fontdef, gid);" "if (CheckCompositGlyph (fontdef, gid, 0) != HPDF_OK) {
                attr->glyph_tbl.flgs[gid] = 0;
                HPDF_SetError (fontdef->error, HPDF_TTF_INVALID_FOMAT, 0);
            }"
    "CheckCompositGlyph (fontdef, glyph_index);" "if (depth >= 64 || CheckCompositGlyph (fontdef, glyph_index, depth + 1) != HPDF_OK) {
                    attr->glyph_tbl.flgs[glyph_index] = 0;
                    return HPDF_TTF_INVALID_FOMAT;
                }"
    "HPDF_BYTE tmp[HPDF_LIMIT_MAX_NAME_LEN * 2 + 1];" "HPDF_BYTE tmp[HPDF_LIMIT_MAX_NAME_LEN * 2 + 1] = {0};")
# A font that cannot be put in the file: C leaves it out and says that all is well.
# Text in a TrueType font: C describes its characters in a form that readers do not take here, so they show the text, but
# cannot find or copy it.
fix_source(src/hpdf_font_cid.c
    "\"Encoding\", \"Identity-H\");
	    attr->cmap_stream = CreateCMap (encoder, xref);" "\"Encoding\", \"Identity-H\");
	    attr->cmap_stream = CreateCMap (encoder, xref);
	    if (attr->cmap_stream) {
	        HPDF_MemStream_FreeData (attr->cmap_stream->stream);
	        ret += HPDF_Stream_WriteStr (attr->cmap_stream->stream,
	            \"/CIDInit /ProcSet findresource begin\\n12 dict begin\\nbegincmap\\n\"
	            \"/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\\n\"
	            \"/CMapName /Adobe-Identity-UCS def\\n/CMapType 2 def\\n\"
	            \"1 begincodespacerange\\n<0000> <FFFF>\\nendcodespacerange\\n\"
	            \"1 beginbfrange\\n<0000> <FFFF> <0000>\\nendbfrange\\n\"
	            \"endcmap\\nCMapName currentdict /CMap defineresource pop\\nend\\nend\\n\");
	    }"
    "font_data->stream) != HPDF_OK)
                return HPDF_Error_GetCode (obj->error);" "font_data->stream) != HPDF_OK)
                return HPDF_Dict_Free (descriptor), HPDF_SetError (obj->error, HPDF_TTF_INVALID_FOMAT, 0);")

# Memory that C never wrote gets into the PDF, for example the unused bits at the end of each row of a PNG.
fix_source(src/hpdf_mmgr.c "return HPDF_MALLOC (size);" "return calloc (1, size);")
# A space in the name of a font ends the name in the PDF, and the rest is garbage.
fix_source(src/hpdf_streams.c "if (HPDF_NEEDS_ESCAPE(c)) {
            *pos2++ = '#';" "if (HPDF_NEEDS_ESCAPE(c) || c == ' ') {
            *pos2++ = '#';")

add_library(libharu_cpp_c STATIC ${sources} $<TARGET_OBJECTS:png_static> $<TARGET_OBJECTS:zlibstatic>)
set_target_properties(libharu_cpp_c PROPERTIES LINKER_LANGUAGE C)
target_include_directories(libharu_cpp_c
    PUBLIC $<BUILD_INTERFACE:${c}/include> $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/config>
           $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/libharu_cpp>
    PRIVATE ${c}/src ${libpng_SOURCE_DIR} ${libpng_BINARY_DIR} ${zlib_BINARY_DIR} ${zlib_SOURCE_DIR})
target_compile_definitions(libharu_cpp_c PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_SECURE_NO_DEPRECATE)

# C++17 stand-ins for std::expected and std::span (header-only; the header picks std:: when it can).
# SOURCE_SUBDIR points nowhere on purpose: we only need their headers, not their CMake projects.
FetchContent_Declare(tl_expected
    GIT_REPOSITORY https://github.com/TartanLlama/expected.git
    GIT_TAG        v1.3.1
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  none)
FetchContent_Declare(span_lite
    GIT_REPOSITORY https://github.com/martinmoene/span-lite.git
    GIT_TAG        v0.11.0
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  none)
FetchContent_MakeAvailable(tl_expected span_lite)

add_library(libharu_cpp INTERFACE)
add_library(libharu_cpp::libharu_cpp ALIAS libharu_cpp) # same name as after find_package
target_include_directories(libharu_cpp INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${tl_expected_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${span_lite_SOURCE_DIR}/include>
    # libharu_cpp/ first: our hpdf.h and stand-ins win over other copies in the same prefix
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/libharu_cpp>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(libharu_cpp INTERFACE libharu_cpp_c)
target_compile_features(libharu_cpp INTERFACE cxx_std_17)

# cmake --install, then find_package(libharu_cpp CONFIG) + libharu_cpp::libharu_cpp.
install(FILES include/haru.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
# libharu's headers and the stand-ins in a subdirectory, so they never overwrite another package's copy of the same files
# (a system libharu installs hpdf.h too).
install(DIRECTORY ${c}/include/ ${CMAKE_CURRENT_BINARY_DIR}/config/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/libharu_cpp
    FILES_MATCHING PATTERN "*.h")
install(FILES ${tl_expected_SOURCE_DIR}/include/tl/expected.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/libharu_cpp/tl)
install(FILES ${span_lite_SOURCE_DIR}/include/nonstd/span.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/libharu_cpp/nonstd)
install(TARGETS libharu_cpp libharu_cpp_c EXPORT libharu_cpp-targets)
install(EXPORT libharu_cpp-targets NAMESPACE libharu_cpp:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/libharu_cpp)
install(FILES cmake/libharu_cpp-config.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/libharu_cpp)

enable_testing()
find_package(Threads REQUIRED)
add_executable(haru_test test/haru_test.cpp)
target_link_libraries(haru_test PRIVATE libharu_cpp Threads::Threads)
# Fonts and images come with the sources of libharu.
target_compile_definitions(haru_test PRIVATE DEMO_DIR="${c}/demo")
target_compile_options(haru_test PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>) # Polish letters in the source
add_test(NAME haru_test COMMAND haru_test)
# What libpng prints on stderr before it ends the program.
set_tests_properties(haru_test PROPERTIES FAIL_REGULAR_EXPRESSION "libpng (warning|error)")
