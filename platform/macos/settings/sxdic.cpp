#include "sxdic.h"
#include "settings.h"

#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <cstdlib>
#include <unordered_map>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>

namespace {

std::wstring trimW(const std::wstring& s) {
    size_t a = 0, b = s.size();
    auto sp = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n'; };
    while (a < b && sp(s[a])) ++a;
    while (b > a && sp(s[b - 1])) --b;
    return s.substr(a, b - a);
}

bool readAll(const std::string& path, std::string& out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n < 0) { std::fclose(f); return false; }
    out.resize((size_t)n);
    const size_t got = n > 0 ? std::fread(&out[0], 1, (size_t)n, f) : 0;
    std::fclose(f);
    out.resize(got);
    return true;
}

bool ensureDir(const std::string& dir) {
    struct stat st;
    if (::stat(dir.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) return true;
    const size_t p = dir.find_last_of('/');
    if (p != std::string::npos && p > 0) ensureDir(dir.substr(0, p));
    return ::mkdir(dir.c_str(), 0755) == 0;
}

bool writeAtomic(const std::wstring& path, const std::string& data) {
    const std::string p = wideToUtf8(path);
    const size_t slash = p.find_last_of('/');
    if (slash != std::string::npos) ensureDir(p.substr(0, slash));
    const std::string tmp = p + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    const size_t n = data.empty() ? 0 : std::fwrite(data.data(), 1, data.size(), f);
    std::fflush(f);
    std::fclose(f);
    if (n != data.size()) { std::remove(tmp.c_str()); return false; }
    // 备份旧文件，出问题能回退
    struct stat st;
    if (::stat(p.c_str(), &st) == 0) {
        const std::string bak = p + ".bak";
        std::remove(bak.c_str());
        std::rename(p.c_str(), bak.c_str());
    }
    if (std::rename(tmp.c_str(), p.c_str()) != 0) { std::remove(tmp.c_str()); return false; }
    return true;
}

struct Entry {
    std::wstring word, code;
    int weight = 10;
};

bool parsePayload(const std::string& raw, std::vector<Entry>& out, std::wstring& err) {
    out.clear();
    std::vector<std::wstring> lines;
    size_t i = 0;
    const size_t n = raw.size();
    if (n >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB &&
        (unsigned char)raw[2] == 0xBF) i = 3;
    while (i <= n) {
        size_t j = raw.find('\n', i);
        if (j == std::string::npos) j = n;
        std::string ln = raw.substr(i, j - i);
        if (!ln.empty() && ln.back() == '\r') ln.pop_back();
        lines.push_back(utf8ToWide(ln));
        if (j == n) break;
        i = j + 1;
    }

    size_t start = 0;
    for (size_t k = 0; k < lines.size() && k < 160; ++k) {
        if (trimW(lines[k]) == L"...") { start = k + 1; break; }
    }

    std::unordered_map<std::wstring, size_t> idx;
    size_t bad = 0;
    for (size_t k = start; k < lines.size(); ++k) {
        const std::wstring& line = lines[k];
        const std::wstring t = trimW(line);
        if (t.empty() || t[0] == L'#') continue;
        std::vector<std::wstring> parts;
        size_t p = 0;
        while (true) {
            const size_t q = line.find(L'\t', p);
            if (q == std::wstring::npos) { parts.push_back(trimW(line.substr(p))); break; }
            parts.push_back(trimW(line.substr(p, q - p)));
            p = q + 1;
            if (parts.size() >= 4) break;
        }
        bool ok = parts.size() >= 2 && !parts[0].empty() && !parts[1].empty() &&
                  parts[1].size() <= 8;
        if (ok) {
            for (wchar_t ch : parts[1]) if (ch < L'a' || ch > L'z') { ok = false; break; }
        }
        if (!ok) { ++bad; continue; }
        double wd = 10.0;
        if (parts.size() >= 3 && !parts[2].empty()) {
            wchar_t* endp = nullptr;
            wd = wcstod(parts[2].c_str(), &endp);
            if (!endp || endp == parts[2].c_str()) wd = 10.0;
        }
        int w = (int)std::lround(wd);
        if (w < 1) w = 10;
        if (w > 100000) w = 100000;
        Entry e;
        e.word = parts[0];
        e.code = parts[1];
        e.weight = w;
        const std::wstring key = e.word + L"\t" + e.code;
        auto it = idx.find(key);
        if (it == idx.end()) { idx[key] = out.size(); out.push_back(e); }
        else if (w > out[it->second].weight) out[it->second].weight = w;
    }

    if (out.size() < 1000) {
        err = L"有效词条不足 1000 条（当前 " + std::to_wstring(out.size()) + L" 条）";
        return false;
    }
    if (bad * 5 > out.size()) { err = L"存在过多无法识别的行"; return false; }
    return true;
}

std::string fnv1a64Hex(const std::string& data) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : data) {
        if (c == '\r') continue;   // CRLF / LF 归一化后再比对
        h ^= c; h *= 1099511628211ULL;
    }
    char buf[24] = {};
    std::snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)h);
    return std::string(buf);
}

bool pinyinHeaderMatches(const std::string& py, const std::string& wubiPayload,
                         size_t remoteEntries, std::wstring& why) {
    const size_t lineEnd = py.find('\n');
    const std::string head = py.substr(0, lineEnd == std::string::npos ? py.size() : lineEnd);
    const size_t hp = head.find("source_fnv1a64=");
    if (hp == std::string::npos || hp + 15 + 16 > head.size()) {
        why = L"拼音词库头缺少 source_fnv1a64";
        return false;
    }
    const std::string expect = head.substr(hp + 15, 16);
    if (expect != fnv1a64Hex(wubiPayload)) {
        why = L"五笔词库与拼音词库不同源（hash 不一致）";
        return false;
    }
    const size_t ep = head.find("entries=");
    if (ep != std::string::npos) {
        const size_t n = strtoull(head.c_str() + ep + 8, nullptr, 10);
        if (n != 0 && n != remoteEntries) {
            why = L"词条数与拼音词库头不一致";
            return false;
        }
    }
    return true;
}

std::string serialize(const std::vector<Entry>& v) {
    std::string s = "# wubi86 IME dict | text\tcode\tweight\n";
    s.reserve(s.size() + v.size() * 28);
    for (const auto& e : v) {
        s += wideToUtf8(e.word);
        s.push_back('\t');
        s += wideToUtf8(e.code);
        s.push_back('\t');
        s += std::to_string(e.weight);
        s.push_back('\n');
    }
    return s;
}

} // namespace

std::wstring sxDictWritablePath() {
    return wubiUserDir() + L"/data/wubi86.txt";
}
std::wstring sxPinyinWritablePath() {
    return wubiUserDir() + L"/data/pinyin86.txt";
}

bool sxDictParse(const std::string& raw, std::vector<std::wstring>& outWords,
                 std::vector<std::wstring>& outCodes, std::vector<int>& outWeights,
                 std::wstring& err) {
    std::vector<Entry> e;
    if (!parsePayload(raw, e, err)) return false;
    outWords.clear(); outCodes.clear(); outWeights.clear();
    for (const auto& x : e) { outWords.push_back(x.word); outCodes.push_back(x.code); outWeights.push_back(x.weight); }
    return true;
}

bool sxDictMergeAndSave(const std::string& payload, const std::string& pinyinPayload,
                        SXDictStats& stats, bool& changed, std::wstring& err) {
    changed = false;
    std::vector<Entry> remote;
    if (!parsePayload(payload, remote, err)) return false;
    if (pinyinPayload.size() < 1000 * 1024) { err = L"拼音词库内容过小或为空"; return false; }
    if (!pinyinHeaderMatches(pinyinPayload, payload, remote.size(), err)) return false;

    const std::wstring dst = sxDictWritablePath();
    const std::wstring pyDst = sxPinyinWritablePath();
    std::string oldW, oldP;
    const bool sameW = readAll(wideToUtf8(dst), oldW) && oldW == payload;
    const bool sameP = readAll(wideToUtf8(pyDst), oldP) && oldP == pinyinPayload;
    stats.total = (int)remote.size();
    stats.added = 0;
    stats.upgraded = 0;
    if (sameW && sameP) return true;

    std::vector<Entry> local;
    if (readAll(wideToUtf8(dst), oldW) && !oldW.empty()) {
        std::wstring ignore;
        parsePayload(oldW, local, ignore);
    }
    stats.added = std::max(0, (int)remote.size() - (int)local.size());

    if (!writeAtomic(dst, payload)) { err = L"写入五笔词库失败（检查用户目录权限）"; return false; }
    if (!writeAtomic(pyDst, pinyinPayload)) {
        // 拼音写失败就恢复五笔备份，避免留下不同源的一份
        const std::string bak = wideToUtf8(dst) + ".bak";
        if (::access(bak.c_str(), F_OK) == 0) ::rename(bak.c_str(), wideToUtf8(dst).c_str());
        err = L"写入拼音词库失败，已回滚五笔词库";
        return false;
    }
    changed = true;
    return true;
}

bool sxDictReplaceFromFile(const std::wstring& srcFile, SXDictStats& stats, std::wstring& err) {
    std::string raw;
    if (!readAll(wideToUtf8(srcFile), raw)) { err = L"无法读取所选文件（过大或不是文本）"; return false; }
    std::vector<Entry> e;
    if (!parsePayload(raw, e, err)) return false;
    const std::wstring dst = sxDictWritablePath();
    if (!writeAtomic(dst, serialize(e))) { err = L"写入词库失败（检查用户目录权限）"; return false; }
    // 本地导入没有对应拼音编码：移除用户目录的旧拼音词库，让混合/纯拼音自动回退纯五笔。
    const std::wstring pyDst = sxPinyinWritablePath();
    const std::string pyp = wideToUtf8(pyDst);
    struct stat pst;
    if (::stat(pyp.c_str(), &pst) == 0) {
        const std::string pybak = pyp + ".bak";
        std::remove(pybak.c_str());
        std::rename(pyp.c_str(), pybak.c_str());
    }
    stats.added = 0;
    stats.upgraded = 0;
    stats.total = (int)e.size();
    return true;
}

std::vector<std::wstring> sxDictMirrors() {
    return {
        L"https://raw.githubusercontent.com/whatisnull/wubi-ime/main/data/wubi86.txt",
        L"https://cdn.jsdelivr.net/gh/whatisnull/wubi-ime@main/data/wubi86.txt",
        L"https://fastly.jsdelivr.net/gh/whatisnull/wubi-ime@main/data/wubi86.txt",
    };
}

std::vector<std::wstring> sxPinyinMirrors() {
    return {
        L"https://raw.githubusercontent.com/whatisnull/wubi-ime/main/data/pinyin86.txt",
        L"https://cdn.jsdelivr.net/gh/whatisnull/wubi-ime@main/data/pinyin86.txt",
        L"https://fastly.jsdelivr.net/gh/whatisnull/wubi-ime@main/data/pinyin86.txt",
    };
}

std::wstring sxDictSourceName() {
    return L"本仓库 wubi86.txt + pinyin86.txt（同源 20.7 万条，成对校验更新）";
}
