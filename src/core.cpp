#include "core.h"
#include "settings.h"
#include <algorithm>

using namespace wubi_ipc;

static std::wstring widenAsciiStr(const std::string& s) {
    return std::wstring(s.begin(), s.end());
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
    switch (vk) {
    case VK_OEM_COMMA:  return shift ? L"《" : L"，";
    case VK_OEM_PERIOD: return shift ? L"》" : L"。";
    case VK_OEM_1:      return shift ? L"：" : L"；";
    case VK_OEM_2:      return shift ? L"？" : L"／";
    case VK_OEM_4:      return shift ? L"『" : L"【";
    case VK_OEM_5:      return shift ? L"｜" : L"、";
    case VK_OEM_6:      return shift ? L"』" : L"】";
    case VK_OEM_7:      return shift ? L"“" : L"‘";
    default:            return nullptr;
    }
}

bool InputCore::init(const std::wstring& dataDir, DictionaryHolder* warm) {
    dictPath_     = dataDir + L"/data/wubi86.txt";
    userDictPath_ = ::userDictPath();
    settingsPath_ = ::userSettingsPath();
    warm_         = warm;

    learner_.load(userDictPath_);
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
            settings_ = loadUiSettings(settingsPath_);
            setStamp_ = stamp;
            setSize_ = size;
        }
    }
}

void InputCore::saveUserDict() {
    learner_.save(userDictPath_);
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
    learner_.observe(code_, word);
    learner_.save(userDictPath_);
    afterCommit(word);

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
            shiftDown_ = true;
            shiftUsed_ = false;
            replyTest(!cmdMod);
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
            shiftDown_ = false;
            const bool single = !shiftUsed_;
            shiftUsed_ = false;
            if (single && !cmdMod) { toggleZh(out); return; }
        }
        fillReply(out, false);
        return;
    }

    // ---------------- 按下阶段 ----------------
    if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT) {
        shiftDown_ = true;
        shiftUsed_ = false;
        fillReply(out, !cmdMod);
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
    if (settings_.punct) {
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
