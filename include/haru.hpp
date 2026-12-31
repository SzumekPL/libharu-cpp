#pragma once
// C++17/C++23 RAII wrapper for libharu 2.4.6: writes new PDF files. Text is UTF-8, sizes are in points (1/72 inch), and
// (0, 0) is the lower left corner of a page. All of it is in memory until Document::save(), which writes the file at
// once, and refuses when any earlier call failed: a file that exists is complete. Errors carry the HPDF_* codes
// (haru::errc) as std::error_code.

#include <hpdf.h>

#include <array>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <share.h>
#endif

namespace haru {

// Everything up to Path is shared by the C++17 and C++23 variants below: one category object, so error codes compare
// equal in a program that mixes both standards.

// The codes of hpdf_error.h, with the texts that C does not have.
#define HARU_ERRORS(X)                                                                                                 \
    X(array_count_err, HPDF_ARRAY_COUNT_ERR, "an array in the file is full")                                           \
    X(array_item_not_found, HPDF_ARRAY_ITEM_NOT_FOUND, "an item of an array was not found")                            \
    X(array_item_unexpected_type, HPDF_ARRAY_ITEM_UNEXPECTED_TYPE, "an item of an array has another type")             \
    X(binary_length_err, HPDF_BINARY_LENGTH_ERR, "the data is too long")                                               \
    X(cannot_get_palette, HPDF_CANNOT_GET_PALLET, "the PNG image has no palette")                                      \
    X(dict_count_err, HPDF_DICT_COUNT_ERR, "a dictionary in the file is full")                                         \
    X(dict_item_not_found, HPDF_DICT_ITEM_NOT_FOUND, "an entry of a dictionary was not found")                         \
    X(dict_item_unexpected_type, HPDF_DICT_ITEM_UNEXPECTED_TYPE, "an entry of a dictionary has another type")          \
    X(dict_stream_length_not_found, HPDF_DICT_STREAM_LENGTH_NOT_FOUND, "a stream has no length")                       \
    X(doc_encryptdict_not_found, HPDF_DOC_ENCRYPTDICT_NOT_FOUND, "no password is set")                                 \
    X(doc_invalid_object, HPDF_DOC_INVALID_OBJECT, "not a document")                                                   \
    X(duplicate_registration, HPDF_DUPLICATE_REGISTRATION, "the font or the encoding is already registered")           \
    X(exceed_jww_code_num_limit, HPDF_EXCEED_JWW_CODE_NUM_LIMIT, "too many line break characters")                     \
    X(encrypt_invalid_password, HPDF_ENCRYPT_INVALID_PASSWORD, "the password cannot be used")                          \
    X(err_unknown_class, HPDF_ERR_UNKNOWN_CLASS, "an object of an unknown class")                                      \
    X(exceed_gstate_limit, HPDF_EXCEED_GSTATE_LIMIT, "too many saved graphics states")                                 \
    X(failed_to_alloc_mem, HPDF_FAILED_TO_ALLOC_MEM, "not enough memory")                                              \
    X(file_io_error, HPDF_FILE_IO_ERROR, "a file could not be read or written")                                        \
    X(file_open_error, HPDF_FILE_OPEN_ERROR, "a file could not be opened")                                             \
    X(font_exists, HPDF_FONT_EXISTS, "another font with the same name is already loaded")                              \
    X(font_invalid_widths_table, HPDF_FONT_INVALID_WIDTHS_TABLE, "the font has no widths")                             \
    X(invalid_afm_header, HPDF_INVALID_AFM_HEADER, "not an AFM file")                                                  \
    X(invalid_annotation, HPDF_INVALID_ANNOTATION, "not an annotation")                                                \
    X(invalid_bit_per_component, HPDF_INVALID_BIT_PER_COMPONENT, "the bits per component are not supported")           \
    X(invalid_char_metrics_data, HPDF_INVALID_CHAR_MATRICS_DATA, "the AFM file is damaged")                            \
    X(invalid_color_space, HPDF_INVALID_COLOR_SPACE, "the color space is not supported")                               \
    X(invalid_compression_mode, HPDF_INVALID_COMPRESSION_MODE, "no such compression mode")                             \
    X(invalid_date_time, HPDF_INVALID_DATE_TIME, "no such date or time")                                               \
    X(invalid_destination, HPDF_INVALID_DESTINATION, "not a destination")                                              \
    X(invalid_document, HPDF_INVALID_DOCUMENT, "the document cannot be used")                                          \
    X(invalid_document_state, HPDF_INVALID_DOCUMENT_STATE, "the document already has pages")                           \
    X(invalid_encoder, HPDF_INVALID_ENCODER, "not an encoder")                                                         \
    X(invalid_encoder_type, HPDF_INVALID_ENCODER_TYPE, "the encoding does not fit the font")                           \
    X(invalid_encoding_name, HPDF_INVALID_ENCODING_NAME, "no such encoding")                                           \
    X(invalid_encrypt_key_len, HPDF_INVALID_ENCRYPT_KEY_LEN, "the length of the key is not in 5..16")                  \
    X(invalid_fontdef_data, HPDF_INVALID_FONTDEF_DATA, "the font has no characters")                                   \
    X(invalid_fontdef_type, HPDF_INVALID_FONTDEF_TYPE, "the font has another type")                                    \
    X(invalid_font_name, HPDF_INVALID_FONT_NAME, "no such font")                                                       \
    X(invalid_image, HPDF_INVALID_IMAGE, "the image cannot be used: over 268 million pixels, or no pixels")            \
    X(invalid_jpeg_data, HPDF_INVALID_JPEG_DATA, "the JPEG file is damaged")                                           \
    X(invalid_n_data, HPDF_INVALID_N_DATA, "the character widths are damaged")                                         \
    X(invalid_object, HPDF_INVALID_OBJECT, "an invalid object")                                                        \
    X(invalid_obj_id, HPDF_INVALID_OBJ_ID, "no such object")                                                           \
    X(invalid_operation, HPDF_INVALID_OPERATION, "the operation is not possible now")                                  \
    X(invalid_outline, HPDF_INVALID_OUTLINE, "the bookmark has no place")                                              \
    X(invalid_page, HPDF_INVALID_PAGE, "the page does not belong to the document")                                     \
    X(invalid_pages, HPDF_INVALID_PAGES, "the pages cannot be used")                                                   \
    X(invalid_parameter, HPDF_INVALID_PARAMETER, "invalid parameter")                                                  \
    X(invalid_png_image, HPDF_INVALID_PNG_IMAGE, "not a PNG file")                                                     \
    X(invalid_stream, HPDF_INVALID_STREAM, "not a stream")                                                             \
    X(missing_file_name_entry, HPDF_MISSING_FILE_NAME_ENTRY, "the image has no file name")                             \
    X(invalid_ttc_file, HPDF_INVALID_TTC_FILE, "not a TrueType collection")                                            \
    X(invalid_ttc_index, HPDF_INVALID_TTC_INDEX, "no such font in the collection")                                     \
    X(invalid_wx_data, HPDF_INVALID_WX_DATA, "the widths in the AFM file are damaged")                                 \
    X(item_not_found, HPDF_ITEM_NOT_FOUND, "an item was not found")                                                    \
    X(libpng_error, HPDF_LIBPNG_ERROR, "the PNG file is damaged")                                                      \
    X(name_invalid_value, HPDF_NAME_INVALID_VALUE, "a name is empty")                                                  \
    X(name_out_of_range, HPDF_NAME_OUT_OF_RANGE, "a name is longer than 127 bytes")                                    \
    X(page_invalid_param_count, HPDF_PAGE_INVALID_PARAM_COUNT, "wrong number of parameters")                           \
    X(pages_missing_kids_entry, HPDF_PAGES_MISSING_KIDS_ENTRY, "the list of pages is missing")                         \
    X(page_cannot_find_object, HPDF_PAGE_CANNOT_FIND_OBJECT, "the page has no such entry")                             \
    X(page_cannot_get_root_pages, HPDF_PAGE_CANNOT_GET_ROOT_PAGES, "the root of the pages is missing")                 \
    X(page_cannot_restore_gstate, HPDF_PAGE_CANNOT_RESTORE_GSTATE, "there is no saved graphics state")                 \
    X(page_cannot_set_parent, HPDF_PAGE_CANNOT_SET_PARENT, "the page is already in a document")                        \
    X(page_font_not_found, HPDF_PAGE_FONT_NOT_FOUND, "no font is set")                                                 \
    X(page_invalid_font, HPDF_PAGE_INVALID_FONT, "the font does not belong to the document")                           \
    X(page_invalid_font_size, HPDF_PAGE_INVALID_FONT_SIZE, "the font size is not over 0 and up to 600")                \
    X(page_invalid_gmode, HPDF_PAGE_INVALID_GMODE, "not allowed at this point of a page")                              \
    X(page_invalid_index, HPDF_PAGE_INVALID_INDEX, "no such entry of the page")                                        \
    X(page_invalid_rotate_value, HPDF_PAGE_INVALID_ROTATE_VALUE, "the rotation is not a multiple of 90")               \
    X(page_invalid_size, HPDF_PAGE_INVALID_SIZE, "a side of the page is not in 3..14400")                              \
    X(page_invalid_xobject, HPDF_PAGE_INVALID_XOBJECT, "the image does not belong to the document")                    \
    X(page_out_of_range, HPDF_PAGE_OUT_OF_RANGE, "a value is out of range")                                            \
    X(real_out_of_range, HPDF_REAL_OUT_OF_RANGE, "a number is NaN or not in -1000000..1000000")                        \
    X(stream_eof, HPDF_STREAM_EOF, "the data ends too early")                                                          \
    X(stream_readln_continue, HPDF_STREAM_READLN_CONTINUE, "the line is longer than the buffer")                       \
    X(string_out_of_range, HPDF_STRING_OUT_OF_RANGE, "the text is too long")                                           \
    X(this_func_was_skipped, HPDF_THIS_FUNC_WAS_SKIPPED, "skipped after an earlier error")                             \
    X(ttf_cannot_embedding_font, HPDF_TTF_CANNOT_EMBEDDING_FONT, "the font does not allow to be put in a file")        \
    X(ttf_invalid_cmap, HPDF_TTF_INVALID_CMAP, "the character table of the font is damaged")                           \
    X(ttf_invalid_format, HPDF_TTF_INVALID_FOMAT, "the font is damaged or not supported")                              \
    X(ttf_missing_table, HPDF_TTF_MISSING_TABLE, "not a TrueType font, or a table is missing in it")                   \
    X(unsupported_font_type, HPDF_UNSUPPORTED_FONT_TYPE, "the type of the font is not supported")                      \
    X(unsupported_func, HPDF_UNSUPPORTED_FUNC, "libharu was built without this function")                              \
    X(unsupported_jpeg_format, HPDF_UNSUPPORTED_JPEG_FORMAT, "the JPEG file is damaged or not supported")              \
    X(unsupported_type1_font, HPDF_UNSUPPORTED_TYPE1_FONT, "the Type 1 font is damaged")                               \
    X(xref_count_err, HPDF_XREF_COUNT_ERR, "too many objects in the document")                                         \
    X(zlib_error, HPDF_ZLIB_ERROR, "zlib could not compress the data")                                                 \
    X(invalid_page_index, HPDF_INVALID_PAGE_INDEX, "no such page")                                                     \
    X(invalid_uri, HPDF_INVALID_URI, "the address is empty")                                                           \
    X(page_layout_out_of_range, HPDF_PAGE_LAYOUT_OUT_OF_RANGE, "no such page layout")                                  \
    X(page_mode_out_of_range, HPDF_PAGE_MODE_OUT_OF_RANGE, "no such page mode")                                        \
    X(page_num_style_out_of_range, HPDF_PAGE_NUM_STYLE_OUT_OF_RANGE, "no such style of page numbers")                  \
    X(annot_invalid_icon, HPDF_ANNOT_INVALID_ICON, "no such icon")                                                     \
    X(annot_invalid_border_style, HPDF_ANNOT_INVALID_BORDER_STYLE, "no such border style")                             \
    X(page_invalid_direction, HPDF_PAGE_INVALID_DIRECTION, "no such page orientation")                                 \
    X(invalid_font, HPDF_INVALID_FONT, "not a font")                                                                   \
    X(page_insufficient_space, HPDF_PAGE_INSUFFICIENT_SPACE, "not even one line fits in the rectangle")                \
    X(page_invalid_display_time, HPDF_PAGE_INVALID_DISPLAY_TIME, "the display time is negative")                       \
    X(page_invalid_transition_time, HPDF_PAGE_INVALID_TRANSITION_TIME, "the transition time is negative")              \
    X(invalid_page_slideshow_type, HPDF_INVALID_PAGE_SLIDESHOW_TYPE, "no such transition")                             \
    X(ext_gstate_out_of_range, HPDF_EXT_GSTATE_OUT_OF_RANGE, "a value of the graphics state is out of range")          \
    X(invalid_ext_gstate, HPDF_INVALID_EXT_GSTATE, "the graphics state does not belong to the document")               \
    X(ext_gstate_read_only, HPDF_EXT_GSTATE_READ_ONLY, "the graphics state is already used")                           \
    X(invalid_u3d_data, HPDF_INVALID_U3D_DATA, "the U3D file is damaged")                                              \
    X(name_cannot_get_names, HPDF_NAME_CANNOT_GET_NAMES, "the list of names is missing")                               \
    X(invalid_icc_component_num, HPDF_INVALID_ICC_COMPONENT_NUM, "wrong number of ICC components")                     \
    X(page_invalid_boundary, HPDF_PAGE_INVALID_BOUNDARY, "no such page boundary")                                      \
    X(invalid_shading_type, HPDF_INVALID_SHADING_TYPE, "no such shading type")                                         \
    /* Not from C, which draws nothing and says that all is well. */                                                   \
    X(missing_character, 0x2000, "the font does not have a character of the text")

// e.code == haru::errc::libpng_error is HPDF_LIBPNG_ERROR in C, and so on.
enum class errc {
#define HARU_ENUM(name, value, text) name = value,
    HARU_ERRORS(HARU_ENUM)
#undef HARU_ENUM
};

} // namespace haru

template <>
struct std::is_error_code_enum<haru::errc> : std::true_type {};

namespace haru {

inline const std::error_category& category() noexcept
{
    struct Category : std::error_category {
        const char* name() const noexcept override { return "libharu"; }
        std::string message(int c) const override
        {
            switch (c) {
#define HARU_CASE(name, value, text)                                                                                   \
    case value: return text;
                HARU_ERRORS(HARU_CASE)
#undef HARU_CASE
            }
            return "libharu error " + std::to_string(c);
        }
    };
    static const Category c;
    return c;
}
#undef HARU_ERRORS

inline std::error_code make_error_code(errc e) noexcept { return {static_cast<int>(e), category()}; }

struct Error {
    std::error_code code; // compare: e.code == haru::errc::libpng_error
    std::string message;  // code.message() or a clearer text, after the page it happened on: "page 2: ..."
};

using Bytes = std::vector<std::uint8_t>;

struct Point {
    double x = 0, y = 0;
};

// x and y are the lower left corner.
struct Rect {
    double x = 0, y = 0, width = 0, height = 0;
};

enum class Paper {
    A3 = HPDF_PAGE_SIZE_A3,
    A4 = HPDF_PAGE_SIZE_A4, // 595.276 x 841.89
    A5 = HPDF_PAGE_SIZE_A5,
    B4 = HPDF_PAGE_SIZE_B4,
    B5 = HPDF_PAGE_SIZE_B5,
    Letter = HPDF_PAGE_SIZE_LETTER,
    Legal = HPDF_PAGE_SIZE_LEGAL,
    Executive = HPDF_PAGE_SIZE_EXECUTIVE,
};

enum class Orientation { Portrait = HPDF_PAGE_PORTRAIT, Landscape = HPDF_PAGE_LANDSCAPE };

enum class Compression { Off = HPDF_COMP_NONE, On = HPDF_COMP_ALL };

enum class Paint { Stroke, Fill, FillAndStroke };

enum class Align { Left, Center, Right };

// The fonts that every PDF reader brings along. They have the letters of most European languages that use the Latin
// alphabet, but not those of Welsh, Maltese or Vietnamese, for example.
enum class StandardFont {
    Helvetica,
    HelveticaBold,
    HelveticaOblique,
    HelveticaBoldOblique,
    TimesRoman,
    TimesBold,
    TimesItalic,
    TimesBoldItalic,
    Courier,
    CourierBold,
    CourierOblique,
    CourierBoldOblique,
};

// What a reader shows as the properties of the document. An empty text means none.
struct Info {
    std::string title, author, subject, keywords, creator;
};

// Passwords have at most 32 characters, only ASCII. The encryption is RC4 with 128 bits, the best that libharu has, and
// it is weak today; the restrictions are only a request to the reader program.
struct Protection {
    std::string userPassword;  // needed to open the file; empty: it opens without a password
    std::string ownerPassword; // opens it without the restrictions below; must not be empty
    bool print = true;
    bool copy = true;     // take out text and images
    bool edit = true;     // change the pages
    bool annotate = true; // add comments, fill in forms
};

namespace detail_shared {

// The single-byte encodings for the standard fonts, together they have all letters of these fonts. Not MacRomanEncoding,
// for its signs like <=: C has the euro there where the PDF standard has another sign.
constexpr std::array<const char*, 5> encodings = {"WinAnsiEncoding", "CP1250", "CP1257", "CP1254", "ISO8859-16"};

// What a Document shares with its Pages, Fonts and Images, so that these can outlive it.
struct State {
    State() = default;
    State(const State&) = delete;
    State& operator=(const State&) = delete;
    ~State() { discard(); }
    void discard() noexcept
    {
        if (doc)
            HPDF_Free(std::exchange(doc, nullptr));
    }

    HPDF_Doc doc = nullptr; // NULL once it is saved or gone
    std::array<HPDF_BasicEncoderAttr, encodings.size()> encoders{};
    std::vector<HPDF_Outline> bookmarks; // the last one of each level
    Bytes file;                          // the finished PDF
    std::optional<Error> error;          // the first one of a call that gives no value
    std::size_t failed = 0;              // how many of these calls failed and were not cleared
    std::optional<Error> unprotected;    // the last protect() failed
};

// The code point at s[i], and i moved behind it. ~0 for a byte that is not valid UTF-8.
inline std::uint32_t next(std::string_view s, std::size_t& i) noexcept
{
    const auto at = [s](std::size_t k) { return static_cast<std::uint32_t>(static_cast<unsigned char>(s[k])); };
    const std::uint32_t lead = at(i++);
    if (lead < 0x80)
        return lead;
    const std::size_t more = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : 1;
    if (lead < 0xC2 || lead > 0xF4 || s.size() - i < more)
        return ~0u;
    std::uint32_t c = lead & (0x3Fu >> more);
    for (std::size_t k = 0; k < more; ++k) {
        if ((at(i + k) & 0xC0) != 0x80)
            return ~0u;
        c = c << 6 | (at(i + k) & 0x3F);
    }
    if ((more == 2 && c < 0x800) || (more == 3 && c < 0x10000) || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
        return ~0u; // too long a form, too large or half of a UTF-16 pair
    i += more;
    return c;
}

// C has a buffer of fixed size for the numbers of one call. Up to here they fit, and a page has at most 14400.
constexpr double maxNumber = 1000000;

inline bool usable(std::initializer_list<double> numbers) noexcept
{
    for (const double v : numbers)
        if (!(std::abs(v) <= maxNumber)) // also NaN, which C writes as garbage
            return false;
    return true;
}

// Very small numbers are very long in the file.
inline HPDF_REAL real(double v) noexcept { return std::abs(v) < 0.00001 ? 0.0f : static_cast<HPDF_REAL>(v); }

// The big endian numbers of a file; 0 behind its end.
struct Numbers {
    const std::uint8_t* data;
    std::size_t size;

    std::uint32_t u8(std::uint64_t at) const noexcept { return at < size ? data[static_cast<std::size_t>(at)] : 0; }
    std::uint32_t u16(std::uint64_t at) const noexcept { return u8(at) << 8 | u8(at + 1); }
    std::uint32_t u32(std::uint64_t at) const noexcept { return u16(at) << 16 | u16(at + 2); }
};

// Is all of a TrueType font inside of the file, and does no small file unpack to a huge one? C looks only when it saves,
// and only at what the text needs. A font without a readable list of tables, or without a table, is left to C, which has
// an error for that.
inline bool wholeFont(Numbers f) noexcept
{
    const std::uint32_t tables = f.u16(4);
    constexpr std::uint64_t none = ~std::uint64_t{0};
    const auto table = [&](const char* tag) {
        for (std::uint64_t i = 12; i < 12 + std::uint64_t{16} * tables; i += 16)
            if (f.u8(i) == std::uint32_t(tag[0]) && f.u8(i + 1) == std::uint32_t(tag[1]) &&
                f.u8(i + 2) == std::uint32_t(tag[2]) && f.u8(i + 3) == std::uint32_t(tag[3]))
                return std::uint64_t{f.u32(i + 8)};
        return none;
    };
    for (const char* const needed : {"head", "maxp", "loca", "glyf", "name"})
        if (table(needed) == none)
            return true;
    for (std::uint64_t i = 12; i < 12 + std::uint64_t{16} * tables; i += 16)
        if (std::uint64_t{f.u32(i + 8)} + f.u32(i + 12) > f.size)
            return false;

    const std::uint64_t loca = table("loca"), glyf = table("glyf"), name = table("name");
    const std::uint32_t glyphs = f.u16(table("maxp") + 4);
    const bool words = f.u16(table("head") + 50) == 0;
    std::uint64_t last = 0;
    for (std::uint64_t i = 0; i <= glyphs; ++i) { // each glyph ends where the next one starts
        const std::uint64_t at = words ? f.u16(loca + 2 * i) * 2 : f.u32(loca + 4 * i);
        if (at < last || glyf + at > f.size)
            return false;
        last = at;
    }
    std::uint64_t text = 0; // of all names, which may lie on top of each other
    for (std::uint64_t i = 0, n = f.u16(name + 2); i < n; ++i)
        text += f.u16(name + 6 + 12 * i + 8);
    return text <= (std::uint64_t{16} << 20);
}

// Does a JPEG file go on to its end mark? C looks only for the size of the image.
inline bool wholeJpeg(Numbers f) noexcept
{
    std::uint64_t i = 2;
    while (f.u8(i) == 0xFF && f.u8(i + 1) != 0xDA) // over the segments, a small image may be in one of them
        i += 2 + std::uint64_t{f.u16(i + 2)};
    for (; i + 1 < f.size; ++i)
        if (f.u16(i) == 0xFFD9)
            return true;
    return false;
}

struct Close {
    void operator()(std::FILE* f) const noexcept { std::fclose(f); }
};
using File = std::unique_ptr<std::FILE, Close>;

// Null with errno on an error. The path is not converted to a narrow string on Windows, so any letters work.
inline File openFile(const std::filesystem::path& path, bool write)
{
    if (path.native().find(std::filesystem::path::value_type()) != std::filesystem::path::string_type::npos) {
        errno = EINVAL; // C would stop at the NUL and open another file
        return {};
    }
#ifdef _WIN32
    return File(_wfsopen(path.c_str(), write ? L"wb" : L"rb", write ? _SH_DENYWR : _SH_DENYNO));
#else
    return File(std::fopen(path.c_str(), write ? "wb" : "rb"));
#endif
}
inline std::error_code lastError() { return {errno ? errno : EIO, std::generic_category()}; }

} // namespace detail_shared

// Lines and curves to draw with Page::draw(): Path().moveTo({10, 10}).lineTo({50, 80}).close().
class Path {
public:
    // Starts a new part of the path. The first step must be this one.
    Path& moveTo(Point to) { return add('m', {to, {}, {}}); }
    Path& lineTo(Point to) { return add('l', {to, {}, {}}); }
    // A cubic Bezier curve to `to`. It leaves towards `control1` and arrives from `control2`.
    Path& curveTo(Point control1, Point control2, Point to) { return add('c', {control1, control2, to}); }
    // A straight line back to the last moveTo().
    Path& close() { return add('h', {}); }

    struct Step {
        char kind;
        std::array<Point, 3> p;
    };
    const std::vector<Step>& steps() const noexcept { return steps_; }

private:
    Path& add(char kind, std::array<Point, 3> p)
    {
        steps_.push_back({kind, p});
        return *this;
    }

    std::vector<Step> steps_;
};

} // namespace haru

// C++23: std::expected and std::span. Older: the header-only tl::expected and span-lite (which
// itself uses std::span in C++20), fetched by CMake and installed next to this header.
// Each variant opens its own inline namespace, so a program mixing C++17 and C++23 targets gets
// distinct symbols instead of one inline function name with two different return types.
#if __has_include(<version>)
#include <version>
#endif
#if defined(__cpp_lib_expected) && __cpp_lib_expected >= 202202L
#include <expected>
#include <span>
namespace haru { inline namespace cxx23 {
using std::expected;
using std::span;
using std::unexpected;
#else
#include <nonstd/span.hpp>
#include <tl/expected.hpp>
namespace haru { inline namespace cxx17 {
using nonstd::span;
using tl::expected;
using tl::unexpected;
#endif

template <class T>
using Result = expected<T, Error>;

// What a call without a value gives: a Result<void> that may be ignored, because save() reports the error anyway.
// A type of its own, since expected itself is [[nodiscard]] in C++17 and in newer standard libraries.
struct Status : Result<void> {
    Status(Result<void> r) : Result<void>(std::move(r)) {}
    Status(unexpected<Error> e) : Result<void>(std::move(e)) {}
};

// The exception API for every function: throws std::system_error(code, message). what() ends with code.message(), so
// that text is taken off the end of message.
template <class T>
T orThrow(Result<T> r)
{
    if (!r) {
        const Error& e = r.error();
        const std::string text = e.code.message();
        if (e.message == text)
            throw std::system_error(e.code);
        if (const std::size_t n = e.message.size(), t = text.size() + 2;
            n > t && e.message.compare(n - t, t, ": " + text) == 0)
            throw std::system_error(e.code, e.message.substr(0, n - t));
        throw std::system_error(e.code, e.message);
    }
    if constexpr (!std::is_void_v<T>)
        return std::move(*r);
}

// The bytes of a font or an image: a std::string, std::string_view or literal (without the NUL at its end), a std::vector,
// std::array or span of std::uint8_t. Does not own the bytes: like a std::string_view, it is for parameters.
class Input : public span<const std::uint8_t> {
    using Span = span<const std::uint8_t>;

public:
    Input() = default;

    template <class T, std::enable_if_t<std::is_convertible_v<const T&, Span>, int> = 0>
    Input(const T& data) : Span(data)
    {
    }

    // Classes only. Not a char*: in f(p, n) the size n would be taken for the next parameter. Say
    // std::string_view(p, n).
    template <class T, std::enable_if_t<std::is_class_v<T> && !std::is_convertible_v<const T&, Span> &&
                                            std::is_convertible_v<const T&, std::string_view>, int> = 0>
    Input(const T& text)
        : Span(reinterpret_cast<const std::uint8_t*>(std::string_view(text).data()), std::string_view(text).size())
    {
    }

    // A literal or a constant array: all of it, but for one NUL at its end. A NUL inside is data.
    template <std::size_t N>
    Input(const char (&text)[N]) : Input(std::string_view(text, text[N - 1] == '\0' ? N - 1 : N))
    {
    }

    // A buffer, not text: say how much of it is data, std::string_view(buf, n).
    template <std::size_t N>
    Input(char (&)[N]) = delete;

    // {pointer, size} and {first, last}, as for a span.
    template <class It, std::enable_if_t<std::is_constructible_v<Span, It, std::size_t>, int> = 0>
    Input(It first, std::size_t size) : Span(first, size)
    {
    }
    template <class It, class End,
              std::enable_if_t<!std::is_integral_v<End> && std::is_constructible_v<Span, It, End>, int> = 0>
    Input(It first, End last) : Span(first, last)
    {
    }
};

namespace detail {

using namespace detail_shared;

inline unexpected<Error> fail(std::error_code e) { return unexpected<Error>(Error{e, e.message()}); }
inline unexpected<Error> fail(std::error_code e, std::string why) { return unexpected<Error>(Error{e, std::move(why)}); }
inline unexpected<Error> invalid(const char* why) { return fail(std::make_error_code(std::errc::invalid_argument), why); }

// The error that C has kept in the document. It is taken out: with an error in the document C ignores all later calls.
inline Result<void> takeError(HPDF_Doc doc)
{
    const HPDF_STATUS code = HPDF_GetError(doc), more = HPDF_GetErrorDetail(doc);
    HPDF_ResetError(doc);
    if (code == HPDF_OK)
        return {};
    const std::error_code e = static_cast<errc>(code);
    return fail(e, more ? e.message() + " (detail " + std::to_string(more) + ")" : e.message());
}

// Keeps the error of a failed call for save().
inline void keep(State& state, const Error& e)
{
    if (!state.error)
        state.error = e;
    ++state.failed;
}

inline Result<void> alive(const std::shared_ptr<State>& state)
{
    if (!state)
        return invalid("the object was moved from");
    if (!state->doc)
        return invalid("the document is already saved or gone");
    return {};
}

// Can the document take a call? If C has an error from a call that was not made through this wrapper, that comes back,
// and stays for save(): what that call should have drawn is missing.
inline Result<void> ready(const std::shared_ptr<State>& state)
{
    if (auto r = alive(state); !r)
        return r;
    auto r = takeError(state->doc);
    if (!r)
        keep(*state, r.error());
    return r;
}

// Makes a call that gives no value. An error gets the number of the page (0: none) and stays for save().
template <class Call>
Status run(const std::shared_ptr<State>& state, std::size_t page, Call call)
{
    Result<void> r = alive(state);
    if (r)
        r = takeError(state->doc); // as in ready(), but with the number of the page
    if (r)
        r = call();
    if (!r && state) {
        if (state->doc)
            HPDF_ResetError(state->doc); // C may have one more, that would come back from the next call
        if (page != 0)
            r.error().message = "page " + std::to_string(page) + ": " + r.error().message;
        keep(*state, r.error());
    }
    return r;
}

inline std::string name(std::uint32_t c)
{
    char text[16];
    std::snprintf(text, sizeof text, "U+%04X", static_cast<unsigned>(c));
    return text;
}

// A text for C, which would cut it at a NUL, take any bytes, and write a space for a character over U+FFFF.
inline Result<std::string> checked(std::string_view text, std::uint32_t last = 0xFFFF)
{
    if (text.size() > 0x0FFFFFFF)
        return fail(errc::string_out_of_range);
    for (std::size_t i = 0; i < text.size();) {
        const std::uint32_t c = next(text, i);
        if (c == ~0u)
            return fail(std::make_error_code(std::errc::illegal_byte_sequence), "the text is not valid UTF-8");
        if (c == 0 || c > last)
            return fail(errc::missing_character, "libharu cannot write the character " + name(c));
    }
    return std::string(text);
}

// What the document had before a call. When that fails, all that it has added goes: C would leave half of an object in
// the file, and the name of a damaged font taken.
class Mark {
public:
    explicit Mark(HPDF_Doc doc) noexcept
        : doc_(doc), objects_(doc->xref->entries->count), fonts_(doc->fontdef_list->count)
    {
    }

    void rollBack() const noexcept
    {
        const HPDF_List objects = doc_->xref->entries, fonts = doc_->fontdef_list;
        while (objects->count > objects_) {
            const auto entry = static_cast<HPDF_XrefEntry>(HPDF_List_RemoveByIndex(objects, objects->count - 1));
            HPDF_Obj_ForceFree(doc_->mmgr, entry->obj);
            HPDF_FreeMem(doc_->mmgr, entry);
        }
        while (fonts->count > fonts_)
            HPDF_FontDef_Free(static_cast<HPDF_FontDef>(HPDF_List_RemoveByIndex(fonts, fonts->count - 1)));
    }

private:
    HPDF_Doc doc_;
    HPDF_UINT objects_, fonts_;
};

inline Result<Bytes> readFile(const std::filesystem::path& path)
{
    errno = 0;
    const File f = openFile(path, false);
    if (!f)
        return fail(lastError());
    constexpr std::size_t piece = 65536;
    Bytes data;
    for (std::size_t got = piece; got == piece;) {
        const std::size_t used = data.size();
        if (used > 0x7FFFFFFF)
            return fail(std::make_error_code(std::errc::file_too_large));
        data.resize(used + piece);
        got = std::fread(data.data() + used, 1, piece, f.get());
        data.resize(used + got);
    }
    if (std::ferror(f.get()))
        return fail(lastError());
    return data;
}

// A piece of text in one encoding, as C takes it.
struct Run {
    std::size_t encoding; // an index of `encodings`, only for the standard fonts
    std::string bytes;
    double width; // in 1/1000 of the font size
};

} // namespace detail

// A font of one document. A cheap handle to copy; it may outlive the document, every call is an error then.
// A Font of another document is an error in the call that gets it.
class Font {
public:
    // How wide Page::text() draws the text, in points.
    // Errors: those of Page::text(), but they do not stop save().
    Result<double> width(double size, std::string_view text) const
    {
        if (auto r = detail::ready(state_); !r)
            return unexpected<Error>(r.error());
        if (!validSize(size))
            return detail::fail(errc::page_invalid_font_size);
        const auto all = runs(text);
        HPDF_ResetError(state_->doc); // C may have one more, about a glyph
        if (!all)
            return unexpected<Error>(all.error());
        return widthOf(*all) * size / 1000;
    }

    // For the C functions that are not wrapped: a font that takes UTF-8. NULL for a StandardFont, which C has only in
    // single-byte encodings, and when the document is saved or gone.
    HPDF_Font handle() const noexcept { return state_ && state_->doc ? utf8_ : nullptr; }

private:
    friend class Document;
    friend class Page;
    Font(std::shared_ptr<detail::State> state, HPDF_FontDef def, HPDF_Font utf8) noexcept
        : state_(std::move(state)), def_(def), utf8_(utf8)
    {
    }

    static bool validSize(double size) noexcept { return size > 0.001 && size <= HPDF_MAX_FONTSIZE; }

    static double widthOf(const std::vector<detail::Run>& runs) noexcept
    {
        double w = 0;
        for (const detail::Run& r : runs)
            w += r.width;
        return w;
    }

    // The width of a character in 1/1000 of the font size, or nothing when the font does not have it.
    std::optional<double> advance(std::uint32_t c) const noexcept
    {
        if (c < 0x20 || c >= 0xFFFF) // some fonts have a glyph for a NUL, where C ends the text, or for a tab
            return {};
        const auto unicode = static_cast<HPDF_UNICODE>(c);
        if (utf8_) {
            const HPDF_UINT16 glyph = HPDF_TTFontDef_GetGlyphid(def_, unicode);
            if (glyph == 0 || glyph >= static_cast<HPDF_TTFontDefAttr>(def_->attr)->num_glyphs)
                return {};
            return HPDF_TTFontDef_GetCharWidth(def_, unicode);
        }
        // Not HPDF_Type1FontDef_GetWidth(): that gives the width of a space for what the font does not have.
        const auto a = static_cast<HPDF_Type1FontDefAttr>(def_->attr);
        for (HPDF_UINT i = 0; i < a->widths_count; ++i)
            if (a->widths[i].unicode == unicode && encodable(c))
                return a->widths[i].width;
        return {};
    }

    // The byte for a character in an encoding, 0 if there is none.
    std::uint8_t byteOf(std::uint32_t c, std::size_t encoding) const noexcept
    {
        const HPDF_UNICODE* map = state_->encoders[encoding]->unicode_map;
        if (c >= 32 && c < 256 && map[c] == c)
            return static_cast<std::uint8_t>(c);
        for (unsigned b = 32; b < 256; ++b)
            if (map[b] == c)
                return static_cast<std::uint8_t>(b);
        return 0;
    }

    bool encodable(std::uint32_t c) const noexcept
    {
        for (std::size_t e = 0; e < detail::encodings.size(); ++e)
            if (byteOf(c, e) != 0)
                return true;
        return false;
    }

    // As detail::next(), but a no-break space becomes a space in a font without one, as the standard fonts are. These
    // have the Romanian t with a comma only under its old number, U+0163, and some readers draw it with a cedilla.
    std::uint32_t next(std::string_view text, std::size_t& i) const noexcept
    {
        const std::uint32_t c = detail::next(text, i);
        if (!utf8_ && (c == 0x21A || c == 0x21B))
            return c - 0x21A + 0x162;
        return c == 0xA0 && !advance(c) ? U' ' : c;
    }

    // The error for a character that advance() does not know.
    static unexpected<Error> missing(std::uint32_t c)
    {
        if (c == ~0u)
            return detail::fail(std::make_error_code(std::errc::illegal_byte_sequence), "the text is not valid UTF-8");
        return detail::fail(errc::missing_character, "the font does not have the character " + detail::name(c));
    }

    // The text for C. A standard font may need more than one encoding for it.
    Result<std::vector<detail::Run>> runs(std::string_view text) const
    {
        std::vector<detail::Run> all;
        if (text.size() > 0x0FFFFFFF)
            return detail::fail(errc::string_out_of_range);
        for (std::size_t i = 0; i < text.size();) {
            const std::size_t begin = i;
            const std::uint32_t c = next(text, i);
            const auto w = advance(c);
            if (!w)
                return missing(c);
            if (all.empty() || (!utf8_ && byteOf(c, all.back().encoding) == 0))
                all.push_back({utf8_ ? 0 : longest(text.substr(begin)), {}, 0});
            detail::Run& r = all.back();
            if (!utf8_)
                r.bytes += static_cast<char>(byteOf(c, r.encoding));
            else if (c == ' ')
                r.bytes += ' ';
            else
                r.bytes.append(text, begin, i - begin);
            r.width += *w;
        }
        if (auto r = detail::takeError(state_->doc); !r) // C has looked at the glyphs, and one was damaged
            return unexpected<Error>(r.error());
        if (utf8_ && !all.empty() && all[0].width == 0)
            return detail::fail(errc::missing_character, "the text has no width in this font, C would not draw it");
        return all;
    }

    // The encoding that takes the most characters from the start of the text.
    std::size_t longest(std::string_view text) const noexcept
    {
        std::size_t best = 0, length = 0;
        for (std::size_t e = 0; e < detail::encodings.size(); ++e) {
            std::size_t n = 0;
            for (std::size_t i = 0; i < text.size() && byteOf(next(text, i), e) != 0;)
                n = i;
            if (n > length) {
                best = e;
                length = n;
            }
        }
        return best;
    }

    // Takes one line off the start of the text: up to a line feed, or as many words as fit in the width, or a part of
    // the first word when it does not fit. `end` is where the last word that fits ends, `word` where the next one starts.
    Result<std::string_view> takeLine(std::string_view& text, double width) const
    {
        const auto cut = [&text](std::size_t length, std::size_t rest) {
            std::string_view line = text.substr(0, length);
            while (!line.empty() && line.back() == ' ')
                line.remove_suffix(1);
            text.remove_prefix(rest);
            return line;
        };
        double w = 0;
        for (std::size_t i = 0, end = text.npos, word = 0; i < text.size();) {
            const std::size_t begin = i;
            std::uint32_t c = next(text, i);
            if (c == '\r' && i < text.size() && text[i] == '\n')
                c = static_cast<std::uint32_t>(text[i++]);
            if (c == '\n')
                return cut(begin, i);
            const auto a = advance(c);
            if (!a)
                return missing(c);
            w += *a;
            if (text[begin] == ' ') { // may hang over the edge
                end = begin;
                word = i;
            } else if (w > width) {
                if (begin == 0)
                    return detail::fail(errc::page_insufficient_space);
                return end != text.npos ? cut(end, word) : cut(begin, begin);
            }
        }
        return cut(text.size(), text.size());
    }

    // What C calls a font.
    HPDF_Font object(const detail::Run& r) const noexcept
    {
        return utf8_ ? utf8_ : HPDF_GetFont(state_->doc, def_->base_font, detail::encodings[r.encoding]);
    }

    std::shared_ptr<detail::State> state_;
    HPDF_FontDef def_;
    HPDF_Font utf8_; // NULL for a standard font
};

// A PNG or JPEG image of one document, to be drawn as often as needed. A cheap handle to copy, as Font.
class Image {
public:
    int width() const noexcept { return width_; } // in pixels
    int height() const noexcept { return height_; }

    // For the C functions that are not wrapped. NULL when the document is saved or gone.
    HPDF_Image handle() const noexcept { return state_ && state_->doc ? image_ : nullptr; }

private:
    friend class Document;
    friend class Page;
    Image(std::shared_ptr<detail::State> state, HPDF_Image image) noexcept
        : state_(std::move(state)), image_(image), width_(static_cast<int>(HPDF_Image_GetWidth(image))),
          height_(static_cast<int>(HPDF_Image_GetHeight(image)))
    {
    }

    std::shared_ptr<detail::State> state_;
    HPDF_Image image_;
    int width_, height_;
};

// One page of a Document. A cheap handle to copy; it may outlive the document, every call is an error then.
// The result of a call may be ignored: Document::save() reports the first error and writes no file. A call that fails
// draws nothing. What is drawn later covers what is under it.
// Errors of all calls: real_out_of_range (NaN, or a number over 1000000).
class Page {
public:
    double width() const noexcept { return width_; }
    double height() const noexcept { return height_; }

    // Draws one line of text in the fill color. `at` is the left end of the baseline.
    // Errors: missing_character (the font does not have it; line feeds and tabs are such characters too),
    // std::errc::illegal_byte_sequence (not UTF-8), page_invalid_font_size (not over 0 and up to 600),
    // page_invalid_font (a font of another document), string_out_of_range (256 MB).
    Status text(const Font& font, double size, Point at, std::string_view text)
    {
        return run({at.x, at.y}, [&]() -> Result<void> {
            if (auto r = usable(font, size); !r)
                return r;
            const auto runs = font.runs(text);
            if (!runs)
                return unexpected<Error>(runs.error());
            show(font, size, at, *runs);
            return {};
        });
    }

    // Draws text in lines from the top of the rectangle, and gives back the rest that did not fit, for the next page or
    // column. A line breaks at spaces and at line feeds; a word wider than the rectangle is broken where the line is
    // full. The baselines are lineHeight * size apart.
    // Errors: page_insufficient_space (not even one line fits), page_out_of_range (lineHeight) and those of text().
    [[nodiscard]] Result<std::string_view> textBox(const Font& font, double size, const Rect& box, std::string_view text,
                                                   Align align = Align::Left, double lineHeight = 1.2)
    {
        const std::size_t length = text.size();
        const Status r = run({box.x, box.y, box.width, box.height}, [&]() -> Result<void> {
            if (auto ok = usable(font, size); !ok)
                return ok;
            if (!(lineHeight >= 0.01 && lineHeight <= 100))
                return detail::fail(errc::page_out_of_range, "the line height is not in 0.01..100");
            struct Line {
                Point at;
                std::vector<detail::Run> runs;
            };
            std::vector<Line> lines;
            constexpr double rounding = 0.01;
            const double ascent = font.def_->ascent * size / 1000, descent = font.def_->descent * size / 1000;
            for (double y = box.y + box.height - ascent; !text.empty() && y + descent >= box.y - rounding;
                 y -= lineHeight * size) {
                const auto line = font.takeLine(text, box.width * 1000 / size + rounding);
                if (!line)
                    return unexpected<Error>(line.error());
                auto runs = font.runs(*line);
                if (!runs)
                    return unexpected<Error>(runs.error());
                const double space = box.width - Font::widthOf(*runs) * size / 1000;
                const double left = align == Align::Left ? 0 : align == Align::Center ? space / 2 : space;
                lines.push_back({{box.x + left, y}, std::move(*runs)});
            }
            if (lines.empty() && length != 0)
                return detail::fail(errc::page_insufficient_space);
            for (const Line& line : lines)
                show(font, size, line.at, line.runs);
            return {};
        });
        if (!r)
            return unexpected<Error>(r.error());
        return text;
    }

    // Colors are 0xRRGGBB, black at the start of each page. Errors: page_out_of_range.
    Status setFillColor(std::uint32_t rgb) // of text too
    {
        return run({}, [&] { return color(rgb, HPDF_Page_SetRGBFill); });
    }
    Status setStrokeColor(std::uint32_t rgb)
    {
        return run({}, [&] { return color(rgb, HPDF_Page_SetRGBStroke); });
    }

    // In points, 1 at the start of each page. 0 is the thinnest line that the printer or screen can draw.
    // Errors: page_out_of_range (below 0).
    Status setLineWidth(double width)
    {
        return run({width}, [&]() -> Result<void> {
            HPDF_Page_SetLineWidth(page_, detail::real(width));
            return {};
        });
    }

    Status line(Point from, Point to) { return draw(Path().moveTo(from).lineTo(to)); }

    Status rectangle(const Rect& r, Paint how = Paint::Stroke)
    {
        return run({r.x, r.y, r.width, r.height}, [&]() -> Result<void> {
            HPDF_Page_Rectangle(page_, detail::real(r.x), detail::real(r.y), detail::real(r.width),
                                detail::real(r.height));
            return paint(how);
        });
    }

    Status circle(Point center, double radius, Paint how = Paint::Stroke)
    {
        return run({center.x, center.y, radius}, [&]() -> Result<void> {
            HPDF_Page_Circle(page_, detail::real(center.x), detail::real(center.y), detail::real(radius));
            return paint(how);
        });
    }

    // Errors: page_invalid_gmode (the path is empty or does not start with moveTo()).
    Status draw(const Path& path, Paint how = Paint::Stroke)
    {
        return run({}, [&]() -> Result<void> {
            if (path.steps().empty() || path.steps()[0].kind != 'm')
                return detail::fail(errc::page_invalid_gmode, "a path has to start with moveTo()");
            for (const Path::Step& s : path.steps())
                for (const Point& p : s.p)
                    if (!detail::usable({p.x, p.y}))
                        return detail::fail(errc::real_out_of_range);
            for (const Path::Step& s : path.steps()) {
                const auto x = [&s](std::size_t i) { return detail::real(s.p[i].x); };
                const auto y = [&s](std::size_t i) { return detail::real(s.p[i].y); };
                switch (s.kind) {
                case 'm': HPDF_Page_MoveTo(page_, x(0), y(0)); break;
                case 'l': HPDF_Page_LineTo(page_, x(0), y(0)); break;
                case 'c': HPDF_Page_CurveTo(page_, x(0), y(0), x(1), y(1), x(2), y(2)); break;
                default: HPDF_Page_ClosePath(page_);
                }
            }
            return paint(how);
        });
    }

    // Stretches the image to the rectangle. Errors: page_invalid_xobject (an image of another document).
    Status drawImage(const Image& image, const Rect& r)
    {
        return run({r.x, r.y, r.width, r.height}, [&]() -> Result<void> {
            if (image.state_ != state_)
                return detail::fail(errc::page_invalid_xobject);
            HPDF_Page_DrawImage(page_, image.image_, detail::real(r.x), detail::real(r.y), detail::real(r.width),
                                detail::real(r.height));
            return {};
        });
    }

    // Makes the rectangle open a web page when it is clicked. Nothing is drawn. Characters that an address cannot have
    // (spaces, Polish letters) are written as %XX, as browsers do.
    // Errors: invalid_uri (empty), std::errc::illegal_byte_sequence (not UTF-8), missing_character (a NUL).
    Status link(const Rect& r, std::string_view url)
    {
        return run({r.x, r.y, r.width, r.height}, [&]() -> Result<void> {
            if (auto ok = detail::checked(url, 0x10FFFF); !ok)
                return unexpected<Error>(ok.error());
            std::string address;
            for (const char c : url) {
                const auto b = static_cast<unsigned char>(c);
                if (b > 0x20 && b < 0x7F) {
                    address += c;
                } else {
                    address += '%';
                    address += "0123456789ABCDEF"[b >> 4];
                    address += "0123456789ABCDEF"[b & 15];
                }
            }
            const HPDF_Rect area = {detail::real(r.x), detail::real(r.y), detail::real(r.x + r.width),
                                    detail::real(r.y + r.height)};
            if (const HPDF_Annotation a = HPDF_Page_CreateURILinkAnnot(page_, area, address.c_str()))
                HPDF_LinkAnnot_SetBorderStyle(a, 0, 0, 0); // else readers draw a black frame
            return {};
        });
    }

    // For the C functions that are not wrapped: HPDF_Page_SetDash(page.handle(), ...). An error of theirs comes back
    // from the next call here. NULL when the document is saved or gone.
    HPDF_Page handle() const noexcept { return state_ && state_->doc ? page_ : nullptr; }

private:
    friend class Document;
    Page(std::shared_ptr<detail::State> state, HPDF_Page page, std::size_t number) noexcept
        : state_(std::move(state)), page_(page), number_(number), width_(HPDF_Page_GetWidth(page)),
          height_(HPDF_Page_GetHeight(page))
    {
    }

    template <class Call>
    Status run(std::initializer_list<double> numbers, Call call)
    {
        return detail::run(state_, number_, [&]() -> Result<void> {
            if (!detail::usable(numbers))
                return detail::fail(errc::real_out_of_range);
            if (HPDF_Page_GetGMode(page_) != HPDF_GMODE_PAGE_DESCRIPTION)
                return detail::fail(errc::page_invalid_gmode, "a text or a path was begun with a C function and not ended");
            if (auto r = call(); !r)
                return r;
            return detail::takeError(state_->doc);
        });
    }

    Result<void> usable(const Font& font, double size) const
    {
        if (font.state_ != state_)
            return detail::fail(errc::page_invalid_font);
        if (!Font::validSize(size))
            return detail::fail(errc::page_invalid_font_size);
        return {};
    }

    void show(const Font& font, double size, Point at, const std::vector<detail::Run>& runs)
    {
        if (runs.empty())
            return;
        HPDF_Page_BeginText(page_);
        HPDF_Page_MoveTextPos(page_, detail::real(at.x), detail::real(at.y));
        for (const detail::Run& r : runs) {
            const HPDF_Font f = font.object(r);
            const HPDF_REAL points = static_cast<HPDF_REAL>(size);
            if (HPDF_Page_GetCurrentFont(page_) != f || HPDF_Page_GetCurrentFontSize(page_) != points)
                HPDF_Page_SetFontAndSize(page_, f, points);
            HPDF_Page_ShowText(page_, r.bytes.c_str());
        }
        HPDF_Page_EndText(page_);
    }

    template <class Set>
    Result<void> color(std::uint32_t rgb, Set set)
    {
        if (rgb > 0xFFFFFF)
            return detail::fail(errc::page_out_of_range, "a color is not 0xRRGGBB");
        const auto part = [rgb](int shift) { return static_cast<HPDF_REAL>(rgb >> shift & 0xFF) / 255; };
        set(page_, part(16), part(8), part(0));
        return {};
    }

    Result<void> paint(Paint how)
    {
        switch (how) {
        case Paint::Stroke: HPDF_Page_Stroke(page_); break;
        case Paint::Fill: HPDF_Page_Fill(page_); break;
        case Paint::FillAndStroke: HPDF_Page_FillStroke(page_); break;
        }
        return {};
    }

    std::shared_ptr<detail::State> state_;
    HPDF_Page page_;
    std::size_t number_; // from 1
    double width_, height_;
};

// Owns a HPDF_Doc; move-only. All of it is in memory, and without save() there is no file, so a program that fails
// halfway leaves none. One document with its pages, fonts and images must not be used from two threads at the same time.
class Document {
public:
    // Compression makes the pages, fonts and PNG images smaller; without it a PDF is easier to look into.
    static Result<Document> create(Compression compression = Compression::On)
    {
        auto state = std::make_shared<detail::State>();
        const HPDF_Doc doc = state->doc = HPDF_New(nullptr, nullptr);
        if (!doc)
            return detail::fail(errc::failed_to_alloc_mem);
        HPDF_SetCompressionMode(doc, static_cast<HPDF_UINT>(compression));
        HPDF_UseUTFEncodings(doc);
        for (std::size_t i = 0; i < detail::encodings.size(); ++i)
            if (const HPDF_Encoder e = HPDF_GetEncoder(doc, detail::encodings[i]))
                state->encoders[i] = static_cast<HPDF_BasicEncoderAttr>(e->attr);
        if (auto r = detail::takeError(doc); !r)
            return unexpected<Error>(r.error());
        return Document(std::move(state));
    }

    Document(Document&&) noexcept = default;
    Document& operator=(Document&& other) noexcept
    {
        if (this != &other) {
            if (state_)
                state_->discard();
            state_ = std::move(other.state_);
        }
        return *this;
    }
    ~Document()
    {
        if (state_)
            state_->discard(); // the Pages, Fonts and Images that are left get an error from now on
    }

    Result<Page> addPage(Paper paper = Paper::A4, Orientation orientation = Orientation::Portrait)
    {
        return addPage([&](HPDF_Page p) {
            HPDF_Page_SetSize(p, static_cast<HPDF_PageSizes>(paper), static_cast<HPDF_PageDirection>(orientation));
        });
    }

    // Errors: page_invalid_size (a side not in 3..14400 points).
    Result<Page> addPage(double width, double height)
    {
        for (const double side : {width, height})
            if (!(side >= HPDF_MIN_PAGE_SIZE && side <= HPDF_MAX_PAGE_SIZE))
                return detail::fail(errc::page_invalid_size);
        return addPage([&](HPDF_Page p) {
            HPDF_Page_SetWidth(p, static_cast<HPDF_REAL>(width));
            HPDF_Page_SetHeight(p, static_cast<HPDF_REAL>(height));
        });
    }

    // Errors: font_exists (a loaded TrueType font has the name of this one).
    Result<Font> font(StandardFont which)
    {
        static constexpr const char* names[] = {"Helvetica",         "Helvetica-Bold",   "Helvetica-Oblique",
                                                "Helvetica-BoldOblique", "Times-Roman",  "Times-Bold",
                                                "Times-Italic",      "Times-BoldItalic", "Courier",
                                                "Courier-Bold",      "Courier-Oblique",  "Courier-BoldOblique"};
        if (auto r = detail::ready(state_); !r)
            return unexpected<Error>(r.error());
        const HPDF_FontDef def = HPDF_GetFontDef(state_->doc, names[static_cast<std::size_t>(which)]);
        if (auto r = detail::takeError(state_->doc); !r)
            return unexpected<Error>(r.error());
        if (def->type != HPDF_FONTDEF_TYPE_TYPE1)
            return detail::fail(errc::font_exists);
        return Font(state_, def, nullptr);
    }

    // A TrueType font (.ttf, not .ttc and not .otf with CFF outlines). It gets into the PDF, with only the characters
    // that are used. Loading the same font again gives the same one.
    // Errors: ttf_missing_table, ttf_invalid_format, stream_eof (not such a font, or damaged),
    // ttf_cannot_embedding_font (the font forbids it), font_exists (a different font with the same name is loaded).
    Result<Font> loadFont(Input ttf)
    {
        if (auto r = detail::ready(state_); !r)
            return unexpected<Error>(r.error());
        const HPDF_Doc doc = state_->doc;
        if (ttf.size() > 0x7FFFFFFF)
            return detail::fail(std::make_error_code(std::errc::file_too_large));
        if (!detail::wholeFont({ttf.data(), ttf.size()}))
            return detail::fail(errc::ttf_invalid_format, "the font is damaged: a part of it is missing");
        const detail::Mark before(doc);
        HPDF_FontDef def = nullptr;
        HPDF_Font font = nullptr;
        const char* const name = HPDF_LoadTTFontFromMemory(doc, ttf.data(), static_cast<HPDF_UINT>(ttf.size()), HPDF_TRUE);
        auto r = detail::takeError(doc);
        if (r && !name) // C has no error for some fonts that end too early
            r = detail::fail(errc::ttf_invalid_format);
        if (r && !same(def = HPDF_Doc_FindFontDef(doc, name), ttf)) // C goes on with the font that is there
            r = detail::fail(errc::font_exists);
        if (r) {
            font = HPDF_GetFont(doc, name, "UTF-8");
            r = detail::takeError(doc);
        }
        if (r && !font) // without it the Font would be taken for a standard one
            r = detail::fail(errc::ttf_invalid_format);
        if (!r) {
            before.rollBack();
            return unexpected<Error>(r.error());
        }
        return Font(state_, def, font);
    }
    // Also the std::errc of the file: no_such_file_or_directory, permission_denied, ...
    Result<Font> loadFontFile(const std::filesystem::path& path)
    {
        const auto file = detail::readFile(path);
        return file ? loadFont(*file) : Result<Font>(unexpected<Error>(file.error()));
    }

    // A PNG or JPEG file. JPEG goes into the PDF as it is, without a look at the pixels. A PNG with 16 bits a color is
    // cut to 8 bits, one with transparent parts stays transparent.
    // Errors: invalid_image (neither PNG nor JPEG, or a PNG with over 268 million pixels), libpng_error,
    // invalid_jpeg_data, stream_eof (damaged), unsupported_jpeg_format (also 12 bits a color).
    Result<Image> loadImage(Input file)
    {
        if (auto r = detail::ready(state_); !r)
            return unexpected<Error>(r.error());
        const HPDF_Doc doc = state_->doc;
        if (file.size() > 0x7FFFFFFF)
            return detail::fail(std::make_error_code(std::errc::file_too_large));
        const detail::Numbers f = {file.data(), file.size()};
        const bool png = f.u32(0) == 0x89504E47;
        if (!png && f.u16(0) != 0xFFD8)
            return detail::fail(errc::invalid_image, "neither a PNG nor a JPEG file");
        const detail::Mark before(doc);
        const auto size = static_cast<HPDF_UINT>(file.size());
        const HPDF_Image image = png ? HPDF_LoadPngImageFromMem(doc, file.data(), size)
                                     : HPDF_LoadJpegImageFromMem(doc, file.data(), size);
        auto r = detail::takeError(doc);
        if (r && (!image || (!png && (!detail::wholeJpeg(f) || HPDF_Image_GetWidth(image) == 0 ||
                                      HPDF_Image_GetHeight(image) == 0))))
            r = detail::fail(png ? errc::invalid_png_image : errc::invalid_jpeg_data);
        if (r && !png && HPDF_Image_GetBitsPerComponent(image) != 8) // PDF allows only 8
            r = detail::fail(errc::unsupported_jpeg_format, "the JPEG file does not have 8 bits a color");
        if (!r) {
            before.rollBack();
            return unexpected<Error>(r.error());
        }
        return Image(state_, image);
    }
    // Also the std::errc of the file.
    Result<Image> loadImageFile(const std::filesystem::path& path)
    {
        const auto file = detail::readFile(path);
        return file ? loadImage(*file) : Result<Image>(unexpected<Error>(file.error()));
    }

    // Replaces all of them, so an empty text removes what an earlier call has set.
    // Errors: std::errc::illegal_byte_sequence (not UTF-8), missing_character (a NUL, or over U+FFFF like emoji).
    Status setInfo(const Info& info)
    {
        return detail::run(state_, 0, [&]() -> Result<void> {
            const struct {
                HPDF_InfoType type;
                const char* key; // of the same entry
                const std::string& text;
            } all[] = {{HPDF_INFO_TITLE, "Title", info.title},
                       {HPDF_INFO_AUTHOR, "Author", info.author},
                       {HPDF_INFO_SUBJECT, "Subject", info.subject},
                       {HPDF_INFO_KEYWORDS, "Keywords", info.keywords},
                       {HPDF_INFO_CREATOR, "Creator", info.creator}};
            for (const auto& a : all)
                if (auto r = detail::checked(a.text); !r)
                    return unexpected<Error>(r.error());
            HPDF_SetCurrentEncoder(state_->doc, "UTF-8");
            for (const auto& a : all) {
                if (a.text.empty())
                    HPDF_Dict_RemoveElement(state_->doc->info, a.key); // from an earlier setInfo()
                else
                    HPDF_SetInfoAttr(state_->doc, a.type, a.text.c_str());
            }
            return detail::takeError(state_->doc);
        });
    }

    // Encrypts the file. After an error save() writes nothing until another protect() has worked: clearError() does not
    // help, so that no file goes out without its password by mistake.
    // Errors: encrypt_invalid_password (over 32 characters or not ASCII, no owner password, or both are the same:
    // whoever opens the file would then have all rights).
    Status protect(const Protection& p)
    {
        Result<void> r = detail::ready(state_);
        if (r)
            r = encrypt(p);
        if (state_)
            state_->unprotected = r ? std::nullopt : std::optional<Error>(r.error());
        return r;
    }

    // An entry in the table of contents at the side of the reader's window. Level 0 is the top one, an entry of level 1
    // goes under the last one of level 0, and so on.
    // Errors: invalid_outline (the level above has no entry yet, or over 64 levels), invalid_page (a page of another
    // document) and those of setInfo() for the title.
    Status addBookmark(std::string_view title, const Page& page, int level = 0)
    {
        return detail::run(state_, 0, [&]() -> Result<void> {
            const auto text = detail::checked(title);
            if (!text)
                return unexpected<Error>(text.error());
            if (page.state_ != state_)
                return detail::fail(errc::invalid_page);
            std::vector<HPDF_Outline>& last = state_->bookmarks;
            if (level >= 64 || static_cast<std::size_t>(level) > last.size()) // C counts them by recursion
                return detail::fail(errc::invalid_outline);
            const auto i = static_cast<std::size_t>(level);
            const HPDF_Doc doc = state_->doc;
            const HPDF_Destination to = HPDF_Page_CreateDestination(page.page_);
            const HPDF_Outline entry =
                HPDF_CreateOutline(doc, i == 0 ? nullptr : last[i - 1], text->c_str(), HPDF_GetEncoder(doc, "UTF-8"));
            if (to && entry)
                HPDF_Outline_SetDestination(entry, to);
            if (auto r = detail::takeError(doc); !r)
                return r;
            last.resize(i);
            last.push_back(entry);
            return {};
        });
    }

    // Finishes the document and writes it to a file, over one that is there. The document takes no changes after that.
    // The first error of an earlier call that was not cleared comes back here, and the disk is not touched.
    // When the file cannot be written (std::errc: no such folder, open in another program...) the document stays finished
    // in memory and save() may be called again, also with another path. A file that cannot be opened keeps what it had;
    // when the disk gets full in the middle, it is left empty.
    // Errors: invalid_pages (no page), std::errc::file_too_large (over 2 GB, C writes a damaged file then).
    [[nodiscard]] Result<void> save(const std::filesystem::path& path)
    {
        if (auto r = finish(); !r)
            return r;
        errno = 0;
        detail::File f = detail::openFile(path, true);
        if (!f)
            return detail::fail(detail::lastError());
        const Bytes& data = state_->file;
        if (std::fwrite(data.data(), 1, data.size(), f.get()) == data.size() && std::fclose(f.release()) == 0)
            return {};
        const std::error_code e = detail::lastError();
        f.reset();
        std::error_code ignored;
        std::filesystem::resize_file(path, 0, ignored);
        return detail::fail(e);
    }

    // The same, to memory.
    [[nodiscard]] Result<Bytes> toBytes()
    {
        if (auto r = finish(); !r)
            return unexpected<Error>(r.error());
        return state_->file;
    }

    // Forgets one failed call that would stop save(): for a program that has just seen it and done something about it.
    // Another one, that nobody has seen, still stops save(). What stops it: calls that give a Status, textBox(), and C
    // functions called with a handle(). So a failed loadFont(), addPage() and the like does not need this.
    void clearError() noexcept
    {
        if (state_ && state_->failed != 0 && --state_->failed == 0)
            state_->error.reset();
    }

    // For the C functions that are not wrapped (do not free it). NULL when the document is saved or moved from.
    HPDF_Doc handle() const noexcept { return state_ ? state_->doc : nullptr; }

private:
    explicit Document(std::shared_ptr<detail::State> state) noexcept : state_(std::move(state)) {}

    template <class SetSize, std::enable_if_t<std::is_invocable_v<SetSize, HPDF_Page>, int> = 0>
    Result<Page> addPage(SetSize setSize)
    {
        if (auto r = detail::ready(state_); !r)
            return unexpected<Error>(r.error());
        const HPDF_Page page = HPDF_AddPage(state_->doc);
        if (page)
            setSize(page);
        if (auto r = detail::takeError(state_->doc); !r)
            return unexpected<Error>(r.error());
        return Page(state_, page, state_->doc->page_list->count);
    }

    Result<void> encrypt(const Protection& p)
    {
        for (const std::string* s : {&p.userPassword, &p.ownerPassword}) {
            bool ascii = s->size() <= HPDF_PASSWD_LEN; // C cuts it there
            for (const char c : *s)
                ascii = ascii && c >= ' ' && c <= '~';
            if (!ascii)
                return detail::fail(errc::encrypt_invalid_password,
                                    "a password has over 32 characters, or not only ASCII");
        }
        if (p.ownerPassword.empty() || p.ownerPassword == p.userPassword)
            return detail::fail(errc::encrypt_invalid_password,
                                "the owner password is empty or the same as the user password");
        // The bits of PDF 1.4, where C knows only the older ones. The reserved ones and reading aloud are always on.
        HPDF_UINT rights = 0xFFFFF2C0;
        rights |= p.print ? HPDF_ENABLE_PRINT | 0x800 : 0; // also in full quality
        rights |= p.copy ? HPDF_ENABLE_COPY : 0;
        rights |= p.edit ? HPDF_ENABLE_EDIT_ALL | 0x400 : 0; // also turn and move pages
        rights |= p.annotate ? HPDF_ENABLE_EDIT | 0x100 : 0; // also fill in forms
        HPDF_SetPassword(state_->doc, p.ownerPassword.c_str(), p.userPassword.c_str());
        HPDF_SetEncryptionMode(state_->doc, HPDF_ENCRYPT_R3, 16);
        HPDF_SetPermission(state_->doc, rights);
        return detail::takeError(state_->doc);
    }

    static bool same(HPDF_FontDef def, Input ttf) noexcept
    {
        if (def->type != HPDF_FONTDEF_TYPE_TRUETYPE)
            return false;
        const HPDF_Stream stream = static_cast<HPDF_TTFontDefAttr>(def->attr)->stream;
        if (!stream || stream->type != HPDF_STREAM_MEMORY) // loaded by a C function
            return false;
        HPDF_UINT size = 0;
        const HPDF_BYTE* const data = HPDF_MemStream_GetBufPtr(stream, 0, &size);
        return size == ttf.size() && std::memcmp(data, ttf.data(), size) == 0;
    }

    // Makes state_->file, once.
    Result<void> finish()
    {
        if (!state_)
            return detail::invalid("the object was moved from");
        detail::State& s = *state_;
        for (const auto* e : {&s.unprotected, &s.error})
            if (*e)
                return unexpected<Error>(Error{(*e)->code, "nothing was saved after an earlier error: " + (*e)->message});
        if (!s.doc)
            return {};
        if (auto r = detail::ready(state_); !r)
            return r;
        if (s.doc->page_list->count == 0) // C writes a file that no reader opens
            return detail::fail(errc::invalid_pages, "the document has no pages");
        HPDF_SaveToStream(s.doc);
        if (auto r = detail::takeError(s.doc); !r)
            return r;
        const std::uint64_t room =
            std::uint64_t{HPDF_MemStream_GetBufCount(s.doc->stream)} * HPDF_MemStream_GetBufSize(s.doc->stream);
        if (room > 0x7FFFFFFF)
            return detail::fail(std::make_error_code(std::errc::file_too_large));
        HPDF_UINT32 size = HPDF_GetStreamSize(s.doc);
        s.file.resize(size);
        HPDF_ResetStream(s.doc); // needed when the program has read from the stream itself: C reads freed memory then
        HPDF_ReadFromStream(s.doc, s.file.data(), &size);
        if (auto r = detail::takeError(s.doc); !r)
            return r;
        s.discard();
        return {};
    }

    std::shared_ptr<detail::State> state_;
};

}} // namespace haru::cxx23 or haru::cxx17
