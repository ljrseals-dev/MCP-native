#pragma once

// Small encoders used to return images to MCP clients: base64 and a PNG writer
// (8-bit RGB, uncompressed deflate "stored" blocks, so no zlib dependency).

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace engine::mcp {

[[nodiscard]] std::string base64_encode(const std::uint8_t* data, std::size_t size);
[[nodiscard]] std::uint32_t crc32(const std::uint8_t* data, std::size_t size) noexcept;
[[nodiscard]] std::uint32_t adler32(const std::uint8_t* data, std::size_t size) noexcept;
// `rgb` holds width*height*3 bytes. Returns an empty vector for zero or oversized dimensions.
[[nodiscard]] std::vector<std::uint8_t> png_encode_rgb(std::uint32_t width, std::uint32_t height,
                                                       const std::uint8_t* rgb);

} // namespace engine::mcp
