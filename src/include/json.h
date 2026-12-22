// ============================================================================
//  json.h — 极简 JSON DOM（UTF-16 字符串；解析 / 写出），供 Phira 谱面 chart.json 读写使用（字段沿用 RPE 约定）
// ============================================================================
#ifndef PHIRA_JSON_H
#define PHIRA_JSON_H

#include "common.h"

struct Json {
    enum Type { NUL, BOOL, NUM, STR, ARR, OBJ };
    Type type;
    bool b;
    double num;
    std::wstring str;
    std::vector<Json> arr;
    std::vector<std::pair<std::wstring, Json> > obj;   // 保持插入顺序

    Json() : type(NUL), b(false), num(0) {}

    static Json Null() { return Json(); }
    static Json Bool(bool v) { Json j; j.type = BOOL; j.b = v; return j; }
    static Json Num(double v) { Json j; j.type = NUM; j.num = v; return j; }
    static Json Int(long long v) { Json j; j.type = NUM; j.num = (double)v; return j; }
    static Json Str(const std::wstring& s) { Json j; j.type = STR; j.str = s; return j; }
    static Json Arr() { Json j; j.type = ARR; return j; }
    static Json Obj() { Json j; j.type = OBJ; return j; }

    // 对象写入（若 key 已存在则覆盖）
    Json& Set(const std::wstring& key, const Json& v) {
        if (type != OBJ) { type = OBJ; obj.clear(); }
        for (size_t i = 0; i < obj.size(); i++) {
            if (obj[i].first == key) { obj[i].second = v; return obj[i].second; }
        }
        obj.push_back(std::make_pair(key, v));
        return obj.back().second;
    }
    void Push(const Json& v) {
        if (type != ARR) { type = ARR; arr.clear(); }
        arr.push_back(v);
    }

    const Json* Get(const wchar_t* key) const {
        if (type != OBJ) return nullptr;
        for (size_t i = 0; i < obj.size(); i++)
            if (obj[i].first == key) return &obj[i].second;
        return nullptr;
    }
    double NumOr(double d) const { return type == NUM ? num : d; }
    int IntOr(int d) const { return type == NUM ? (int)(num >= 0 ? num + 0.5 : num - 0.5) : d; }
    std::wstring StrOr(const wchar_t* d) const { return type == STR ? str : std::wstring(d); }

    // 便捷构造
    static Json NumArr(const double* v, int n) {
        Json a = Arr();
        for (int i = 0; i < n; i++) a.Push(Num(v[i]));
        return a;
    }
};

// 解析 UTF-8 JSON 文本；失败返回 false 并写 err（UTF-8 描述）
bool ParseJson(const std::string& utf8, Json& out, std::string* err);

// 序列化为 UTF-8 文本；pretty=true 时带缩进换行
std::string WriteJson(const Json& j, bool pretty);

#endif // PHIRA_JSON_H