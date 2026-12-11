#include "engine/mcp/encode.hpp"

#include <algorithm>
#include <array>

namespace engine::mcp {

namespace {

constexpr std::uint32_t kMaxPngDim = 16384;

const std::array<std::uint32_t, 256>& crc_table() {
    static const std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t n = 0; n < 256; ++n) {
            std::uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = (c & 1U) != 0U ? 0xEDB88320U ^ (c >> 1U) : c >> 1U;
            t[n] = c;
        }
        return t;
    }();
    return table;
}

void put32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>(x >> 24U));
    v.push_back(static_cast<std::uint8_t>(x >> 16U));
    v.push_back(static_cast<std::uint8_t>(x >> 8U));
    v.push_back(static_cast<std::uint8_t>(x));
}

void chunk(std::vector<std::uint8_t>& out, const char type[4], const std::vector<std::uint8_t>& data) {
    put32(out, static_cast<std::uint32_t>(data.size()));
    const std::size_t crc_start = out.size();
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(type[i]));
    out.insert(out.end(), data.begin(), data.end());
    put32(out, crc32(out.data() + crc_start, out.size() - crc_start));
}

} // namespace

std::string base64_encode(const std::uint8_t* data, std::size_t size) {
    static constexpr char kAlpha[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((size + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 3 <= size; i += 3) {
        const std::uint32_t v = (static_cast<std::uint32_t>(data[i]) << 16U) |
                                (static_cast<std::uint32_t>(data[i + 1]) << 8U) | data[i + 2];
        out.push_back(kAlpha[(v >> 18U) & 63U]);
        out.push_back(kAlpha[(v >> 12U) & 63U]);
        out.push_back(kAlpha[(v >> 6U) & 63U]);
        out.push_back(kAlpha[v & 63U]);
    }
    if (size - i == 1) {
        const std::uint32_t v = static_cast<std::uint32_t>(data[i]) << 16U;
        out.push_back(kAlpha[(v >> 18U) & 63U]);
        out.push_back(kAlpha[(v >> 12U) & 63U]);
        out += "==";
    } else if (size - i == 2) {
        const std::uint32_t v = (static_cast<std::uint32_t>(data[i]) << 16U) |
                                (static_cast<std::uint32_t>(data[i + 1]) << 8U);
        out.push_back(kAlpha[(v >> 18U) & 63U]);
        out.push_back(kAlpha[(v >> 12U) & 63U]);
        out.push_back(kAlpha[(v >> 6U) & 63U]);
        out.push_back('=');
    }
    return out;
}

std::uint32_t crc32(const std::uint8_t* data, std::size_t size) noexcept {
    const auto& t = crc_table();
    std::uint32_t c = 0xFFFFFFFFU;
    for (std::size_t i = 0; i < size; ++i) c = t[(c ^ data[i]) & 0xFFU] ^ (c >> 8U);
    return c ^ 0xFFFFFFFFU;
}

std::uint32_t adler32(const std::uint8_t* data, std::size_t size) noexcept {
    std::uint32_t a = 1, b = 0;
    for (std::size_t i = 0; i < size; ++i) {
        a = (a + data[i]) % 65521U;
        b = (b + a) % 65521U;
    }
    return (b << 16U) | a;
}

std::vector<std::uint8_t> png_encode_rgb(std::uint32_t width, std::uint32_t height,
                                         const std::uint8_t* rgb) {
    if (width == 0 || height == 0 || width > kMaxPngDim || height > kMaxPngDim || rgb == nullptr) {
        return {};
    }
    // Raw scanlines: one filter byte (0 = none) then RGB.
    std::vector<std::uint8_t> raw;
    raw.reserve((static_cast<std::size_t>(width) * 3U + 1U) * height);
    for (std::uint32_t y = 0; y < height; ++y) {
        raw.push_back(0);
        const std::uint8_t* row = rgb + static_cast<std::size_t>(y) * width * 3U;
        raw.insert(raw.end(), row, row + static_cast<std::size_t>(width) * 3U);
    }
    // zlib stream made of stored deflate blocks.
    std::vector<std::uint8_t> z{0x78, 0x01};
    std::size_t pos = 0;
    do {
        const std::size_t n = std::min<std::size_t>(65535, raw.size() - pos);
        const bool last = pos + n == raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(static_cast<std::uint8_t>(n & 0xFFU));
        z.push_back(static_cast<std::uint8_t>((n >> 8U) & 0xFFU));
        z.push_back(static_cast<std::uint8_t>(~n & 0xFFU));
        z.push_back(static_cast<std::uint8_t>((~n >> 8U) & 0xFFU));
        z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos),
                 raw.begin() + static_cast<std::ptrdiff_t>(pos + n));
        pos += n;
    } while (pos < raw.size());
    put32(z, adler32(raw.data(), raw.size()));

    std::vector<std::uint8_t> out{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<std::uint8_t> ihdr;
    put32(ihdr, width);
    put32(ihdr, height);
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});  // 8-bit, RGB, deflate, no filter method, no interlace
    chunk(out, "IHDR", ihdr);
    chunk(out, "IDAT", z);
    chunk(out, "IEND", {});
    return out;
}

} // namespace engine::mcp
