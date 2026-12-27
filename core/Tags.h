#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace pbc
{
// What an MP3 (or a WAV / AIFF with an "id3 " chunk) says about itself: ID3v2.2, 2.3, 2.4.
struct Tags
{
    std::string title, artist, album, bpm, key; // UTF-8
    std::vector<uint8_t> picture;               // JPEG or PNG, as it is in the file
    bool empty() const { return artist.empty() && album.empty() && picture.empty(); }
};
Tags readId3 (const uint8_t* data, size_t size); // from "ID3" on
} // namespace pbc
