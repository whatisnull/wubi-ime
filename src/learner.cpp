#include "learner.h"
#include <algorithm>
#include <fstream>
#include <cmath>
#include <iomanip>

static void ensureDirTree(const std::wstring& dir) {
    if (dir.empty()) return;
    DWORD attr = GetFileAttributesW(dir.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) return;
    size_t pos = dir.find_last_of(L"\\/");
    if (pos != std::wstring::npos && pos > 0) ensureDirTree(dir.substr(0, pos));
    CreateDirectoryW(dir.c_str(), nullptr);
}

std::string Learner::makeKey(const std::string& code, const std::wstring& word) {
    return code + '\x1f' + wideToUtf8(word);
}

void Learner::splitKey(const std::string& key, std::string& code, std::string& wordUtf8) {
    size_t p = key.find('\x1f');
    if (p == std::string::npos) { code = key; wordUtf8.clear(); return; }
    code = key.substr(0, p);
    wordUtf8 = key.substr(p + 1);
}

double Learner::currentDee(const Rec& r) const {
    if (tick_ <= r.tick) return 1.0 + r.dee;
    double dt = static_cast<double>(r.tick) - static_cast<double>(tick_);
    return 1.0 + r.dee * std::exp(dt / 300.0);
}

bool Learner::load(const std::wstring& pathW) {
    std::ifstream in(wideToUtf8(pathW));
    if (!in.is_open()) return false;

    recs_.clear();
    customByCode_.clear();
    tick_ = 0;

    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;

        std::string code, wordUtf8;
        Rec r;
        bool parsed = false;

        if (line.find('\t') != std::string::npos) {
            // v2 TSV: code \t word \t commits \t dee \t tick \t custom
            std::vector<std::string> f;
            size_t pos = 0;
            while (pos <= line.size()) {
                size_t t = line.find('\t', pos);
                if (t == std::string::npos) t = line.size();
                f.push_back(line.substr(pos, t - pos));
                if (t == line.size()) break;
                pos = t + 1;
            }
            if (f.size() >= 5 && !f[0].empty() && !f[1].empty()) {
                try {
                    code = f[0];
                    wordUtf8 = f[1];
                    r.commits = std::stoi(f[2]);
                    r.dee = std::stod(f[3]);
                    r.tick = std::stoull(f[4]);
                    r.custom = f.size() >= 6 && std::stoi(f[5]) != 0;
                    parsed = true;
                } catch (...) { parsed = false; }
            }
        } else if (line.find('\x1e') != std::string::npos) {
            // 旧版格式: key \x1e commits \x1e dee \x1e tick
            size_t p1 = line.find('\x1e');
            size_t p2 = line.find('\x1e', p1 + 1);
            size_t p3 = p2 == std::string::npos ? std::string::npos : line.find('\x1e', p2 + 1);
            if (p3 != std::string::npos) {
                try {
                    splitKey(line.substr(0, p1), code, wordUtf8);
                    r.commits = std::stoi(line.substr(p1 + 1, p2 - p1 - 1));
                    r.dee = std::stod(line.substr(p2 + 1, p3 - p2 - 1));
                    r.tick = std::stoull(line.substr(p3 + 1));
                    r.custom = false;
                    parsed = !code.empty() && !wordUtf8.empty();
                } catch (...) { parsed = false; }
            }
        }

        if (!parsed) continue;
        std::wstring word = utf8ToWide(wordUtf8);
        recs_[makeKey(code, word)] = r;
        if (r.custom) customByCode_[code].push_back(word);
        if (r.tick > tick_) tick_ = r.tick;
    }
    return true;
}

bool Learner::save(const std::wstring& pathW) const {
    // 确保 %APPDATA%\WubiIME 目录存在
    size_t slash = pathW.find_last_of(L"\\/");
    if (slash != std::wstring::npos) ensureDirTree(pathW.substr(0, slash));

    // 原子写：先完整写入 .tmp，再替换正式文件，避免崩溃/断电写坏用户词典
    std::wstring tmpW = pathW + L".tmp";
    std::ofstream out(wideToUtf8(tmpW), std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    out << "# wubi user dict v2 | code<TAB>word<TAB>commits<TAB>dee<TAB>tick<TAB>custom(1=new word)\n";
    out << std::setprecision(10);
    for (auto const& kv : recs_) {
        std::string code, wordUtf8;
        splitKey(kv.first, code, wordUtf8);
        auto const& r = kv.second;
        out << code << '\t' << wordUtf8 << '\t' << r.commits << '\t'
            << r.dee << '\t' << r.tick << '\t' << (r.custom ? 1 : 0) << '\n';
    }
    out.flush();
    bool good = out.good();
    out.close();
    if (!good) {
        DeleteFileW(tmpW.c_str());
        return false;
    }
    if (!MoveFileExW(tmpW.c_str(), pathW.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        // 极少数环境（杀毒/占用）替换失败：退回直接写正式文件
        DeleteFileW(tmpW.c_str());
        std::ofstream direct(wideToUtf8(pathW), std::ios::binary | std::ios::trunc);
        if (!direct.is_open()) return false;
        direct << "# wubi user dict v2 | code<TAB>word<TAB>commits<TAB>dee<TAB>tick<TAB>custom(1=new word)\n";
        direct << std::setprecision(10);
        for (auto const& kv : recs_) {
            std::string code, wordUtf8;
            splitKey(kv.first, code, wordUtf8);
            auto const& r = kv.second;
            direct << code << '\t' << wordUtf8 << '\t' << r.commits << '\t'
                   << r.dee << '\t' << r.tick << '\t' << (r.custom ? 1 : 0) << '\n';
        }
        return direct.good();
    }
    return true;
}

void Learner::observe(const std::string& code, const std::wstring& word) {
    ++tick_;
    std::string key = makeKey(code, word);
    auto it = recs_.find(key);
    if (it == recs_.end()) {
        Rec r;
        r.commits = 1;
        r.dee = 1.0;
        r.tick = tick_;
        recs_[key] = r;
    } else {
        Rec& r = it->second;
        double d = currentDee(r);
        ++r.commits;
        r.dee = d;
        r.tick = tick_;
    }
}

double Learner::bonus(const std::string& code, const std::wstring& word) const {
    auto it = recs_.find(makeKey(code, word));
    if (it == recs_.end()) return 0.0;
    auto const& r = it->second;
    double fresh = currentDee(r);
    return 9.0 * std::log(1.0 + r.commits) + 2.0 * fresh;
}

void Learner::forget(const std::string& code, const std::wstring& word) {
    std::string key = makeKey(code, word);
    auto it = recs_.find(key);
    if (it == recs_.end()) return;
    bool wasCustom = it->second.custom;
    recs_.erase(it);
    if (wasCustom) {
        auto cit = customByCode_.find(code);
        if (cit != customByCode_.end()) {
            auto& v = cit->second;
            v.erase(std::remove(v.begin(), v.end(), word), v.end());
            if (v.empty()) customByCode_.erase(cit);
        }
    }
}

bool Learner::addCustomWord(const std::string& code, const std::wstring& word) {
    if (code.empty() || word.empty()) return false;
    std::string key = makeKey(code, word);
    if (recs_.find(key) != recs_.end()) return false;
    Rec r;
    r.commits = 0;      // 初始不加次数，只靠基础分排在候选后部
    r.dee = 0.0;
    r.tick = tick_;
    r.custom = true;
    recs_[key] = r;
    customByCode_[code].push_back(word);
    return true;
}

bool Learner::isCustomWord(const std::string& code, const std::wstring& word) const {
    auto it = recs_.find(makeKey(code, word));
    return it != recs_.end() && it->second.custom;
}

const std::vector<std::wstring>& Learner::customWords(const std::string& code) const {
    static const std::vector<std::wstring> kEmpty;
    auto it = customByCode_.find(code);
    return it == customByCode_.end() ? kEmpty : it->second;
}

size_t Learner::customCount() const {
    size_t n = 0;
    for (auto const& kv : recs_) if (kv.second.custom) ++n;
    return n;
}
