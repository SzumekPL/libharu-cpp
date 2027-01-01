<p align="center">
  <img width="592" src="docs/logo.svg" alt="libharu-cpp: pdf files for modern C++">
</p>

<p align="center">
  <img src="https://img.shields.io/badge/C%2B%2B-17%20%7C%2023-a855f7?style=flat-square" alt="C++17 and C++23">
  <img src="https://img.shields.io/badge/libharu-2.4.6-f87171?style=flat-square" alt="libharu 2.4.6">
  <img src="https://img.shields.io/badge/wrapper-one%20header-0ea5e9?style=flat-square" alt="the wrapper is one header">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-3fb950?style=flat-square" alt="MIT license"></a>
</p>

<p align="center">
  <a href="#-quick-start">Quick start</a> ·
  <a href="#-api">API</a> ·
  <a href="#-errors">Errors</a> ·
  <a href="#-differences-from-the-c-api">Differences from C</a>
</p>

<h1></h1>

<img align="right" width="50%" src="docs/typed.svg" alt="The same job: 25 lines in C, 6 with libharu-cpp">

**The libharu you know, without the pain of C.**

A small C++17/C++23 wrapper for [libharu](https://github.com/libharu/libharu) 2.4.6, the C library that makes PDF files.

- **Easy:** text in UTF-8, also with letters outside ASCII, and long text breaks into lines itself.
- **Safe:** no pointers to watch, and a file appears only when the whole document is good.
- **Clear:** errors are values (`std::expected`) with the page number, or exceptions with `haru::orThrow`.
- **Small:** one header, C++17 or C++23.

<br clear="right">

## 🚀 Quick start

### Step 1. Add it to your project

<details>
<summary><b>As a subfolder</b></summary>
<br>

```cmake
add_subdirectory(libharu-cpp)
target_link_libraries(my_app PRIVATE libharu_cpp::libharu_cpp)
```

</details>

<details>
<summary><b>As an installed package</b></summary>
<br>

First `cmake --install build --prefix <folder>`, then:

```cmake
find_package(libharu_cpp CONFIG REQUIRED) # with -DCMAKE_PREFIX_PATH=<folder>
target_link_libraries(my_app PRIVATE libharu_cpp::libharu_cpp)
```

The install puts the libharu headers and the two C++17 headers in the subfolder `libharu_cpp`, and names the C library (libharu together with zlib and libpng) `libharu_cpp_c`, so it does not overwrite system files.

</details>

### Step 2. Use it

```cpp
#include <haru.hpp>
#include <cstdio>

int main()
{
    auto doc = haru::Document::create().value();
    auto page = doc.addPage().value(); // A4
    auto font = doc.font(haru::StandardFont::Helvetica).value();

    page.text(font, 24, {50, 780}, "Zażółć gęślą jaźń");
    page.line({50, 770}, {545, 770});

    if (auto r = doc.save("report.pdf"); !r) { // also the first error from the lines above
        std::fprintf(stderr, "%s\n", r.error().message.c_str());
        return 1;
    }
}
```

A longer text on many pages, your own font, an image and colors, here with exceptions (`haru::orThrow` throws `std::system_error`):

```cpp
const haru::Font font = haru::orThrow(doc.loadFontFile("DejaVuSans.ttf"));
const haru::Image logo = haru::orThrow(doc.loadImageFile("logo.png"));

std::string_view rest = text;
while (!rest.empty()) {
    haru::Page page = haru::orThrow(doc.addPage(haru::Paper::A4, haru::Orientation::Portrait));
    page.drawImage(logo, {50, 760, 100, 100.0 * logo.height() / logo.width()});
    page.setFillColor(0x1F4E79); // 0xRRGGBB, also the color of text
    page.rectangle({50, 740, 495, 4}, haru::Paint::Fill);
    page.setFillColor(0x000000);
    rest = haru::orThrow(page.textBox(font, 11, {50, 50, 495, 680}, rest)); // returns what did not fit
}
doc.setInfo({"Report", "John Smith", "", "", ""}); // title, author, subject, keywords, program
haru::orThrow(doc.save(path));
```

Coordinates are in points (1/72 inch, A4 is 595 × 842), and the point (0, 0) is the lower left corner of the page, as in PDF. MSVC reads letters outside ASCII in the literals of your code correctly only with the option `/utf-8`.

## 📖 API

| Call | What it does |
|---|---|
| `haru::Document::create(compression = On)` | A new document, all in memory. `Compression::Off` gives a PDF that is easier to look into. |
| `Document::addPage(paper = A4, orientation = Portrait)`, `addPage(width, height)` | A new page at the end: a size from `haru::Paper`, or sides of 3–14400 points. |
| `Document::font(which)` | One of the 12 fonts that every PDF reader has: Helvetica, Times and Courier in four styles. |
| `Document::loadFont(bytes)`, `loadFontFile(path)` | A TrueType font (`.ttf`). Only the characters that you use go into the PDF. |
| `Document::loadImage(bytes)`, `loadImageFile(path)` | A PNG or JPEG image. The transparency of a PNG stays. |
| `Document::setInfo(info)` | The properties of the document: `haru::Info`. It replaces all of them, so an empty text removes the previous one. |
| `Document::addBookmark(title, page, level = 0)` | An entry in the table of contents of the reader. Level 1 goes under the last entry of level 0 and so on, up to 64 levels. |
| `Document::protect(protection)` | Passwords and restrictions: `haru::Protection`. |
| `Document::save(path)`, `toBytes()` | Ends the document and writes a file, or gives it in memory (`haru::Bytes`). |
| `Document::clearError()` | Forgets one failed call that would stop `save()`. |
| `Page::text(font, size, at, text)` | One line of text from a point on the baseline. |
| `Page::textBox(font, size, box, text, align = Left, lineHeight = 1.2)` | Text broken into lines in a rectangle, from the top. Returns the rest that did not fit. |
| `Page::line`, `rectangle`, `circle`, `draw(path)` | Drawing: `Paint::Stroke`, `Fill` or `FillAndStroke`. `haru::Path` joins lines and Bézier curves. |
| `Page::setFillColor`, `setStrokeColor`, `setLineWidth` | They are valid on this page from this place on. |
| `Page::drawImage(image, rect)` | An image stretched to a rectangle. |
| `Page::link(rect, url)` | The rectangle opens a web page. The link itself draws nothing. |
| `Font::width(size, text)` | The width of a line of text in points. |
| `handle()` | The raw `HPDF_Doc`, `HPDF_Page`, `HPDF_Image` and `HPDF_Font` for the other C functions; `NULL` after saving. |
| `haru::Result<T>`, `haru::Status` | `haru::expected<T, haru::Error>`; `Status` is a `Result<void>` that you may ignore. |
| `haru::expected`, `haru::span` | `std::expected` and `std::span` when the standard library has them (C++23, C++20); in C++17 `tl::expected` and `nonstd::span` (span-lite) with almost the same interface. |
| `haru::orThrow(result)` | Returns the value or throws `std::system_error` with the same code. |

C can do what the wrapper does not have. For example text at an angle:

```cpp
const HPDF_Page p = page.handle();
HPDF_Page_GSave(p);
HPDF_Page_BeginText(p);
HPDF_Page_SetFontAndSize(p, font.handle(), 60); // a font from loadFont(); text in UTF-8
HPDF_Page_SetTextMatrix(p, 0.707f, 0.707f, -0.707f, 0.707f, 150, 250);
HPDF_Page_ShowText(p, "COPY");
HPDF_Page_EndText(p);
HPDF_Page_GRestore(p);
```

An error of such a call comes back from the next call of the wrapper, at the latest from `save()`, and stops the writing in the same way as an error of drawing: until `clearError()`.

## 💾 When the file appears

- **Only in `save()`.** A program that stops in the middle or throws an exception does not leave a file that looks complete. The destructor without `save()` drops the document.
- **You cannot miss an error of drawing.** You can check the result of `text` and the others at once or ignore it: `save()` then gives the first of these errors, with the page number (`page 2: ...`), and writes nothing. When your program has handled an error itself, it calls `clearError()`: once for each such failed call, so an error that nobody saw still stops the writing. `loadFont`, `loadImage`, `addPage`, `font` and `width` return a value, do not stop the writing and do not need `clearError()`. A call that failed drew nothing.
- **A failed `protect()`** stops the writing until a next `protect()` succeeds. `clearError()` does not change this, so a file does not go out without a password by mistake.
- **You can repeat a failed `save()`**, also with another path: the document stays ready in memory. You cannot skip the result of `save()` and `toBytes()` without a compiler warning (`[[nodiscard]]`).
- **An old file** with the same name stays untouched if it cannot be opened for writing. When the disk gets full while writing, an empty file (0 bytes) stays, never a cut one.
- **After `save()` and `toBytes()`** you can no longer change the document. A `Page`, `Font` or `Image` that outlived the document gives the error `invalid_argument`, and does not read freed memory. Used in another document they also give an error.

## 🔤 Fonts and letters

- **The built-in fonts** have the letters of most European languages written in the Latin alphabet: Polish, Czech, Romanian, Turkish, Lithuanian and others. The wrapper chooses the encodings, also several in one text. They do not have for example Welsh, Maltese and Vietnamese letters, Cyrillic, Greek, and characters like `≤`. Some readers draw and copy the Romanian `ț` as the older `ţ`, with a cedilla. The built-in fonts are not in the file, so the look depends on the reader: when it must always be the same, load a TrueType font.
- **A character that the font does not have** is the error `haru::errc::missing_character` with its number, not an empty place. This is also true for a new line and a tab in `text()`. `textBox()` breaks the text at new lines.
- **Emoji** and other characters over U+FFFF are not possible in text, a title and bookmarks: libharu does not have them.
- Scripts in which letters join or go from the right (Arabic, Hebrew, Hindi) need HarfBuzz. libharu draws character by character, without kerning.

## 🚨 Errors

`result.error()` is `haru::Error { std::error_code code; std::string message; }`. The `HPDF_*` codes from C have the category `"libharu"` and names in `haru::errc`: `e.code == haru::errc::libpng_error`. When C gives a detail code, it is in the text: `(detail 4)`.

| Code | When |
|---|---|
| `haru::errc::missing_character` | the font does not have a character from the text (the only code that is not in C) |
| `haru::errc::page_invalid_font_size` | a font size outside the range from 0 to 600 |
| `haru::errc::page_insufficient_space` | not even one line fits in the rectangle of `textBox` |
| `haru::errc::real_out_of_range` | a coordinate is NaN or outside ±1000000 |
| `haru::errc::page_out_of_range` | a color bigger than `0xFFFFFF`, a negative line width, a wrong line height |
| `haru::errc::page_invalid_size` | a side of a page outside 3–14400 points |
| `haru::errc::page_invalid_font`, `page_invalid_xobject`, `invalid_page` | a font, an image or a page from another document |
| `haru::errc::page_invalid_gmode` | a path without `moveTo` at the start, or a text started with a C function and not ended |
| `haru::errc::ttf_missing_table`, `ttf_invalid_format`, `stream_eof` | this is not a TrueType font, or it is damaged |
| `haru::errc::ttf_cannot_embedding_font` | the font does not allow putting it in files |
| `haru::errc::font_exists` | another font with the same name is already loaded |
| `haru::errc::invalid_image`, `libpng_error`, `invalid_jpeg_data`, `unsupported_jpeg_format` | this is not PNG or JPEG, a damaged file, a PNG over 268 million pixels, a JPEG that does not have 8 bits per color |
| `haru::errc::encrypt_invalid_password` | a password over 32 characters, outside ASCII, empty, or two that are the same |
| `haru::errc::invalid_outline`, `invalid_uri`, `invalid_pages` | a bookmark without an entry above it, an empty address, a document without pages |
| `std::errc::illegal_byte_sequence` | the text is not in UTF-8 |
| `std::errc::invalid_argument` | the document was already saved or moved |
| `std::errc::no_such_file_or_directory`, `permission_denied` and others from `errno` | reading and writing files |

## 🔍 Differences from the C API

The test does the same with the wrapper and with raw libharu and compares the result: the file byte by byte or the error code. The differences below are there on purpose. They are fixes:

<details>
<summary><b>Show all 15 differences</b></summary>
<br>

1. **A wrong text is an error.** C accepts any bytes: it draws letters in a wrong encoding as other letters, and missing ones as spaces or empty places.
2. **NaN, infinity and numbers over 1000000** are an error, C writes garbage. Numbers below 0.00001 become zero.
3. **A cut font or JPEG** is an error. C accepts them if the start is complete, and sometimes loses the error code. A JPEG that does not have 8 bits per color is also an error, because PDF does not know it.
4. **A document without pages** is an error. C writes a file that no reader opens.
5. **An error of drawing stops `save()`**, and the other calls go on working. In C after an error all next ones silently do nothing, and a next error hides the first.
6. **A second font with the same name** but other content is an error. C silently uses the first one.
7. **A failed loading of a font or an image** leaves nothing in the document. C leaves an unfinished object in the file.
8. **Passwords** longer than 32 characters are cut by C, and readers do not accept letters outside ASCII. Here this is an error. The encryption is RC4 128 bits and not the default 40, and forbidding changes also covers newer permissions (page order, forms).
9. **Bookmarks** have at most 64 levels. C goes through them with recursion.
10. **The address of a link** with a space or letters outside ASCII is written with `%XX`. A link has no black frame.
11. **Compression** is on by default.

`CMakeLists.txt` also corrects copies of five C files (when a new release changes this code, the configuration stops):

- **PNG:** with a damaged file C ends the whole program (`abort`). A correct PNG with a transparent color can end with reading from NULL or past the end of a row, and a very big one with writing outside a buffer.
- **TrueType:** a file of 6 bytes makes C read from NULL, a damaged font makes it read outside an array or overflow the stack. C skips a font that cannot be written and reports success. A space in the name of a font breaks the PDF.
- **Searching and copying:** you can see a text in a TrueType font from raw libharu, but readers cannot find or copy it.
- **Memory that nobody has written** goes into the file in C, e.g. in unused bits at the end of PNG rows. Here it is set to zero.

</details>

## 🔧 For developers

<details>
<summary><b>Build and test</b></summary>
<br>

You need CMake 3.24 or newer and a compiler with C++17 or newer. With FetchContent, CMake downloads libharu (git, the release tag from the first `GIT_TAG` in `CMakeLists.txt`), zlib 1.4 and libpng 1.6.59, and builds one static library from them. You do not need the system versions. It also downloads two headers that replace missing types in C++17: [tl::expected](https://github.com/TartanLlama/expected) v1.3.1 and [span-lite](https://github.com/martinmoene/span-lite) v0.11.0. C++23 does not use them.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
```

```powershell
cmake --build build --config Release
```

```powershell
ctest --test-dir build -C Release --output-on-failure
```

</details>

<details>
<summary><b>CI</b></summary>
<br>

- **CI** (`.github/workflows/ci.yml`) builds the project and runs the tests on every push to `main` and every PR: GCC and Clang on Ubuntu, MSVC on Windows, in Debug and Release (C++23), GCC in C++17, and GCC with ASan and UBSan (leaks, double free, access outside a buffer, undefined behavior). After the tests it installs the package and builds `test/consumer` with `find_package`, like another project would.
- **Upstream** (`.github/workflows/upstream.yml`) checks every Monday if there is a newer libharu release tag. If yes, it updates the first `GIT_TAG`, builds, runs the tests and opens an issue `Upstream <tag>: tests passed/failed` with the result and a ready change for `CMakeLists.txt` (one issue for each release). You can also start it by hand (Actions → Upstream → Run workflow). It watches and updates the tags of zlib and libpng in the same way.

</details>

## 🚧 Limits

- Only new files: libharu does not read or change existing ones.
- Not supported: rotating and scaling a drawing, dashed lines, half-transparent drawings, justified text, links to pages, annotations, forms, PDF/A, 3D, the CJK fonts of libharu, Type 1 from files, `.ttc` collections and `.otf` fonts with CFF outlines. For some of these there is `handle()`. A font must have a table of Unicode characters: Symbol and Wingdings do not have it.
- **The encryption is weak** (RC4), and forbidding printing and copying is only a request to the reader. It does not protect secrets.
- A JPEG goes to the file without checking its pixels, so only the reader sees damage in the middle of an image.
- The whole document and the ready file are in memory. A file can have up to 2 GB.
- You can make separate documents in many threads at the same time. One document with its pages, fonts and images only in one.
- When there is no memory, the wrapper throws `std::bad_alloc`, but libharu itself does not check this everywhere and can end the program.

## 📄 License

libharu has a license in the style of zlib/libpng (file `LICENSE` in its source), zlib has the zlib license, and libpng the PNG Reference Library license. All of it is linked statically here and allows use in closed programs. Five libharu files are changed during the build, and its license says that this must be marked: who distributes the source must keep this information. The wrapper itself uses the MIT license (file `LICENSE`). The two C++17 headers installed with the package have their own licenses: tl::expected CC0, span-lite Boost Software License 1.0.

---

🤖 AI model used: Claude Opus 5.6 eXtra
