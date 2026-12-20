// ============================================================================
//  json.cpp — JSON DOM 解析与写出实现
// ============================================================================
#include "json.h"

namespace {

struct Parser {
    const std::string& s;
    size_t i;
    int depth;
    std::string err;

    explicit Parser(const std::string& text) : s(text), i(0), depth(0) {}

    void SkipWs() {
        while (i < s.size()) {
            char c = s[i];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') i++;
            else break;
        }
    }
    bool Fail(const char* msg) {
        if (err.empty()) {
            char buf[256];
            snprintf(buf, sizeof(buf), "%s (at byte %u)", msg, (unsigned)i);
            err = buf;
        }
        return false;
    }

    static void AppendUtf8(std::string& out, unsigned cp) {
        if (cp < 0x80) out.push_back((char)cp);
        else if (cp < 0x800) {
            out.push_back((char)(0xC0 | (cp >> 6)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back((char)(0xE0 | (cp >> 12)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else {
            out.push_back((char)(0xF0 | (cp >> 18)));
            out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        }
    }

    bool ReadHex4(unsigned& out) {
        if (i + 4 > s.size()) return Fail("bad \\u escape");
        out = 0;
        for (int k = 0; k < 4; k++) {
            char c = s[i++];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') out |= (unsigned)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= (unsigned)(c - 'A' + 10);
            else return Fail("bad hex digit");
        }
        return true;
    }

    bool ParseString(std::string& bytesOut) {
        // 调用前已消费 '"'
        bytesOut.clear();
        while (i < s.size()) {
            char c = s[i++];
            if (c == '"') {
                return true;
            } else if (c == '\\') {
                if (i >= s.size()) return Fail("unexpected end in string");
                char e = s[i++];
                switch (e) {
                    case '"': bytesOut.push_back('"'); break;
                    case '\\': bytesOut.push_back('\\'); break;
                    case '/': bytesOut.push_back('/'); break;
                    case 'b': bytesOut.push_back('\b'); break;
                    case 'f': bytesOut.push_back('\f'); break;
                    case 'n': bytesOut.push_back('\n'); break;
                    case 'r': bytesOut.push_back('\r'); break;
                    case 't': bytesOut.push_back('\t'); break;
                    case 'u': {
                        unsigned cp = 0;
                        if (!ReadHex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                            size_t save = i;
                            i += 2;
                            unsigned lo = 0;
                            if (ReadHex4(lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            } else {
                                i = save;
                            }
                        }
                        AppendUtf8(bytesOut, cp);
                        break;
                    }
                    default: return Fail("bad escape");
                }
            } else {
                bytesOut.push_back(c);
            }
        }
        return Fail("unterminated string");
    }

    bool ParseValue(Json& out) {
        SkipWs();
        if (depth > 200) return Fail("nesting too deep");
        if (i >= s.size()) return Fail("unexpected end");
        char c = s[i];
        if (c == '{') {
            i++;
            out = Json::Obj();
            SkipWs();
            if (i < s.size() && s[i] == '}') { i++; return true; }
            while (true) {
                SkipWs();
                if (i >= s.size() || s[i] != '"') return Fail("expected key string");
                i++;
                std::string keyBytes;
                if (!ParseString(keyBytes)) return false;
                SkipWs();
                if (i >= s.size() || s[i] != ':') return Fail("expected ':'");
                i++;
                depth++;
                Json v;
                bool ok = ParseValue(v);
                depth--;
                if (!ok) return false;
                out.Set(WFromU8(keyBytes), v);
                SkipWs();
                if (i < s.size() && s[i] == ',') { i++; continue; }
                if (i < s.size() && s[i] == '}') { i++; return true; }
                return Fail("expected ',' or '}'");
            }
        } else if (c == '[') {
            i++;
            out = Json::Arr();
            SkipWs();
            if (i < s.size() && s[i] == ']') { i++; return true; }
            while (true) {
                depth++;
                Json v;
                bool ok = ParseValue(v);
                depth--;
                if (!ok) return false;
                out.arr.push_back(v);
                SkipWs();
                if (i < s.size() && s[i] == ',') { i++; continue; }
                if (i < s.size() && s[i] == ']') { i++; return true; }
                return Fail("expected ',' or ']'");
            }
        } else if (c == '"') {
            i++;
            std::string bytes;
            if (!ParseString(bytes)) return false;
            out = Json::Str(WFromU8(bytes));
            return true;
        } else if (c == 't') {
            if (s.compare(i, 4, "true") != 0) return Fail("bad literal");
            i += 4; out = Json::Bool(true); return true;
        } else if (c == 'f') {
            if (s.compare(i, 5, "false") != 0) return Fail("bad literal");
            i += 5; out = Json::Bool(false); return true;
        } else if (c == 'n') {
            if (s.compare(i, 4, "null") != 0) return Fail("bad literal");
            i += 4; out = Json::Null(); return true;
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            size_t start = i;
            if (s[i] == '-') i++;
            while (i < s.size() && ((s[i] >= '0' && s[i] <= '9') || s[i] == '.' || s[i] == 'e' || s[i] == 'E' || s[i] == '+' || s[i] == '-')) {
                if ((s[i] == '+' || s[i] == '-') && i != start && s[i - 1] != 'e' && s[i - 1] != 'E') break;
                i++;
            }
            std::string tok = s.substr(start, i - start);
            char* endp = nullptr;
            double v = strtod(tok.c_str(), &endp);
            if (endp == tok.c_str()) return Fail("bad number");
            out = Json::Num(v);
            return true;
        }
        return Fail("unexpected character");
    }
};

void EscapeToUtf8(const std::wstring& ws, std::string& out) {
    std::string u = U8FromW(ws);
    out.push_back('"');
    for (size_t k = 0; k < u.size(); k++) {
        unsigned char c = (unsigned char)u[k];
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", (unsigned)c);
                    out += buf;
                } else {
                    out.push_back((char)c);
                }
        }
    }
    out.push_back('"');
}

void WriteNum(double v, std::string& out) {
    if (!(v == v) || v > 1e300 || v < -1e300) { out += "0"; return; }
    if (v == 0) v = 0; // 消除 -0
    double r = floor(v + (v >= 0 ? 0.5 : -0.5));
    if (fabs(v - r) < 1e-12 && fabs(v) < 1e15) {
        char buf[48];
        snprintf(buf, sizeof(buf), "%.0f", r);
        out += buf;
        return;
    }
    char buf[64];
    snprintf(buf, sizeof(buf), "%.10g", v);
    out += buf;
}

void Indent(std::string& out, int level) {
    out.push_back('\n');
    for (int k = 0; k < level; k++) out += "  ";
}

void WriteValue(const Json& j, bool pretty, int level, std::string& out) {
    switch (j.type) {
        case Json::NUL: out += "null"; break;
        case Json::BOOL: out += j.b ? "true" : "false"; break;
        case Json::NUM: WriteNum(j.num, out); break;
        case Json::STR: EscapeToUtf8(j.str, out); break;
        case Json::ARR: {
            if (j.arr.empty()) { out += "[]"; break; }
            // 纯数字小数组写在一行（例如 [0,0,1]）
            bool allNum = true;
            for (size_t k = 0; k < j.arr.size(); k++) if (j.arr[k].type != Json::NUM) { allNum = false; break; }
            out.push_back('[');
            for (size_t k = 0; k < j.arr.size(); k++) {
                if (k) out.push_back(',');
                if (pretty && !allNum) Indent(out, level + 1);
                WriteValue(j.arr[k], pretty && !allNum, level + 1, out);
            }
            if (pretty && !allNum) Indent(out, level);
            out.push_back(']');
            break;
        }
        case Json::OBJ: {
            if (j.obj.empty()) { out += "{}"; break; }
            out.push_back('{');
            for (size_t k = 0; k < j.obj.size(); k++) {
                if (k) out.push_back(',');
                if (pretty) Indent(out, level + 1);
                EscapeToUtf8(j.obj[k].first, out);
                out.push_back(':');
                if (pretty) out.push_back(' ');
                WriteValue(j.obj[k].second, pretty, level + 1, out);
            }
            if (pretty) Indent(out, level);
            out.push_back('}');
            break;
        }
    }
}

} // namespace

bool ParseJson(const std::string& utf8, Json& out, std::string* err) {
    Parser p(utf8);
    // 跳过 UTF-8 BOM
    if (utf8.size() >= 3 && (unsigned char)utf8[0] == 0xEF && (unsigned char)utf8[1] == 0xBB && (unsigned char)utf8[2] == 0xBF) p.i = 3;
    if (!p.ParseValue(out)) {
        if (err) *err = p.err;
        return false;
    }
    p.SkipWs();
    if (p.i != utf8.size()) {
        if (err) *err = "trailing characters after JSON value";
        return false;
    }
    return true;
}

std::string WriteJson(const Json& j, bool pretty) {
    std::string out;
    out.reserve(4096);
    WriteValue(j, pretty, 0, out);
    if (pretty) out.push_back('\n');
    return out;
}