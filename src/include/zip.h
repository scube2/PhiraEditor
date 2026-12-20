// ============================================================================
//  zip.h — 自带的小型 ZIP 读写（写：STORE 不压缩；读：STORE + DEFLATE）与 CRC32
//  以及默认插图的 PNG 生成（zlib stored 块，无第三方依赖）
// ============================================================================
#ifndef PHIRA_ZIP_H
#define PHIRA_ZIP_H

#include "common.h"

namespace zip {

struct Entry {
    std::string name;          // UTF-8
    std::vector<u8> data;
};

struct Reader {
    struct Item {
        std::string name;      // UTF-8
        u32 method;
        u32 compSize;
        u32 uncompSize;
        u32 localOffset;
    };
    std::vector<u8> buf;
    std::vector<Item> items;

    bool Open(std::vector<u8>& data);                 // 接管数据（move/swap）
    bool Open(const std::vector<u8>& data);           // 拷贝数据
    int  Find(const std::string& nameLower) const;    // 大小写不敏感地查找条目，找不到返回 -1
    bool Extract(size_t idx, std::vector<u8>& out) const;
    bool ExtractByName(const std::string& nameLower, std::vector<u8>& out) const;
};

// 生成 .pez / .zip 字节流（全部 STORE）
std::vector<u8> Build(const std::vector<Entry>& entries);
bool WriteZipFile(const std::wstring& path, const std::vector<Entry>& entries);

u32 Crc32(const u8* data, size_t len, u32 crc);
bool InflateRaw(const u8* src, size_t srcLen, std::vector<u8>& out, size_t expectedSize);

// 生成一张 w×h 的深色渐变插图 PNG（带斜向光带 + 星点），旧版缺省插图（保留兼容）
std::vector<u8> MakeDefaultIllustrationPng(int w, int h);

// v18：生成 1×1 纯黑 PNG（default_picture.png 的文件缺失时作为导出兜底）
std::vector<u8> Make1x1BlackPng();

} // namespace zip

#endif // PHIRA_ZIP_H