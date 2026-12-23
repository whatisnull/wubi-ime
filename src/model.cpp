#include "common.h"
#include "candidate.h"
#include <algorithm>
#include <cmath>

// ================= CandidateModel =================
// 页边界用 pageStarts 数组显式记录，不再由 page * pageSize 推算。
// 原因：候选窗是固定宽度网格，长词（「中华人民共和国」）按整格数占位，
// 一页有时只排得下 9 个候选；若仍按「每页 10 个」切页，中间那个候选会被永久跳过。
void CandidateModel::reset(const std::vector<Candidate>& newItems, int selIdx) {
    items = newItems;
    if ((int)items.size() > CAND_STORE_MAX) items.resize(CAND_STORE_MAX);
    expanded    = false;
    page        = 0;
    shownCount  = 0;
    pageStarts.assign(1, 0);
    sel = selIdx;
    if (sel < 0) sel = 0;
    if (sel >= (int)items.size()) sel = items.empty() ? 0 : (int)items.size() - 1;
    clamp();
}

void CandidateModel::clamp() {
    if (pageStarts.empty()) pageStarts.assign(1, 0);
    if (items.empty()) { sel = 0; page = 0; pageStarts.assign(1, 0); return; }
    int n = (int)items.size();
    if (sel < 0) sel = 0;
    if (sel >= n) sel = n - 1;
    if (page < 0) page = 0;
    if (page >= (int)pageStarts.size()) page = (int)pageStarts.size() - 1;
    int ps = pageSize();
    int st = pageStart();
    // 选中项必须落在当前页范围内，否则拉回本页首格
    if (sel < st || sel >= st + ps) sel = st;
    if (sel >= n) sel = n - 1;
}

bool CandidateModel::toggleExpand() {
    expanded = !expanded;
    // 展开/折叠改变了每页容量，页边界必须重算：把当前页起点当作新的第一页起点，
    // 用户展开后看到的仍是刚才那一批候选，不会突然跳回最前面。
    const int st = pageStart();
    pageStarts.assign(1, st);
    page       = 0;
    shownCount = 0;
    sel        = st;
    clamp();
    return true;
}

bool CandidateModel::nextPage() {
    const int n = (int)items.size();
    if (n <= 0) return false;
    int ps   = pageSize();
    int take = (shownCount > 0) ? shownCount : ps;   // 本页实际排入数，未算过则按整页
    if (take > ps) take = ps;
    if (take < 1)  take = 1;
    const int next = pageStart() + take;
    if (next >= n) return false;
    ++page;
    if ((int)pageStarts.size() <= page) pageStarts.push_back(next);
    else                                pageStarts[page] = next;
    sel = next;
    clamp();
    return true;
}

bool CandidateModel::prevPage() {
    if (page <= 0) return false;
    --page;
    sel = pageStart();
    clamp();
    return true;
}

bool CandidateModel::moveSel(int dcol, int drow) {
    if (items.empty()) return false;
    int n = (int)items.size();
    int idx = sel + dcol + drow * cols();
    if (idx < 0) idx = 0;
    if (idx >= n) idx = n - 1;
    if (idx == sel) return false;
    sel = idx;
    // 高亮移到哪一页，就切到哪一页（页边界由 pageStarts 决定）
    for (int p = (int)pageStarts.size() - 1; p >= 0; --p) {
        if (idx >= pageStarts[p]) { page = p; break; }
    }
    if (page >= (int)pageStarts.size()) page = (int)pageStarts.size() - 1;
    if (page < 0) page = 0;
    clamp();
    return true;
}

bool CandidateModel::pickSlot(int slot) {
    if (slot < 0 || slot >= visibleCount()) return false;
    sel = pageStart() + slot;
    return true;
}
