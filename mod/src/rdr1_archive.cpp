#include "rdr1_archive.h"

#include "log.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <cstring>
#include <map>

namespace dsr1::rdr1 {

namespace {

#ifndef BCRYPT_SUCCESS
#define BCRYPT_SUCCESS(s) (((NTSTATUS)(s)) >= 0)
#endif

uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
uint32_t le32(const uint8_t* p) { return uint32_t(p[3]) << 24 | uint32_t(p[2]) << 16 | uint32_t(p[1]) << 8 | p[0]; }
uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }

// SHA-1 of the RPF6 AES key (tools/rpf6/rpf6.py)
const uint8_t kKeySha1[20] = {0x87, 0x86, 0x24, 0x97, 0xee, 0x46, 0x85, 0x53, 0x72, 0xb5,
                              0x1c, 0x7a, 0x32, 0x4a, 0x2b, 0xb5, 0xcd, 0x66, 0xf4, 0xaf};
constexpr uint64_t kKeyFileOffset = 0x22A2300;   // in RDR.exe of the release this was made with; else searched

struct Sha1 {
    BCRYPT_ALG_HANDLE alg = nullptr;
    Sha1() { BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA1_ALGORITHM, nullptr, 0); }
    ~Sha1() { if (alg) BCryptCloseAlgorithmProvider(alg, 0); }
    bool operator()(const uint8_t* p, size_t n, uint8_t out[20]) const {
        BCRYPT_HASH_HANDLE h = nullptr;
        bool ok = alg && BCRYPT_SUCCESS(BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0)) &&
                  BCRYPT_SUCCESS(BCryptHashData(h, const_cast<uint8_t*>(p), ULONG(n), 0)) &&
                  BCRYPT_SUCCESS(BCryptFinishHash(h, out, 20, 0));
        if (h) BCryptDestroyHash(h);
        return ok;
    }
};

bool find_key(const fs::path& exe, uint8_t key[32]) {
    std::ifstream f(exe, std::ios::binary);
    if (!f) return false;
    const Sha1 sha1;
    uint8_t h[20];
    f.seekg(std::streamoff(kKeyFileOffset));
    if (f.read(reinterpret_cast<char*>(key), 32) && sha1(key, 32, h) && std::memcmp(h, kKeySha1, 20) == 0) return true;
    // another build: search the whole file (16-byte aligned)
    f.clear();
    f.seekg(0, std::ios::end);
    const size_t n = size_t(f.tellg());
    std::vector<uint8_t> d(n);
    f.seekg(0);
    if (!f.read(reinterpret_cast<char*>(d.data()), std::streamsize(n))) return false;
    for (size_t o = 0; o + 32 <= n; o += 16) {
        // the key is the same in every build (only where it is changes): its 32 bytes have 31 different values -
        // only candidates like that are hashed
        bool seen[256] = {};
        int distinct = 0;
        for (int i = 0; i < 32; ++i) distinct += !seen[d[o + i]], seen[d[o + i]] = true;
        if (distinct != 31) continue;
        if (sha1(d.data() + o, 32, h) && std::memcmp(h, kKeySha1, 20) == 0) {
            std::memcpy(key, d.data() + o, 32);
            LOGI("rdr1 archive: key found at RDR.exe+0x%zX", o);
            return true;
        }
    }
    return false;
}

// AES-256-ECB decryption applied 16 times
bool aes16(const uint8_t key[32], std::vector<uint8_t>& buf) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE k = nullptr;
    bool ok = BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0)) &&
              BCRYPT_SUCCESS(BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_ECB,
                                               sizeof(BCRYPT_CHAIN_MODE_ECB), 0)) &&
              BCRYPT_SUCCESS(BCryptGenerateSymmetricKey(alg, &k, nullptr, 0, const_cast<uint8_t*>(key), 32, 0));
    const ULONG n = ULONG(buf.size() & ~size_t(15));
    std::vector<uint8_t> tmp(n);
    for (int r = 0; ok && r < 16 && n; ++r) {
        ULONG got = 0;
        ok = BCRYPT_SUCCESS(BCryptDecrypt(k, buf.data(), n, nullptr, nullptr, 0, tmp.data(), n, &got, 0)) && got == n;
        if (ok) std::memcpy(buf.data(), tmp.data(), n);
    }
    if (k) BCryptDestroyKey(k);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

}  // namespace

bool Archive::open(const fs::path& rpf, const fs::path& exe) {
    std::lock_guard<std::mutex> l(mu_);
    entries_.clear();
    f_.close();
    f_.clear();
    f_.open(rpf, std::ios::binary);
    if (!f_) {
        LOGW("rdr1 archive: cannot open %s", rpf.string().c_str());
        return false;
    }
    uint8_t hdr[16];
    if (!f_.read(reinterpret_cast<char*>(hdr), 16) || std::memcmp(hdr, "RPF6", 4) != 0) {
        LOGW("rdr1 archive: %s is not an RPF6 archive", rpf.string().c_str());
        return false;
    }
    const uint32_t count = be32(hdr + 4), enc = be32(hdr + 12);
    if (count == 0 || count > 2000000) return false;
    std::vector<uint8_t> toc((size_t(count) * 20 + 15) & ~size_t(15));
    if (!f_.read(reinterpret_cast<char*>(toc.data()), std::streamsize(toc.size()))) return false;
    if (enc) {
        uint8_t key[32];
        if (!find_key(exe, key)) {
            LOGW("rdr1 archive: the archive key was not found in %s", exe.string().c_str());
            return false;
        }
        if (!aes16(key, toc)) {
            LOGW("rdr1 archive: decryption failed");
            return false;
        }
    }
    entries_.resize(count);
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* e = toc.data() + size_t(i) * 20;
        entries_[i] = {be32(e), be32(e + 4), be32(e + 8), be32(e + 12), be32(e + 16)};
    }
    const Entry& root = entries_[0];
    if ((root.c >> 24) != 0x80) {
        LOGW("rdr1 archive: %s - unexpected table of contents", rpf.string().c_str());
        entries_.clear();
        return false;
    }
    LOGI("rdr1 archive: %s, %u entries", rpf.filename().string().c_str(), count);
    return true;
}

bool Archive::find(const std::string& path, uint64_t& offset, uint32_t& size) const {
    if (entries_.empty()) return false;
    auto is_dir = [](const Entry& e) { return (e.c >> 24) == 0x80 && e.x == 0 && e.b == 0; };
    const Entry* cur = &entries_[0];
    size_t pos = 0;
    while (pos <= path.size()) {
        size_t end = path.find('/', pos);
        if (end == std::string::npos) end = path.size();
        const uint32_t h = joaat(path.substr(pos, end - pos));
        if (!is_dir(*cur)) return false;
        const uint32_t first = cur->c & 0x7FFFFFFF, n = cur->d & 0x0FFFFFFF;
        const Entry* next = nullptr;
        for (uint32_t j = first; j < first + n && j < entries_.size(); ++j)
            if (entries_[j].hash == h) {
                next = &entries_[j];
                break;
            }
        if (!next) return false;
        cur = next;
        pos = end + 1;
    }
    if (is_dir(*cur) || (cur->d >> 31) || (cur->d & 0x40000000)) return false;   // resources / compressed: not here
    offset = uint64_t(cur->c & 0x7FFFFFFF) * 8;
    size = cur->b & 0x0FFFFFFF;
    return true;
}

bool Archive::read(uint64_t offset, uint32_t size, std::vector<uint8_t>& out) {
    std::lock_guard<std::mutex> l(mu_);
    out.resize(size);
    f_.clear();
    f_.seekg(std::streamoff(offset));
    return size == 0 || bool(f_.read(reinterpret_cast<char*>(out.data()), size));
}

bool decode_msadpcm_wav(const uint8_t* p, size_t n, std::vector<float>& pcm, int& riff_rate) {
    pcm.clear();
    if (n < 12 || std::memcmp(p, "RIFF", 4) != 0 || std::memcmp(p + 8, "WAVE", 4) != 0) return false;
    const uint8_t* fmt = nullptr;
    const uint8_t* data = nullptr;
    size_t fmt_n = 0, data_n = 0;
    for (size_t o = 12; o + 8 <= n;) {
        const uint32_t sz = le32(p + o + 4);
        const size_t body = o + 8, have = std::min<size_t>(sz, n - body);
        if (std::memcmp(p + o, "fmt ", 4) == 0) { fmt = p + body; fmt_n = have; }
        if (std::memcmp(p + o, "data", 4) == 0) { data = p + body; data_n = have; }
        o = body + sz + (sz & 1);
    }
    if (!fmt || !data || fmt_n < 20 || le16(fmt) != 2 || le16(fmt + 2) != 1) return false;   // MS ADPCM, mono
    riff_rate = int(le32(fmt + 4));
    const size_t align = le16(fmt + 12);
    const int per_block = le16(fmt + 18);
    int coef[32][2] = {{256, 0}, {512, -256}, {0, 0}, {192, 64}, {240, 0}, {460, -208}, {392, -232}};
    int ncoef = 7;
    if (fmt_n >= 22) {
        ncoef = std::min<int>(le16(fmt + 20), 32);
        if (fmt_n < size_t(22 + 4 * ncoef)) return false;
        for (int i = 0; i < ncoef; ++i) {
            coef[i][0] = int16_t(le16(fmt + 22 + 4 * i));
            coef[i][1] = int16_t(le16(fmt + 24 + 4 * i));
        }
    }
    if (align < 7 || per_block < 2) return false;
    static const int kAdapt[16] = {230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230};
    pcm.reserve(data_n / align * size_t(per_block) + size_t(per_block));
    for (size_t b = 0; b + 7 <= data_n; b += align) {
        const uint8_t* blk = data + b;
        const size_t len = std::min(align, data_n - b);
        const int pred = blk[0];
        if (pred >= ncoef) return false;
        const int c1 = coef[pred][0], c2 = coef[pred][1];
        int delta = int16_t(le16(blk + 1)), s1 = int16_t(le16(blk + 3)), s2 = int16_t(le16(blk + 5));
        pcm.push_back(s2 / 32768.0f);
        pcm.push_back(s1 / 32768.0f);
        int got = 2;
        for (size_t i = 7; i < len && got < per_block; ++i) {
            for (int nib : {blk[i] >> 4, blk[i] & 15}) {
                if (got >= per_block) break;
                const int sn = nib >= 8 ? nib - 16 : nib;
                int v = ((s1 * c1) + (s2 * c2)) >> 8;
                v = std::clamp(v + sn * delta, -32768, 32767);
                s2 = s1;
                s1 = v;
                pcm.push_back(v / 32768.0f);
                ++got;
                delta = (kAdapt[nib] * delta) >> 8;
                if (delta < 16) delta = 16;
            }
        }
    }
    return !pcm.empty();
}

bool awc_wave(Archive& a, const std::string& path, uint32_t id, std::vector<float>& pcm, int& rate) {
    struct Wave { uint64_t fmt_off = 0, data_off = 0; uint32_t fmt_n = 0, data_n = 0; };
    struct Bank { bool ok = false; std::map<uint32_t, Wave> waves; };
    static std::mutex mu;
    static std::map<std::string, Bank> banks;          // headers parsed once per file
    Bank* bank;
    {
        std::lock_guard<std::mutex> l(mu);
        auto it = banks.find(path);
        if (it == banks.end()) {
            Bank nb;
            uint64_t base = 0;
            uint32_t size = 0;
            std::vector<uint8_t> h;
            if (a.find(path, base, size) && size >= 16 && a.read(base, 16, h) && std::memcmp(h.data(), "ADAT", 4) == 0) {
                const uint16_t flags = le16(h.data() + 6);
                const uint32_t count = le32(h.data() + 8);
                const uint64_t info_at = 16 + ((flags & 1) ? 2ull * count : 0);
                std::vector<uint8_t> info, chunks;
                if (count && count < 200000 && info_at + 4ull * count <= size && a.read(base + info_at, 4 * count, info)) {
                    uint64_t total = 0;
                    for (uint32_t i = 0; i < count; ++i) total += le32(info.data() + 4 * i) >> 29;
                    const uint64_t chunk_at = info_at + 4ull * count;
                    if (chunk_at + 8 * total <= size && a.read(base + chunk_at, uint32_t(8 * total), chunks)) {
                        size_t c = 0;
                        for (uint32_t i = 0; i < count; ++i) {
                            const uint32_t inf = le32(info.data() + 4 * i);
                            Wave w;
                            for (uint32_t k = 0; k < (inf >> 29); ++k, ++c) {
                                const uint64_t v = uint64_t(le32(chunks.data() + 8 * c)) |
                                                   uint64_t(le32(chunks.data() + 8 * c + 4)) << 32;
                                const uint32_t type = uint32_t(v >> 56), sz = uint32_t((v >> 28) & 0x0FFFFFFF),
                                               off = uint32_t(v & 0x0FFFFFFF);
                                if (type == 0xFA) { w.fmt_off = base + off; w.fmt_n = sz; }
                                if (type == 0x55) { w.data_off = base + off; w.data_n = sz; }
                            }
                            nb.waves[inf & 0x1FFFFFFF] = w;
                        }
                        nb.ok = true;
                    }
                }
            }
            if (!nb.ok) LOGW("rdr1 audio: %s not readable", path.c_str());
            it = banks.emplace(path, std::move(nb)).first;
        }
        bank = &it->second;
    }
    if (!bank->ok) return false;
    auto w = bank->waves.find(id & 0x1FFFFFFF);
    if (w == bank->waves.end() || w->second.fmt_n < 20 || !w->second.data_n) return false;
    std::vector<uint8_t> fmt, data;
    if (!a.read(w->second.fmt_off, 20, fmt) || !a.read(w->second.data_off, w->second.data_n, data)) return false;
    const uint32_t samples = le32(fmt.data());
    const int codec = fmt[19];
    rate = le16(fmt.data() + 8);
    if (codec != 17) {
        LOGW("rdr1 audio: %s 0x%08X has codec %d (only 17 = ADPCM is read)", path.c_str(), id, codec);
        return false;
    }
    int riff_rate = 0;
    if (!decode_msadpcm_wav(data.data(), data.size(), pcm, riff_rate)) return false;
    if (samples && pcm.size() > samples) pcm.resize(samples);
    return rate > 0;
}

}  // namespace dsr1::rdr1
