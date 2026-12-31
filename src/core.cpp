#include "core.h"
#include "settings.h"
#include <algorithm>
#include <cstdio>
#include <unordered_set>

using namespace wubi_ipc;

static std::wstring widenAsciiStr(const std::string& s) {
    return std::wstring(s.begin(), s.end());
}

std::wstring InputCore::pinyinUserDictPath() const {
    return wubiUserDir() + L"/pinyin_user.dict";
}

bool InputCore::isModifier(uint32_t vk) {
    switch (vk) {
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_MENU: case VK_LMENU: case VK_RMENU:
    case VK_CAPITAL: case VK_LWIN: case VK_RWIN:
    case VK_APPS: case VK_NUMLOCK: case VK_SCROLL:
        return true;
    default:
        return false;
    }
}

std::string InputCore::vkToCode(uint32_t vk) {
    char c = (char)(vk & 0xff);
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return std::string(1, c);
}

const wchar_t* InputCore::punctFor(uint32_t vk, bool shift) {
    // 中文标点：除常见 OEM 标点键外，补齐 Shift+数字等全角符号。
    // 注：@ # % & * 等保持半角（邮箱、话题、公式等场景更常用半角），
    // 只转换中文排版里默认应为全角的 ! $ ^ ( ) - 和反引号。
    if (shift) {
        switch (vk) {
        case '1': return L"！";
        case '4': return L"￥";
        case '6': return L"……";
        case '9': return L"（";
        case '0': return L"）";
        case VK_OEM_MINUS: return L"——";
        case VK_OEM_3: return L"～";
        default: break;
        }
    } else if (vk == VK_OEM_3) {
        return L"·";
    }
    switch (vk) {
    case VK_OEM_COMMA:  return shift ? L"《" : L"，";
    case VK_OEM_PERIOD: return shift ? L"》" : L"。";
    case VK_OEM_1:      return shift ? L"：" : L"；";
    // 顿号兼容键位：反斜杠 \、斜杠 /（搜狗等中文 IME 常用）、以及 ISO 键盘的 OEM_102
    case VK_OEM_2:      return shift ? L"？" : L"、";
    case VK_OEM_4:      return shift ? L"『" : L"【";
    case VK_OEM_5:      return shift ? L"｜" : L"、";
    case VK_OEM_6:      return shift ? L"』" : L"】";
    case VK_OEM_7:      return shift ? L"“" : L"‘";
    case 0xE2:          return shift ? L"｜" : L"、";   // VK_OEM_102（ISO 反斜杠键）
    default:            return nullptr;
    }
}

bool InputCore::init(const std::wstring& dataDir, DictionaryHolder* warm) {
    dataDir_      = dataDir;
    dictPath_     = dataDir + L"/data/wubi86.txt";
    pyPath_       = dataDir + L"/data/pinyin86.txt";
    userDictPath_ = ::userDictPath();
    settingsPath_ = ::userSettingsPath();
    warm_         = warm;

    learner_.load(userDictPath_);
    pyLearnerLoaded_ = false;
    pyAvailable_     = false;
    pyLex_.reset();
    pyStamp_ = pyBytes_ = pyDictStamp_ = pyDictSize_ = 0;
    settings_ = loadUiSettings(settingsPath_);
    resetDiscovery(discovery_);
    zhMode_    = true;
    shiftDown_ = shiftUsed_ = false;
    inited_    = true;

    // 引擎已经预热好的那份词库直接用（同一进程里所有宿主连接共用一份索引，
    // 20 万行只解析一次）。只有词库文件在预热之后被改过（stamp/size 对不上）
    // 才退回自己加载，避免拿一份过期索引去裁决按键。
    if (warm_) {
        uint64_t size = 0;
        uint64_t st = fileStamp(dictPath_, &size);
        auto d = warm_->get();
        if (d && st != 0 && st == d->stamp && size == d->bytes) {
            dict_.bind(d);
            dictLoaded_ = true;
            dictStamp_  = st;
            dictSize_   = size;
        }
    }

    ensureFresh();
    return dict_.size() > 0;
}

void InputCore::ensureFresh() {
    if (!dictPath_.empty()) {
        uint64_t size = 0;
        uint64_t stamp = fileStamp(dictPath_, &size);
        if (warm_) {
            // 词库由引擎统一加载/热重载：这里只换指针，不重读文件。
            // 每个宿主连接各读一遍 20 万行正是"首次打字卡几秒"的来源。
            if (stamp != 0 && (stamp != dictStamp_ || size != dictSize_)) {
                auto d = warm_->get();
                if (d && d->stamp == stamp && d->bytes == size) {
                    dict_.bind(d);
                    dictLoaded_ = true;
                    dictStamp_  = stamp;
                    dictSize_   = size;
                    resetDiscovery(discovery_);
                } else if (!dictLoaded_ && size >= 64 * 1024) {
                    // 引擎那份还没就绪/预热失败（词库缺失或损坏）：自兜底加载一次，
                    // 至少让输入法能用，不至于打完字什么都没有。
                    if (dict_.load(dictPath_)) {
                        dictLoaded_ = true;
                        resetDiscovery(discovery_);
                        dictStamp_ = stamp;
                        dictSize_  = size;
                    }
                }
            }
        } else if (stamp != 0 && (!dictLoaded_ || stamp != dictStamp_ || size != dictSize_)) {
            if (size >= 64 * 1024 && dict_.load(dictPath_)) {
                dictLoaded_ = true;
                resetDiscovery(discovery_);
            }
            dictStamp_ = stamp;
            dictSize_ = size;
        }
    }
    if (!settingsPath_.empty()) {
        uint64_t size = 0;
        uint64_t stamp = fileStamp(settingsPath_, &size);
        if (stamp != 0 && (stamp != setStamp_ || size != setSize_)) {
            const int oldMode = settings_.inputMode;
            settings_ = loadUiSettings(settingsPath_);
            setStamp_ = stamp;
            setSize_ = size;
            if (oldMode != settings_.inputMode) {
                // 切换输入模式时丢弃上一次未完成的编码，避免把五笔码当拼音接着算
                code_.clear();
                model_.reset({}, 0);
                resetDiscovery(discovery_);
            }
        }
    }
    // 纯五笔模式绝不加载拼音词库；只有切到混输/纯拼音才懒加载并校验同源
    refreshPinyin();
}

int InputCore::activeMode() const {
    if (settings_.inputMode == 0) return 0;
    if (!pyAvailable_ || !pyLex_ || !pyLex_->loaded()) return 0;   // 拼音词库缺失/不同源：自动回退纯五笔
    return settings_.inputMode;
}

void InputCore::refreshPinyin() {
    if (settings_.inputMode == 0 || pyPath_.empty()) {
        pyAvailable_ = false;
        return;
    }
    uint64_t psize = 0;
    const uint64_t pstamp = fileStamp(pyPath_, &psize);
    if (pstamp == 0 || psize == 0) {
        pyAvailable_ = false;
        pyLex_.reset();
        return;
    }
    if (pyLex_ && pstamp == pyStamp_ && psize == pyBytes_ &&
        pyDictStamp_ == dictStamp_ && pyDictSize_ == dictSize_) {
        pyAvailable_ = true;
        return;
    }
    auto lex = loadPinyinShared(pyPath_);
    if (!lex || !lex->loaded()) {
        pyAvailable_ = false;
        pyLex_.reset();
        return;
    }
    // 同源校验：拼音词库头里的五笔源哈希必须等于当前 data/wubi86.txt；
    // 不匹配宁可回退纯五笔，也不让两份对不上的词库混着跑。
    bool ok = false;
    const uint64_t h = fnv1a64File(dictPath_, &ok);
    if (!ok) {
        pyAvailable_ = false;
        pyLex_.reset();
        return;
    }
    char buf[24] = {};
    std::snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)h);
    if (lex->sourceHash() != std::string(buf)) {
        pyAvailable_ = false;
        pyLex_.reset();
        return;
    }
    pyLex_ = lex;
    pyStamp_ = pstamp;
    pyBytes_ = psize;
    pyDictStamp_ = dictStamp_;
    pyDictSize_ = dictSize_;
    pyAvailable_ = true;
    if (!pyLearnerLoaded_) {
        pyLearner_.load(pinyinUserDictPath());
        pyLearnerLoaded_ = true;
    }
}

void InputCore::saveUserDict() {
    learner_.save(userDictPath_);
    if (pyLearnerLoaded_) pyLearner_.save(pinyinUserDictPath());
}

void InputCore::refreshCandidates() {
    std::vector<Candidate> list;
    if (!code_.empty()) {
        auto ranked = rankCandidates(dict_, learner_, code_);
        list.reserve(ranked.size());
        for (auto& r : ranked) {
            Candidate c;
            c.text   = r.word;
            c.weight = r.score;
            c.custom = r.custom;
            list.push_back(std::move(c));
        }
    }
    model_.reset(list, 0);
}

// 拼音/混输候选：完整五笔码排最前；2/3 码五笔前缀与拼音按各自组内名次融合排序，
// 避免整组五笔压死拼音或整组拼音压死五笔；同词去重保留先出现的一方。纯拼音只走拼音。
// 第 5 个字母起五笔侧自然退出，不会自动上屏或顶字。
void InputCore::refreshPinyinCandidates() {
    std::vector<Candidate> list;
    if (!code_.empty()) {
        const int mode = activeMode();
        std::unordered_set<std::wstring> seen;
        std::vector<Candidate> wubiExact, pinyin, wubiPrefix;
        if (mode == 1 && isWubiCodeUsable(code_)) {
            auto ranked = rankCandidates(dict_, learner_, code_);
            for (auto& r : ranked) {
                Candidate c;
                c.text = r.word;
                c.weight = r.score;
                c.custom = r.custom;
                if (r.exact) wubiExact.push_back(std::move(c));
                else         wubiPrefix.push_back(std::move(c));
            }
        }
        if (pyLex_) {
            if (!pyLearnerLoaded_) {
                pyLearner_.load(pinyinUserDictPath());
                pyLearnerLoaded_ = true;
            }
            std::vector<PinyinLexicon::Match> matches;
            pyLex_->lookup(code_, 240, matches);
            for (auto& m : matches) {
                Candidate c;
                c.text = m.word;
                // 拼音静态分是「字频*10 + 词频」的万级分值，Wubi Learner 的一次
                // 选词加成只有约 10 分，直接相加几乎看不出变化；按同一量级放大后，
                // 选过的词才会真正前移，选得越多越靠前。
                c.weight = (double)m.score + pyLearner_.bonus(code_, m.word) * 10000.0;
                c.custom = false;
                pinyin.push_back(std::move(c));
            }
            std::stable_sort(pinyin.begin(), pinyin.end(),
                             [](const Candidate& a, const Candidate& b) {
                                 return a.weight > b.weight;
                             });
        }

        // 名次融合：两组分数量纲不同（五笔词库只有 4~30 的粗权重，拼音是万级常用度分），
        // 直接比原始分不可比。改为按组内名次打分：五笔前缀 1.25/(6+名次)，拼音 1/(6+名次)，
        // 五笔仍占优，但常用拼音词能自然混入前几位，不会被整组压到后面。
        constexpr double kRankOffset = 6.0;
        constexpr double kWubiPrefixBias = 1.25;
        for (size_t i = 0; i < wubiPrefix.size(); ++i) {
            wubiPrefix[i].weight = kWubiPrefixBias / (kRankOffset + (double)i);
        }
        for (size_t i = 0; i < pinyin.size(); ++i) {
            pinyin[i].weight = 1.0 / (kRankOffset + (double)i);
        }
        std::vector<Candidate> merged;
        merged.reserve(wubiPrefix.size() + pinyin.size());
        for (auto& c : wubiPrefix) merged.push_back(std::move(c));
        for (auto& c : pinyin)      merged.push_back(std::move(c));
        std::stable_sort(merged.begin(), merged.end(),
                         [](const Candidate& a, const Candidate& b) {
                             return a.weight > b.weight;
                         });

        auto appendGroup = [&](std::vector<Candidate>& group) {
            for (auto& c : group) {
                if (list.size() >= (size_t)CAND_STORE_MAX) break;
                if (!seen.insert(c.text).second) continue;
                list.push_back(std::move(c));
            }
        };
        appendGroup(wubiExact);
        appendGroup(merged);
    }
    model_.reset(list, 0);
}

void InputCore::afterCommit(const std::wstring& word) {
    std::wstring added;
    std::string  addedCode;
    if (recordCommitForDiscovery(discovery_, word, GetTickCount64(), dict_, learner_,
                                 added, addedCode)) {
        learner_.save(userDictPath_);
    }
}

// 填充"状态类"字段；不清 commit（由调用方按需设置）
void InputCore::fillReply(KeyReply& out, bool eaten) {
    out.eaten         = eaten ? 1u : 0u;
    out.cancelPreedit = 0;
    out.setConversion = 0;
    out.zhMode        = zhMode_ ? 1u : 0u;
    out.code          = widenAsciiStr(code_);
    out.preedit       = code_.empty() ? std::wstring() : widenAsciiStr(code_);
    out.selIndex      = (uint32_t)(model_.currentIndex() >= 0 ? model_.currentIndex() : 0);
    out.pageStart     = (uint32_t)model_.pageStart();
    out.candidates.clear();
    if (!code_.empty() && !model_.items.empty()) {
        out.showCand = 1;
        // 把全部候选都发给壳，由壳自己分页/展开渲染。
        // 只发当前页会让壳以为总共就这 10 条，于是「更多 +」和翻页永远不出现，
        // 用户看到的就是"候选怎么就这么几个"。
        for (auto const& it : model_.items) out.candidates.push_back(it.text);
    } else {
        out.showCand = 0;
    }
}

void InputCore::commitIndex(int index, KeyReply& out) {
    if (index < 0 || index >= (int)model_.items.size()) {
        if (!code_.empty()) commitRaw(out);
        return;
    }
    const std::wstring word = model_.items[index].text;
    if (activeMode() != 0) {
        if (!pyLearnerLoaded_) {
            pyLearner_.load(pinyinUserDictPath());
            pyLearnerLoaded_ = true;
        }
        pyLearner_.observe(code_, word);
        pyLearner_.save(pinyinUserDictPath());
    } else {
        learner_.observe(code_, word);
        learner_.save(userDictPath_);
        afterCommit(word);
    }

    code_.clear();
    model_.reset({}, 0);
    fillReply(out, true);
    out.commit        = word;
    out.cancelPreedit = 1;
    out.showCand      = 0;
}

void InputCore::commitRaw(KeyReply& out) {
    std::wstring raw = widenAsciiStr(code_);
    code_.clear();
    model_.reset({}, 0);
    resetDiscovery(discovery_);
    fillReply(out, true);
    out.commit        = raw;
    out.cancelPreedit = 1;
    out.showCand      = 0;
}

void InputCore::toggleZh(KeyReply& out) {
    const bool had = !code_.empty();
    // 编码中单击 Shift：把当前编码原样上屏并切到英文（而不是把已打的字母丢掉）。
    // 例：打 ghdh 时按 Shift → 文档落下 "ghdh"，同时进入英文态，下一次 Shift 再切回中文。
    const std::wstring raw = widenAsciiStr(code_);
    zhMode_ = had ? false : !zhMode_;
    code_.clear();
    model_.reset({}, 0);
    resetDiscovery(discovery_);
    fillReply(out, false);
    out.setConversion = 1;
    out.showCand      = 0;
    if (had) {
        out.commit        = raw;
        out.cancelPreedit = 1;
    }
}

void InputCore::onFocusLost(KeyReply& out) {
    const bool had = !code_.empty();
    code_.clear();
    model_.reset({}, 0);
    resetDiscovery(discovery_);
    fillReply(out, false);
    out.showCand = 0;
    if (had) out.cancelPreedit = 1;
}

void InputCore::pick(int index, KeyReply& out) {
    out = KeyReply{};
    if (code_.empty()) { fillReply(out, false); return; }
    commitIndex(index, out);
}

void InputCore::handleKey(const KeyRequest& req, KeyReply& out) {
    out = KeyReply{};
    const uint32_t vk     = req.vk;
    const bool     shift  = (req.mods & kModShift) != 0;
    const bool     cmdMod = (req.mods & (kModCtrl | kModAlt | kModWin)) != 0;

    // 注入的 Unicode 事件必须放行，否则上屏兜底会自锁
    if (vk == VK_PACKET) { fillReply(out, false); return; }

    ensureFresh();

    // 混输/纯拼音走独立状态机（纯五笔完全走下面原有路径，行为与 1.7.77 一致）
    if (activeMode() != 0) {
        handlePinyinKey(req, out);
        return;
    }

    // ---------------- 测试阶段：只决定是否接管 ----------------
    // TEST 回复只需要 eaten，不需要候选列表。以前这里也顺手把上一次的 150~300 条
    // 候选整包序列化一遍，Windows 每按一键要跑两趟管道（TEST+DOWN），白搬一倍数据。
    if (req.phase == PHASE_TEST) {
        auto replyTest = [&](bool eaten) {
            fillReply(out, eaten);
            out.candidates.clear();
            out.showCand = 0;
        };
        if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT) {
            if (!shiftDown_) shiftUsed_ = cmdMod;
            shiftDown_ = true;
            // Shift 按下必须放行：系统 Ctrl+Shift 切换输入法要靠原生 Shift 按下事件。
            // 若这里吞掉，先按 Shift 再按 Ctrl 时系统就看不到完整的 Ctrl+Shift，
            // 表现为要按好几次才切得动。单击 Shift 切中英仍由 OnTestKeyUp / OnKeyUp 接管抬起。
            replyTest(false);
            return;
        }
        // 带 Shift 的普通按键一定是组合使用（Shift+字母/数字），必须记成「已用」，
        // 不能等抬起时当成单击切中英。macOS 的 Shift 由输入法进程轮询系统修饰键状态补发，
        // 按下沿可能晚于第一个组合键到达，所以这里用 req.mods 里的 Shift 位兜底。
        if ((shiftDown_ || shift) && vk != VK_PROCESSKEY) shiftUsed_ = true;
        if (cmdMod)   { replyTest(false); return; }
        // 大写锁定（CapsLock 亮）：字母键直通，交给系统输出大写英文，不当作五笔编码。
        // 微软五笔/搜狗在锁定状态下都是这个行为。
        if (req.mods & kModCaps) { replyTest(false); return; }
        if (!zhMode_) { replyTest(false); return; }

        if (settings_.punct && !shift && punctFor(vk, false)) { replyTest(true); return; }
        if (settings_.punct && shift && punctFor(vk, true) &&
            vk != VK_OEM_PLUS && vk != VK_OEM_MINUS) { replyTest(true); return; }
        if (settings_.punct && shift && vk == VK_OEM_MINUS && code_.empty() &&
            punctFor(vk, true)) { replyTest(true); return; }
        if (shift) { replyTest(false); return; }

        bool eat = false;
        if (!code_.empty()) {
            if (isWubiLetter(vk) || vk == VK_SPACE || vk == VK_BACK || vk == VK_RETURN ||
                vk == VK_ESCAPE || (vk >= '0' && vk <= '9') ||
                vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN ||
                vk == VK_PRIOR || vk == VK_NEXT ||
                vk == VK_OEM_MINUS || vk == VK_OEM_PLUS) {
                eat = true;
            }
        } else if (isWubiLetter(vk)) {
            if (hasPrefix(vkToCode(vk))) eat = true;
        }
        if (!eat) resetDiscovery(discovery_);
        replyTest(eat);
        return;
    }

    // ---------------- 抬起阶段：Shift 单击切中英 ----------------
    if (req.phase == PHASE_UP) {
        if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT) {
            // 只有本次实例真正收到过 Shift 按下，抬起才算单击切中英。切换输入法时
            // TSF 会 Deactivate 再 Activate（重连引擎即重置状态），系统残留的
            // Shift 抬起若当单击处理，会把刚切回的王五笔误切成英文态。
            const bool hadDown = shiftDown_;
            shiftDown_ = false;
            const bool single = hadDown && !shiftUsed_;
            shiftUsed_ = false;
            if (single && !cmdMod) { toggleZh(out); return; }
        }
        fillReply(out, false);
        return;
    }

    // ---------------- 按下阶段 ----------------
    if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT) {
        if (!shiftDown_) shiftUsed_ = cmdMod;
        shiftDown_ = true;
        fillReply(out, false);
        return;
    }
    if (shiftDown_ || shift) shiftUsed_ = true;

    // 组合键（Ctrl/Alt/Win）一律放行，正在编码则取消，避免残留
    if (cmdMod) {
        const bool had = !code_.empty();
        code_.clear();
        model_.reset({}, 0);
        resetDiscovery(discovery_);
        fillReply(out, false);
        if (had) out.cancelPreedit = 1;
        return;
    }

    // 大写锁定（CapsLock 亮）：先把可能残留的编码撤掉，再把按键交还系统，
    // 这样锁定状态下打的是大写英文，不会出现"灯亮着还出五笔字"的情况。
    if (req.mods & kModCaps) {
        const bool had = !code_.empty();
        code_.clear();
        model_.reset({}, 0);
        resetDiscovery(discovery_);
        fillReply(out, false);
        if (had) out.cancelPreedit = 1;
        return;
    }

    if (!zhMode_) {
        const bool had = !code_.empty();
        code_.clear();
        model_.reset({}, 0);
        resetDiscovery(discovery_);
        fillReply(out, false);
        if (had) out.cancelPreedit = 1;
        return;
    }

    // 中文标点：编码中先上屏当前候选，再上屏标点
    // 编码中的 -/= 是翻页键，不能当成全角标点吞掉
    const bool pagingKey = !code_.empty() && (vk == VK_OEM_MINUS || vk == VK_OEM_PLUS);
    if (settings_.punct && !pagingKey) {
        if (const wchar_t* p = punctFor(vk, shift)) {
            std::wstring commit;
            if (!code_.empty() && !model_.items.empty()) {
                int idx = model_.currentIndex();
                if (idx >= 0 && idx < (int)model_.items.size()) {
                    commit = model_.items[idx].text;
                    learner_.observe(code_, commit);
                    learner_.save(userDictPath_);
                    afterCommit(commit);
                }
            }
            commit += p;
            code_.clear();
            model_.reset({}, 0);
            resetDiscovery(discovery_);
            fillReply(out, true);
            out.commit        = commit;
            out.cancelPreedit = 1;
            out.showCand      = 0;
            return;
        }
    }

    // ---------------- 非编码状态 ----------------
    if (code_.empty()) {
        if (isWubiLetter(vk) && !shift) {
            std::string c = vkToCode(vk);
            if (hasPrefix(c)) {
                code_ = c;
                refreshCandidates();
                fillReply(out, true);
            }
        }
        return;
    }

    // ---------------- 编码中 ----------------
    if (vk == VK_ESCAPE) {
        code_.clear();
        model_.reset({}, 0);
        resetDiscovery(discovery_);
        fillReply(out, true);
        out.cancelPreedit = 1;
        return;
    }

    if (vk == VK_BACK) {
        code_.pop_back();
        if (code_.empty()) {
            model_.reset({}, 0);
            resetDiscovery(discovery_);
            fillReply(out, true);
            out.cancelPreedit = 1;
        } else {
            refreshCandidates();
            if (model_.items.empty()) {
                if (hasPrefix(code_)) fillReply(out, true);   // 仍是前缀：等待下一码
                else                  commitRaw(out);         // 不可能成词：字母上屏
            } else {
                fillReply(out, true);
            }
        }
        return;
    }

    // 数字选词
    if (vk >= '1' && vk <= '9') {
        int idx = model_.pageStart() + (int)(vk - '1');
        if (idx < (int)model_.items.size()) commitIndex(idx, out);
        else fillReply(out, true);
        return;
    }
    if (vk == '0') {
        int idx = model_.pageStart() + 9;
        if (idx < (int)model_.items.size()) commitIndex(idx, out);
        else fillReply(out, true);
        return;
    }

    // 候选网格移动 / 翻页
    if (vk == VK_LEFT)  { model_.moveSel(-1, 0); fillReply(out, true); return; }
    if (vk == VK_RIGHT) { model_.moveSel( 1, 0); fillReply(out, true); return; }
    if (vk == VK_UP)    { model_.moveSel( 0,-1); fillReply(out, true); return; }
    if (vk == VK_DOWN)  { model_.moveSel( 0, 1); fillReply(out, true); return; }
    // 候选全量下发，分页/展开交给壳自己渲染。引擎侧不再维护页号——
    // 否则 pageStart 会和壳的页号打架，点选/数字键会选错字。
    // 这些键仍然吞掉，避免 PageDown/减号被当成字符打进文档。
    if (vk == VK_PRIOR || vk == VK_OEM_MINUS || vk == VK_NEXT || vk == VK_OEM_PLUS) {
        fillReply(out, true); return;
    }

    // 空格 / 回车：上屏当前高亮；没有候选则把编码字母上屏（五笔惯例）
    if (vk == VK_SPACE || vk == VK_RETURN) {
        if (model_.items.empty()) commitRaw(out);
        else                      commitIndex(model_.currentIndex(), out);
        return;
    }

    if (isModifier(vk)) return;

    // 字母：继续编码
    if (isWubiLetter(vk)) {
        std::string c = vkToCode(vk);

        if (shift) {  // Shift+字母：不接管，交给应用输入大写
            if (!model_.items.empty()) commitIndex(model_.currentIndex(), out);
            else fillReply(out, false);
            out.eaten = 0;
            resetDiscovery(discovery_);
            return;
        }

        if ((int)code_.size() >= WUBI_MAX_CODE) {
            // 满 4 码：先上屏当前候选，再以本字母开新编码
            std::wstring carry;
            if (!model_.items.empty()) {
                int idx = model_.currentIndex();
                if (idx >= 0 && idx < (int)model_.items.size()) {
                    carry = model_.items[idx].text;
                    learner_.observe(code_, carry);
                    learner_.save(userDictPath_);
                    afterCommit(carry);
                }
            }
            code_.clear();
            model_.reset({}, 0);
            if (hasPrefix(c)) {
                code_ = c;
                refreshCandidates();
                fillReply(out, true);
                out.commit        = carry;
                out.cancelPreedit = 1;
            } else {
                fillReply(out, true);
                out.commit        = carry + widenAsciiStr(c);
                out.cancelPreedit = 1;
                out.showCand      = 0;
            }
            return;
        }

        code_.push_back(c[0]);
        refreshCandidates();
        if (model_.items.empty()) {
            // 中间码没有完整词条，但可能是更长词条的前缀（工作 aawt 的 aaw）：
            // 继续等下一码，绝不把编码原样吐出去
            if (hasPrefix(code_)) fillReply(out, true);
            else                  commitRaw(out);
        } else {
            fillReply(out, true);
        }
        return;
    }

    // 其他按键（标点等）：先上屏当前候选，再放行给应用
    if (!model_.items.empty()) commitIndex(model_.currentIndex(), out);
    else fillReply(out, false);
    out.eaten = 0;
    resetDiscovery(discovery_);
}

// ================= 五笔拼音混合 / 纯拼音状态机 =================
// 纯五笔不进入这里。混输模式下所有字母先留在编码缓冲区：
//   - 1~4 码且五笔有效时：候选顺序 = 完整五笔码 → 拼音 → 五笔前缀；
//   - 第 5 码起五笔退出，只走拼音；不做四码自动上屏/第五码顶字，避免吃掉拼音后续；
//   - 纯拼音模式只用拼音词库。
void InputCore::handlePinyinKey(const KeyRequest& req, KeyReply& out) {
    const uint32_t vk     = req.vk;
    const bool     shift  = (req.mods & kModShift) != 0;
    const bool     cmdMod = (req.mods & (kModCtrl | kModAlt | kModWin)) != 0;

    auto replyTest = [&](bool eaten) {
        fillReply(out, eaten);
        out.candidates.clear();
        out.showCand = 0;
    };

    // ---------------- 测试阶段 ----------------
    if (req.phase == PHASE_TEST) {
        if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT) {
            if (!shiftDown_) shiftUsed_ = cmdMod;
            shiftDown_ = true;
            // Shift 按下必须放行：系统 Ctrl+Shift 切换输入法要靠原生 Shift 按下事件。
            // 若这里吞掉，先按 Shift 再按 Ctrl 时系统就看不到完整的 Ctrl+Shift，
            // 表现为要按好几次才切得动。单击 Shift 切中英仍由 OnTestKeyUp / OnKeyUp 接管抬起。
            replyTest(false);
            return;
        }
        if ((shiftDown_ || shift) && vk != VK_PROCESSKEY) shiftUsed_ = true;
        if (cmdMod) { replyTest(false); return; }
        if (req.mods & kModCaps) { replyTest(false); return; }
        if (!zhMode_) { replyTest(false); return; }

        if (settings_.punct && !shift && punctFor(vk, false)) { replyTest(true); return; }
        if (settings_.punct && shift && punctFor(vk, true) &&
            vk != VK_OEM_PLUS && vk != VK_OEM_MINUS) { replyTest(true); return; }
        if (settings_.punct && shift && vk == VK_OEM_MINUS && code_.empty() &&
            punctFor(vk, true)) { replyTest(true); return; }
        if (shift) { replyTest(false); return; }

        bool eat = false;
        if (isPinyinLetter(vk)) {
            eat = true;   // 混输/纯拼音：字母永远进入编码缓冲区
        } else if (!code_.empty()) {
            if (vk == VK_SPACE || vk == VK_BACK || vk == VK_RETURN ||
                vk == VK_ESCAPE || (vk >= '0' && vk <= '9') ||
                vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN ||
                vk == VK_PRIOR || vk == VK_NEXT ||
                vk == VK_OEM_MINUS || vk == VK_OEM_PLUS) {
                eat = true;
            }
        }
        if (!eat) resetDiscovery(discovery_);
        replyTest(eat);
        return;
    }

    // ---------------- 抬起阶段：单击 Shift 切中英/原样上屏 ----------------
    if (req.phase == PHASE_UP) {
        if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT) {
            // 只有本次实例真正收到过 Shift 按下，抬起才算单击切中英。切换输入法时
            // TSF 会 Deactivate 再 Activate（重连引擎即重置状态），系统残留的
            // Shift 抬起若当单击处理，会把刚切回的王五笔误切成英文态。
            const bool hadDown = shiftDown_;
            shiftDown_ = false;
            const bool single = hadDown && !shiftUsed_;
            shiftUsed_ = false;
            if (single && !cmdMod) { toggleZh(out); return; }
        }
        fillReply(out, false);
        return;
    }

    // ---------------- 按下阶段 ----------------
    if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT) {
        if (!shiftDown_) shiftUsed_ = cmdMod;
        shiftDown_ = true;
        fillReply(out, false);
        return;
    }
    if (shiftDown_ || shift) shiftUsed_ = true;

    auto clearComposition = [&](bool cancel) {
        const bool had = !code_.empty();
        code_.clear();
        model_.reset({}, 0);
        resetDiscovery(discovery_);
        fillReply(out, false);
        out.showCand = 0;
        if (had && cancel) out.cancelPreedit = 1;
    };
    auto commitPickedWithPinyinLearn = [&](int idx) -> bool {
        if (idx < 0 || idx >= (int)model_.items.size()) return false;
        const std::wstring word = model_.items[idx].text;
        if (!pyLearnerLoaded_) {
            pyLearner_.load(pinyinUserDictPath());
            pyLearnerLoaded_ = true;
        }
        pyLearner_.observe(code_, word);
        pyLearner_.save(pinyinUserDictPath());
        code_.clear();
        model_.reset({}, 0);
        resetDiscovery(discovery_);
        fillReply(out, true);
        out.commit = word;
        out.cancelPreedit = 1;
        out.showCand = 0;
        return true;
    };

    if (cmdMod) { clearComposition(true); return; }
    if (req.mods & kModCaps) { clearComposition(true); return; }
    if (!zhMode_) { clearComposition(true); return; }

    // 中文标点：编码中先上屏当前候选（没候选则先落下原始字母），再上标点
    // 编码中的 -/= 是翻页键，不能当成全角标点吞掉
    const bool pagingKey = !code_.empty() && (vk == VK_OEM_MINUS || vk == VK_OEM_PLUS);
    if (settings_.punct && !pagingKey) {
        if (const wchar_t* p = punctFor(vk, shift)) {
            std::wstring commit;
            if (!code_.empty()) {
                if (!model_.items.empty()) {
                    int idx = model_.currentIndex();
                    if (idx >= 0 && idx < (int)model_.items.size()) {
                        commit = model_.items[idx].text;
                        if (!pyLearnerLoaded_) {
                            pyLearner_.load(pinyinUserDictPath());
                            pyLearnerLoaded_ = true;
                        }
                        pyLearner_.observe(code_, commit);
                        pyLearner_.save(pinyinUserDictPath());
                    }
                } else {
                    commit = widenAsciiStr(code_);
                }
            }
            commit += p;
            code_.clear();
            model_.reset({}, 0);
            resetDiscovery(discovery_);
            fillReply(out, true);
            out.commit = commit;
            out.cancelPreedit = 1;
            out.showCand = 0;
            return;
        }
    }

    // ---------------- 非编码状态 ----------------
    if (code_.empty()) {
        if (isPinyinLetter(vk) && !shift) {
            std::string c = vkToCode(vk);
            if (!c.empty()) {
                code_.push_back(c[0]);
                refreshPinyinCandidates();
                fillReply(out, true);
            }
        } else {
            fillReply(out, false);
        }
        return;
    }

    // ---------------- 编码中 ----------------
    if (vk == VK_ESCAPE) {
        code_.clear();
        model_.reset({}, 0);
        resetDiscovery(discovery_);
        fillReply(out, true);
        out.cancelPreedit = 1;
        return;
    }

    if (vk == VK_BACK) {
        if (!code_.empty()) code_.pop_back();
        if (code_.empty()) {
            model_.reset({}, 0);
            resetDiscovery(discovery_);
            fillReply(out, true);
            out.cancelPreedit = 1;
        } else {
            refreshPinyinCandidates();
            fillReply(out, true);   // 仍是拼音缓冲：即使暂时没候选也保留预编辑
        }
        return;
    }

    // 数字选词
    if (vk >= '1' && vk <= '9') {
        int idx = model_.pageStart() + (int)(vk - '1');
        if (idx < (int)model_.items.size()) commitPickedWithPinyinLearn(idx);
        else fillReply(out, true);
        return;
    }
    if (vk == '0') {
        int idx = model_.pageStart() + 9;
        if (idx < (int)model_.items.size()) commitPickedWithPinyinLearn(idx);
        else fillReply(out, true);
        return;
    }

    // 候选网格移动 / 翻页（分页与展开由壳处理）
    if (vk == VK_LEFT)  { model_.moveSel(-1, 0); fillReply(out, true); return; }
    if (vk == VK_RIGHT) { model_.moveSel( 1, 0); fillReply(out, true); return; }
    if (vk == VK_UP)    { model_.moveSel( 0,-1); fillReply(out, true); return; }
    if (vk == VK_DOWN)  { model_.moveSel( 0, 1); fillReply(out, true); return; }
    if (vk == VK_PRIOR || vk == VK_OEM_MINUS || vk == VK_NEXT || vk == VK_OEM_PLUS) {
        fillReply(out, true);
        return;
    }

    // 空格 / 回车：上屏高亮候选；没有候选则把当前字母原样上屏
    if (vk == VK_SPACE || vk == VK_RETURN) {
        if (model_.items.empty()) commitRaw(out);
        else commitPickedWithPinyinLearn(model_.currentIndex());
        return;
    }

    if (isModifier(vk)) { fillReply(out, false); return; }

    if (isPinyinLetter(vk)) {
        if (shift) {
            if (!model_.items.empty()) commitPickedWithPinyinLearn(model_.currentIndex());
            else fillReply(out, false);
            out.eaten = 0;
            resetDiscovery(discovery_);
            return;
        }
        std::string c = vkToCode(vk);
        if (!c.empty() && code_.size() < 64) {
            code_.push_back(c[0]);
            refreshPinyinCandidates();
            fillReply(out, true);
        } else {
            fillReply(out, true);
        }
        return;
    }

    // 其他按键：有候选先上屏，再放行
    if (!model_.items.empty()) commitPickedWithPinyinLearn(model_.currentIndex());
    else fillReply(out, false);
    out.eaten = 0;
    resetDiscovery(discovery_);
}
