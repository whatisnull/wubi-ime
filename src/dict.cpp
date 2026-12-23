#include "dict.h"
#include "settings.h"
#include <fstream>
#include <algorithm>
#include <cstdlib>
#include <cstring>

// ============ 解析期的加速小工具 ============
// 词库 20 万行、3.4MB，冷加载要逐行做「切字段 + UTF-8 转宽字符 + 建索引」。
// 这里的三样东西是实测出来的大头（改之前引擎冷启动预热 7750ms）：
//   1. getline 每行一次流缓冲 + 虚调用，substr 每行三次临时 std::string；
//   2. 每个前缀都构造 std::string 塞 unordered_set，70 万次；
//   3. 首字母/前缀单字分桶里的查重是 O(n²) 的 wstring 线性比较。
// 对应改成：一次读入 + 指针切分、位图标记前缀、先全收再排序去重。
namespace {

// 编码按 base-26 编号：1 码 0..25、2 码 26..701、3 码 702..18277、4 码 18278..
constexpr int kPrefixOff[5] = { 0, 0, 26, 702, 18278 };
constexpr int kPrefixSlots  = 18278 + 26 * 26 * 26 * 26;   // 475254

// 编码 -> 位图下标；编码含非 a-z 或长度不在 1..4 时返回 -1
inline int codeIndex(const char* p, size_t n) {
    if (n < 1 || n > 4) return -1;
    int v = 0;
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)p[i];
        if (c < 'a' || c > 'z') return -1;
        v = v * 26 + (int)(c - 'a');
    }
    return kPrefixOff[n] + v;
}

// 自带的 UTF-8 -> UTF-16 解码：词库正文基本都是汉字，走 MultiByteToWideChar
// 每行还要先探一次长度，20 万行相当于 40 万次系统调用。
inline void appendUtf8(const char* p, size_t n, std::wstring& out) {
    size_t i = 0;
    while (i < n) {
        unsigned char c = (unsigned char)p[i];
        if (c < 0x80) {
            out.push_back((wchar_t)c);
            ++i;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < n) {
            out.push_back((wchar_t)(((c & 0x1Fu) << 6) | ((unsigned char)p[i + 1] & 0x3Fu)));
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < n) {
            out.push_back((wchar_t)(((c & 0x0Fu) << 12) |
                                    (((unsigned char)p[i + 1] & 0x3Fu) << 6) |
                                    ((unsigned char)p[i + 2] & 0x3Fu)));
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < n) {
            unsigned cp = ((unsigned)(c & 0x07u) << 18) |
                          ((unsigned)(p[i + 1] & 0x3F) << 12) |
                          ((unsigned)(p[i + 2] & 0x3F) << 6) |
                          (unsigned)(p[i + 3] & 0x3F);
            cp -= 0x10000u;
            out.push_back((wchar_t)(0xD800 + (cp >> 10)));
            out.push_back((wchar_t)(0xDC00 + (cp & 0x3FFu)));
            i += 4;
        } else {
            ++i;   // 非法字节按原样跳过
        }
    }
}

inline std::wstring utf8ToWideFast(const char* p, size_t n) {
    std::wstring w;
    w.reserve(n / 2 + 1);   // 汉字 3 字节 -> 1 个 wchar_t
    appendUtf8(p, n, w);
    return w;
}

// 去重 + 取前 150，全部按「分高优先、同分按词」定序，保证每次加载结果一致
inline void dedupAndCap(std::vector<Dictionary::Entry>& v, size_t cap) {
    if (v.empty()) return;
    std::sort(v.begin(), v.end(), [](const Dictionary::Entry& a, const Dictionary::Entry& b) {
        if (a.word != b.word) return a.word < b.word;
        return a.freq > b.freq;
    });
    v.erase(std::unique(v.begin(), v.end(),
                        [](const Dictionary::Entry& a, const Dictionary::Entry& b) {
                            return a.word == b.word;
                        }),
            v.end());
    std::sort(v.begin(), v.end(), [](const Dictionary::Entry& a, const Dictionary::Entry& b) {
        if (a.freq != b.freq) return a.freq > b.freq;
        return a.word < b.word;
    });
    if (v.size() > cap) v.resize(cap);
}

// ============ 二进制词库缓存 ============
// 上面那套解析（切分 + UTF-8 解码 + 位图 + 三轮排序去重）实测 6047ms。
// 但解析结果是确定的：同一份词库每次算出来都一样。所以解析一次后把整份
// 索引按顺序写成紧凑二进制，下次启动直接读回来 —— 省掉全部文本处理和排序，
// 只留"把数据装进容器"这一件事。
// 校验靠源文件的 (修改时间, 字节数)：词库一被替换，缓存自动判废重建。
// 大厂输入法都是这个套路（微软五笔的 winwb86.dat 就是预编译二进制词库）。
constexpr char     kCacheMagic[4] = { 'W', 'B', 'C', '1' };
constexpr uint32_t kCacheFmt      = 1;

// 顺序写：小端、定宽。字符串一律 UTF-16 码元序列（Windows wchar_t 即 16 位），
// 不写裸 wchar_t，避免以后换 ABI 时读出乱码。
struct CacheWriter {
    std::string b;
    void u8(unsigned v)  { b.push_back((char)(uint8_t)v); }
    void u16(unsigned v) { u8(v & 0xFF); u8((v >> 8) & 0xFF); }
    void u32(uint32_t v) { u16(v & 0xFFFF); u16((v >> 16) & 0xFFFF); }
    void u64(uint64_t v) { u32((uint32_t)(v & 0xFFFFFFFFu)); u32((uint32_t)(v >> 32)); }
    void i32(int v)      { u32((uint32_t)v); }
    void raw(const void* p, size_t n) { b.append((const char*)p, n); }
    void wstr(const std::wstring& s) {
        u16((unsigned)s.size());
        for (wchar_t c : s) u16((unsigned)(uint16_t)c);
    }
    void str(const std::string& s) { u8((unsigned)s.size()); raw(s.data(), s.size()); }
    void entries(const std::vector<Dictionary::Entry>& v) {
        u16((unsigned)v.size());
        for (auto& e : v) { i32(e.freq); wstr(e.word); }
    }
};

// 顺序读：任何越界都置 ok=false，调用方据此整份丢弃，回退到文本解析。
struct CacheReader {
    const char* p   = nullptr;
    const char* end = nullptr;
    const char* base = nullptr;
    bool        ok  = true;
    bool need(size_t n) {
        if (!ok || (size_t)(end - p) < n) { ok = false; return false; }
        return true;
    }
    unsigned u8()  { if (!need(1)) return 0; return (unsigned)(uint8_t)*p++; }
    unsigned u16() { unsigned lo = u8(), hi = u8(); return lo | (hi << 8); }
    uint32_t u32() { uint32_t lo = u16(), hi = u16(); return lo | (hi << 16); }
    uint64_t u64() { uint64_t lo = u32(), hi = u32(); return lo | (hi << 32); }
    int      i32() { return (int)u32(); }
    void raw(void* dst, size_t n) { if (!need(n)) return; memcpy(dst, p, n); p += n; }
    std::wstring wstr() {
        unsigned n = u16();
        if (!need((size_t)n * 2)) return std::wstring();
        std::wstring s;
        s.resize(n);
        for (unsigned i = 0; i < n; ++i) {
            s[i] = (wchar_t)((unsigned)(uint8_t)p[0] | ((unsigned)(uint8_t)p[1] << 8));
            p += 2;
        }
        return s;
    }
    std::string str() {
        unsigned n = u8();
        if (!need(n)) return std::string();
        std::string s(p, n);
        p += n;
        return s;
    }
};

} // namespace

// 把一份已解析好的索引写成二进制（临时文件 + 原子改名，避免别人读到半成品）
static bool saveDictCache(const std::wstring& cachePathW, const Dictionary::Data& d) {
    if (d.totalEntries == 0) return false;
    std::ofstream out(wideToUtf8(cachePathW + L".tmp"), std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    CacheWriter w;
    w.raw(kCacheMagic, 4);
    w.u32(kCacheFmt);
    w.u64(d.stamp);
    w.u64(d.bytes);
    w.u64((uint64_t)d.totalEntries);

    w.u32((uint32_t)d.prefixBits.size());
    if (!d.prefixBits.empty()) w.raw(d.prefixBits.data(), d.prefixBits.size());

    w.u32((uint32_t)d.longPrefixes.size());
    for (auto& s : d.longPrefixes) w.str(s);

    w.u32((uint32_t)d.table.size());
    for (auto& kv : d.table) { w.str(kv.first); w.entries(kv.second); }

    w.u32((uint32_t)d.words.size());
    for (auto& s : d.words) w.wstr(s);

    w.u32((uint32_t)d.singleCodes.size());
    for (auto& kv : d.singleCodes) { w.u32((uint32_t)kv.first); w.str(kv.second); }

    w.u32((uint32_t)d.firstSingles.size());
    for (auto& kv : d.firstSingles) { w.u8((unsigned)(uint8_t)kv.first); w.entries(kv.second); }

    w.u32((uint32_t)d.prefixSingles.size());
    for (auto& kv : d.prefixSingles) { w.str(kv.first); w.entries(kv.second); }

    w.u32((uint32_t)d.prefixWords.size());
    for (auto& kv : d.prefixWords) { w.str(kv.first); w.entries(kv.second); }

    w.u32((uint32_t)d.headFreq.size());
    for (auto& kv : d.headFreq) { w.u32((uint32_t)kv.first); w.i32(kv.second); }
    w.u32((uint32_t)d.tailFreq.size());
    for (auto& kv : d.tailFreq) { w.u32((uint32_t)kv.first); w.i32(kv.second); }

    out.write(w.b.data(), (std::streamsize)w.b.size());
    const bool ok = out.good();
    out.close();
    const std::wstring tmpW = cachePathW + L".tmp";
    if (!ok) { DeleteFileW(tmpW.c_str()); return false; }
    if (!MoveFileExW(tmpW.c_str(), cachePathW.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmpW.c_str());
        return false;
    }
    return true;
}

// 读二进制缓存。校验 (源文件 stamp, 源文件字节数) 与格式版本，任何不一致都返回
// false，由调用方回退到文本解析 —— 缓存永远只是加速，不是唯一来源。
static bool loadDictCache(const std::wstring& cachePathW, uint64_t srcStamp, uint64_t srcBytes,
                          Dictionary::Data& out) {
    std::ifstream in(wideToUtf8(cachePathW), std::ios::binary);
    if (!in.is_open()) return false;
    std::string buf;
    {
        in.seekg(0, std::ios::end);
        std::streamoff sz = in.tellg();
        if (sz <= 32 || sz > (std::streamoff)512 * 1024 * 1024) return false;
        in.seekg(0, std::ios::beg);
        buf.resize((size_t)sz);
        in.read(&buf[0], sz);
        if (in.gcount() != sz) return false;
    }

    CacheReader r;
    r.base = buf.data();
    r.p    = buf.data();
    r.end  = buf.data() + buf.size();

    char magic[4] = {};
    r.raw(magic, 4);
    if (!r.ok || memcmp(magic, kCacheMagic, 4) != 0) return false;
    if (r.u32() != kCacheFmt) return false;
    const uint64_t cStamp = r.u64();
    const uint64_t cBytes = r.u64();
    const uint64_t cTotal = r.u64();
    if (!r.ok) return false;
    if (cStamp != srcStamp || cBytes != srcBytes) return false;   // 词库已被替换
    if (cTotal == 0 || cTotal > 4000000u) return false;

    // 上限是用来挡住损坏/伪造文件的：任何一段数量离谱就整份作废
    auto saneCount = [](uint32_t n, uint32_t cap) { return n <= cap; };

    const uint32_t pbSize = r.u32();
    if (!r.ok || pbSize != (uint32_t)kPrefixSlots) return false;
    out.prefixBits.resize(pbSize);
    r.raw(out.prefixBits.data(), pbSize);

    uint32_t n = r.u32();
    if (!r.ok || !saneCount(n, 100000u)) return false;
    out.longPrefixes.reserve(n);
    for (uint32_t i = 0; i < n && r.ok; ++i) out.longPrefixes.push_back(r.str());

    n = r.u32();
    if (!r.ok || !saneCount(n, 2000000u)) return false;
    out.table.reserve(n);
    out.table.max_load_factor(0.75f);
    for (uint32_t i = 0; i < n && r.ok; ++i) {
        std::string code = r.str();
        const unsigned cnt = r.u16();
        std::vector<Dictionary::Entry> v;
        v.reserve(cnt);
        for (unsigned j = 0; j < cnt && r.ok; ++j) {
            Dictionary::Entry e;
            e.freq = r.i32();
            e.word = r.wstr();
            v.push_back(std::move(e));
        }
        out.table.emplace(std::move(code), std::move(v));
    }

    n = r.u32();
    if (!r.ok || !saneCount(n, 2000000u)) return false;
    out.words.reserve(n);
    for (uint32_t i = 0; i < n && r.ok; ++i) out.words.insert(r.wstr());

    n = r.u32();
    if (!r.ok || !saneCount(n, 200000u)) return false;
    out.singleCodes.reserve(n);
    for (uint32_t i = 0; i < n && r.ok; ++i) {
        wchar_t ch = (wchar_t)r.u32();
        std::string c = r.str();
        out.singleCodes.emplace(ch, std::move(c));
    }

    n = r.u32();
    if (!r.ok || !saneCount(n, 256u)) return false;
    for (uint32_t i = 0; i < n && r.ok; ++i) {
        char k = (char)r.u8();
        const unsigned cnt = r.u16();
        std::vector<Dictionary::Entry> v;
        v.reserve(cnt);
        for (unsigned j = 0; j < cnt && r.ok; ++j) {
            Dictionary::Entry e;
            e.freq = r.i32();
            e.word = r.wstr();
            v.push_back(std::move(e));
        }
        out.firstSingles.emplace(k, std::move(v));
    }

    n = r.u32();
    if (!r.ok || !saneCount(n, 20000u)) return false;
    for (uint32_t i = 0; i < n && r.ok; ++i) {
        std::string k = r.str();
        const unsigned cnt = r.u16();
        std::vector<Dictionary::Entry> v;
        v.reserve(cnt);
        for (unsigned j = 0; j < cnt && r.ok; ++j) {
            Dictionary::Entry e;
            e.freq = r.i32();
            e.word = r.wstr();
            v.push_back(std::move(e));
        }
        out.prefixSingles.emplace(std::move(k), std::move(v));
    }

    n = r.u32();
    if (!r.ok || !saneCount(n, 200000u)) return false;
    for (uint32_t i = 0; i < n && r.ok; ++i) {
        std::string k = r.str();
        const unsigned cnt = r.u16();
        std::vector<Dictionary::Entry> v;
        v.reserve(cnt);
        for (unsigned j = 0; j < cnt && r.ok; ++j) {
            Dictionary::Entry e;
            e.freq = r.i32();
            e.word = r.wstr();
            v.push_back(std::move(e));
        }
        out.prefixWords.emplace(std::move(k), std::move(v));
    }

    n = r.u32();
    if (!r.ok || !saneCount(n, 200000u)) return false;
    out.headFreq.reserve(n);
    for (uint32_t i = 0; i < n && r.ok; ++i) {
        wchar_t ch = (wchar_t)r.u32();
        out.headFreq.emplace(ch, r.i32());
    }

    n = r.u32();
    if (!r.ok || !saneCount(n, 200000u)) return false;
    out.tailFreq.reserve(n);
    for (uint32_t i = 0; i < n && r.ok; ++i) {
        wchar_t ch = (wchar_t)r.u32();
        out.tailFreq.emplace(ch, r.i32());
    }

    // 必须正好读到底：多一个字节就说明文件被截断过或被拼接过，宁可重解析
    if (!r.ok || r.p != r.end) return false;
    if (out.table.empty()) return false;

    out.totalEntries = (size_t)cTotal;
    out.stamp        = cStamp;
    out.bytes        = cBytes;
    return true;
}

bool Dictionary::load(const std::wstring& pathW) {
    // 源文件指纹：既用来校验缓存是否还有效，也留着给热重载判断
    uint64_t srcBytes = 0;
    const uint64_t srcStamp = fileStamp(pathW, &srcBytes);
    if (srcStamp == 0 || srcBytes == 0) return false;

    // 缓存放哪：词库同目录优先（跟着词库走，换词库/卸载时自动作废）；
    // 若装在 Program Files 且以普通用户运行，那里不可写，退回 %APPDATA%\WubiIME。
    std::vector<std::wstring> cachePaths;
    cachePaths.push_back(pathW + L".cache");
    cachePaths.push_back(wubiUserDir() + L"\\dict.cache");

    // 命中缓存就直接返回 —— 这才是把 6 秒变成零点几秒的地方
    for (auto& cp : cachePaths) {
        Data cd;
        if (loadDictCache(cp, srcStamp, srcBytes, cd)) {
            d_ = std::make_shared<const Data>(std::move(cd));
            return true;
        }
    }

    std::string path = wideToUtf8(pathW);
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return false;

    // 一次读入整个文件（3.4MB），后面纯指针切分，不再走流缓冲
    std::string buf;
    {
        in.seekg(0, std::ios::end);
        std::streamoff sz = in.tellg();
        if (sz <= 0) return false;
        in.seekg(0, std::ios::beg);
        buf.resize((size_t)sz);
        in.read(&buf[0], sz);
        if (in.gcount() != sz) buf.resize((size_t)in.gcount());
    }

    // 先加载到临时表，解析成功后再原子替换：热重载遇到写了一半的文件时保留旧词库
    Data nd;
    auto& table       = nd.table;
    auto& words       = nd.words;
    auto& singleCodes = nd.singleCodes;
    // 单字当前最高权重：解析期临时表，不进 Data
    std::unordered_map<wchar_t, int> singleFreq;
    // 单字出现过的「最短编码长度」。五笔的码长本身就编码了使用频率：
    // 1 码=一级简码(最常用25字)，2 码=常用字，3 码次之，4 码最次。
    // 单键候选要靠这个排，不能拿「同码内相对权重」跨码比较——那样 4 码生僻字
    // （如 璻 gnyf 权重 50）会冲到一级简码前面。
    std::unordered_map<wchar_t, int> minLen;
    size_t total = 0;

    table.reserve(200000);
    table.max_load_factor(0.75f);
    words.reserve(200000);
    singleCodes.reserve(12000);
    singleFreq.reserve(12000);
    minLen.reserve(12000);

    std::vector<uint8_t> prefixBits((size_t)kPrefixSlots, 0);
    std::vector<std::string> longPrefixes;

    const char* p   = buf.data();
    const char* end = p + buf.size();
    while (p < end) {
        const char* nl      = (const char*)memchr(p, '\n', (size_t)(end - p));
        const char* lineEnd = nl ? nl : end;
        const char* next    = nl ? nl + 1 : end;

        if (p < lineEnd && *p != '#') {
            const char* t1 = (const char*)memchr(p, '\t', (size_t)(lineEnd - p));
            if (t1) {
                const char* t2 = (const char*)memchr(t1 + 1, '\t', (size_t)(lineEnd - t1 - 1));
                if (t2) {
                    size_t wlen = (size_t)(t1 - p);
                    size_t clen = (size_t)(t2 - t1 - 1);
                    if (wlen && clen) {
                        int freq = 1;
                        {
                            const char* r = t2 + 1;
                            long v = 0;
                            bool any = false;
                            while (r < lineEnd && *r >= '0' && *r <= '9') {
                                v = v * 10 + (*r - '0');
                                ++r;
                                any = true;
                            }
                            if (any) freq = (int)v;
                        }

                        std::wstring word = utf8ToWideFast(p, wlen);
                        if (!word.empty()) {
                            std::string code(t1 + 1, clen);
                            table[code].push_back({ word, freq });

                            // 登记 1..min(clen,4) 全部前缀
                            int v = 0;
                            size_t upto = clen < 4 ? clen : 4;
                            for (size_t i = 0; i < upto; ++i) {
                                unsigned char c = (unsigned char)code[i];
                                int d = (c >= 'a' && c <= 'z') ? (int)(c - 'a') : -1;
                                if (d < 0) { v = -1; break; }
                                v = v * 26 + d;
                                prefixBits[(size_t)(kPrefixOff[i + 1] + v)] = 1;
                            }
                            if (clen > 4) {
                                // 全库只有 1 条这种脏编码（TF卡 ttfhh），按原行为保留前缀判断
                                for (size_t i = 5; i <= clen; ++i)
                                    longPrefixes.push_back(code.substr(0, i));
                            }
                            words.insert(word);

                            // 单字全码：同一字有简码/全码多条时取「最长且与更短码构成前缀链」的编码。
                            // 极点词库混有脏条目（如 品 cccc、众 cccc），必须靠前缀一致性挡掉，
                            // 否则会污染 phraseCode 推导出的词组编码。
                            if (word.size() == 1) {
                                wchar_t ch = word[0];
                                int cl = (int)code.size();
                                auto ml = minLen.find(ch);
                                if (ml == minLen.end() || cl < ml->second) minLen[ch] = cl;
                                auto it = singleCodes.find(ch);
                                if (it == singleCodes.end()) {
                                    singleCodes[ch] = code;
                                    singleFreq[ch] = freq;
                                } else {
                                    const std::string& cur = it->second;
                                    if (code.size() > cur.size() && code.compare(0, cur.size(), cur) == 0) {
                                        singleCodes[ch] = code;   // 合法升级为更长的全码
                                        singleFreq[ch] = freq;
                                    } else if (code.size() == cur.size() && code != cur && freq > singleFreq[ch]) {
                                        // 同长且互不前缀：保留高权重者（脏数据里这种极少）
                                        singleCodes[ch] = code;
                                        singleFreq[ch] = freq;
                                    }
                                    // 其余（互不为前缀的脏编码、更短码）一律忽略
                                }
                            }
                            ++total;
                        }
                    }
                }
            }
        }
        p = next;
    }

    if (total == 0) return false;

    for (auto& kv : table) {
        auto& v = kv.second;
        std::sort(v.begin(), v.end(), [](const Entry& a, const Entry& b) {
            if (a.freq != b.freq) return a.freq > b.freq;
            return a.word < b.word;
        });
    }

    // ---- 一级简码：单字母的第一候选必须是它 ----
    // 词库里单字母编码下往往只有字根字（q=金、e=月、i=水…），一级简码字
    // （q=我、e=有、i=不…）根本没收录，于是按一个 q 只弹一个「金」。
    // 微软五笔/搜狗都保证"一级简码字排第一"，这里统一补上，权重压过字根字。
    static const struct { char code; wchar_t ch; } kLevel1[] = {
        {'a', L'工'}, {'b', L'了'}, {'c', L'以'}, {'d', L'在'}, {'e', L'有'},
        {'f', L'地'}, {'g', L'一'}, {'h', L'上'}, {'i', L'不'}, {'j', L'是'},
        {'k', L'中'}, {'l', L'国'}, {'m', L'同'}, {'n', L'民'}, {'o', L'为'},
        {'p', L'这'}, {'q', L'我'}, {'r', L'的'}, {'s', L'要'}, {'t', L'和'},
        {'u', L'产'}, {'v', L'发'}, {'w', L'人'}, {'x', L'经'}, {'y', L'主'},
    };
    // 分数分层（远大于词库原始权重 10~50，避免被生僻字压过）：
    //   一级简码 1,000,000  >  字根字 500,000+  >  2 码字 8,000+  >  3 码字 7,000+
    constexpr int kLevel1Score = 1000000;
    constexpr int kRootScore   = 500000;
    for (auto& s : kLevel1) {
        std::string key(1, s.code);
        auto& v = table[key];
        bool dup = false;
        for (auto& e : v) {
            if (e.word.size() == 1 && e.word[0] == s.ch) {
                e.freq = kLevel1Score;
                dup = true;
                break;
            }
        }
        if (!dup) v.push_back({ std::wstring(1, s.ch), kLevel1Score });
        prefixBits[(size_t)(kPrefixOff[1] + (s.code - 'a'))] = 1;
    }
    // 单键下其余条目是字根字（q=金、g=王、e=月…），紧随一级简码之后
    for (char c = 'a'; c <= 'z'; ++c) {
        auto it = table.find(std::string(1, c));
        if (it == table.end()) continue;
        for (auto& e : it->second) {
            if (e.freq < kLevel1Score) e.freq = kRootScore + (e.freq % 1000);
        }
        std::sort(it->second.begin(), it->second.end(),
                  [](const Entry& a, const Entry& b) {
                      if (a.freq != b.freq) return a.freq > b.freq;
                      return a.word < b.word;
                  });
    }

    // ---- 首字母 -> 高频单字（供"只按了一个字母"时列全用）----
    // 只收编码长度 <=3 的字：4 码字是生僻字，不该出现在单键候选里
    // （否则 璻 gnyf 权重 50 会顶掉一级简码）。
    // 分数按最短码长分层：2 码 8000+、3 码 7000+，越短越常用。
    std::unordered_map<char, std::vector<Entry>> firstSingles;
    for (auto& kv : table) {
        if (kv.first.empty()) continue;
        char lead = kv.first[0];
        if (lead < 'a' || lead > 'z') continue;
        auto& bucket = firstSingles[lead];
        for (auto& e : kv.second) {
            if (e.word.size() != 1) continue;
            auto ml = minLen.find(e.word[0]);
            if (ml == minLen.end()) continue;
            int L = ml->second;
            if (L > 3) continue;
            int f;
            if (e.freq >= kRootScore) {
                f = e.freq;                        // 一级简码 / 字根字，保持最高层
            } else {
                f = ((L <= 2) ? 8000 : 7000) + (e.freq % 1000);
            }
            bucket.push_back({ e.word, f });
        }
    }
    for (auto& kv : firstSingles) dedupAndCap(kv.second, 150);   // 同一字取最高分
    nd.firstSingles.swap(firstSingles);

    // ---- 1~2 码前缀 -> 该前缀下的常用单字（两字词自动组词用）----
    // 例：前缀 "lk" 下要有「回(lkd)」「加(lkg)」，avlk 才能拼出「切回」。
    // 只收最短码长 <=3 的字：4 码生僻字进组词池会拼出满屏垃圾词。
    std::unordered_map<std::string, std::vector<Entry>> prefixSingles;
    for (auto& kv : table) {
        const std::string& code = kv.first;
        if (code.empty() || code.size() > 4) continue;
        for (auto& e : kv.second) {
            if (e.word.size() != 1) continue;
            auto ml = minLen.find(e.word[0]);
            if (ml == minLen.end() || ml->second > 3) continue;
            int f = (e.freq >= kRootScore)
                        ? e.freq
                        : (((ml->second <= 2) ? 8000 : 7000) + (e.freq % 1000));
            for (size_t i = 1; i <= code.size() && i <= 2; ++i) {
                prefixSingles[code.substr(0, i)].push_back({ e.word, f });
            }
        }
    }
    for (auto& kv : prefixSingles) dedupAndCap(kv.second, 150);
    nd.prefixSingles.swap(prefixSingles);

    // ---- 2~3 码前缀 -> 该前缀开头的真实词条 ----
    // 打 avl 时列出 切边/切回… 等所有 avl? 的词，这是微软五笔的行为。
    // 只索引长度 >=3 的编码（2 码词精确查即可），每条词登记它的 2 码、3 码前缀。
    std::unordered_map<std::string, std::vector<Entry>> prefixWords;
    for (auto& kv : table) {
        const std::string& code = kv.first;
        if (code.size() < 3) continue;
        for (auto& e : kv.second) {
            if (e.word.size() < 2) continue;   // 只要词，不要单字
            for (size_t i = 2; i < code.size(); ++i) {
                prefixWords[code.substr(0, i)].push_back(e);
            }
        }
    }
    // 以前每个前缀桶都要建一个 unordered_set<wstring> 去重（1.8 万次），
    // 改成排序去重后一次性截断，结果等价但快得多。
    for (auto& kv : prefixWords) dedupAndCap(kv.second, 150);
    nd.prefixWords.swap(prefixWords);

    // ---- 组词倾向：每个字作词首 / 词尾的累计权重 ----
    // 词库权重只是"同码内相对权重"，没有全局字频，导致大量字同分并列。
    // 组两字词时用「首字组词倾向 × 尾字组词倾向」排序，才能让真实的搭配
    // （切|回、返|回）浮到前面，而不是把「切加」这种随机组合排第一。
    std::unordered_map<wchar_t, int> headFreq, tailFreq;
    for (auto& kv : table) {
        for (auto& e : kv.second) {
            if (e.word.size() >= 2) {
                headFreq[e.word.front()] += e.freq;
                tailFreq[e.word.back()]  += e.freq;
            }
        }
    }
    nd.headFreq.swap(headFreq);
    nd.tailFreq.swap(tailFreq);

    nd.prefixBits.swap(prefixBits);
    nd.longPrefixes.swap(longPrefixes);
    nd.totalEntries = total;
    nd.stamp = srcStamp;
    nd.bytes = srcBytes;

    // 解析成功立刻落一份二进制缓存：这一次仍要等满解析时间（只在装机/换词库时
    // 发生一次），之后每次启动都直接读缓存。写不进去也无所谓，下次再解析一遍。
    for (auto& cp : cachePaths) {
        if (saveDictCache(cp, nd)) break;
    }

    // 原子替换：这份 Data 一旦交给 d_ 就只读共享，别的线程永远看不到半成品
    d_ = std::make_shared<const Data>(std::move(nd));
    return true;
}

const std::vector<Dictionary::Entry>* Dictionary::lookup(const std::string& code) const {
    auto it = d_->table.find(code);
    return it == d_->table.end() ? nullptr : &it->second;
}

bool Dictionary::hasPrefix(const std::string& code) const {
    if (code.empty()) return true;
    if (code.size() <= 4) {
        int idx = codeIndex(code.data(), code.size());
        if (idx < 0) return false;
        return d_->prefixBits[(size_t)idx] != 0;
    }
    // >4 码的脏编码：全库只有一两条，线性查足够
    for (auto& s : d_->longPrefixes)
        if (s == code) return true;
    return false;
}

bool Dictionary::hasWord(const std::wstring& word) const {
    return d_->words.find(word) != d_->words.end();
}

std::string Dictionary::singleCode(wchar_t ch) const {
    auto it = d_->singleCodes.find(ch);
    return it == d_->singleCodes.end() ? std::string() : it->second;
}

std::vector<Dictionary::Entry> Dictionary::firstCharSingles(char c) const {
    auto it = d_->firstSingles.find(c);
    if (it == d_->firstSingles.end()) return {};
    return it->second;
}

std::vector<Dictionary::Entry> Dictionary::prefixPreview(const std::string& code, size_t maxCount) const {
    auto it = d_->prefixWords.find(code);
    if (it == d_->prefixWords.end()) return {};
    std::vector<Entry> out(it->second.begin(), it->second.end());
    if (out.size() > maxCount) out.resize(maxCount);
    return out;
}

// 两字词自动组词：3 码 / 4 码都能拼。
//   4 码 avlk：前 2 码 av 的字 × 后 2 码 lk 的字 → 切回
//   3 码 avl ：前 2 码 av 的字 × 第 3 码 l 的字 → 切回/切边/切加…（提前预览四码词）
// 「切回」这种词任何词表都不收，只能靠这条兜底。
std::vector<Dictionary::Entry> Dictionary::combineTwoChar(const std::string& code, int perSide) const {
    std::vector<Entry> out;
    if (code.size() != 3 && code.size() != 4) return out;
    std::string ka = code.substr(0, 2);
    std::string kb = (code.size() == 4) ? code.substr(2, 2) : code.substr(2, 1);
    auto a = d_->prefixSingles.find(ka);
    auto b = d_->prefixSingles.find(kb);
    if (a == d_->prefixSingles.end() || b == d_->prefixSingles.end()) return out;

    auto rankOf = [](const std::unordered_map<wchar_t, int>& m, wchar_t ch) {
        auto it = m.find(ch);
        return it == m.end() ? 0 : it->second;
    };
    // 两侧各取候选字：首字按"作词首倾向"、尾字按"作词尾倾向"重排。
    // 必须重排，否则同分字按 unordered_map 遍历顺序随机截断（「回」就被挤出过 lk 桶）。
    std::vector<Entry> left = a->second, right = b->second;
    std::stable_sort(left.begin(), left.end(), [&](const Entry& x, const Entry& y) {
        return rankOf(d_->headFreq, x.word[0]) > rankOf(d_->headFreq, y.word[0]);
    });
    std::stable_sort(right.begin(), right.end(), [&](const Entry& x, const Entry& y) {
        return rankOf(d_->tailFreq, x.word[0]) > rankOf(d_->tailFreq, y.word[0]);
    });

    int na = std::min((int)left.size(), perSide);
    int nb = std::min((int)right.size(), perSide);
    for (int i = 0; i < na; ++i) {
        int hf = rankOf(d_->headFreq, left[i].word[0]);
        if (hf <= 0) continue;   // 该字在词库中从不作词首，拼出来必然是臆造词（荨回/艽回）
        for (int j = 0; j < nb; ++j) {
            int tf = rankOf(d_->tailFreq, right[j].word[0]);
            if (tf <= 0) continue;  // 同理：从不作词尾
            // 两边都要有足够的真实搭配佐证才算词（「荨|回」只有「荨麻疹」一个来源，
            // 低于阈值直接丢掉；「切|回」两边都有几十个词支撑，稳留在前）。
            if (std::min(hf, tf) < 20) continue;
            std::wstring w = left[i].word + right[j].word;
            if (d_->words.count(w)) continue;  // 词库任意编码里已有该词，不重复造
            // 组合分 = 首字作词首倾向 + 尾字作词尾倾向（加法保留两者差异，
            // 用 min 会让 headFreq[切] 这类相同前缀的组合同分并列，排序被打乱）
            out.push_back({ w, hf + tf });
        }
    }
    std::sort(out.begin(), out.end(), [](const Entry& x, const Entry& y) {
        if (x.freq != y.freq) return x.freq > y.freq;
        return x.word < y.word;
    });
    return out;
}

std::string Dictionary::phraseCode(const std::wstring& text) const {
    size_t n = text.size();
    if (n < 2 || n > 4) return "";
    std::string c[4];
    for (size_t i = 0; i < n; ++i) {
        c[i] = singleCode(text[i]);
        if (c[i].empty()) return "";
    }
    std::string out;
    if (n == 2) {
        // 二字词：每字前 2 码（中 khk + 国 lgyi -> khlg）
        if (c[0].size() < 2 || c[1].size() < 2) return "";
        out = c[0].substr(0, 2) + c[1].substr(0, 2);
    } else if (n == 3) {
        // 三字词：前两字各第 1 码 + 末字前 2 码（中 k + 国 l + 人 ww -> klww）
        if (c[1].size() < 1 || c[2].size() < 2) return "";
        out.push_back(c[0][0]);
        out.push_back(c[1][0]);
        out += c[2].substr(0, 2);
    } else {
        // 四字词：每字第 1 码（中 k 国 l 人 w 民 n -> klwn）
        for (int i = 0; i < 4; ++i) out.push_back(c[i][0]);
    }
    return out;
}
