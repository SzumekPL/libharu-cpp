#ifdef _WIN32
#include <windows.h> // without NOMINMAX on purpose: its macros (min, max, RGB) must not break haru.hpp
#endif
#include <haru.hpp>

int main()
{
    auto doc = haru::Document::create();
    if (!doc)
        return 1;
    auto page = doc->addPage();
    auto font = doc->font(haru::StandardFont::Helvetica);
    if (!page || !font)
        return 1;
    page->text(*font, 12, {50, 780}, "text");
    page->rectangle({50, 700, 100, 50}, haru::Paint::Fill);
    const auto file = doc->toBytes();
    return file && file->size() > 500 && (*file)[0] == '%' ? 0 : 1;
}
