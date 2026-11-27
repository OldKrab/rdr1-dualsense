// Red Dead Redemption (2024 PC port) files read straight from the game's archives, read-only:
//   RPF6 archives (game\*.rpf): the table of contents is AES-256-ECB encrypted (16 rounds), the key is in RDR.exe
//   (found by its SHA-1); files are walked by joaat of each path part. Plain (uncompressed) files only.
//   AWC wave banks inside them (little-endian "ADAT"); codec 17 = a RIFF/WAVE in Microsoft ADPCM.
// Format notes: tools/rpf6/rpf6.py, tools/audio/rdr1audio.py.
#pragma once

#include "common.h"

#include <cstdint>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

namespace dsr1::rdr1 {

class Archive {
public:
    // rpf: the archive; exe: RDR.exe (for the key)
    bool open(const fs::path& rpf, const fs::path& exe);
    bool is_open() const { return !entries_.empty(); }
    // byte range of a plain file inside the archive ("audio/d11generic/sfx/static/sfx.awc")
    bool find(const std::string& path, uint64_t& offset, uint32_t& size) const;
    bool read(uint64_t offset, uint32_t size, std::vector<uint8_t>& out);

private:
    struct Entry { uint32_t hash, b, c, d, x; };
    std::vector<Entry> entries_;
    std::ifstream f_;
    std::mutex mu_;
};

// One wave (stream id = joaat(wave name) & 0x1FFFFFFF) of an AWC bank inside the archive, decoded to mono floats.
bool awc_wave(Archive& a, const std::string& path, uint32_t id, std::vector<float>& pcm, int& rate);

// Microsoft ADPCM (WAVE format tag 2), mono; the whole RIFF/WAVE file.
bool decode_msadpcm_wav(const uint8_t* p, size_t n, std::vector<float>& pcm, int& riff_rate);

}  // namespace dsr1::rdr1
