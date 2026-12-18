// Json.h — 本機後端用的小型 JSON 編碼／解析（只放在 server/，可以使用 STL）
//
// 為什麼自己寫：請求與回應的格式很簡單（物件、陣列、字串、整數、布林、null），
// 不想為此引入單一 900 KB 的第三方標頭與它的編譯時間；自寫版有單元測試（tests/test_server.cpp）。
//
//   JsonWriter：邊走邊寫的輸出器（自動處理逗號）；字串會跳脫並保證輸出是合法的 UTF-8
//               （不合法的位元組換成 U+FFFD），所以不管資料裡有什麼，回應永遠是合法 JSON。
//   JsonValue ：解析結果；JsonValue::parse(text, value, error) 失敗時回傳 false 並寫入中文錯誤訊息。

#ifndef SERVER_JSON_H
#define SERVER_JSON_H

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

// ---------------------------------------------------------------- 輸出

// 解出 UTF-8 的一個字元長度；不合法時回傳 0
inline int jsonUtf8Length(const std::string& s, size_t i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    int len = 0;
    unsigned int minimum = 0;
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) { len = 2; minimum = 0x80; }
    else if ((c & 0xF0) == 0xE0) { len = 3; minimum = 0x800; }
    else if ((c & 0xF8) == 0xF0) { len = 4; minimum = 0x10000; }
    else return 0;
    if (i + static_cast<size_t>(len) > s.size()) return 0;
    unsigned int code = c & (0xFF >> (len + 1));
    for (int k = 1; k < len; k++) {
        unsigned char cc = static_cast<unsigned char>(s[i + k]);
        if ((cc & 0xC0) != 0x80) return 0;
        code = (code << 6) | (cc & 0x3F);
    }
    if (code < minimum || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) return 0;
    return len;
}

// 整個字串是否都是合法的 UTF-8
inline bool jsonUtf8Valid(const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        int len = jsonUtf8Length(s, i);
        if (len == 0) return false;
        i += static_cast<size_t>(len);
    }
    return true;
}


class JsonWriter {
public:
    JsonWriter& beginObject() { separator(); out_ += '{'; stack_.push_back(false); return *this; }
    JsonWriter& endObject() { out_ += '}'; stack_.pop_back(); return *this; }
    JsonWriter& beginArray() { separator(); out_ += '['; stack_.push_back(false); return *this; }
    JsonWriter& endArray() { out_ += ']'; stack_.pop_back(); return *this; }

    // 物件的欄位名稱（之後接一個值或 beginObject / beginArray）
    JsonWriter& key(const std::string& name) {
        separator();
        appendString(name);
        out_ += ':';
        afterKey_ = true;
        return *this;
    }

    JsonWriter& value(const std::string& text) { separator(); appendString(text); return *this; }
    JsonWriter& value(const char* text) { return value(std::string(text)); }
    JsonWriter& value(bool flag) { separator(); out_ += flag ? "true" : "false"; return *this; }
    JsonWriter& value(int number) { separator(); out_ += std::to_string(number); return *this; }
    JsonWriter& value(long long number) { separator(); out_ += std::to_string(number); return *this; }
    JsonWriter& value(double number) {
        separator();
        if (!std::isfinite(number)) {
            out_ += "null";
        } else {
            char buffer[64];
            std::snprintf(buffer, sizeof(buffer), "%.6g", number);
            out_ += buffer;
        }
        return *this;
    }
    JsonWriter& null() { separator(); out_ += "null"; return *this; }

    // 方便的 key + value
    template <typename T>
    JsonWriter& field(const std::string& name, const T& v) { key(name); return value(v); }

    // 直接放入「已經是合法 JSON」的文字（呼叫端負責保證）
    JsonWriter& raw(const std::string& json) { separator(); out_ += json; return *this; }

    const std::string& str() const { return out_; }

    // 把任意字串編成 JSON 字串字面量（含引號）
    static std::string quote(const std::string& text) {
        JsonWriter w;
        w.appendString(text);
        return w.out_;
    }

private:
    std::string out_;
    std::vector<bool> stack_;   // 每一層「這層已經有元素了嗎」
    bool afterKey_ = false;

    void separator() {
        if (afterKey_) {          // 緊接在 key 後面的值，不需要逗號
            afterKey_ = false;
            return;
        }
        if (!stack_.empty()) {
            if (stack_.back()) out_ += ',';
            stack_.back() = true;
        }
    }

    void appendString(const std::string& s) {
        out_ += '"';
        size_t i = 0;
        while (i < s.size()) {
            unsigned char c = static_cast<unsigned char>(s[i]);
            if (c == '"') { out_ += "\\\""; i++; }
            else if (c == '\\') { out_ += "\\\\"; i++; }
            else if (c == '\n') { out_ += "\\n"; i++; }
            else if (c == '\r') { out_ += "\\r"; i++; }
            else if (c == '\t') { out_ += "\\t"; i++; }
            else if (c < 0x20 || c == 0x7F) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", c);
                out_ += buffer;
                i++;
            } else if (c < 0x80) {
                out_ += static_cast<char>(c);
                i++;
            } else {
                int len = jsonUtf8Length(s, i);
                if (len == 0) {
                    out_ += "\xEF\xBF\xBD";   // U+FFFD：不合法的位元組
                    i++;
                } else {
                    out_.append(s, i, static_cast<size_t>(len));
                    i += static_cast<size_t>(len);
                }
            }
        }
        out_ += '"';
    }
};

// ---------------------------------------------------------------- 解析

struct JsonValue {
    enum Type { NUL, BOOL, NUMBER, STRING, ARRAY, OBJECT };

    Type type = NUL;
    bool boolean = false;
    double number = 0;
    bool isInteger = false;       // 數字是整數（沒有小數點與指數）且在 long long 範圍內
    long long integer = 0;
    std::string text;
    std::vector<JsonValue> items;                              // ARRAY
    std::vector<std::pair<std::string, JsonValue> > members;   // OBJECT（保留順序）

    // 物件取欄位；不存在回傳 nullptr
    const JsonValue* get(const std::string& name) const {
        if (type != OBJECT) return nullptr;
        for (size_t i = 0; i < members.size(); i++) {
            if (members[i].first == name) return &members[i].second;
        }
        return nullptr;
    }

    // 解析整段文字（前後可有空白）。失敗回傳 false，error 是中文訊息
    static bool parse(const std::string& source, JsonValue& out, std::string& error) {
        Parser p(source, error);
        p.skipSpace();
        if (!p.parseValue(out, 0)) return false;
        p.skipSpace();
        if (p.pos_ != source.size()) {
            error = "JSON 結尾多了多餘的字元";
            return false;
        }
        return true;
    }

private:
    struct Parser {
        const std::string& s_;
        std::string& error_;
        size_t pos_ = 0;
        Parser(const std::string& s, std::string& e) : s_(s), error_(e) {}

        void skipSpace() {
            while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\n' || s_[pos_] == '\r')) pos_++;
        }
        bool fail(const std::string& message) {
            error_ = message + "（第 " + std::to_string(pos_) + " 個位元組附近）";
            return false;
        }
        bool literal(const char* word) {
            size_t n = std::char_traits<char>::length(word);
            if (s_.compare(pos_, n, word) == 0) { pos_ += n; return true; }
            return false;
        }

        bool parseValue(JsonValue& v, int depth) {
            if (depth > 64) return fail("JSON 巢狀太深");
            if (pos_ >= s_.size()) return fail("JSON 不完整");
            char c = s_[pos_];
            if (c == '{') return parseObject(v, depth);
            if (c == '[') return parseArray(v, depth);
            if (c == '"') { v.type = STRING; return parseString(v.text); }
            if (c == 't') { if (literal("true")) { v.type = BOOL; v.boolean = true; return true; } return fail("JSON 格式錯誤"); }
            if (c == 'f') { if (literal("false")) { v.type = BOOL; v.boolean = false; return true; } return fail("JSON 格式錯誤"); }
            if (c == 'n') { if (literal("null")) { v.type = NUL; return true; } return fail("JSON 格式錯誤"); }
            if (c == '-' || (c >= '0' && c <= '9')) return parseNumber(v);
            return fail("JSON 格式錯誤");
        }

        bool parseNumber(JsonValue& v) {
            size_t start = pos_;
            bool simpleInteger = true;
            if (s_[pos_] == '-') pos_++;
            if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') return fail("JSON 數字格式錯誤");
            if (s_[pos_] == '0' && pos_ + 1 < s_.size() && s_[pos_ + 1] >= '0' && s_[pos_ + 1] <= '9') return fail("JSON 數字格式錯誤");
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') pos_++;
            if (pos_ < s_.size() && s_[pos_] == '.') {
                simpleInteger = false;
                pos_++;
                if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') return fail("JSON 數字格式錯誤");
                while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') pos_++;
            }
            if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
                simpleInteger = false;
                pos_++;
                if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) pos_++;
                if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') return fail("JSON 數字格式錯誤");
                while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') pos_++;
            }
            std::string token = s_.substr(start, pos_ - start);
            v.type = NUMBER;
            v.number = std::strtod(token.c_str(), nullptr);
            v.isInteger = false;
            if (simpleInteger && token.size() <= 18) {     // 18 位數以內一定放得進 long long
                v.isInteger = true;
                v.integer = std::strtoll(token.c_str(), nullptr, 10);
            } else if (simpleInteger) {
                // 19 位數以上：只要 double 轉換後仍在安全範圍就當作整數，否則視為「不是合法的整數」
                v.isInteger = false;
            }
            return true;
        }

        static void appendUtf8(std::string& out, unsigned int code) {
            if (code < 0x80) {
                out += static_cast<char>(code);
            } else if (code < 0x800) {
                out += static_cast<char>(0xC0 | (code >> 6));
                out += static_cast<char>(0x80 | (code & 0x3F));
            } else if (code < 0x10000) {
                out += static_cast<char>(0xE0 | (code >> 12));
                out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (code & 0x3F));
            } else {
                out += static_cast<char>(0xF0 | (code >> 18));
                out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
                out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (code & 0x3F));
            }
        }

        bool hex4(unsigned int& code) {
            if (pos_ + 4 > s_.size()) return fail("JSON 字串的 \\u 跳脫不完整");
            code = 0;
            for (int i = 0; i < 4; i++) {
                char c = s_[pos_ + i];
                code <<= 4;
                if (c >= '0' && c <= '9') code |= static_cast<unsigned int>(c - '0');
                else if (c >= 'a' && c <= 'f') code |= static_cast<unsigned int>(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') code |= static_cast<unsigned int>(c - 'A' + 10);
                else return fail("JSON 字串的 \\u 跳脫格式錯誤");
            }
            pos_ += 4;
            return true;
        }

        bool parseString(std::string& out) {
            out.clear();
            pos_++;                                            // 開頭的引號
            while (true) {
                if (pos_ >= s_.size()) return fail("JSON 字串沒有結尾");
                unsigned char c = static_cast<unsigned char>(s_[pos_]);
                if (c == '"') { pos_++; return true; }
                if (c < 0x20) return fail("JSON 字串內不能有未跳脫的控制字元");
                if (c >= 0x80) {                                 // 原始位元組：必須是合法的 UTF-8
                    int len = jsonUtf8Length(s_, pos_);
                    if (len == 0) return fail("JSON 字串含有不合法的 UTF-8（請用 UTF-8 編碼傳送）");
                    out.append(s_, pos_, static_cast<size_t>(len));
                    pos_ += static_cast<size_t>(len);
                    continue;
                }
                if (c != '\\') { out += static_cast<char>(c); pos_++; continue; }
                pos_++;
                if (pos_ >= s_.size()) return fail("JSON 字串沒有結尾");
                char e = s_[pos_++];
                if (e == '"') out += '"';
                else if (e == '\\') out += '\\';
                else if (e == '/') out += '/';
                else if (e == 'b') out += '\b';
                else if (e == 'f') out += '\f';
                else if (e == 'n') out += '\n';
                else if (e == 'r') out += '\r';
                else if (e == 't') out += '\t';
                else if (e == 'u') {
                    unsigned int code = 0;
                    if (!hex4(code)) return false;
                    if (code >= 0xD800 && code <= 0xDBFF) {      // 高代理：後面要接低代理
                        if (pos_ + 2 <= s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            unsigned int low = 0;
                            if (!hex4(low)) return false;
                            if (low < 0xDC00 || low > 0xDFFF) return fail("JSON 字串的代理對不合法");
                            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                        } else {
                            return fail("JSON 字串的代理對不合法");
                        }
                    } else if (code >= 0xDC00 && code <= 0xDFFF) {
                        return fail("JSON 字串的代理對不合法");
                    }
                    appendUtf8(out, code);
                } else {
                    return fail("JSON 字串有不認得的跳脫字元");
                }
            }
        }

        bool parseArray(JsonValue& v, int depth) {
            v.type = ARRAY;
            pos_++;
            skipSpace();
            if (pos_ < s_.size() && s_[pos_] == ']') { pos_++; return true; }
            while (true) {
                JsonValue item;
                skipSpace();
                if (!parseValue(item, depth + 1)) return false;
                v.items.push_back(std::move(item));
                skipSpace();
                if (pos_ >= s_.size()) return fail("JSON 陣列沒有結尾");
                if (s_[pos_] == ',') { pos_++; continue; }
                if (s_[pos_] == ']') { pos_++; return true; }
                return fail("JSON 陣列格式錯誤");
            }
        }

        bool parseObject(JsonValue& v, int depth) {
            v.type = OBJECT;
            pos_++;
            skipSpace();
            if (pos_ < s_.size() && s_[pos_] == '}') { pos_++; return true; }
            while (true) {
                skipSpace();
                if (pos_ >= s_.size() || s_[pos_] != '"') return fail("JSON 物件的欄位名稱必須是字串");
                std::string name;
                if (!parseString(name)) return false;
                skipSpace();
                if (pos_ >= s_.size() || s_[pos_] != ':') return fail("JSON 物件缺少冒號");
                pos_++;
                skipSpace();
                JsonValue member;
                if (!parseValue(member, depth + 1)) return false;
                v.members.push_back(std::make_pair(name, std::move(member)));
                skipSpace();
                if (pos_ >= s_.size()) return fail("JSON 物件沒有結尾");
                if (s_[pos_] == ',') { pos_++; continue; }
                if (s_[pos_] == '}') { pos_++; return true; }
                return fail("JSON 物件格式錯誤");
            }
        }
    };
};

#endif  // SERVER_JSON_H
