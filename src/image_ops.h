// Picture files read and written with Windows' imaging component (WIC): what glTF needs that Softimage's own scene does not
// hold, such as pictures packed into channels of one.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace xf {

struct Bitmap {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;           // straight alpha, the top row first
    bool Valid() const { return width > 0 && height > 0 && rgba.size() == size_t(width) * size_t(height) * 4; }
};

bool ReadBitmap(const std::wstring& path, Bitmap& out);
// A PNG file's bytes; `alpha` false leaves the alpha channel out (opaque RGB).
bool EncodePng(const Bitmap& bitmap, bool alpha, std::string& bytes);
// Whether a picture's colour channels are all alike (a greyscale picture, however it is stored).
bool IsGreyscale(const std::wstring& path);

enum class Channel { Red, Green, Blue, Alpha, Grey, InvertedGrey, Constant };
struct Source {
    const Bitmap* image = nullptr;       // null: the constant
    Channel channel = Channel::Red;
    uint8_t constant = 255;
};
// A picture whose red, green, blue and alpha come from the given sources; as large as the largest of them (the others are
// scaled to it).
bool Pack(const Source sources[4], Bitmap& out);

}  // namespace xf
