#undef NDEBUG // keep asserts in Release builds
#include <haru.hpp>

#include <algorithm>
#include <atomic>
#include <cassert>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>
#ifdef _MSC_VER
#include <crtdbg.h>
#endif
#ifdef _WIN32
#include <io.h>
#include <sys/locking.h>
#endif

// The same calls to the wrapper and to raw libharu must give the same PDF, byte for byte, and the same HPDF_* code for
// bad input. "Raw" is the C library as CMakeLists.txt builds it, with bugs fixed that no test could live with: C ends
// the program at a damaged PNG, and reads out of bounds at some good ones.
// Deliberate differences (fixes), all of them asserted below:
//  1. Text that is not UTF-8, or has a NUL or a character the font does not have: C returns OK and draws something else.
//  2. NaN, infinity and numbers over 1000000: C writes garbage. Numbers under 0.00001 become 0.
//  3. A font or a JPEG file that is cut: C takes it, when what it looks at is still there. Garbage without any error
//     code of C gets one. A JPEG without 8 bits a color: PDF does not know others.
//  4. A document without pages: C writes a file that no reader opens.
//  5. An error of any drawing call stops save(). In C it makes all later calls do nothing.
//  6. A different font with a name that is taken: C goes on with the first one.
//  7. A failed loadFont() or loadImage() leaves nothing in the document: C leaves a half-made object.
//  8. Passwords over 32 bytes, outside ASCII or the same twice: C cuts them or takes them.
//  9. Bookmarks deeper than 64 levels: C goes through them by recursion, for each one again.
// 10. Addresses of links with spaces or letters outside ASCII are written with %XX: C writes them as they are.

namespace fs = std::filesystem;
using haru::Bytes;
using haru::Document;
using haru::errc;
using haru::Page;
using haru::Paint;
using haru::StandardFont;

static std::atomic<int> cases{0}, errors{0};
static const std::string demo = DEMO_DIR;

static_assert(!std::is_copy_constructible_v<Document> && std::is_nothrow_move_assignable_v<Document>);
static_assert(std::is_copy_constructible_v<Page> && std::is_copy_constructible_v<haru::Font>);
static_assert(!std::is_constructible_v<haru::Input, const char*> && !std::is_constructible_v<haru::Input, char*> &&
              !std::is_constructible_v<haru::Input, std::nullptr_t>);
static_assert(!std::is_constructible_v<haru::Input, char (&)[8]> && std::is_constructible_v<haru::Input, const char (&)[8]>);

template <class T>
static bool failsWith(const haru::Result<T>& r, std::error_code e)
{
    if (r)
        return false;
    if (r.error().code != e)
        std::printf("got %s %d: %s\n", r.error().code.category().name(), r.error().code.value(), r.error().message.c_str());
    assert(!r.error().message.empty());
    ++errors;
    return r.error().code == e;
}
static bool failsWith(const haru::Status& r, std::error_code e)
{
    return failsWith(static_cast<const haru::Result<void>&>(r), e);
}

// A name in the temporary folder that no other run of the test has.
static const std::string thisRun = std::to_string(std::random_device()()) + "_";
static fs::path temporary(const fs::path& name)
{
    return fs::temp_directory_path() / (fs::path(thisRun) += name);
}

static Bytes readAll(const std::string& path)
{
    return haru::orThrow(haru::detail::readFile(path));
}

// --- Raw side --------------------------------------------------------------------------------------------------------

using RawCall = std::function<void(HPDF_Doc)>;
using Call = std::function<void(Document&)>;

struct Raw {
    HPDF_STATUS code = HPDF_OK;
    Bytes file;
};

static Raw raw(const RawCall& fill, haru::Compression compression = haru::Compression::On)
{
    Raw r;
    const HPDF_Doc doc = HPDF_New(nullptr, nullptr);
    HPDF_SetCompressionMode(doc, static_cast<HPDF_UINT>(compression));
    HPDF_UseUTFEncodings(doc);
    fill(doc);
    r.code = HPDF_GetError(doc);
    if (r.code == HPDF_OK) {
        r.code = HPDF_SaveToStream(doc);
        HPDF_UINT32 size = HPDF_GetStreamSize(doc);
        r.file.resize(size);
        HPDF_ResetStream(doc);
        if (r.code == HPDF_OK)
            assert(HPDF_ReadFromStream(doc, r.file.data(), &size) == HPDF_OK && size == r.file.size());
    }
    HPDF_Free(doc);
    return r;
}

static Bytes ours(const Call& fill, haru::Compression compression = haru::Compression::On)
{
    Document doc = haru::orThrow(Document::create(compression));
    fill(doc);
    return haru::orThrow(doc.toBytes());
}

static void same(const RawCall& c, const Call& cpp)
{
    for (const auto compression : {haru::Compression::Off, haru::Compression::On}) {
        const Raw theirs = raw(c, compression);
        const Bytes mine = ours(cpp, compression);
        assert(theirs.code == HPDF_OK && theirs.file.size() > 300);
        if (theirs.file != mine) {
            const auto at = std::mismatch(mine.begin(), mine.end(), theirs.file.begin(), theirs.file.end());
            const auto print = [](const char* who, const Bytes& b, std::ptrdiff_t i) {
                const std::string s(b.begin() + std::max<std::ptrdiff_t>(i - 200, 0), b.end());
                std::printf("%s, differs at %d:\n%.260s\n", who, static_cast<int>(i), s.c_str());
            };
            print("wrapper", mine, at.first - mine.begin());
            print("C", theirs.file, at.second - theirs.file.begin());
            assert(false);
        }
        ++cases;
    }
}

// The error code of the first call that fails: from the raw document, and from save().
static void sameError(const RawCall& c, const Call& cpp)
{
    const Raw theirs = raw(c);
    assert(theirs.code != HPDF_OK);
    Document doc = haru::orThrow(Document::create());
    cpp(doc);
    assert(failsWith(doc.toBytes(), static_cast<errc>(theirs.code)));
    ++cases;
}

static HPDF_Page rawPage(HPDF_Doc doc)
{
    const HPDF_Page p = HPDF_AddPage(doc);
    HPDF_Page_SetSize(p, HPDF_PAGE_SIZE_A4, HPDF_PAGE_PORTRAIT);
    return p;
}
static Page page(Document& doc) { return haru::orThrow(doc.addPage()); }
static haru::Font helvetica(Document& doc) { return haru::orThrow(doc.font(StandardFont::Helvetica)); }
static haru::Font penguin(Document& doc) { return haru::orThrow(doc.loadFontFile(demo + "/ttfont/PenguinAttack.ttf")); }

struct Piece {
    const char* encoding;
    std::string bytes;
};
static void rawText(HPDF_Doc doc, HPDF_Page p, const char* font, double size, double x, double y,
                    const std::vector<Piece>& pieces)
{
    const auto points = static_cast<HPDF_REAL>(size);
    HPDF_Page_BeginText(p);
    HPDF_Page_MoveTextPos(p, static_cast<HPDF_REAL>(x), static_cast<HPDF_REAL>(y));
    for (const Piece& piece : pieces) {
        const HPDF_Font f = HPDF_GetFont(doc, font, piece.encoding);
        if (HPDF_Page_GetCurrentFont(p) != f || HPDF_Page_GetCurrentFontSize(p) != points)
            HPDF_Page_SetFontAndSize(p, f, points);
        HPDF_Page_ShowText(p, piece.bytes.c_str());
    }
    HPDF_Page_EndText(p);
}
static const char* rawPenguin(HPDF_Doc doc)
{
    return HPDF_LoadTTFontFromFile(doc, (demo + "/ttfont/PenguinAttack.ttf").c_str(), HPDF_TRUE);
}

// --- Text ------------------------------------------------------------------------------------------------------------

static const std::string polish = "Zażółć gęślą jaźń", polish1250 = "Za\xBF\xF3\xB3\xE6 g\xEA\x9Cl\xB9 ja\x9F\xF1";

static void testText()
{
    const std::pair<StandardFont, const char*> fonts[] = {{StandardFont::Helvetica, "Helvetica"},
                                                          {StandardFont::HelveticaBold, "Helvetica-Bold"},
                                                          {StandardFont::HelveticaOblique, "Helvetica-Oblique"},
                                                          {StandardFont::HelveticaBoldOblique, "Helvetica-BoldOblique"},
                                                          {StandardFont::TimesRoman, "Times-Roman"},
                                                          {StandardFont::TimesBold, "Times-Bold"},
                                                          {StandardFont::TimesItalic, "Times-Italic"},
                                                          {StandardFont::TimesBoldItalic, "Times-BoldItalic"},
                                                          {StandardFont::Courier, "Courier"},
                                                          {StandardFont::CourierBold, "Courier-Bold"},
                                                          {StandardFont::CourierOblique, "Courier-Oblique"},
                                                          {StandardFont::CourierBoldOblique, "Courier-BoldOblique"}};
    for (const auto& f : fonts)
        same(
            [&](HPDF_Doc d) {
                const HPDF_Page p = rawPage(d);
                const auto text = [&](double size, double y, const std::vector<Piece>& pieces) {
                    rawText(d, p, f.second, size, 50, y, pieces);
                };
                text(12, 700, {{"WinAnsiEncoding", "Hello (world) \\ 1% \x80 \x84quote\x94 \x97"}});
                text(9.5, 680, {{"CP1250", polish1250}});
                text(9.5, 660, {{"CP1250", "\xA3\xF3" "d\x9F"}}); // no change of the font in between
                text(600, 640, {{"WinAnsiEncoding", "se\xF1or "}, {"ISO8859-16", "\xA3ukasz fa\xE7" "ade \xE0"}, {"CP1257", "\xEC"}});
                text(9.5, 630, {{"ISO8859-16", "\xAA" "erban Bra\xBAov Constan"}, {"CP1250", "\xFE" "a \xDE"}});
                text(9.5, 620, {{"CP1257", "\xEC\xFB"}});
                text(9.5, 600, {{"CP1254", "a\xF0" "a\xE7 \xFD \xDD\xFE"}});
                text(9.5, 590, {{"WinAnsiEncoding", "one"}});
                text(9.6, 585, {{"WinAnsiEncoding", "larger"}});
                text(9.5, 580, {{"WinAnsiEncoding", "10 z"}}); // a no-break space, which these fonts do not have
            },
            [&](Document& d) {
                Page p = page(d);
                const haru::Font font = haru::orThrow(d.font(f.first));
                p.text(font, 12, {50, 700}, "Hello (world) \\ 1% € „quote” —");
                p.text(font, 9.5, {50, 680}, polish);
                p.text(font, 9.5, {50, 660}, "Łódź");
                p.text(font, 600, {50, 640}, "señor Łukasz façade àģ");
                p.text(font, 9.5, {50, 630}, "Șerban Brașov Constanța Ț");
                p.text(font, 9.5, {50, 620}, "ģū");
                p.text(font, 9.5, {50, 600}, "ağaç ı İş");
                p.text(font, 9.5, {50, 590}, "one");
                p.text(font, 9.6, {50, 585}, "larger");
                p.text(font, 9.5, {50, 580}, "10\xC2\xA0z");
                p.text(font, 9.5, {50, 560}, ""); // draws nothing
            });

    // A TrueType font from memory and from a file, loaded twice.
    const Bytes ttf = readAll(demo + "/ttfont/PenguinAttack.ttf");
    same(
        [&](HPDF_Doc d) {
            const char* name = HPDF_LoadTTFontFromMemory(d, ttf.data(), static_cast<HPDF_UINT>(ttf.size()), HPDF_TRUE);
            HPDF_GetFont(d, name, "UTF-8");
            const HPDF_Page p = rawPage(d);
            rawText(d, p, name, 12, 50, 700, {{"UTF-8", "Hello (world) 123 ñ"}});
            rawText(d, p, "Helvetica", 12, 50, 680, {{"WinAnsiEncoding", "between"}});
            rawText(d, p, name, 13, 50, 660, {{"UTF-8", "éà"}});
        },
        [&](Document& d) {
            const haru::Font font = haru::orThrow(d.loadFont(ttf));
            Page p = page(d);
            p.text(font, 12, {50, 700}, "Hello (world) 123 ñ");
            p.text(helvetica(d), 12, {50, 680}, "between");
            p.text(penguin(d), 13, {50, 660}, "éà");
        });

    // The widths are those of C.
    Document d = haru::orThrow(Document::create());
    raw([&](HPDF_Doc c) {
        const HPDF_Page p = rawPage(c);
        HPDF_Page_SetFontAndSize(p, HPDF_GetFont(c, "Helvetica", "CP1250"), 11);
        const auto close = [](double a, double b) { return std::abs(a - b) < 0.001; };
        assert(close(helvetica(d).width(11, polish).value(), HPDF_Page_TextWidth(p, polish1250.c_str())));
        HPDF_Page_SetFontAndSize(p, HPDF_GetFont(c, rawPenguin(c), "UTF-8"), 17);
        assert(close(penguin(d).width(17, "Hello ñ").value(), HPDF_Page_TextWidth(p, "Hello ñ")));
        assert(helvetica(d).width(11, "").value() == 0);
    });

    // All that is in a standard font can be used, but for these signs. None of them is a letter.
    const HPDF_FontDef def = HPDF_GetFontDef(d.handle(), "Helvetica");
    std::vector<unsigned> refused;
    for (HPDF_UINT i = 0; i < static_cast<HPDF_Type1FontDefAttr>(def->attr)->widths_count; ++i) {
        const unsigned c = static_cast<HPDF_Type1FontDefAttr>(def->attr)->widths[i].unicode;
        std::string text;
        if (c < 0x80)
            text = {static_cast<char>(c)};
        else if (c < 0x800)
            text = {static_cast<char>(0xC0 | c >> 6), static_cast<char>(0x80 | (c & 63))};
        else
            text = {static_cast<char>(0xE0 | c >> 12), static_cast<char>(0x80 | (c >> 6 & 63)), static_cast<char>(0x80 | (c & 63))};
        if (!helvetica(d).width(12, text))
            refused.push_back(c);
    }
    std::sort(refused.begin(), refused.end());
    assert((refused == std::vector<unsigned>{0x02DA, 0x0394, 0x2044, 0x2202, 0x2211, 0x2212, 0x221A, 0x2260, 0x2264, 0x2265,
                                              0x25CA, 0xF6C3, 0xFB01, 0xFB02}));

    // What the font does not have, and what is not text: an error, and nothing is drawn.
    const std::error_code notUtf8 = std::make_error_code(std::errc::illegal_byte_sequence);
    const std::pair<std::string, std::error_code> bad[] = {
        {"żółw \xF0\x9F\x90\xA2", errc::missing_character}, // an emoji: C draws a space
        {"\xF0\x9F\x90\xA2 and more", errc::missing_character},
        {"Привет", errc::missing_character},
        {"a \xE2\x89\xA4 b", errc::missing_character}, // <=
        {std::string("a\0b", 3), errc::missing_character},
        {"a\nb", errc::missing_character},
        {"a\tb", errc::missing_character},
        {"\xEF\xBF\xBF", errc::missing_character}, // U+FFFF
        {polish1250, notUtf8},                     // the wrong encoding: C draws other letters
        {"abc\xC5", notUtf8},                      // cut in the middle of a letter
        {"\xC0\xAF", notUtf8},                     // an overlong /
        {"\xED\xA0\x80", notUtf8},                 // half of a UTF-16 pair
        {"\xF4\x90\x80\x80", notUtf8},             // over U+10FFFF
        {"\x80", notUtf8},
        {"\xE0\x80\xAF", notUtf8},                 // an overlong / of three bytes
    };
    for (const auto& b : bad)
        for (const haru::Font& font : {helvetica(d), penguin(d)}) {
            Document clean = haru::orThrow(Document::create());
            Page p = page(clean);
            const haru::Font f = font.handle() ? penguin(clean) : helvetica(clean);
            const HPDF_UINT before = clean.handle()->xref->entries->count;
            assert(failsWith(p.text(f, 12, {1, 1}, b.first), b.second));
            assert(failsWith(f.width(12, b.first), b.second));
            if (b.first == "a\nb")
                assert(p.textBox(f, 12, {0, 0, 500, 500}, b.first)); // two lines
            else
                assert(failsWith(p.textBox(f, 12, {0, 0, 500, 500}, b.first), b.second) &&
                       clean.handle()->xref->entries->count == before &&
                       static_cast<HPDF_PageAttr>(p.handle()->attr)->stream->size == 0);
            assert(failsWith(clean.toBytes(), b.second)); // also when nobody looked
        }
    const auto message = helvetica(d).width(12, "\xF0\x9F\x90\xA2").error().message;
    assert(message.find("U+1F422") != message.npos);
    assert(failsWith(helvetica(d).width(12, std::string_view("\xC5\xBC", 1)), notUtf8)); // not read past its end
    // One over the longest text: refused before the first look at it.
    const std::string_view huge("x", 0x10000000);
    assert(failsWith(helvetica(d).width(12, huge), errc::string_out_of_range));
    assert(failsWith(page(d).text(helvetica(d), 12, {1, 1}, huge), errc::string_out_of_range));
    assert(failsWith(d.addBookmark(huge, page(d)), errc::string_out_of_range));

    for (const double size : {0.0, -1.0, 600.1, std::nan(""), std::numeric_limits<double>::infinity()})
        assert(failsWith(helvetica(d).width(size, "a"), errc::page_invalid_font_size));
    for (const double size : {0.0, -1.0, 600.1})
        sameError([&](HPDF_Doc c) { // only this call: the next one would put its own error over the first
                      HPDF_Page_SetFontAndSize(rawPage(c), HPDF_GetFont(c, "Helvetica", nullptr), static_cast<HPDF_REAL>(size));
                  },
                  [&](Document& o) { page(o).text(helvetica(o), size, {50, 50}, "a"); });
}

// The strings that a page of an uncompressed PDF shows with a standard font.
static std::vector<std::string> shown(const Bytes& pdf)
{
    std::vector<std::string> all;
    const std::string s(pdf.begin(), pdf.end());
    for (std::size_t end = 0; (end = s.find(") Tj", end)) != s.npos; ++end)
        all.push_back(s.substr(s.rfind('(', end) + 1, end - s.rfind('(', end) - 1));
    return all;
}

static void testTextBox()
{
    std::mt19937 random(1);
    const auto upTo = [&random](unsigned n) { return static_cast<double>(random() % n); };
    // Breaks lines where C does, and puts them where they belong.
    for (int round = 0; round < 60; ++round) {
        const bool useTtf = round % 2 != 0;
        std::string text;
        for (int i = 0; i < 80; ++i) {
            text.append(1 + random() % 9, static_cast<char>('a' + random() % 26));
            text += random() % 12 == 0 ? "\n" : random() % 12 == 0 && !useTtf ? "  " : " "; // at "  " C measures one letter
                                                                                       // less, and embeds one less
        }
        text += "end";
        const double size = 6 + upTo(20) / 2, width = size * 9 + upTo(200), lineHeight = round % 3 == 0 ? 1.2 : 1.5;
        const haru::Rect box = {20.5, 30, width, 100 + upTo(600)};
        const auto align = static_cast<haru::Align>(round % 3);
        std::size_t used = 0;
        same(
            [&](HPDF_Doc c) {
                const char* name = useTtf ? rawPenguin(c) : "Helvetica";
                const char* encoding = useTtf ? "UTF-8" : "WinAnsiEncoding";
                if (useTtf)
                    HPDF_GetFont(c, name, encoding); // the wrapper makes the others only when they draw
                const HPDF_Page p = rawPage(c);
                const HPDF_Font font = HPDF_GetFont(c, name, encoding);
                double y = box.y + box.height - HPDF_Font_GetAscent(font) * size / 1000;
                for (used = 0; used < text.size(); y -= lineHeight * size) {
                    if (y + HPDF_Font_GetDescent(font) * size / 1000 < box.y)
                        break;
                    const char* rest = text.c_str() + used;
                    const std::size_t length =
                        HPDF_Font_MeasureText(font, reinterpret_cast<const HPDF_BYTE*>(rest),
                                              static_cast<HPDF_UINT>(text.size() - used), static_cast<HPDF_REAL>(width),
                                              static_cast<HPDF_REAL>(size), 0, 0, HPDF_TRUE, nullptr);
                    assert(length > 0);
                    std::string line(rest, length);
                    line.erase(line.find_last_not_of(" \n") + 1);
                    used += length;
                    if (used < text.size() && text[used] == ' ' && text[used - 1] == ' ')
                        ++used; // C starts the next line with the second of two spaces
                    if (line.empty())
                        continue;
                    const HPDF_TextWidth w = HPDF_Font_TextWidth(
                        font, reinterpret_cast<const HPDF_BYTE*>(line.c_str()), static_cast<HPDF_UINT>(line.size()));
                    const double space = width - w.width * size / 1000;
                    rawText(c, p, name, size, box.x + (round % 3 == 0 ? 0 : round % 3 == 1 ? space / 2 : space), y,
                            {{encoding, line}});
                }
            },
            [&](Document& d) {
                const haru::Font font = useTtf ? penguin(d) : helvetica(d);
                const auto rest = page(d).textBox(font, size, box, text, align, lineHeight).value();
                assert(rest == std::string_view(text).substr(used));
            });
    }

    // A long text over many pages: nothing is lost, and it comes to an end.
    std::string words;
    for (int i = 0; i < 3000; ++i)
        words += (i ? " " : "") + std::to_string(i * 7919);
    int pages = 0;
    const Bytes pdf = ours(
        [&](Document& d) {
            const haru::Font font = helvetica(d);
            for (std::string_view rest = words; !rest.empty(); ++pages)
                rest = page(d).textBox(font, 12, {50, 50, 495, 200}, rest).value();
        },
        haru::Compression::Off);
    std::string joined;
    for (const std::string& line : shown(pdf))
        joined += (joined.empty() ? "" : " ") + line;
    assert(pages > 10 && joined == words);

    const auto lines = [](const haru::Rect& box, std::string_view text, double size = 10) {
        std::string rest = "?";
        auto all = shown(ours(
            [&](Document& d) { rest = std::string(page(d).textBox(helvetica(d), size, box, text).value()); },
            haru::Compression::Off));
        all.push_back(rest);
        return all;
    };
    using Lines = std::vector<std::string>;
    assert((lines({0, 0, 100, 100}, "a\r\nb\n\nc \n") == Lines{"a", "b", "c", ""}));
    assert((lines({0, 0, 5.6, 100}, "aaa bb") == Lines{"a", "a", "a", "b", "b", ""})); // broken words; an a is 5.56 wide
    assert((lines({0, 0, 11.12, 100}, "aaa bb") == Lines{"aa", "a", "bb", ""}));       // exactly two
    assert((lines({0, 0, 100, 9.3}, "a\nb") == Lines{"a", "b"}));                      // 0.925 of the size is one line
    assert((lines({0, 0, 100, 21.2}, "a\nb") == Lines{"a", "b"}));
    assert((lines({0, 0, 100, 21.3}, "a\nb") == Lines{"a", "b", ""}));
    assert((lines({0, 0, 100, 100}, "a\xC2\xA0" "b c") == Lines{"a b c", ""}));
    assert((lines({0, 0, 14, 100}, "a\xC2\xA0" "b c") == Lines{"a b", "c", ""})); // no break at a no-break space
    assert((lines({0, 0, 11.2, 100}, "c a\xC2\xA0" "b") == Lines{"c", "a ", "b", ""}));

    // One space at the start, and a word that fits alone but not after it. An a is 5.56 wide, a space 2.78.
    assert((lines({0, 0, 17, 100}, " aaa") == Lines{"aaa", ""}) && (lines({0, 0, 17, 100}, "  aaa") == Lines{"aaa", ""}));

    // Lines of more than one encoding, on the right and in the middle.
    for (const auto align : {haru::Align::Center, haru::Align::Right})
        same(
            [&](HPDF_Doc c) {
                const HPDF_Page p = rawPage(c);
                const auto put = [&](double y, double width, const std::vector<Piece>& pieces) {
                    const double space = 300 - width * 10 / 1000;
                    rawText(c, p, "Helvetica", 10, 20 + (align == haru::Align::Right ? space : space / 2), y, pieces);
                };
                // The widths of the letters, from the tables of Adobe.
                put(130 - 7.18, 556 + 556 + 278 + 556 + 556, {{"WinAnsiEncoding", "\xF1" "a "}, {"CP1250", "\xA3\xB9"}});
                put(130 - 7.18 - 12, 500 + 556, {{"CP1250", "\xBF" "a"}});
            },
            [&](Document& o) {
                assert(page(o).textBox(helvetica(o), 10, {20, 30, 300, 100}, "ña Łą\nża", align).value().empty());
            });

    Document d = haru::orThrow(Document::create());
    const haru::Font font = helvetica(d);
    { // An error in a later line: nothing is drawn, not even the first one.
        Page p = page(d);
        for (const char* text : {"good\nbad \xE2\x89\xA4", "good\nbad \x80"})
            assert(!p.textBox(font, 10, {0, 0, 300, 300}, text) &&
                   static_cast<HPDF_PageAttr>(p.handle()->attr)->stream->size == 0);
        const double nan = std::nan("");
        for (const haru::Rect& box : {haru::Rect{nan, 1, 99, 99}, {1, nan, 99, 99}, {1, 1, nan, 99}, {1, 1, 99, nan}, {1, 1e7, 99, 99}, {1e7, 1, 99, 99}})
            assert(failsWith(p.textBox(font, 10, box, "a"), errc::real_out_of_range));
        for (int i = 0; i < 8; ++i)
            d.clearError();
    }
    for (int i = 1; i < 6000; i += 7) { // a box as wide as the text says it is
        const double size = i / 10.0;
        const std::string_view word = "Szerokość";
        assert(page(d).textBox(font, size, {0, 0, font.width(size, word).value(), size}, word).value().empty());
    }
    for (const haru::Rect& box : {haru::Rect{0, 0, 100, 9.2}, {0, 0, 5.5, 100}, {0, 0, 0, 0}, {50, 50, -100, 100}, {50, 50, 100, -100}})
        assert(failsWith(page(d).textBox(font, 10, box, "a"), errc::page_insufficient_space));
    assert(page(d).textBox(font, 10, {0, 0, 0, 0}, "").value().empty()); // nothing to draw always fits
    for (const double lineHeight : {0.0, -1.0, 100.1, std::nan("")})
        assert(failsWith(page(d).textBox(font, 10, {0, 0, 9, 99}, "a", haru::Align::Left, lineHeight), errc::page_out_of_range));
    assert(failsWith(page(d).textBox(font, 601, {0, 0, 9, 99}, "a"), errc::page_invalid_font_size));
}

// --- Drawing ---------------------------------------------------------------------------------------------------------

static void rawPaint(HPDF_Page p, Paint how)
{
    how == Paint::Stroke ? HPDF_Page_Stroke(p) : how == Paint::Fill ? HPDF_Page_Fill(p) : HPDF_Page_FillStroke(p);
}

static void testDrawing()
{
    std::mt19937 random(2);
    const auto number = [&random] { // whole ones, long ones, negative and large ones
        const double v = static_cast<double>(random()) / 4294967296.0;
        const double scales[] = {1, 100, 800, 1000000, 0.001};
        const double scaled = (random() % 5 == 0 ? -v : v) * scales[random() % 5];
        return std::abs(scaled) < 0.00001 ? 0.0 : scaled; // difference 2
    };
    // Random calls, the same ones on both sides.
    for (int round = 0; round < 40; ++round) {
        std::vector<RawCall> c = {[](HPDF_Doc d) { rawPage(d); }};
        std::vector<std::function<void(Page&)>> cpp;
        for (int i = 0; i < 60; ++i) {
            const auto f = [&number] { return static_cast<HPDF_REAL>(number()); };
            const HPDF_REAL x = f(), y = f(), z = f(), w = f();
            const auto how = static_cast<Paint>(random() % 3);
            const std::uint32_t rgb = random() & 0xFFFFFF;
            const HPDF_REAL r = static_cast<HPDF_REAL>(rgb >> 16) / 255, g = static_cast<HPDF_REAL>(rgb >> 8 & 255) / 255,
                            b = static_cast<HPDF_REAL>(rgb & 255) / 255;
            const haru::Point points[] = {{x, y}, {z, w}, {y, x}};
            switch (random() % 7) {
            case 0:
                c.push_back([=](HPDF_Doc d) { HPDF_Page_SetRGBFill(d->cur_page, r, g, b); });
                cpp.push_back([=](Page& p) { p.setFillColor(rgb); });
                break;
            case 1:
                c.push_back([=](HPDF_Doc d) { HPDF_Page_SetRGBStroke(d->cur_page, r, g, b); });
                cpp.push_back([=](Page& p) { p.setStrokeColor(rgb); });
                break;
            case 2:
                c.push_back([=](HPDF_Doc d) { HPDF_Page_SetLineWidth(d->cur_page, std::abs(x)); });
                cpp.push_back([=](Page& p) { p.setLineWidth(std::abs(x)); });
                break;
            case 3:
                c.push_back([=](HPDF_Doc d) {
                    HPDF_Page_Rectangle(d->cur_page, x, y, z, w);
                    rawPaint(d->cur_page, how);
                });
                cpp.push_back([=](Page& p) { p.rectangle({x, y, z, w}, how); });
                break;
            case 4:
                c.push_back([=](HPDF_Doc d) {
                    HPDF_Page_Circle(d->cur_page, x, y, z);
                    rawPaint(d->cur_page, how);
                });
                cpp.push_back([=](Page& p) { p.circle({x, y}, z, how); });
                break;
            case 5:
                c.push_back([=](HPDF_Doc d) {
                    HPDF_Page_MoveTo(d->cur_page, x, y);
                    HPDF_Page_LineTo(d->cur_page, z, w);
                    HPDF_Page_Stroke(d->cur_page);
                });
                cpp.push_back([=](Page& p) { p.line({x, y}, {z, w}); });
                break;
            default:
                c.push_back([=](HPDF_Doc d) {
                    HPDF_Page_MoveTo(d->cur_page, x, y);
                    HPDF_Page_CurveTo(d->cur_page, x, y, z, w, y, x);
                    HPDF_Page_ClosePath(d->cur_page);
                    HPDF_Page_MoveTo(d->cur_page, w, w);
                    HPDF_Page_LineTo(d->cur_page, x, x);
                    rawPaint(d->cur_page, how);
                });
                cpp.push_back([=](Page& p) {
                    p.draw(haru::Path().moveTo({x, y}).curveTo(points[0], points[1], points[2]).close().moveTo({w, w}).lineTo({x, x}), how);
                });
            }
        }
        same(
            [&](HPDF_Doc d) {
                for (const auto& call : c)
                    call(d);
            },
            [&](Document& d) {
                Page p = page(d);
                for (const auto& call : cpp)
                    call(p);
            });
    }

    // A handle that is copied is the same page, and an older page can still be drawn on.
    same(
        [](HPDF_Doc d) {
            const HPDF_Page one = rawPage(d), two = rawPage(d);
            HPDF_Page_SetRGBFill(one, 1, 0, 0);
            HPDF_Page_SetLineWidth(two, 0);
            HPDF_Page_Rectangle(one, 1, 2, 3, 4);
            HPDF_Page_Fill(one);
        },
        [](Document& d) {
            Page one = page(d), two = page(d), copy = one;
            one.setFillColor(0xFF0000);
            two.setLineWidth(0);
            copy.rectangle({1, 2, 3, 4}, Paint::Fill);
        });

    // Errors that C knows, and calls in the wrong order.
    sameError([](HPDF_Doc d) { HPDF_Page_SetLineWidth(rawPage(d), -1); }, [](Document& d) { page(d).setLineWidth(-1); });
    sameError([](HPDF_Doc d) { HPDF_Page_SetRGBFill(rawPage(d), 256 / 255.0f, 0, 0); },
              [](Document& d) { page(d).setFillColor(0x1000000); });
    sameError([](HPDF_Doc d) { HPDF_Page_LineTo(rawPage(d), 1, 1); },
              [](Document& d) { page(d).draw(haru::Path().lineTo({1, 1})); });
    sameError([](HPDF_Doc d) { HPDF_Page_Stroke(rawPage(d)); }, [](Document& d) { page(d).draw(haru::Path()); });
    sameError(
        [](HPDF_Doc d) {
            const HPDF_Page p = rawPage(d);
            HPDF_Page_BeginText(p);
            HPDF_Page_Rectangle(p, 1, 1, 1, 1);
        },
        [](Document& d) {
            Page p = page(d);
            HPDF_Page_BeginText(p.handle()); // only a C function can do that
            p.rectangle({1, 1, 1, 1});
        });
    sameError( // an error of a C function comes back from the next call
        [](HPDF_Doc d) { HPDF_Page_GRestore(rawPage(d)); },
        [](Document& d) {
            Page p = page(d);
            HPDF_Page_GRestore(p.handle());
            const auto before = static_cast<HPDF_PageAttr>(p.handle()->attr)->stream->size;
            assert(!p.line({1, 1}, {2, 2}));
            assert(static_cast<HPDF_PageAttr>(p.handle()->attr)->stream->size == before);
        });

    // Numbers that C writes as garbage, or that run over its buffers.
    const double inf = std::numeric_limits<double>::infinity();
    for (const double v : {std::nan(""), inf, -inf, 1000000.1, -1000000.1, 1e38, 1e300}) {
        const std::function<haru::Status(Page&, const haru::Font&, const haru::Image&)> calls[] = {
            [=](Page& p, auto&, auto&) { return p.line({v, 1}, {1, 1}); },
            [=](Page& p, auto&, auto&) { return p.line({1, 1}, {1, v}); },
            [=](Page& p, auto&, auto&) { return p.rectangle({1, 1, v, 1}); },
            [=](Page& p, auto&, auto&) { return p.rectangle({1, 1, 1, v}); },
            [=](Page& p, auto&, auto&) { return p.rectangle({v, 1, 1, 1}); },
            [=](Page& p, auto&, auto&) { return p.rectangle({1, v, 1, 1}); },
            [=](Page& p, auto&, auto&) { return p.circle({1, 1}, v); },
            [=](Page& p, auto&, auto&) { return p.circle({v, 1}, 1); },
            [=](Page& p, auto&, auto&) { return p.setLineWidth(v); },
            [=](Page& p, auto&, auto&) { return p.draw(haru::Path().moveTo({1, 1}).curveTo({1, 1}, {1, 1}, {v, 1})); },
            [=](Page& p, auto&, auto&) { return p.draw(haru::Path().moveTo({1, 1}).curveTo({v, 1}, {1, 1}, {1, 1})); },
            [=](Page& p, auto&, auto&) { return p.link({1, 1, 1, v}, "x"); },
            [=](Page& p, const haru::Font& f, auto&) { return p.text(f, 12, {1, v}, "x"); },
            [=](Page& p, const haru::Font& f, auto&) {
                return haru::Result<void>(haru::unexpected<haru::Error>(p.textBox(f, 12, {1, 1, v, 1}, "x").error()));
            },
            [=](Page& p, auto&, const haru::Image& i) { return p.drawImage(i, {1, 1, v, 1}); },
        };
        for (const auto& call : calls) {
            Document d = haru::orThrow(Document::create());
            const haru::Font f = helvetica(d);
            const haru::Image i = haru::orThrow(d.loadImageFile(demo + "/pngsuite/basn2c08.png"));
            Page p = page(d);
            assert(failsWith(call(p, f, i), errc::real_out_of_range));
            assert(static_cast<HPDF_PageAttr>(p.handle()->attr)->stream->size == 0);
            assert(failsWith(d.toBytes(), errc::real_out_of_range));
        }
    }
    same( // the largest and the smallest ones
        [](HPDF_Doc d) {
            HPDF_Page_Circle(rawPage(d), 1000000, -1000000, 0);
            HPDF_Page_Stroke(d->cur_page);
        },
        [](Document& d) { page(d).circle({1000000, -1000000}, 1e-19); });
    same(
        [](HPDF_Doc d) {
            HPDF_Page_Circle(rawPage(d), 0, 0, 0);
            HPDF_Page_Stroke(d->cur_page);
        },
        [](Document& d) { page(d).circle({1e-300, -1e-6}, 1e-19); }); // in C over 600 characters, cut in the middle
    Document d = haru::orThrow(Document::create());
    Page p = page(d);
    HPDF_Page_MoveTo(p.handle(), 1, 1); // C would take the rectangle for a part of this path
    assert(failsWith(p.rectangle({1, 1, 1, 1}), errc::page_invalid_gmode));
    const auto why = page(d).draw(haru::Path().lineTo({1, 1})).error().message;
    assert(why.find("moveTo") != why.npos);
}

// --- Pages, document, links ------------------------------------------------------------------------------------------

static void testDocument()
{
    const std::pair<haru::Paper, HPDF_PageSizes> papers[] = {
        {haru::Paper::A3, HPDF_PAGE_SIZE_A3},         {haru::Paper::A4, HPDF_PAGE_SIZE_A4},
        {haru::Paper::A5, HPDF_PAGE_SIZE_A5},         {haru::Paper::B4, HPDF_PAGE_SIZE_B4},
        {haru::Paper::B5, HPDF_PAGE_SIZE_B5},         {haru::Paper::Letter, HPDF_PAGE_SIZE_LETTER},
        {haru::Paper::Legal, HPDF_PAGE_SIZE_LEGAL},   {haru::Paper::Executive, HPDF_PAGE_SIZE_EXECUTIVE}};
    same(
        [&](HPDF_Doc d) {
            for (const auto& paper : papers) {
                HPDF_Page_SetSize(HPDF_AddPage(d), paper.second, HPDF_PAGE_PORTRAIT);
                HPDF_Page_SetSize(HPDF_AddPage(d), paper.second, HPDF_PAGE_LANDSCAPE);
            }
            for (const auto& size : {std::pair(3.0f, 14400.0f), {14400.0f, 3.0f}, {500.5f, 100.0f}}) {
                const HPDF_Page p = HPDF_AddPage(d);
                HPDF_Page_SetWidth(p, size.first);
                HPDF_Page_SetHeight(p, size.second);
            }
        },
        [&](Document& d) {
            for (const auto& paper : papers) {
                haru::orThrow(d.addPage(paper.first));
                const Page p = d.addPage(paper.first, haru::Orientation::Landscape).value();
                assert(p.width() > p.height());
            }
            haru::orThrow(d.addPage(3, 14400));
            haru::orThrow(d.addPage(14400, 3));
            const Page p = d.addPage(500.5, 100).value();
            assert(p.width() == 500.5 && p.height() == 100);
        });
    for (const double side : {2.9, 14400.5, 0.0, -100.0}) {
        const Raw theirs = raw([&](HPDF_Doc d) { HPDF_Page_SetWidth(HPDF_AddPage(d), static_cast<HPDF_REAL>(side)); });
        Document d = haru::orThrow(Document::create());
        assert(failsWith(d.addPage(side, 100), static_cast<errc>(theirs.code)));
        assert(failsWith(d.addPage(100, side), static_cast<errc>(theirs.code)));
        assert(d.handle()->page_list->count == 0);
    }
    Document d = haru::orThrow(Document::create());
    assert(failsWith(d.addPage(std::nan(""), 100), errc::page_invalid_size));

    // Document information, bookmarks and links.
    same(
        [](HPDF_Doc c) {
            const HPDF_Page p = rawPage(c), q = rawPage(c);
            HPDF_SetCurrentEncoder(c, "UTF-8");
            HPDF_SetInfoAttr(c, HPDF_INFO_TITLE, "Tytuł (żółty)");
            HPDF_SetInfoAttr(c, HPDF_INFO_AUTHOR, "Иван");
            HPDF_SetInfoAttr(c, HPDF_INFO_CREATOR, std::string(1000, 'x').c_str());
            const HPDF_Encoder e = HPDF_GetEncoder(c, "UTF-8");
            HPDF_Outline last[3] = {};
            const auto add = [&](const char* title, HPDF_Page to, int level) {
                const HPDF_Destination dst = HPDF_Page_CreateDestination(to);
                last[level] = HPDF_CreateOutline(c, level ? last[level - 1] : nullptr, title, e);
                HPDF_Outline_SetDestination(last[level], dst);
            };
            add("Rozdział 1", p, 0);
            add("1.1", p, 1);
            add("1.1.1", q, 2);
            add("1.2", q, 1);
            add("Rozdział 2", q, 0);
            add("2.1", q, 1);
            const HPDF_Rect rect = {10, 20, 110, 50};
            HPDF_LinkAnnot_SetBorderStyle(HPDF_Page_CreateURILinkAnnot(p, rect, "https://example.com/a?b=(1)&c=%20"), 0, 0, 0);
            HPDF_LinkAnnot_SetBorderStyle(HPDF_Page_CreateURILinkAnnot(p, rect, "https://x.pl/%C5%81%20d%0A%7F"), 0, 0, 0);
        },
        [](Document& o) {
            Page p = page(o), q = page(o);
            o.setInfo({"Tytuł (żółty)", "Иван", "", "", std::string(1000, 'x')});
            o.addBookmark("Rozdział 1", p);
            o.addBookmark("1.1", p, 1);
            o.addBookmark("1.1.1", q, 2);
            o.addBookmark("1.2", q, 1);
            o.addBookmark("Rozdział 2", q);
            o.addBookmark("2.1", q, 1);
            p.link({10, 20, 100, 30}, "https://example.com/a?b=(1)&c=%20");
            p.link({10, 20, 100, 30}, "https://x.pl/Ł d\n\x7F");
        });
    same( // the next setInfo() replaces all of the first one
        [](HPDF_Doc c) {
            rawPage(c);
            HPDF_SetCurrentEncoder(c, "UTF-8");
            HPDF_SetInfoAttr(c, HPDF_INFO_AUTHOR, "Anna");
        },
        [](Document& o) {
            page(o);
            o.setInfo({"Draft SECRET", "Jan", "a", "b", "c"});
            o.setInfo({"", "Anna", "", "", ""});
        });
    sameError(
        [](HPDF_Doc c) {
            const HPDF_Rect rect = {1, 1, 2, 2};
            HPDF_Page_CreateURILinkAnnot(rawPage(c), rect, "");
        },
        [](Document& o) { page(o).link({1, 1, 1, 1}, ""); });
    const std::error_code notUtf8 = std::make_error_code(std::errc::illegal_byte_sequence);
    const std::pair<std::string, std::error_code> bad[] = {
        {"\xC5", notUtf8}, {std::string("a\0", 2), errc::missing_character}, {"\xF0\x9F\x90\xA2", errc::missing_character}};
    for (const auto& b : bad) {
        assert(failsWith(d.setInfo({"ok", "ok", "ok", "ok", b.first}), b.second));
        assert(!HPDF_GetInfoAttr(d.handle(), HPDF_INFO_TITLE)); // none of them is set
        assert(failsWith(d.addBookmark(b.first, page(d)), b.second));
        if (b.first[0] == '\xF0')
            assert(page(d).link({1, 1, 1, 1}, b.first)); // %F0%9F%90%A2
        else
            assert(failsWith(page(d).link({1, 1, 1, 1}, b.first), b.second));
    }

    // The place of a bookmark. 64 levels, and one more.
    Page p = page(d);
    for (const int level : {-1, 1, 5, INT_MAX, INT_MIN})
        assert(failsWith(d.addBookmark("x", p, level), errc::invalid_outline));
    for (int level = 0; level < 64; ++level)
        assert(d.addBookmark("x", p, level));
    assert(failsWith(d.addBookmark("x", p, 64), errc::invalid_outline));
    assert(d.addBookmark("x", p, 1) && failsWith(d.addBookmark("x", p, 3), errc::invalid_outline)); // the old level 2 is over

    // No page.
    Document empty = haru::orThrow(Document::create());
    assert(failsWith(empty.toBytes(), errc::invalid_pages));
    assert(raw([](HPDF_Doc) {}).code == HPDF_OK);
    page(empty);
    assert(empty.toBytes());
}

static void testProtect()
{
    const auto rights = [](bool print, bool copy, bool edit, bool annotate) {
        // PDF 32000-1, table 22: bits 1 and 2 are 0, 7, 8, 13 to 32 are 1, 10 (reading aloud) too.
        std::uint32_t p = 0xFFFFF000 | 1u << 6 | 1u << 7 | 1u << 9;
        p |= print ? 1u << 2 | 1u << 11 : 0;
        p |= edit ? 1u << 3 | 1u << 10 : 0;
        p |= copy ? 1u << 4 : 0;
        return p | (annotate ? 1u << 5 | 1u << 8 : 0);
    };
    for (int i = 0; i < 17; ++i) {
        haru::Protection p;
        p.userPassword = i % 2 ? "" : "user (1)";
        p.ownerPassword = std::string(i == 16 ? 32 : 5, '~');
        p.print = i & 1, p.copy = i & 2, p.edit = i & 4, p.annotate = i & 8;
        for (;;) { // C puts the time in seconds into the file
            const std::time_t start = std::time(nullptr);
            const Raw theirs = raw([&](HPDF_Doc c) {
                HPDF_SetPassword(c, p.ownerPassword.c_str(), p.userPassword.c_str());
                HPDF_SetEncryptionMode(c, HPDF_ENCRYPT_R3, 16);
                HPDF_SetPermission(c, rights(p.print, p.copy, p.edit, p.annotate));
                rawText(c, rawPage(c), "Helvetica", 12, 1, 1, {{"WinAnsiEncoding", "secret"}});
            });
            const Bytes mine = ours([&](Document& d) {
                d.protect(p);
                page(d).text(helvetica(d), 12, {1, 1}, "secret");
            });
            if (std::time(nullptr) != start)
                continue;
            assert(theirs.code == HPDF_OK && theirs.file == mine);
            break;
        }
        ++cases;
    }
    sameError([](HPDF_Doc c) { HPDF_SetPassword(c, "", "x"); },
              [](Document& d) { d.protect({"x", "", true, true, true, true}); });
    const std::pair<const char*, const char*> bad[] = {
        {"same", "same"}, {"", ""}, {"", "hasło"}, {"hasło", "x"}, {"", "a\tb"}, {"", "123456789012345678901234567890123"},
        {"123456789012345678901234567890123", "x"}};
    for (const auto& b : bad) {
        Document d = haru::orThrow(Document::create());
        page(d);
        assert(failsWith(d.protect({b.first, b.second, true, true, true, true}), errc::encrypt_invalid_password));
        assert(failsWith(d.toBytes(), errc::encrypt_invalid_password)); // no file without the password
    }
}

// --- Images ----------------------------------------------------------------------------------------------------------

static void put32(Bytes& to, std::uint32_t v)
{
    for (int shift = 24; shift >= 0; shift -= 8)
        to.push_back(static_cast<std::uint8_t>(v >> shift));
}

// A PNG chunk and an uncompressed zlib stream, made without libpng.
static void chunk(Bytes& png, const std::string& type, const Bytes& data)
{
    put32(png, static_cast<std::uint32_t>(data.size()));
    const std::size_t start = png.size();
    png.insert(png.end(), type.begin(), type.end());
    png.insert(png.end(), data.begin(), data.end());
    std::uint32_t crc = ~0u;
    for (std::size_t i = start; i < png.size(); ++i) {
        crc ^= png[i];
        for (int k = 0; k < 8; ++k)
            crc = crc & 1 ? 0xEDB88320 ^ crc >> 1 : crc >> 1;
    }
    put32(png, ~crc);
}
static Bytes makePng(std::uint32_t width, std::uint32_t height, int bits, int color, const Bytes& rows,
                     const std::vector<std::pair<std::string, Bytes>>& chunks = {})
{
    Bytes png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'}, head, data = {0x78, 0x01};
    put32(head, width);
    put32(head, height);
    for (const int v : {bits, color, 0, 0, 0})
        head.push_back(static_cast<std::uint8_t>(v));
    chunk(png, "IHDR", head);
    for (const auto& c : chunks)
        chunk(png, c.first, c.second);
    std::uint32_t a = 1, b = 0;
    for (std::size_t i = 0; i < rows.size(); i += 65535) {
        const std::size_t n = std::min<std::size_t>(rows.size() - i, 65535);
        data.push_back(i + n == rows.size());
        for (const std::size_t v : {n & 255, n >> 8, ~n & 255, ~n >> 8 & 255})
            data.push_back(static_cast<std::uint8_t>(v));
        data.insert(data.end(), rows.begin() + static_cast<std::ptrdiff_t>(i), rows.begin() + static_cast<std::ptrdiff_t>(i + n));
    }
    for (const std::uint8_t v : rows) {
        a = (a + v) % 65521;
        b = (b + a) % 65521;
    }
    put32(data, b << 16 | a);
    chunk(png, "IDAT", data);
    chunk(png, "IEND", {});
    return png;
}

static Bytes withImage(const Bytes& image)
{
    return ours([&](Document& d) { page(d).drawImage(haru::orThrow(d.loadImage(image)), {10, 20, 30, 40}); });
}

static void testImages()
{
    std::vector<fs::path> files = {demo + "/images/rgb.jpg", demo + "/images/gray.jpg"};
    for (const auto& entry : fs::directory_iterator(demo + "/pngsuite"))
        if (entry.path().extension() == ".png")
            files.push_back(entry.path());
    assert(files.size() == 18);
    for (const fs::path& file : files) {
        const bool png = file.extension() == ".png";
        same(
            [&](HPDF_Doc d) {
                const HPDF_Image i = png ? HPDF_LoadPngImageFromFile(d, file.string().c_str())
                                         : HPDF_LoadJpegImageFromFile(d, file.string().c_str());
                const HPDF_Page p = rawPage(d);
                HPDF_Page_DrawImage(p, i, 50, 60.5f, 100, 200);
                HPDF_Page_DrawImage(p, i, 1, 2, -3, 0);
            },
            [&](Document& d) {
                const haru::Image i = haru::orThrow(d.loadImageFile(file));
                assert((i.width() == 32 && i.height() == 32) || (!png && i.width() == 240 && i.height() == 320) ||
                       file.filename() == "maskimage.png");
                Page p = page(d);
                p.drawImage(i, {50, 60.5, 100, 200});
                p.drawImage(i, {1, 2, -3, 0});
            });
    }

    // Transparent colors, which C reads wrongly: the same picture as with 8 bits a pixel and with an alpha channel.
    const Bytes palette = {255, 0, 0, 0, 255, 0, 0, 0, 255, 9, 9, 9}, alpha = {0, 128};
    const std::vector<std::pair<std::string, Bytes>> two = {{"PLTE", {255, 0, 0, 0, 255, 0}}, {"tRNS", {77}}};
    const std::vector<std::pair<std::string, Bytes>> four = {{"PLTE", palette}, {"tRNS", alpha}};
    assert(withImage(makePng(5, 2, 1, 3, {0, 0x58, 0, 0xA0}, two)) ==
           withImage(makePng(5, 2, 8, 3, {0, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 0}, two)));
    assert(withImage(makePng(3, 2, 2, 3, {0, 0x1B, 0, 0xE4}, four)) ==
           withImage(makePng(3, 2, 8, 3, {0, 0, 1, 2, 0, 3, 2, 1}, four)));
    assert(withImage(makePng(3, 1, 4, 3, {0, 0x01, 0x20}, four)) == withImage(makePng(3, 1, 8, 3, {0, 0, 1, 2}, four)));
    assert(withImage(makePng(2, 1, 8, 2, {0, 0, 1, 2, 3, 4, 5}, {{"tRNS", {0, 3, 0, 4, 0, 5}}})) ==
           withImage(makePng(2, 1, 8, 6, {0, 0, 1, 2, 255, 3, 4, 5, 0})));
    assert(withImage(makePng(2, 1, 8, 0, {0, 7, 8}, {{"tRNS", {0, 7}}})) == withImage(makePng(2, 1, 8, 4, {0, 7, 0, 8, 255})));
    assert(withImage(makePng(4, 1, 2, 0, {0, 0x1B}, {{"tRNS", {0, 1}}})) ==
           withImage(makePng(4, 1, 8, 4, {0, 0, 255, 0x55, 0, 0xAA, 255, 0xFF, 255})));
    assert(withImage(makePng(1, 1, 16, 2, {0, 1, 2, 3, 4, 5, 6}, {{"tRNS", {1, 2, 3, 4, 5, 6}}})) ==
           withImage(makePng(1, 1, 8, 6, {0, 1, 3, 5, 0})));
    cases += 7;

    // The unused bits at the end of a row: the ones of the file and of old memory in C, 0 here.
    for (const int extra : {0x00, 0x07}) {
        const auto junk = static_cast<std::uint8_t>(extra);
        std::vector<std::vector<char>> old(1000, std::vector<char>(1, '\xFF')); // what the next blocks have in them
        old.clear();
        const auto rows = [junk](std::uint8_t row) { return Bytes{0, static_cast<std::uint8_t>(row | junk), 0, static_cast<std::uint8_t>(0xA0 | junk)}; };
        const Bytes pdf = ours([&](Document& o) { page(o).drawImage(haru::orThrow(o.loadImage(makePng(5, 2, 1, 0, rows(0x58)))), {1, 1, 9, 9}); },
                               haru::Compression::Off);
        const std::string bits = "\nstream\r\n\x58\xA0\nendstream";
        assert(std::search(pdf.begin(), pdf.end(), bits.begin(), bits.end(), [](std::uint8_t a, char b) {
                   return a == static_cast<unsigned char>(b);
               }) != pdf.end());
    }

    // Sizes: 2^28 pixels go to libpng, which finds the end of the data; one row more does not.
    Document d = haru::orThrow(Document::create());
    assert(failsWith(d.loadImage(makePng(16384, 16384, 8, 0, {0})), errc::libpng_error));
    assert(failsWith(d.loadImage(makePng(16384, 16385, 8, 0, {0})), errc::invalid_image));
    assert(failsWith(d.loadImage(makePng(1000000, 1000000, 8, 6, {0})), errc::invalid_image));
    assert(failsWith(d.loadImage(makePng(0xFFFFFFFF, 0xFFFFFFFF, 8, 6, {0})), errc::libpng_error)); // over its own limit
    // libpng skips an unknown chunk before the sizes. 65537 * 65536 is 65536 in 32 bits: C wrote behind such a buffer.
    Bytes hidden = makePng(65537, 65536, 1, 3, {0}, two), front(hidden.begin(), hidden.begin() + 8);
    chunk(front, "abCd", Bytes(8, 0));
    hidden.erase(hidden.begin(), hidden.begin() + 8);
    hidden.insert(hidden.begin(), front.begin(), front.end());
    assert(failsWith(d.loadImage(hidden), errc::invalid_image));
    assert(failsWith(d.loadImage(makePng(0, 5, 8, 6, {0})), errc::libpng_error));
    assert(failsWith(d.loadImage(""), errc::invalid_image) && failsWith(d.loadImage("GIF89a......"), errc::invalid_image));
    assert(failsWith(d.loadImage("\xFF\xD8\xFF\xD9"), errc::invalid_jpeg_data)); // OK in C, an image without a size
    // No height: C takes it.
    Bytes jpeg = readAll(files[0].string());
    const std::uint8_t sof[] = {0xFF, 0xC0};
    const auto at = std::search(jpeg.begin(), jpeg.end(), sof, sof + 2);
    assert(at != jpeg.end());
    const auto with = [&jpeg, &at](std::ptrdiff_t i, std::uint8_t a, std::uint8_t b) {
        Bytes changed = jpeg;
        const auto start = changed.begin() + (at - jpeg.begin()) + i;
        start[0] = a;
        start[1] = b;
        return changed;
    };
    assert(d.loadImage(jpeg));
    assert(failsWith(d.loadImage(with(5, 0, 0)), errc::invalid_jpeg_data)); // the height
    assert(failsWith(d.loadImage(with(7, 0, 0)), errc::invalid_jpeg_data)); // the width
    for (const std::uint8_t bits : {std::uint8_t{12}, std::uint8_t{16}, std::uint8_t{7}, std::uint8_t{0}})
        assert(failsWith(d.loadImage(with(4, bits, at[5])), errc::unsupported_jpeg_format)); // bits a color, C takes all
    // A small image in the header of a cut one: its end mark is not the end of the file.
    Bytes preview = {0xFF, 0xD8, 0xFF, 0xE1, 0, 8, 0xFF, 0xD8, 0xFF, 0xDA, 0xFF, 0xD9};
    preview.insert(preview.end(), jpeg.begin() + 2, jpeg.end());
    assert(d.loadImage(preview));
    preview.resize(preview.size() - 2);
    assert(failsWith(d.loadImage(preview), errc::invalid_jpeg_data));
    d = haru::orThrow(Document::create());
    assert(!d.loadImage(preview) && !d.loadImage(hidden) && !d.loadImage(with(4, 12, at[5])));
    // Nothing of all that is left in the document.
    page(d);
    assert(haru::orThrow(d.toBytes()) == ours([](Document& o) { page(o); }));
}

// --- Damaged files ---------------------------------------------------------------------------------------------------

static Bytes be16(std::initializer_list<unsigned> values)
{
    Bytes b;
    for (const unsigned v : values) {
        b.push_back(static_cast<std::uint8_t>(v >> 8));
        b.push_back(static_cast<std::uint8_t>(v));
    }
    return b;
}
static void put16(Bytes& b, std::size_t at, unsigned v)
{
    assert(at + 2 <= b.size());
    b[at] = static_cast<std::uint8_t>(v >> 8);
    b[at + 1] = static_cast<std::uint8_t>(v);
}

using Tables = std::map<std::string, Bytes>;

static Tables tablesOf(const Bytes& ttf)
{
    const haru::detail::Numbers f = {ttf.data(), ttf.size()};
    Tables t;
    for (std::uint32_t i = 0; i < f.u16(4); ++i) {
        const auto start = ttf.begin() + f.u32(12 + 16 * i + 8);
        t[std::string(reinterpret_cast<const char*>(&ttf[12 + 16 * i]), 4)] = Bytes(start, start + f.u32(12 + 16 * i + 12));
    }
    return t;
}
static Bytes makeTtf(const Tables& tables)
{
    Bytes ttf = be16({0, 1, static_cast<unsigned>(tables.size()), 0, 0, 0}), data;
    ttf[1] = 1, ttf[3] = 0;
    for (const auto& t : tables) {
        ttf.insert(ttf.end(), t.first.begin(), t.first.end());
        put32(ttf, 0);
        put32(ttf, static_cast<std::uint32_t>(12 + 16 * tables.size() + data.size()));
        put32(ttf, static_cast<std::uint32_t>(t.second.size()));
        data.insert(data.end(), t.second.begin(), t.second.end());
        data.resize((data.size() + 3) / 4 * 4);
    }
    ttf.insert(ttf.end(), data.begin(), data.end());
    return ttf;
}

// Loads the font, writes some text and saves. The code of the first error.
static std::error_code useFont(const Bytes& ttf, const std::string& text = "Hello ABC")
{
    Document d = haru::orThrow(Document::create());
    const auto font = d.loadFont(ttf);
    if (!font) {
        page(d); // a font that is refused leaves nothing behind
        assert(haru::orThrow(d.toBytes()) == ours([](Document& o) { page(o); }));
        return font.error().code;
    }
    page(d).text(*font, 12, {1, 1}, text);
    const auto file = d.toBytes();
    if (file)
        return {};
    assert(failsWith(d.toBytes(), file.error().code)); // the second time too
    return file.error().code;
}

static void testFonts()
{
    const Bytes ttf = readAll(demo + "/ttfont/PenguinAttack.ttf");
    const Tables good = tablesOf(ttf);
    assert(!useFont(ttf) && !useFont(makeTtf(good)));

    // Cut at every byte: always an error, and the one of C when C has one.
    for (std::size_t size = 0; size < ttf.size(); size += size < 400 || size + 200 > ttf.size() ? 1 : 97) {
        const Bytes cut(ttf.begin(), ttf.begin() + static_cast<std::ptrdiff_t>(size));
        Document d = haru::orThrow(Document::create());
        const auto font = d.loadFont(cut);
        assert(!font);
        if (size < 12 + 16 * good.size()) { // no whole list of tables: C looks
            const HPDF_STATUS code =
                raw([&](HPDF_Doc c) { HPDF_LoadTTFontFromMemory(c, cut.data(), static_cast<HPDF_UINT>(size), HPDF_TRUE); }).code;
            assert(failsWith(font, code ? static_cast<errc>(code) : errc::ttf_invalid_format));
        } else {
            assert(failsWith(font, errc::ttf_invalid_format));
        }
    }

    // Damaged bytes: an error or a file, never a crash.
    std::mt19937 random(3);
    int refused = 0;
    for (int round = 0; round < 1500; ++round) {
        Bytes bad = ttf;
        for (unsigned n = 1 + random() % 4; n > 0; --n) {
            // Most of them where the structure is: the list of tables with the small ones after it, cmap, loca, name.
            const std::size_t starts[] = {0, 6224, 65416, 66320}, lengths[] = {512, 1678, 404, 200}, i = random() % 5;
            bad[i == 4 ? random() % ttf.size() : starts[i] + random() % lengths[i]] = static_cast<std::uint8_t>(random() % 3 == 0 ? 0xFF : random());
        }
        refused += static_cast<bool>(useFont(bad));
    }
    std::printf("%d of 1500 damaged fonts refused\n", refused);
    assert(refused > 100 && refused < 1400);

    const auto with = [&good](const std::string& tag, const std::function<void(Bytes&)>& change) {
        Tables t = good;
        change(t[tag]);
        return makeTtf(t);
    };
    const auto without = [&good](const char* tag) {
        Tables t = good;
        t.erase(tag);
        return makeTtf(t);
    };
    for (const char* tag : {"OS/2", "cmap", "glyf", "head", "hhea", "hmtx", "loca", "maxp", "name"}) {
        const Bytes bad = without(tag);
        const HPDF_STATUS code =
            raw([&](HPDF_Doc c) { HPDF_LoadTTFontFromMemory(c, bad.data(), static_cast<HPDF_UINT>(bad.size()), HPDF_TRUE); }).code;
        assert(code == HPDF_TTF_MISSING_TABLE && useFont(bad) == errc::ttf_missing_table);
    }
    // No glyphs: C wrote behind an empty array.
    {
        Tables t = good;
        put16(t["maxp"], 4, 0);
        put16(t["hhea"], 34, 0);
        assert(useFont(makeTtf(t)) == errc::ttf_invalid_format);
    }
    assert(useFont(with("head", [](Bytes& b) { put16(b, 18, 0); })) == errc::ttf_invalid_format);      // 0 units
    assert(useFont(with("OS/2", [](Bytes& b) { put16(b, 8, 2); })) == errc::ttf_cannot_embedding_font); // forbidden
    // Glyphs that go backwards or end behind the file.
    assert(useFont(with("loca", [](Bytes& b) { put16(b, 20, 0xFFFF); })) == errc::ttf_invalid_format);
    assert(useFont(with("loca", [](Bytes& b) { put16(b, b.size() - 2, 0); })) == errc::ttf_invalid_format);
    assert(useFont(with("loca", [](Bytes& b) { put16(b, b.size() - 2, 40000); })) == errc::ttf_invalid_format); // * 2
    assert(useFont(with("hmtx", [](Bytes& b) { b.assign(b.size(), 0); })) == errc::missing_character); // C draws nothing
    { // C has no error for the end of the file here.
        Bytes bad = ttf;
        for (std::size_t i = 12; i < 12 + 16 * good.size(); i += 16)
            if (std::memcmp(&bad[i], "maxp", 4) == 0) {
                put16(bad, i + 8, static_cast<unsigned>((bad.size() - 4) >> 16));
                put16(bad, i + 10, static_cast<unsigned>(bad.size() - 4) & 0xFFFF);
                put16(bad, i + 14, 4);
            }
        assert(useFont(bad) == errc::ttf_invalid_format);
    }
    // A name that is not in the file: C leaves the whole font out and says OK. It is known only when the file is saved.
    assert(useFont(with("name", [](Bytes& b) { put16(b, 6 + 10, 0xFFFF); })) == errc::ttf_invalid_format);
    // 60000 names of 60000 bytes each, all in the same place: 3.6 GB of names from a font of 850 kB.
    const Bytes bomb = with("name", [](Bytes& b) {
        Bytes names = be16({0, 60002, 0, 1, 0, 0, 6, 1, 0, 1, 0, 0, 2, 1, 0});
        for (int i = 0; i < 60000; ++i) {
            const Bytes one = be16({1, 0, 0, 9, 60000, 0});
            names.insert(names.end(), one.begin(), one.end());
        }
        put16(names, 4, 60000);
        names.resize(std::max<std::size_t>(names.size(), 130000), 'x');
        b = names;
    });
    assert(useFont(bomb) == errc::ttf_invalid_format);

    // Glyphs made of glyphs, each of the next one: C went as deep as there are glyphs, 65000 levels.
    const auto chain = [&good](unsigned depth) {
        const unsigned count = depth + 2;
        Tables t = good;
        put16(t["maxp"], 4, count);
        put16(t["hhea"], 34, 1);
        put16(t["head"], 50, 1); // long offsets
        t["hmtx"] = Bytes(4 + 2 * (count - 1), 1);
        t["cmap"] = be16({0, 1, 3, 1, 0, 12, 4, 32, 0, 4, 4, 1, 0, 'A', 0xFFFF, 0, 'A', 0xFFFF, 0x10000 + 1 - 'A', 1, 0, 0});
        Bytes glyf, loca;
        put32(loca, 0); // glyph 0 is empty
        for (unsigned i = 1; i < count; ++i) {
            put32(loca, static_cast<std::uint32_t>(glyf.size()));
            const Bytes one = i + 1 < count ? be16({0xFFFF, 0, 0, 0, 0, 0, i + 1, 0}) : be16({0, 0, 0, 0, 0, 0});
            glyf.insert(glyf.end(), one.begin(), one.end());
        }
        put32(loca, static_cast<std::uint32_t>(glyf.size()));
        t["glyf"] = glyf;
        t["loca"] = loca;
        return makeTtf(t);
    };
    assert(!useFont(chain(3), "AA") && !useFont(chain(60), "A"));
    assert(useFont(chain(70), "A") == errc::ttf_invalid_format && useFont(chain(65000), "A") == errc::ttf_invalid_format);
    { // Each time again, and never in the way of the next call.
        Document d = haru::orThrow(Document::create());
        const haru::Font f = haru::orThrow(d.loadFont(chain(70)));
        Page p = page(d);
        for (int i = 0; i < 3; ++i) {
            assert(failsWith(f.width(12, "A"), errc::ttf_invalid_format) && p.line({1, 1}, {2, 2}));
            assert(failsWith(f.width(12, "AB"), errc::missing_character) && p.line({1, 1}, {2, 2}));
            assert(failsWith(p.text(f, 12, {1, 1}, "A"), errc::ttf_invalid_format) && p.line({1, 1}, {2, 2}));
            assert(failsWith(p.text(f, 12, {1, 1}, "AB"), errc::missing_character) && p.line({1, 1}, {2, 2}));
        }
    }
    { // A good font whose last glyph is empty, like many spaces: it ends where the file ends.
        const haru::detail::Numbers loca = {good.at("loca").data(), good.at("loca").size()};
        const std::uint32_t count = haru::detail::Numbers{good.at("maxp").data(), 6}.u16(4), end = loca.u16(2 * count);
        Tables t = tablesOf(ttf);
        t["cmap"] = be16({0, 1, 3, 1, 0, 12, 4, 32, 0, 4, 4, 1, 0, 'A', 0xFFFF, 0, 'A', 0xFFFF, 0x10000 + count - 1 - 'A', 1, 0, 0});
        put16(t["loca"], 2 * count - 2, end);
        Bytes font = makeTtf(t);
        for (std::size_t i = 12; i < 12 + 16 * t.size(); i += 16)
            if (std::memcmp(&font[i], "glyf", 4) == 0) { // moved to the end of the file
                const std::size_t start = font.size();
                font.insert(font.end(), t["glyf"].begin(), t["glyf"].begin() + 2 * end);
                put16(font, i + 8, static_cast<unsigned>(start >> 16));
                put16(font, i + 10, static_cast<unsigned>(start & 0xFFFF));
                put16(font, i + 12, 2 * end >> 16);
                put16(font, i + 14, 2 * end & 0xFFFF);
            }
        assert(!useFont(font, "AAA"));
    }
    // The characters first..last are the glyphs from `glyph` on.
    const auto mapped = [&good](unsigned first, unsigned last, unsigned glyph) {
        Tables t = good;
        t["cmap"] = be16({0, 1, 3, 1, 0, 12, 4, 32, 0, 4, 4, 1, 0, last, 0xFFFF, 0, first, 0xFFFF, 0x10000 + glyph - first, 1, 0, 0});
        return makeTtf(t);
    };
    assert(!useFont(mapped('A', 'C', 36), "ABC") && useFont(mapped('A', 'C', 36), "D") == errc::missing_character);
    assert(useFont(mapped('A', 'A', 60000), "A") == errc::missing_character); // the font has 201 glyphs
    // What some fonts have a glyph for, but C ends the text there or does not write the character.
    assert(useFont(mapped(0, 0xFFFE, 1), std::string("a\0b", 3)) == errc::missing_character);
    assert(useFont(mapped(0, 0xFFFE, 1), "a\tb") == errc::missing_character);
    assert(useFont(mapped(0xFFFF, 0xFFFF, 1), "\xEF\xBF\xBF") == errc::missing_character);
    // A no-break space: the font's own, or its space.
    const auto draw = [](const Bytes& font, const char* text) {
        return ours([&](Document& d) { page(d).text(haru::orThrow(d.loadFont(font)), 12, {1, 1}, text); });
    };
    assert(draw(mapped(' ', 'Z', 3), "A\xC2\xA0" "B") == draw(mapped(' ', 'Z', 3), "A B"));
    assert(draw(mapped(' ', 0xFF, 3), "A\xC2\xA0" "B") != draw(mapped(' ', 0xFF, 3), "A B"));

    // The character table points one behind the end of the list of glyphs.
    for (const unsigned offset : {2u, 4u, 6u}) {
        Tables t = good;
        t["cmap"] = be16({0, 1, 3, 1, 0, 12, 4, 34, 0, 4, 4, 1, 0, 'A', 0xFFFF, 0, 'A', 0xFFFF, 0, 1, offset + 2, 0, 5});
        const std::error_code e = useFont(makeTtf(t), "A");
        assert(offset == 2 ? !e : e == errc::missing_character);
    }

    // Two fonts with one name: C goes on with the first.
    Bytes other = ttf;
    ++other.back(); // no text needs that byte
    Document d = haru::orThrow(Document::create());
    penguin(d);
    assert(failsWith(d.loadFont(other), errc::font_exists));
    const Bytes courier = with("name", [](Bytes& b) {
        b = be16({0, 2, 30, 1, 0, 0, 6, 7, 0, 1, 0, 0, 2, 7, 7});
        for (const char c : std::string("CourierRegular"))
            b.push_back(static_cast<std::uint8_t>(c));
    });
    assert(d.loadFont(courier) && d.font(StandardFont::CourierBold));
    assert(failsWith(d.font(StandardFont::Courier), errc::font_exists));
    Document e = haru::orThrow(Document::create());
    assert(e.font(StandardFont::Courier) && failsWith(e.loadFont(courier), errc::font_exists));
    // A font that is refused does not keep its name. No name at all is refused too.
    Tables damaged = tablesOf(courier);
    damaged["cmap"] = be16({0, 1, 3, 1, 0, 12, 4, 16, 0, 0, 0, 0, 0, 0});
    e = haru::orThrow(Document::create());
    assert(!e.loadFont(makeTtf(damaged)) && e.font(StandardFont::Courier));
    assert(useFont(with("name", [](Bytes& b) {
               b = be16({0, 2, 30, 1, 0, 0, 6, 0, 0, 1, 0, 0, 2, 7, 0});
               for (const char c : std::string("Regular"))
                   b.push_back(static_cast<std::uint8_t>(c));
           })) == errc::name_invalid_value);
    // Loaded by a C function: C reads such a font from the file, or has thrown it away.
    for (const HPDF_BOOL embed : {HPDF_TRUE, HPDF_FALSE}) {
        e = haru::orThrow(Document::create());
        HPDF_LoadTTFontFromFile(e.handle(), (demo + "/ttfont/PenguinAttack.ttf").c_str(), embed);
        assert(failsWith(e.loadFont(ttf), errc::font_exists) && e.addPage());
    }
    // A space in the name.
    const Bytes spaced = with("name", [](Bytes& b) {
        b = be16({0, 2, 30, 1, 0, 0, 6, 8, 0, 1, 0, 0, 2, 7, 8});
        for (const char c : std::string("Ev 5 0 RRegular"))
            b.push_back(static_cast<std::uint8_t>(c));
    });
    const Bytes named = ours([&](Document& o) { page(o).text(haru::orThrow(o.loadFont(spaced)), 9, {1, 1}, "a"); }, haru::Compression::Off);
    const std::string all(named.begin(), named.end());
    assert(all.find("/BaseFont /HPDFAA+Ev#205#200#20R\n") != all.npos);
}

static void testDamagedImages()
{
    std::mt19937 random(4);
    std::vector<fs::path> files = {demo + "/images/gray.jpg"};
    for (const auto& entry : fs::directory_iterator(demo + "/pngsuite"))
        if (entry.path().extension() == ".png")
            files.push_back(entry.path());
    const auto load = [](HPDF_Doc c, const Bytes& b) {
        return b[0] == 0xFF ? HPDF_LoadJpegImageFromMem(c, b.data(), static_cast<HPDF_UINT>(b.size()))
                            : HPDF_LoadPngImageFromMem(c, b.data(), static_cast<HPDF_UINT>(b.size()));
    };
    for (const fs::path& file : files) {
        const Bytes good = readAll(file.string()), result = withImage(good);
        const bool png = file.extension() == ".png";
        // Cut at every byte: an error, or the whole picture when only the end of a PNG is missing.
        for (std::size_t size = 0; size < good.size(); size += png || size < 300 || size + 50 > good.size() ? 1 : 211) {
            const Bytes cut(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(size));
            Document d = haru::orThrow(Document::create());
            const auto image = d.loadImage(cut);
            assert(image ? png && size + 20 > good.size() && withImage(cut) == result
                         : image.error().code != errc::missing_character && ++errors > 0);
            if (size > 8 && !image) {
                HPDF_STATUS code = raw([&](HPDF_Doc c) { load(c, cut); }).code;
                assert(failsWith(image, code ? static_cast<errc>(code) : errc::invalid_jpeg_data));
            }
        }
        // Damaged bytes: what C says, with the checks of the wrapper on top.
        for (int round = 0; round < (png ? 150 : 300); ++round) {
            Bytes bad = good;
            for (unsigned n = 1 + random() % 3; n > 0; --n)
                bad[2 + random() % (random() % 2 ? std::min<std::size_t>(bad.size(), 200) - 2 : bad.size() - 2)] =
                    static_cast<std::uint8_t>(random() % 3 == 0 ? 0xFF : random());
            Document d = haru::orThrow(Document::create());
            const auto image = d.loadImage(bad);
            const Raw theirs = raw([&](HPDF_Doc c) {
                const HPDF_Page p = rawPage(c);
                const HPDF_Image i = load(c, bad);
                if (i)
                    HPDF_Page_DrawImage(p, i, 10, 20, 30, 40);
            });
            if (image) {
                assert(theirs.code == HPDF_OK && withImage(bad) == theirs.file);
            } else {
                const std::error_code code = image.error().code;
                assert(theirs.code ? code == static_cast<errc>(theirs.code) || code == errc::invalid_image
                                   : code == errc::invalid_jpeg_data || code == errc::unsupported_jpeg_format);
                page(d);
                assert(haru::orThrow(d.toBytes()) == ours([](Document& o) { page(o); }));
                ++errors;
            }
            ++cases;
        }
    }
}

// --- Errors that stay, objects that outlive others, files ------------------------------------------------------------

static bool isGone(Page p) // every call is an error, and none of them crashes
{
    const std::error_code gone = std::make_error_code(std::errc::invalid_argument);
    return !p.handle() && failsWith(p.line({1, 1}, {2, 2}), gone) && failsWith(p.setLineWidth(1), gone) &&
           failsWith(p.rectangle({1, 1, 2, 2}), gone) && failsWith(p.link({1, 1, 2, 2}, "x"), gone) && p.width() > 0;
}

static void testLife()
{
    const std::error_code gone = std::make_error_code(std::errc::invalid_argument);
    { // The first error stays, with its page.
        Document d = haru::orThrow(Document::create());
        Page one = page(d), two = page(d);
        const haru::Font font = helvetica(d);
        assert(one.line({1, 1}, {2, 2}) && two.line({1, 1}, {2, 2}));
        two.setFillColor(0xFFFFFFFF);
        one.setLineWidth(-1);
        assert(one.line({1, 1}, {2, 2})); // the calls after it still work
        for (int i = 0; i < 2; ++i) {
            const auto r = d.toBytes();
            assert(failsWith(r, errc::page_out_of_range) && r.error().message.find("page 2: ") != std::string::npos);
        }
        const fs::path never = temporary("haru_test_never.pdf");
        assert(failsWith(d.save(never), errc::page_out_of_range) && !fs::exists(never));
        d.clearError(); // two calls failed, and one of them may be one that nobody has seen
        assert(failsWith(d.toBytes(), errc::page_out_of_range));
        d.clearError();
        d.clearError();
        assert(d.toBytes());
        { // A password that was not set, and an error that the program has handled.
            Document o = haru::orThrow(Document::create());
            Page p = page(o);
            o.protect({"has\xC5\x82o", "x", true, true, true, true});
            assert(!p.text(helvetica(o), 12, {1, 1}, "\x80"));
            for (int i = 0; i < 5; ++i)
                o.clearError();
            const auto r = o.toBytes();
            assert(failsWith(r, errc::encrypt_invalid_password));
            assert(o.protect({"", "x", true, true, true, true}) && o.toBytes()); // the next one works
        }
        for (const HPDF_UINT32 read : {0u, 100u, 5000u}) { // the program has used the stream of C itself
            Document o = haru::orThrow(Document::create(haru::Compression::Off));
            const auto fill = [](Document& x) { page(x).text(penguin(x), 9, {1, 1}, "Hello"); };
            fill(o);
            HPDF_SaveToStream(o.handle());
            Bytes some(read + 1);
            HPDF_UINT32 size = read;
            if (read != 0)
                HPDF_ReadFromStream(o.handle(), some.data(), &size);
            HPDF_ResetError(o.handle());
            assert(haru::orThrow(o.toBytes()) == raw([](HPDF_Doc c) {
                       const HPDF_Page p = rawPage(c);
                       rawText(c, p, rawPenguin(c), 9, 1, 1, {{"UTF-8", "Hello"}});
                       HPDF_SaveToStream(c); // the second time C writes the font as another object
                   }, haru::Compression::Off).file);
        }
        { // To clear when nothing has failed changes nothing.
            Document o = haru::orThrow(Document::create());
            Page p = page(o);
            o.clearError();
            assert(!p.setLineWidth(-1));
            o.clearError();
            assert(o.toBytes());
        }
        // Errors of calls that give a value are not kept.
        Document e = haru::orThrow(Document::create());
        page(e);
        assert(!e.addPage(1, 1) && !e.loadFont("x") && !e.loadImage("x") && !helvetica(e).width(-1, "x"));
        assert(e.toBytes());
        // But textBox() draws.
        Document f = haru::orThrow(Document::create());
        assert(!page(f).textBox(helvetica(f), 12, {}, "x"));
        assert(failsWith(f.toBytes(), errc::page_insufficient_space));
    }
    // The error of a C function stays too, whichever call sees it first: what C should have drawn is missing.
    const std::function<void(Document&, Page&, const haru::Font&)> first[] = {
        [](Document& d, Page&, const haru::Font&) { assert(failsWith(d.toBytes(), errc::page_invalid_font_size)); },
        [](Document&, Page&, const haru::Font& f) { assert(failsWith(f.width(9, "x"), errc::page_invalid_font_size)); },
        [](Document& d, Page&, const haru::Font&) { assert(failsWith(d.addPage(), errc::page_invalid_font_size)); },
        [](Document& d, Page&, const haru::Font&) { assert(failsWith(d.loadImage("x"), errc::page_invalid_font_size)); },
        [](Document& d, Page&, const haru::Font&) { assert(failsWith(d.loadFont("x"), errc::page_invalid_font_size)); },
        [](Document& d, Page&, const haru::Font&) { assert(failsWith(d.font(StandardFont::Courier), errc::page_invalid_font_size)); },
        [](Document&, Page& p, const haru::Font&) { assert(failsWith(p.line({1, 1}, {2, 2}), errc::page_invalid_font_size)); },
    };
    for (const auto& call : first) {
        Document d = haru::orThrow(Document::create());
        Page p = page(d);
        const haru::Font f = helvetica(d);
        HPDF_Page_SetFontAndSize(p.handle(), HPDF_GetFont(d.handle(), "Helvetica", nullptr), 700);
        call(d, p, f);
        for (int i = 0; i < 2; ++i)
            assert(failsWith(d.toBytes(), errc::page_invalid_font_size));
        d.clearError(); // one failed call
        assert(d.toBytes());
    }
    { // Objects of another document.
        Document a = haru::orThrow(Document::create()), b = haru::orThrow(Document::create());
        Page p = page(a), q = page(b);
        const haru::Font font = helvetica(b), ttf = penguin(b);
        const haru::Image image = haru::orThrow(b.loadImageFile(demo + "/images/rgb.jpg"));
        assert(failsWith(p.text(font, 12, {1, 1}, "x"), errc::page_invalid_font));
        assert(failsWith(p.text(ttf, 12, {1, 1}, "x"), errc::page_invalid_font));
        assert(failsWith(p.textBox(ttf, 12, {1, 1, 99, 99}, "x"), errc::page_invalid_font));
        assert(failsWith(p.drawImage(image, {1, 1, 1, 1}), errc::page_invalid_xobject));
        assert(static_cast<HPDF_PageAttr>(p.handle()->attr)->stream->size == 0);
        assert(failsWith(a.addBookmark("x", q), errc::invalid_page));
        assert(raw([&](HPDF_Doc c) { HPDF_Page_ExecuteXObject(rawPage(c), image.handle()); }).code == HPDF_PAGE_INVALID_XOBJECT);
        assert(raw([&](HPDF_Doc c) { HPDF_Page_SetFontAndSize(rawPage(c), ttf.handle(), 1); }).code == HPDF_PAGE_INVALID_FONT);
        for (int i = 0; i < 5; ++i)
            a.clearError();
        assert(a.toBytes() && b.toBytes());
    }
    { // They outlive the document: saved, gone, replaced or moved.
        auto d = std::make_unique<Document>(haru::orThrow(Document::create()));
        Page p = page(*d);
        const haru::Font font = helvetica(*d), ttf = penguin(*d);
        const haru::Image image = haru::orThrow(d->loadImageFile(demo + "/images/rgb.jpg"));
        assert(p.handle() && ttf.handle() && !font.handle() && image.handle() && d->handle());
        const auto check = [&] {
            assert(isGone(p) && !ttf.handle() && !image.handle() && image.width() == 240);
            assert(failsWith(font.width(12, "x"), gone) && failsWith(ttf.width(12, "x"), gone));
            assert(failsWith(p.text(ttf, 12, {1, 1}, "x"), gone) && failsWith(p.drawImage(image, {1, 1, 1, 1}), gone));
        };
        Document moved = std::move(*d);
        assert(p.line({1, 1}, {2, 2})); // follows the document
        assert(failsWith(d->toBytes(), gone) && failsWith(d->addPage(), gone) && failsWith(d->font(StandardFont::Courier), gone));
        assert(failsWith(d->setInfo({}), gone) && failsWith(d->protect({}), gone) && failsWith(d->loadImage("x"), gone));
        assert(failsWith(d->addBookmark("x", p), gone) && failsWith(d->loadFont("x"), gone) && !d->handle());
        d->clearError();
        Document& self = moved;
        moved = std::move(self);
        const Bytes file = haru::orThrow(moved.toBytes());
        assert(file.size() > 1000);
        check();
        assert(failsWith(moved.addPage(), gone) && failsWith(moved.setInfo({}), gone) && !moved.handle());
        assert(failsWith(moved.toBytes(), gone)); // what was drawn too late is not in the file
        for (int i = 0; i < 99; ++i)
            moved.clearError();
        for (int i = 0; i < 2; ++i) // as often as you like
            assert(haru::orThrow(moved.toBytes()) == file);
        *d = haru::orThrow(Document::create());
        p = page(*d);
        *d = haru::orThrow(Document::create());
        assert(isGone(p));
        p = page(*d);
        d.reset();
        assert(isGone(p));
        const Page q = std::move(p);
        assert(failsWith(p.line({1, 1}, {2, 2}), gone));
    }
}

static void testFiles()
{
    const fs::path dir = temporary(u"haru_test_\u0105\u4E2D"); // no code page has both
    fs::create_directories(dir);
    const fs::path pdf = dir / fs::path(u"za\u017C\u00F3\u0142\u0107.pdf"), ttf = dir / fs::path(u"\u0142.ttf"), png = dir / fs::path(u"\u0142.png");
    fs::copy_file(demo + "/ttfont/PenguinAttack.ttf", ttf);
    fs::copy_file(demo + "/pngsuite/basn6a08.png", png);
    const auto read = [](const fs::path& path) { return haru::orThrow(haru::detail::readFile(path)); };

    Document d = haru::orThrow(Document::create());
    page(d).text(haru::orThrow(d.loadFontFile(ttf)), 12, {1, 1}, "Hello");
    page(d).drawImage(haru::orThrow(d.loadImageFile(png)), {1, 1, 9, 9});
    assert(failsWith(d.save(dir / "none" / "x.pdf"), std::make_error_code(std::errc::no_such_file_or_directory)));
    assert(!d.save(dir)); // a folder
    assert(!fs::exists(dir / "none"));
    fs::path::string_type nul = pdf.native();
    nul.push_back(0);
    nul.push_back('x');
    assert(failsWith(d.save(fs::path(nul)), std::make_error_code(std::errc::invalid_argument)) && !fs::exists(pdf));
    haru::orThrow(haru::Result<void>(d.save(pdf))); // may be repeated after an error
    const Bytes file = haru::orThrow(d.toBytes());
    assert(read(pdf) == file);
    { // Over a longer file.
        const haru::detail::File f = haru::detail::openFile(pdf, true);
        const Bytes longer(file.size() * 2, 'x');
        assert(std::fwrite(longer.data(), 1, longer.size(), f.get()) == longer.size());
    }
    assert(d.save(pdf) && read(pdf) == file);
#ifdef _WIN32
    { // Another program has locked the file: it opens, and only the write fails.
        const haru::detail::File other = haru::detail::openFile(pdf, false);
        assert(_locking(_fileno(other.get()), _LK_NBLCK, 1 << 30) == 0);
        assert(failsWith(d.save(pdf), std::make_error_code(std::errc::permission_denied)));
        assert(fs::file_size(pdf) == 0); // no half of a file
        // A small file stays in the buffer of C until it is closed: only that fails.
        Document small = haru::orThrow(Document::create());
        page(small);
        assert(haru::orThrow(small.toBytes()).size() < 1000);
        assert(failsWith(small.save(pdf), std::make_error_code(std::errc::permission_denied)));
    }
#elif defined(__linux__)
    assert(failsWith(d.save("/dev/full"), std::make_error_code(std::errc::no_space_on_device)));
    Document small = haru::orThrow(Document::create());
    page(small); // stays in the buffer of C until the file is closed
    assert(failsWith(small.save("/dev/full"), std::make_error_code(std::errc::no_space_on_device)));
#endif
    assert(d.save(pdf) && read(pdf) == file);

    Document e = haru::orThrow(Document::create());
    const std::error_code none = std::make_error_code(std::errc::no_such_file_or_directory);
    assert(failsWith(e.loadFontFile(dir / "none"), none) && failsWith(e.loadImageFile(dir / "none"), none));
    assert(!e.loadFontFile(dir) && failsWith(e.loadFontFile(png), errc::ttf_invalid_format));
    assert(failsWith(e.loadImageFile(ttf), errc::invalid_image));
    fs::remove_all(dir); // works on Windows only when every file is closed
    assert(!fs::exists(dir));
}

static void testThreads() // one document in each: C has no state that they share
{
    const Bytes damaged = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 0};
    const auto make = [&damaged] {
        return ours([&](Document& d) {
            Page p = page(d);
            p.text(penguin(d), 12, {50, 50}, "Hello");
            p.text(helvetica(d), 12, {50, 80}, polish);
            p.drawImage(haru::orThrow(d.loadImageFile(demo + "/pngsuite/basn6a08.png")), {1, 1, 9, 9});
            assert(!d.loadImage(damaged));
        });
    };
    const Bytes alone = make();
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; ++i)
        threads.emplace_back([&] {
            for (int k = 0; k < 20; ++k)
                assert(make() == alone);
        });
    for (std::thread& t : threads)
        t.join();
}

static void testErrors()
{
    assert(std::string(haru::category().name()) == "libharu");
    for (int c = HPDF_ARRAY_COUNT_ERR; c <= HPDF_INVALID_SHADING_TYPE; ++c)
        assert(!haru::category().message(c).empty());
    assert(static_cast<int>(errc::libpng_error) == HPDF_LIBPNG_ERROR && haru::category().message(1) == "libharu error 1");
    try {
        haru::orThrow(haru::orThrow(Document::create()).addPage(1, 1));
        assert(false);
    } catch (const std::system_error& e) {
        assert(e.code() == errc::page_invalid_size);
    }
    try {
        Document d = haru::orThrow(Document::create());
        haru::orThrow<void>(page(d).setLineWidth(-1));
        assert(false);
    } catch (const std::system_error& e) {
        assert(e.code() == errc::page_out_of_range && std::string(e.what()).find("page 1") == 0);
    }
    // The detail code of C is in the message: which table is missing.
    Document d = haru::orThrow(Document::create());
    Tables noGlyphs = tablesOf(readAll(demo + "/ttfont/PenguinAttack.ttf"));
    noGlyphs.erase("glyf");
    assert(d.loadFont(makeTtf(noGlyphs)).error().message.find("(detail 4)") != std::string::npos);

    const auto off = ours([](Document& o) { page(o).text(penguin(o), 9, {1, 1}, "a"); }, haru::Compression::Off);
    const auto on = ours([](Document& o) { page(o).text(penguin(o), 9, {1, 1}, "a"); });
    const std::string text(off.begin(), off.end());
    assert(on.size() * 4 < off.size() && text.find("beginbfrange\n<0000> <FFFF> <0000>") != text.npos); // text can be found
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0); // else a failed assert loses what was printed before it
#ifdef _MSC_VER // a failed assert prints and exits instead of opening a dialog
    _set_error_mode(_OUT_TO_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
    const std::pair<const char*, void (*)()> all[] = {
        {"text", testText},   {"text box", testTextBox}, {"drawing", testDrawing},     {"document", testDocument},
        {"protect", testProtect}, {"images", testImages}, {"fonts", testFonts},        {"damaged images", testDamagedImages},
        {"life", testLife},   {"files", testFiles},      {"threads", testThreads},
        {"errors", testErrors}};
    for (const auto& test : all) {
        const std::clock_t start = std::clock();
#ifdef _DEBUG // MSVC: nothing of C or of the wrapper is left in memory
        _CrtMemState before, after, difference;
        _CrtMemCheckpoint(&before);
        test.second();
        _CrtMemCheckpoint(&after);
        if (_CrtMemDifference(&difference, &before, &after)) {
            _CrtSetReportMode(_CRT_WARN, _CRTDBG_MODE_FILE);
            _CrtSetReportFile(_CRT_WARN, _CRTDBG_FILE_STDERR);
            _CrtMemDumpAllObjectsSince(&before);
            assert(difference.lCounts[_NORMAL_BLOCK] == 0);
        }
#else
        test.second();
#endif
        std::printf("%-15s %6.2f s\n", test.first, static_cast<double>(std::clock() - start) / CLOCKS_PER_SEC);
    }
    std::printf("%d cases, %d errors, all the same as in C or on purpose different\n", cases.load(), errors.load());
}
