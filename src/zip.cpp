// ============================================================================
//  zip.cpp — 小型 ZIP 读/写、raw DEFLATE 解压（canonical Huffman）、PNG 生成
// ============================================================================
#include "zip.h"

namespace zip {

// ------------------------------------------------------------------ CRC32
static u32 gCrcTable[256];
static bool gCrcInit = false;

static void CrcInit() {
    if (gCrcInit) return;
    for (u32 i = 0; i < 256; i++) {
        u32 c = i;
        for (int k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        gCrcTable[i] = c;
    }
    gCrcInit = true;
}

u32 Crc32(const u8* data, size_t len, u32 crc) {
    CrcInit();
    crc = crc ^ 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) crc = gCrcTable[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

// ------------------------------------------------------------------ raw DEFLATE 解压
namespace {

struct Huff {
    short count[16];
    short symbol[288];
};

struct BitIn {
    const u8* src;
    size_t len, pos;
    u32 bb;
    int bc;
    bool error;

    BitIn(const u8* s, size_t n) : src(s), len(n), pos(0), bb(0), bc(0), error(false) {}

    int Bits(int need) {
        while (bc < need) {
            if (pos >= len) { error = true; return 0; }
            bb |= ((u32)src[pos++]) << bc;
            bc += 8;
        }
        int v = (int)(bb & ((need == 32) ? 0xFFFFFFFFu : ((1u << need) - 1u)));
        bb >>= need;
        bc -= need;
        return v;
    }
    void AlignByte() { bb = 0; bc = 0; }
};

// 返回 0 表示完整码表；负值表示超定（非法）；正值表示不完整（对单符号距离表允许）
int BuildHuff(Huff& h, const unsigned char* lengths, int n) {
    for (int len = 0; len < 16; len++) h.count[len] = 0;
    for (int s = 0; s < n; s++) h.count[lengths[s]]++;
    if (h.count[0] == n) return 0;
    int left = 1;
    for (int len = 1; len < 16; len++) {
        left <<= 1;
        left -= h.count[len];
        if (left < 0) return left;
    }
    short offs[16];
    offs[1] = 0;
    for (int len = 1; len < 15; len++) offs[len + 1] = (short)(offs[len] + h.count[len]);
    for (int s = 0; s < n; s++)
        if (lengths[s]) h.symbol[offs[lengths[s]]++] = (short)s;
    return left;
}

int DecodeSym(BitIn& in, const Huff& h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= in.Bits(1);
        if (in.error) return -1;
        int count = h.count[len];
        if (code - count < first) return h.symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

bool DecodeBlock(BitIn& in, const Huff& lit, const Huff& dist, std::vector<u8>& out) {
    static const short lenBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                      35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const short lenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                       3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const short distBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
                                       257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
                                       8193, 12289, 16385, 24577};
    static const short distExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
                                        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
        int sym = DecodeSym(in, lit);
        if (sym < 0 || in.error) return false;
        if (sym < 256) {
            out.push_back((u8)sym);
        } else if (sym == 256) {
            return true;
        } else {
            sym -= 257;
            if (sym >= 29) return false;
            int length = lenBase[sym] + in.Bits(lenExtra[sym]);
            int dsym = DecodeSym(in, dist);
            if (dsym < 0 || dsym >= 30 || in.error) return false;
            int d = distBase[dsym] + in.Bits(distExtra[dsym]);
            if (in.error || (size_t)d > out.size()) return false;
            size_t srcPos = out.size() - (size_t)d;
            for (int k = 0; k < length; k++) out.push_back(out[srcPos + k]);
        }
        if (out.size() > (size_t)0x40000000) return false;
    }
}

} // namespace

bool InflateRaw(const u8* src, size_t srcLen, std::vector<u8>& out, size_t expectedSize) {
    out.clear();
    if (expectedSize > 0 && expectedSize < 0x20000000u) out.reserve(expectedSize);
    BitIn in(src, srcLen);
    int last = 0;
    do {
        last = in.Bits(1);
        int type = in.Bits(2);
        if (in.error) return false;
        if (type == 0) {
            in.AlignByte();
            if (in.pos + 4 > in.len) return false;
            unsigned len = (unsigned)src[in.pos] | ((unsigned)src[in.pos + 1] << 8);
            unsigned nlen = (unsigned)src[in.pos + 2] | ((unsigned)src[in.pos + 3] << 8);
            in.pos += 4;
            if ((len ^ 0xFFFFu) != nlen) return false;
            if (in.pos + len > in.len) return false;
            out.insert(out.end(), src + in.pos, src + in.pos + len);
            in.pos += len;
        } else if (type == 1 || type == 2) {
            Huff lit, dist;
            if (type == 1) {
                unsigned char ll[288], dl[32];
                int k = 0;
                for (; k < 144; k++) ll[k] = 8;
                for (; k < 256; k++) ll[k] = 9;
                for (; k < 280; k++) ll[k] = 7;
                for (; k < 288; k++) ll[k] = 8;
                for (k = 0; k < 32; k++) dl[k] = 5;
                BuildHuff(lit, ll, 288);
                BuildHuff(dist, dl, 32);
            } else {
                int hlit = in.Bits(5) + 257;
                int hdist = in.Bits(5) + 1;
                int hclen = in.Bits(4) + 4;
                if (in.error || hlit > 286 || hdist > 30) return false;
                static const unsigned char order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
                unsigned char cl[19];
                memset(cl, 0, sizeof(cl));
                for (int k = 0; k < hclen; k++) cl[order[k]] = (unsigned char)in.Bits(3);
                if (in.error) return false;
                Huff clh;
                if (BuildHuff(clh, cl, 19) != 0) return false;
                unsigned char lengths[286 + 30];
                int n = hlit + hdist;
                int k = 0;
                while (k < n) {
                    int sym = DecodeSym(in, clh);
                    if (sym < 0 || in.error) return false;
                    if (sym < 16) {
                        lengths[k++] = (unsigned char)sym;
                    } else if (sym == 16) {
                        if (k == 0) return false;
                        int rep = 3 + in.Bits(2);
                        unsigned char prev = lengths[k - 1];
                        while (rep-- > 0 && k < n) lengths[k++] = prev;
                    } else if (sym == 17) {
                        int rep = 3 + in.Bits(3);
                        while (rep-- > 0 && k < n) lengths[k++] = 0;
                    } else {
                        int rep = 11 + in.Bits(7);
                        while (rep-- > 0 && k < n) lengths[k++] = 0;
                    }
                }
                if (k != n) return false;
                if (lengths[256] == 0) return false;
                int e1 = BuildHuff(lit, lengths, hlit);
                int e2 = BuildHuff(dist, lengths + hlit, hdist);
                if (e1 < 0 || e2 < 0) return false;
            }
            if (!DecodeBlock(in, lit, dist, out)) return false;
        } else {
            return false;
        }
    } while (!last);
    if (expectedSize > 0 && out.size() != expectedSize) return false;
    return true;
}

// ------------------------------------------------------------------ 读 ZIP
static std::string LowerAscii(const std::string& s) {
    std::string r = s;
    for (size_t i = 0; i < r.size(); i++) if (r[i] >= 'A' && r[i] <= 'Z') r[i] = (char)(r[i] - 'A' + 'a');
    return r;
}

bool Reader::Open(std::vector<u8>& data) {
    buf.swap(data);
    items.clear();
    size_t n = buf.size();
    if (n < 22) return false;
    size_t eocd = (size_t)-1;
    size_t minPos = n > 65557 ? n - 65557 : 0;
    for (size_t i = n - 22 + 1; i-- > minPos;) {
        if (buf[i] == 0x50 && buf[i + 1] == 0x4b && buf[i + 2] == 0x05 && buf[i + 3] == 0x06) { eocd = i; break; }
    }
    if (eocd == (size_t)-1) return false;
    auto rd16 = [&](size_t p) -> u32 { return (u32)buf[p] | ((u32)buf[p + 1] << 8); };
    auto rd32 = [&](size_t p) -> u32 { return (u32)buf[p] | ((u32)buf[p + 1] << 8) | ((u32)buf[p + 2] << 16) | ((u32)buf[p + 3] << 24); };
    u32 count = rd16(eocd + 10);
    u32 cdSize = rd32(eocd + 12);
    u32 cdOff = rd32(eocd + 16);
    if (count == 0xFFFF || cdOff == 0xFFFFFFFFu) return false;  // 不支持 ZIP64
    if ((size_t)cdOff + cdSize > n) return false;
    size_t p = cdOff;
    for (u32 k = 0; k < count; k++) {
        if (p + 46 > n || rd32(p) != 0x02014b50u) return false;
        Item it;
        it.method = rd16(p + 10);
        it.compSize = rd32(p + 20);
        it.uncompSize = rd32(p + 24);
        u32 nameLen = rd16(p + 28);
        u32 extraLen = rd16(p + 30);
        u32 commentLen = rd16(p + 32);
        it.localOffset = rd32(p + 42);
        if (p + 46 + nameLen > n) return false;
        it.name.assign((const char*)&buf[p + 46], nameLen);
        items.push_back(it);
        p += 46 + nameLen + extraLen + commentLen;
    }
    return true;
}

bool Reader::Open(const std::vector<u8>& data) {
    std::vector<u8> copy = data;
    return Open(copy);
}

int Reader::Find(const std::string& nameLower) const {
    std::string key = LowerAscii(nameLower);
    for (size_t i = 0; i < items.size(); i++)
        if (LowerAscii(items[i].name) == key) return (int)i;
    return -1;
}

bool Reader::Extract(size_t idx, std::vector<u8>& out) const {
    out.clear();
    if (idx >= items.size()) return false;
    const Item& it = items[idx];
    size_t n = buf.size();
    size_t lo = it.localOffset;
    if (lo + 30 > n) return false;
    auto rd16 = [&](size_t p) -> u32 { return (u32)buf[p] | ((u32)buf[p + 1] << 8); };
    auto rd32 = [&](size_t p) -> u32 { return (u32)buf[p] | ((u32)buf[p + 1] << 8) | ((u32)buf[p + 2] << 16) | ((u32)buf[p + 3] << 24); };
    if (rd32(lo) != 0x04034b50u) return false;
    size_t nameLen = rd16(lo + 26);
    size_t extraLen = rd16(lo + 28);
    size_t dataPos = lo + 30 + nameLen + extraLen;
    if (dataPos + it.compSize > n) return false;
    if (it.method == 0) {
        out.assign(buf.begin() + dataPos, buf.begin() + dataPos + it.compSize);
        return out.size() == it.uncompSize;
    } else if (it.method == 8) {
        return InflateRaw(&buf[dataPos], it.compSize, out, it.uncompSize);
    }
    return false;
}

bool Reader::ExtractByName(const std::string& nameLower, std::vector<u8>& out) const {
    int idx = Find(nameLower);
    if (idx < 0) return false;
    return Extract((size_t)idx, out);
}

// ------------------------------------------------------------------ 写 ZIP
static void Put16(std::vector<u8>& o, u32 v) { o.push_back((u8)(v & 0xFF)); o.push_back((u8)((v >> 8) & 0xFF)); }
static void Put32(std::vector<u8>& o, u32 v) {
    o.push_back((u8)(v & 0xFF)); o.push_back((u8)((v >> 8) & 0xFF));
    o.push_back((u8)((v >> 16) & 0xFF)); o.push_back((u8)((v >> 24) & 0xFF));
}
// v17.1：PNG 内部所有多字节整数（块长度、CRC、zlib adler32）都是大端，不能复用 ZIP 的小端 Put32
static void Put32BE(std::vector<u8>& o, u32 v) {
    o.push_back((u8)((v >> 24) & 0xFF)); o.push_back((u8)((v >> 16) & 0xFF));
    o.push_back((u8)((v >> 8) & 0xFF)); o.push_back((u8)(v & 0xFF));
}

std::vector<u8> Build(const std::vector<Entry>& entries) {
    CrcInit();
    SYSTEMTIME st;
    GetLocalTime(&st);
    u32 dosTime = ((u32)st.wHour << 11) | ((u32)st.wMinute << 5) | ((u32)st.wSecond / 2);
    u32 dosDate = ((u32)(st.wYear < 1980 ? 1980 : st.wYear - 1980) << 9) | ((u32)st.wMonth << 5) | (u32)st.wDay;

    std::vector<u8> out;
    out.reserve(1 << 20);
    struct CD { u32 crc, compSize, uncompSize, offset; std::string name; };
    std::vector<CD> cds;
    for (size_t i = 0; i < entries.size(); i++) {
        const Entry& e = entries[i];
        u32 crc = Crc32(e.data.empty() ? nullptr : &e.data[0], e.data.size(), 0);
        CD cd;
        cd.crc = crc;
        cd.compSize = cd.uncompSize = (u32)e.data.size();
        cd.offset = (u32)out.size();
        cd.name = e.name;
        // local file header
        Put32(out, 0x04034b50u);
        Put16(out, 20);          // version needed
        Put16(out, 0x0800);      // UTF-8 文件名
        Put16(out, 0);           // method: store
        Put16(out, dosTime);
        Put16(out, dosDate);
        Put32(out, crc);
        Put32(out, cd.compSize);
        Put32(out, cd.uncompSize);
        Put16(out, (u32)e.name.size());
        Put16(out, 0);
        out.insert(out.end(), e.name.begin(), e.name.end());
        out.insert(out.end(), e.data.begin(), e.data.end());
        cds.push_back(cd);
    }
    u32 cdStart = (u32)out.size();
    for (size_t i = 0; i < cds.size(); i++) {
        const CD& cd = cds[i];
        Put32(out, 0x02014b50u);
        Put16(out, 20);          // version made by
        Put16(out, 20);          // version needed
        Put16(out, 0x0800);
        Put16(out, 0);
        Put16(out, dosTime);
        Put16(out, dosDate);
        Put32(out, cd.crc);
        Put32(out, cd.compSize);
        Put32(out, cd.uncompSize);
        Put16(out, (u32)cd.name.size());
        Put16(out, 0);           // extra
        Put16(out, 0);           // comment
        Put16(out, 0);           // disk
        Put16(out, 0);           // internal attr
        Put32(out, 0);           // external attr
        Put32(out, cd.offset);
        out.insert(out.end(), cd.name.begin(), cd.name.end());
    }
    u32 cdSize = (u32)out.size() - cdStart;
    Put32(out, 0x06054b50u);
    Put16(out, 0);
    Put16(out, 0);
    Put16(out, (u32)cds.size());
    Put16(out, (u32)cds.size());
    Put32(out, cdSize);
    Put32(out, cdStart);
    Put16(out, 0);
    return out;
}

bool WriteZipFile(const std::wstring& path, const std::vector<Entry>& entries) {
    std::vector<u8> bytes = Build(entries);
    return WriteFileBytes(path, bytes.empty() ? nullptr : &bytes[0], bytes.size());
}

// ------------------------------------------------------------------ PNG 生成
static void PngChunk(std::vector<u8>& out, const char type[4], const u8* data, size_t len) {
    std::vector<u8> body;
    body.insert(body.end(), type, type + 4);
    body.insert(body.end(), data, data + len);
    Put32BE(out, (u32)len);
    out.insert(out.end(), body.begin(), body.end());
    u32 crc = Crc32(&body[0], body.size(), 0);
    Put32BE(out, crc);
}

std::vector<u8> MakeDefaultIllustrationPng(int w, int h) {
    CrcInit();
    // 1) 原始扫描线数据：每行 1 字节滤波类型 0 + RGB
    std::vector<u8> raw;
    raw.reserve((size_t)h * (1 + (size_t)w * 3));
    for (int y = 0; y < h; y++) {
        raw.push_back(0);
        double fy = (double)y / (double)(h - 1);
        for (int x = 0; x < w; x++) {
            double fx = (double)x / (double)(w - 1);
            // 深紫 → 深蓝 对角渐变
            double d = (fx * 0.65 + fy * 0.35);
            double r = 34 + 54 * (1 - d);
            double g = 22 + 40 * d;
            double b = 70 + 80 * (1 - d * 0.5);
            // 斜向光带
            double band = fx * 1.0 + fy * 0.45;
            double glow = exp(-pow((band - 0.78) / 0.085, 2.0));
            double glow2 = exp(-pow((band - 0.32) / 0.05, 2.0));
            r += 130 * glow + 30 * glow2;
            g += 90 * glow + 50 * glow2;
            b += 170 * glow + 90 * glow2;
            // 伪随机"星点"
            u32 hsh = (u32)(x * 73856093) ^ (u32)(y * 19349663);
            hsh = hsh * 2654435761u;
            if ((hsh >> 8) % 190 == 0) { r += 150; g += 150; b += 150; }
            if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
            raw.push_back((u8)r);
            raw.push_back((u8)g);
            raw.push_back((u8)b);
        }
    }
    // 2) zlib 流：stored deflate blocks + adler32
    std::vector<u8> z;
    z.push_back(0x78);
    z.push_back(0x01);
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t n = std::min<size_t>(raw.size() - pos, 65535);
        bool final = (pos + n >= raw.size());
        z.push_back(final ? 1 : 0);
        z.push_back((u8)(n & 0xFF));
        z.push_back((u8)((n >> 8) & 0xFF));
        z.push_back((u8)((~n) & 0xFF));
        z.push_back((u8)(((~n) >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + n);
        pos += n;
    }
    u32 s1 = 1, s2 = 0;
    for (size_t i = 0; i < raw.size(); i++) {
        s1 = (s1 + raw[i]) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    Put32BE(z, (s2 << 16) | s1);

    // 3) PNG 文件
    std::vector<u8> png;
    static const u8 sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    png.insert(png.end(), sig, sig + 8);
    u8 ihdr[13];
    ihdr[0] = (u8)(w >> 24); ihdr[1] = (u8)(w >> 16); ihdr[2] = (u8)(w >> 8); ihdr[3] = (u8)w;
    ihdr[4] = (u8)(h >> 24); ihdr[5] = (u8)(h >> 16); ihdr[6] = (u8)(h >> 8); ihdr[7] = (u8)h;
    ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    PngChunk(png, "IHDR", ihdr, 13);
    PngChunk(png, "IDAT", &z[0], z.size());
    PngChunk(png, "IEND", nullptr, 0);
    return png;
}

std::vector<u8> Make1x1BlackPng() {
    // 1×1 RGB8：扫描线首字节为滤波器类型 0，随后像素 (0,0,0)
    std::vector<u8> raw;
    raw.push_back(0); raw.push_back(0); raw.push_back(0); raw.push_back(0);
    std::vector<u8> z;
    z.push_back(0x78); z.push_back(0x01);
    z.push_back(1);                                   // BFINAL=1, BTYPE=00 (stored)
    z.push_back(4); z.push_back(0);                   // LEN = 4 (LE)
    z.push_back((u8)(~4 & 0xFF)); z.push_back((u8)((~4 >> 8) & 0xFF));   // NLEN
    z.insert(z.end(), raw.begin(), raw.end());
    u32 s1 = 1, s2 = 0;
    for (size_t i = 0; i < raw.size(); i++) {
        s1 = (s1 + raw[i]) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    Put32BE(z, (s2 << 16) | s1);
    std::vector<u8> png;
    static const u8 sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    png.insert(png.end(), sig, sig + 8);
    u8 ihdr[13];
    ihdr[0] = 0; ihdr[1] = 0; ihdr[2] = 0; ihdr[3] = 1;
    ihdr[4] = 0; ihdr[5] = 0; ihdr[6] = 0; ihdr[7] = 1;
    ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    PngChunk(png, "IHDR", ihdr, 13);
    PngChunk(png, "IDAT", &z[0], z.size());
    PngChunk(png, "IEND", nullptr, 0);
    return png;
}

} // namespace zip