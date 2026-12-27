#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace monoflac {

struct QrMatrix {
    int size = 0;
    std::vector<uint8_t> modules;  // 1 = dark, 0 = light

    bool get(int x, int y) const {
        if (x < 0 || y < 0 || x >= size || y >= size) return false;
        return modules[static_cast<size_t>(y * size + x)] != 0;
    }

    void set(int x, int y, bool dark) {
        if (x < 0 || y < 0 || x >= size || y >= size) return;
        modules[static_cast<size_t>(y * size + x)] = dark ? 1 : 0;
    }
};

namespace qr_detail {

// ISO/IEC 18004 EC Level L table for Versions 1..12:
// { total_codewords, ec_per_block, g1_blocks, g1_data_cw, g2_blocks, g2_data_cw }
struct VersionInfo {
    int total_cw;
    int ec_per_block;
    int g1_blocks;
    int g1_data_cw;
    int g2_blocks;
    int g2_data_cw;
};

constexpr std::array<VersionInfo, 13> kVersionsL = {{
    {0,   0,  0,  0,  0,  0},   // index 0 unused
    {26,  7,  1, 19,  0,  0},   // V1  (21x21, max 17 bytes)
    {44,  10, 1, 34,  0,  0},   // V2  (25x25, max 32 bytes)
    {70,  15, 1, 55,  0,  0},   // V3  (29x29, max 53 bytes)
    {100, 20, 1, 80,  0,  0},   // V4  (33x33, max 78 bytes)
    {134, 26, 1, 108, 0,  0},   // V5  (37x37, max 106 bytes)
    {172, 18, 2, 68,  0,  0},   // V6  (41x41, max 134 bytes)
    {196, 20, 2, 78,  0,  0},   // V7  (45x45, max 154 bytes)
    {242, 24, 2, 97,  0,  0},   // V8  (49x49, max 192 bytes)
    {292, 30, 2, 116, 0,  0},   // V9  (53x53, max 230 bytes)
    {346, 18, 2, 68,  2, 69},   // V10 (57x57, max 271 bytes)
    {404, 20, 4, 81,  0,  0},   // V11 (61x61, max 321 bytes)
    {466, 24, 2, 92,  2, 93},   // V12 (65x65, max 367 bytes)
}};

inline uint8_t gfMul(uint8_t a, uint8_t b) {
    uint8_t r = 0;
    for (int i = 0; i < 8; ++i) {
        if (b & 1) r ^= a;
        bool hi = (a & 0x80) != 0;
        a = static_cast<uint8_t>(a << 1);
        if (hi) a ^= 0x1D;
        b >>= 1;
    }
    return r;
}

inline std::vector<uint8_t> rsGeneratorPoly(int degree) {
    std::vector<uint8_t> gen(static_cast<size_t>(degree), 0);
    gen.back() = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; ++i) {
        for (size_t j = 0; j < gen.size(); ++j) {
            gen[j] = gfMul(gen[j], root);
            if (j + 1 < gen.size()) gen[j] ^= gen[j + 1];
        }
        root = gfMul(root, 0x02);
    }
    return gen;
}

inline std::vector<uint8_t> rsComputeRemainder(const std::vector<uint8_t>& data, int ec_len) {
    std::vector<uint8_t> gen = rsGeneratorPoly(ec_len);
    std::vector<uint8_t> rem(static_cast<size_t>(ec_len), 0);
    for (uint8_t b : data) {
        uint8_t factor = b ^ rem[0];
        rem.erase(rem.begin());
        rem.push_back(0);
        for (int i = 0; i < ec_len; ++i) {
            rem[static_cast<size_t>(i)] ^= gfMul(gen[static_cast<size_t>(i)], factor);
        }
    }
    return rem;
}

inline void appendBits(std::vector<uint8_t>& bits, uint32_t val, int count) {
    for (int i = count - 1; i >= 0; --i) {
        bits.push_back(static_cast<uint8_t>((val >> i) & 1U));
    }
}

inline std::vector<int> alignmentPositions(int version) {
    if (version == 1) return {};
    static const std::array<std::vector<int>, 13> kAlign = {{
        {}, {},
        {6, 18}, {6, 22}, {6, 26}, {6, 30}, {6, 34},
        {6, 22, 38}, {6, 24, 42}, {6, 26, 46},
        {6, 28, 50}, {6, 30, 54}, {6, 32, 58}
    }};
    return kAlign[static_cast<size_t>(version)];
}

inline uint32_t bchFormatBits(int ec_bits_l_is_1, int mask) {
    uint32_t data = static_cast<uint32_t>((ec_bits_l_is_1 << 3) | mask);
    uint32_t rem = data;
    for (int i = 0; i < 10; ++i) {
        rem = (rem << 1) ^ (((rem >> 9) & 1U) * 0x537U);
    }
    return ((data << 10) | rem) ^ 0x5412U;
}

inline uint32_t bchVersionBits(int version) {
    uint32_t rem = static_cast<uint32_t>(version);
    for (int i = 0; i < 12; ++i) {
        rem = (rem << 1) ^ (((rem >> 11) & 1U) * 0x1F25U);
    }
    return (static_cast<uint32_t>(version) << 12) | rem;
}

inline bool maskPredicate(int mask, int x, int y) {
    switch (mask) {
        case 0: return ((x + y) % 2) == 0;
        case 1: return (y % 2) == 0;
        case 2: return (x % 3) == 0;
        case 3: return ((x + y) % 3) == 0;
        case 4: return (((y / 2) + (x / 3)) % 2) == 0;
        case 5: return (((x * y) % 2) + ((x * y) % 3)) == 0;
        case 6: return ((((x * y) % 2) + ((x * y) % 3)) % 2) == 0;
        case 7: return ((((x + y) % 2) + ((x * y) % 3)) % 2) == 0;
        default: return false;
    }
}

inline void placeFinder(QrMatrix& m, std::vector<uint8_t>& func, int ox, int oy) {
    for (int dy = -1; dy <= 7; ++dy) {
        for (int dx = -1; dx <= 7; ++dx) {
            int x = ox + dx;
            int y = oy + dy;
            if (x < 0 || y < 0 || x >= m.size || y >= m.size) continue;
            bool in_outer = (dx >= 0 && dx <= 6 && dy >= 0 && dy <= 6);
            bool dark = false;
            if (in_outer) {
                int dist = std::max(std::abs(dx - 3), std::abs(dy - 3));
                dark = (dist != 2 && dist != 4);
            }
            m.set(x, y, dark);
            func[static_cast<size_t>(y * m.size + x)] = 1;
        }
    }
}

inline void placeAlignment(QrMatrix& m, std::vector<uint8_t>& func, int cx, int cy) {
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            int x = cx + dx;
            int y = cy + dy;
            bool dark = (std::max(std::abs(dx), std::abs(dy)) != 1);
            m.set(x, y, dark);
            func[static_cast<size_t>(y * m.size + x)] = 1;
        }
    }
}

inline void drawFormatBits(QrMatrix& m, std::vector<uint8_t>& func, int mask) {
    uint32_t bits = bchFormatBits(1, mask);  // EC Level L = 01
    auto bit = [&](int i) { return ((bits >> i) & 1U) != 0; };

    for (int i = 0; i <= 5; ++i) { m.set(8, i, bit(i)); func[static_cast<size_t>(i * m.size + 8)] = 1; }
    m.set(8, 7, bit(6)); func[static_cast<size_t>(7 * m.size + 8)] = 1;
    m.set(8, 8, bit(7)); func[static_cast<size_t>(8 * m.size + 8)] = 1;
    m.set(7, 8, bit(8)); func[static_cast<size_t>(8 * m.size + 7)] = 1;
    for (int i = 9; i < 15; ++i) { m.set(14 - i, 8, bit(i)); func[static_cast<size_t>(8 * m.size + (14 - i))] = 1; }

    for (int i = 0; i < 8; ++i) { m.set(m.size - 1 - i, 8, bit(i)); func[static_cast<size_t>(8 * m.size + (m.size - 1 - i))] = 1; }
    for (int i = 8; i < 15; ++i) { m.set(8, m.size - 15 + i, bit(i)); func[static_cast<size_t>((m.size - 15 + i) * m.size + 8)] = 1; }
    m.set(8, m.size - 8, true);  // Dark module
    func[static_cast<size_t>((m.size - 8) * m.size + 8)] = 1;
}

inline void drawVersionBits(QrMatrix& m, std::vector<uint8_t>& func, int version) {
    if (version < 7) return;
    uint32_t bits = bchVersionBits(version);
    for (int i = 0; i < 18; ++i) {
        bool dark = ((bits >> i) & 1U) != 0;
        int a = m.size - 11 + (i % 3);
        int b = i / 3;
        m.set(a, b, dark);
        func[static_cast<size_t>(b * m.size + a)] = 1;
        m.set(b, a, dark);
        func[static_cast<size_t>(a * m.size + b)] = 1;
    }
}

inline int computePenaltyScore(const QrMatrix& m) {
    int score = 0;
    const int n = m.size;

    // Rule 1: runs of 5+ same-color modules
    for (int dir = 0; dir < 2; ++dir) {
        for (int i = 0; i < n; ++i) {
            bool prev = (dir == 0) ? m.get(0, i) : m.get(i, 0);
            int run = 1;
            for (int j = 1; j < n; ++j) {
                bool cur = (dir == 0) ? m.get(j, i) : m.get(i, j);
                if (cur == prev) {
                    ++run;
                } else {
                    if (run >= 5) score += 3 + (run - 5);
                    prev = cur;
                    run = 1;
                }
            }
            if (run >= 5) score += 3 + (run - 5);
        }
    }

    // Rule 2: 2x2 blocks of same color
    for (int y = 0; y < n - 1; ++y) {
        for (int x = 0; x < n - 1; ++x) {
            bool c = m.get(x, y);
            if (c == m.get(x + 1, y) && c == m.get(x, y + 1) && c == m.get(x + 1, y + 1)) {
                score += 3;
            }
        }
    }

    // Rule 4: dark module ratio balance
    int dark_count = 0;
    for (uint8_t v : m.modules) dark_count += (v != 0) ? 1 : 0;
    int total = n * n;
    int k = std::abs(dark_count * 20 - total * 10) / total;
    score += k * 10;
    return score;
}

}  // namespace qr_detail

inline QrMatrix encodeQrCode(const std::string& text) {
    // Select smallest Version 1..12 (EC Level L, Byte mode) that fits text.
    int version = 0;
    for (int v = 1; v <= 12; ++v) {
        const auto& info = qr_detail::kVersionsL[static_cast<size_t>(v)];
        int data_cw = info.g1_blocks * info.g1_data_cw + info.g2_blocks * info.g2_data_cw;
        int count_bits = (v <= 9) ? 8 : 16;
        int needed_bits = 4 + count_bits + static_cast<int>(text.size()) * 8;
        if (needed_bits <= data_cw * 8) {
            version = v;
            break;
        }
    }
    if (version == 0) {
        return {};
    }

    const auto& info = qr_detail::kVersionsL[static_cast<size_t>(version)];
    const int total_data_cw = info.g1_blocks * info.g1_data_cw + info.g2_blocks * info.g2_data_cw;
    const int count_bits = (version <= 9) ? 8 : 16;

    std::vector<uint8_t> bits;
    bits.reserve(static_cast<size_t>(total_data_cw * 8));
    qr_detail::appendBits(bits, 0b0100, 4);  // Byte mode
    qr_detail::appendBits(bits, static_cast<uint32_t>(text.size()), count_bits);
    for (unsigned char ch : text) {
        qr_detail::appendBits(bits, ch, 8);
    }

    const int max_bits = total_data_cw * 8;
    int term = std::min(4, max_bits - static_cast<int>(bits.size()));
    qr_detail::appendBits(bits, 0, term);
    while ((bits.size() % 8) != 0) bits.push_back(0);

    std::vector<uint8_t> data_cw;
    data_cw.reserve(static_cast<size_t>(total_data_cw));
    for (size_t i = 0; i < bits.size(); i += 8) {
        uint8_t b = 0;
        for (int k = 0; k < 8; ++k) b = static_cast<uint8_t>((b << 1) | bits[i + static_cast<size_t>(k)]);
        data_cw.push_back(b);
    }
    for (uint8_t pad = 0xEC; static_cast<int>(data_cw.size()) < total_data_cw; pad = (pad == 0xEC ? 0x11 : 0xEC)) {
        data_cw.push_back(pad);
    }

    // Split into RS blocks & interleave
    std::vector<std::vector<uint8_t>> data_blocks;
    std::vector<std::vector<uint8_t>> ec_blocks;
    size_t offset = 0;
    auto addBlocks = [&](int n_blocks, int block_len) {
        for (int i = 0; i < n_blocks; ++i) {
            std::vector<uint8_t> blk(data_cw.begin() + static_cast<std::ptrdiff_t>(offset),
                                     data_cw.begin() + static_cast<std::ptrdiff_t>(offset + block_len));
            offset += static_cast<size_t>(block_len);
            ec_blocks.push_back(qr_detail::rsComputeRemainder(blk, info.ec_per_block));
            data_blocks.push_back(std::move(blk));
        }
    };
    addBlocks(info.g1_blocks, info.g1_data_cw);
    addBlocks(info.g2_blocks, info.g2_data_cw);

    std::vector<uint8_t> all_cw;
    all_cw.reserve(static_cast<size_t>(info.total_cw));
    int max_data_len = std::max(info.g1_data_cw, info.g2_data_cw);
    for (int i = 0; i < max_data_len; ++i) {
        for (const auto& blk : data_blocks) {
            if (static_cast<size_t>(i) < blk.size()) all_cw.push_back(blk[static_cast<size_t>(i)]);
        }
    }
    for (int i = 0; i < info.ec_per_block; ++i) {
        for (const auto& ec : ec_blocks) {
            all_cw.push_back(ec[static_cast<size_t>(i)]);
        }
    }

    // Build base matrix with function patterns
    QrMatrix base;
    base.size = version * 4 + 17;
    base.modules.assign(static_cast<size_t>(base.size * base.size), 0);
    std::vector<uint8_t> func(static_cast<size_t>(base.size * base.size), 0);

    for (int i = 0; i < base.size; ++i) {
        bool dark = (i % 2) == 0;
        base.set(6, i, dark);
        base.set(i, 6, dark);
        func[static_cast<size_t>(i * base.size + 6)] = 1;
        func[static_cast<size_t>(6 * base.size + i)] = 1;
    }

    qr_detail::placeFinder(base, func, 0, 0);
    qr_detail::placeFinder(base, func, base.size - 7, 0);
    qr_detail::placeFinder(base, func, 0, base.size - 7);

    auto align = qr_detail::alignmentPositions(version);
    for (size_t i = 0; i < align.size(); ++i) {
        for (size_t j = 0; j < align.size(); ++j) {
            if ((i == 0 && j == 0) ||
                (i == 0 && j == align.size() - 1) ||
                (i == align.size() - 1 && j == 0)) {
                continue;
            }
            qr_detail::placeAlignment(base, func, align[i], align[j]);
        }
    }

    qr_detail::drawFormatBits(base, func, 0);
    qr_detail::drawVersionBits(base, func, version);

    // Place data codewords in zig-zag order
    size_t bit_idx = 0;
    const size_t total_bits = all_cw.size() * 8;
    for (int right = base.size - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < base.size; ++vert) {
            for (int j = 0; j < 2; ++j) {
                int x = right - j;
                bool upward = ((right + 1) & 2) == 0;
                int y = upward ? (base.size - 1 - vert) : vert;
                if (func[static_cast<size_t>(y * base.size + x)] == 0 && bit_idx < total_bits) {
                    bool dark = ((all_cw[bit_idx >> 3] >> (7 - (bit_idx & 7))) & 1U) != 0;
                    base.set(x, y, dark);
                    ++bit_idx;
                }
            }
        }
    }

    // Choose optimal mask 0..7
    QrMatrix best;
    int best_score = 1 << 30;
    for (int mask = 0; mask < 8; ++mask) {
        QrMatrix cand = base;
        for (int y = 0; y < cand.size; ++y) {
            for (int x = 0; x < cand.size; ++x) {
                if (func[static_cast<size_t>(y * cand.size + x)] == 0 && qr_detail::maskPredicate(mask, x, y)) {
                    cand.set(x, y, !cand.get(x, y));
                }
            }
        }
        std::vector<uint8_t> tmp_func = func;
        qr_detail::drawFormatBits(cand, tmp_func, mask);
        int score = qr_detail::computePenaltyScore(cand);
        if (score < best_score) {
            best_score = score;
            best = std::move(cand);
        }
    }
    return best;
}

}  // namespace monoflac
