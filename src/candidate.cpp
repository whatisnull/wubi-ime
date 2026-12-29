#include "pch.h"
#include "candidate.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <shellapi.h>
#include <gdiplus.h>

using namespace Gdiplus;

// 排版测量复用：以前每量一个候选都 GetDC + CreateFont + DeleteObject 一次，
// 一屏 150~300 个候选就是每按一个键创建 150~300 个字体对象，老机器上一按一卡、
// 连打时按键消息越积越多，停手后还要再忙几秒才追上。现在整次排版共用一套
// DC + 常规/加粗字体，只做 GetTextExtentPoint32W；测量参数与 gdiTextWidth 完全一致。
struct MeasureFonts {
    HDC   dc  = nullptr;
    HFONT reg = nullptr;
    HFONT bold = nullptr;

    void init(const wchar_t* face, int px) {
        dc = GetDC(nullptr);
        if (!dc) return;
        reg = CreateFontW(-px, 0, 0, 0, FW_MEDIUM,
                          FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
        bold = CreateFontW(-px, 0, 0, 0, FW_BOLD,
                           FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    }

    int width(bool isBold, const std::wstring& t) const {
        if (!dc || t.empty()) return 0;
        HFONT hf = isBold ? (bold ? bold : reg) : (reg ? reg : bold);
        if (!hf) return 0;
        HGDIOBJ old = SelectObject(dc, hf);
        SIZE sz = {};
        GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &sz);
        SelectObject(dc, old);
        return sz.cx;
    }

    void done() {
        if (reg)  DeleteObject(reg);
        if (bold) DeleteObject(bold);
        if (dc)   ReleaseDC(nullptr, dc);
        reg = bold = nullptr;
        dc = nullptr;
    }
};

// ================= 绘制辅助 =================
namespace {

ULONG_PTR g_gdipToken = 0;

// GDI 在 32bpp DIB 上绘制文字时会把 alpha 字节清零（GDI 不感知 alpha，第 4 字节
// 当作保留位写 0），直接用 DrawText 上屏会让文字整个透明。卡片内部本来就是
// 全不透明的实色，所以画完文字把这个矩形区域的 alpha 补回 255 即可 —— 抗锯齿
// 边缘的 RGB 已经被 GDI 按背景色混合过，补 alpha 不会破坏它。
void restoreAlpha(BYTE* bits, int stride, int x, int y, int w, int h) {
    if (!bits) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (w <= 0 || h <= 0) return;
    for (int j = 0; j < h; ++j) {
        BYTE* row = bits + (size_t)(y + j) * (size_t)stride;
        for (int i = 0; i < w; ++i) row[(size_t)(x + i) * 4 + 3] = 255;
    }
}

bool ensureGdiplus() {
    if (g_gdipToken) return true;
    GdiplusStartupInput in;
    return GdiplusStartup(&g_gdipToken, &in, nullptr) == Ok;
}

// 候选文字字体：思源黑体（Noto Sans SC）优先 —— 字形比微软雅黑方正、笔画更匀，
// 小字号下更清爽；没装就依次退回微软雅黑 UI / 微软雅黑。
// 实测这三款的 CJK 字宽完全一致（16px 下每字 16px、4 字 64px、7 字 112px），
// 所以换字体不会改变「一格放不放得下」的判定，布局与分页不受影响。
// 字重用 Medium(500) 而非 Regular(400)：400 在 16px 下笔画偏细发灰，500 更实更清楚。
// 实测 500 字宽仍是 16px/字，判定不变；600 会涨到 17px/字（68px/4字）撑破格子，不能用。
const wchar_t* candFaceName() {
    static std::wstring cached;
    if (cached.empty()) {
        static const wchar_t* const kFaces[] = {
            L"Noto Sans SC", L"Microsoft YaHei UI", L"Microsoft YaHei"
        };
        for (auto f : kFaces) {
            FontFamily fam(f);
            if (!fam.IsAvailable()) continue;
            WCHAR buf[LF_FACESIZE] = {};
            fam.GetFamilyName(buf);
            if (buf[0]) { cached = buf; break; }
        }
        if (cached.empty()) cached = L"Microsoft YaHei";
    }
    return cached.c_str();
}

// 候选文字的宽度必须用 GDI 量，因为文字最终就是 GDI 画的（为了 ClearType）。
// GDI+ 的 MeasureString 会给每个串附加一段尾部空白，16px 中文实测每个字多算
// 1.8px：「各奔前程」量成 71.2px，而实际只画 64px。这点误差就足以让 4 字词在
// 104px 的格子里判成「放不下」，于是被排成两格、右边空出大半个格子，两行的
// 列也就对不齐了。改用 GetTextExtentPoint32W 后量多少就画多少，逐像素一致。
int gdiTextWidth(const wchar_t* face, int px, bool bold, const std::wstring& t) {
    if (t.empty()) return 0;
    HDC dc = GetDC(nullptr);
    if (!dc) return 0;
    HFONT hf = CreateFontW(-px, 0, 0, 0, bold ? FW_BOLD : FW_MEDIUM,
                           FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    HGDIOBJ old = SelectObject(dc, hf);
    SIZE sz = {};
    GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &sz);
    SelectObject(dc, old);
    DeleteObject(hf);
    ReleaseDC(nullptr, dc);
    return sz.cx;
}


const wchar_t* kWndClass = L"WubiCandidateWindow";

// 窗口类名必须按 CLSID 唯一：换 CLSID 升级后，某些已打开的程序进程里会同时存在
// 「旧版 DLL（旧 CLSID 的 TIP 实例）」和「新版 DLL（新 CLSID 的 TIP 实例）」。
// 如果两版用同一个类名，后注册的一方会撞上 ERROR_CLASS_ALREADY_EXISTS，于是它
// CreateWindowEx 出来的窗口实际由**另一份 DLL 的 wndProc** 处理，候选窗要么画不出来、
// 要么画在旧代码里。带上 CLSID 后两版各注册各的类，互不干扰。
const wchar_t* wndClassUnique() {
    static std::wstring name;
    if (name.empty()) {
        wchar_t buf[64] = {};
        if (StringFromGUID2(CLSID_WubiIME, buf, 64) > 0) {
            name = std::wstring(L"WubiCandidateWindow") + buf;
        } else {
            name = L"WubiCandidateWindow";
        }
    }
    return name.c_str();
}

int R(double v) { return (int)std::lround(v); }

double systemUiScale() {
    static double cached = 0.0;
    if (cached <= 0.0) {
        HDC dc = GetDC(nullptr);
        int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
        if (dc) ReleaseDC(nullptr, dc);
        if (dpi <= 0) dpi = 96;
        cached = dpi / 96.0;
    }
    return cached;
}

bool systemUsesDarkTheme() {
    DWORD v = 1, sz = sizeof(v), type = 0;
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0, KEY_READ, &k) == ERROR_SUCCESS) {
        RegQueryValueExW(k, L"AppsUseLightTheme", nullptr, &type, (LPBYTE)&v, &sz);
        RegCloseKey(k);
    }
    return v == 0;
}

struct Metrics {
    double s = 1.0;
    int colW = 104, itemH = 36, padX = 12, headerH = 36, padB = 8;
    int radius = 12, margin = 12;
    int brandPx = 12, codePx = 15, candPx = 15, numPx = 11;
    int chipPx = 12, badgePx = 10, pagePx = 12;
    int chipW = 58, chipH = 24, navBox = 22, navText = 36;
};

Metrics makeMetrics(double fontScale) {
    Metrics m;
    double s = systemUiScale() * (fontScale > 0.5 ? fontScale : 1.0);
    m.s = s;
    m.colW    = R(104 * s);
    m.itemH   = R(38 * s);
    m.padX    = R(14 * s);
    m.headerH = R(38 * s);
    m.padB    = R(10 * s);
    m.radius  = R(12 * s);
    m.margin  = R(12 * s);
    m.brandPx = R(12 * s);
    m.codePx  = R(16 * s);
    m.candPx  = R(16 * s);
    m.numPx   = R(12 * s);
    m.chipPx  = R(12 * s);
    m.badgePx = R(10 * s);
    m.pagePx  = R(12 * s);
    m.chipW   = R(58 * s);
    m.chipH   = R(24 * s);
    m.navBox  = R(22 * s);
    m.navText = R(34 * s);
    return m;
}

struct Palette {
    Color card, border, shadow;
    Color brand, code, text, index;
    Color selBg, selText, selIndex, hoverBg;
    Color customText, badgeBg, badgeText;
    Color chipBg, chipHoverBg, chipText;
    Color pageText, arrow, arrowDisabled, arrowHoverBg;
};

Palette makePalette(bool dark) {
    Palette p;
    if (!dark) {
        p.card          = Color(255, 255, 255, 255);
        p.border        = Color(255, 216, 223, 233);
        p.shadow        = Color(255, 15, 23, 42);
        p.brand         = Color(255, 148, 163, 184);
        p.code          = Color(255, 37, 99, 235);
        p.text          = Color(255, 31, 41, 55);
        p.index         = Color(255, 124, 138, 155);
        p.selBg         = Color(255, 232, 241, 255);
        p.selText       = Color(255, 29, 78, 216);
        p.selIndex      = Color(255, 59, 130, 246);
        p.hoverBg       = Color(255, 244, 247, 251);
        p.customText    = Color(255, 5, 150, 105);
        p.badgeBg       = Color(255, 209, 250, 229);
        p.badgeText     = Color(255, 4, 120, 87);
        p.chipBg        = Color(255, 238, 244, 255);
        p.chipHoverBg   = Color(255, 219, 234, 254);
        p.chipText      = Color(255, 37, 99, 235);
        p.pageText      = Color(255, 100, 116, 139);
        p.arrow         = Color(255, 100, 116, 139);
        p.arrowDisabled = Color(255, 203, 213, 225);
        p.arrowHoverBg  = Color(255, 241, 245, 249);
    } else {
        p.card          = Color(255, 30, 32, 36);
        p.border        = Color(255, 62, 68, 77);
        p.shadow        = Color(255, 0, 0, 0);
        p.brand         = Color(255, 140, 148, 160);
        p.code          = Color(255, 143, 179, 255);
        p.text          = Color(255, 242, 244, 247);
        p.index         = Color(255, 152, 162, 179);
        p.selBg         = Color(255, 40, 68, 112);
        p.selText       = Color(255, 255, 255, 255);
        p.selIndex      = Color(255, 191, 219, 254);
        p.hoverBg       = Color(255, 39, 43, 50);
        p.customText    = Color(255, 52, 211, 153);
        p.badgeBg       = Color(255, 6, 78, 59);
        p.badgeText     = Color(255, 110, 231, 183);
        p.chipBg        = Color(255, 43, 58, 85);
        p.chipHoverBg   = Color(255, 52, 72, 105);
        p.chipText      = Color(255, 147, 197, 253);
        p.pageText      = Color(255, 169, 182, 199);
        p.arrow         = Color(255, 148, 163, 184);
        p.arrowDisabled = Color(255, 75, 85, 99);
        p.arrowHoverBg  = Color(255, 45, 50, 58);
    }
    return p;
}

void makeRoundRect(GraphicsPath& p, const RectF& r, REAL radius) {
    REAL rad = radius;
    REAL maxR = std::min(r.Width, r.Height) / 2.0f;
    if (rad > maxR) rad = maxR;
    if (rad <= 0.1f) { p.AddRectangle(r); return; }
    REAL d = rad * 2.0f;
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    p.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    p.CloseFigure();
}

void fillRound(Graphics& g, const RectF& r, REAL radius, const Color& c) {
    GraphicsPath path;
    makeRoundRect(path, r, radius);
    SolidBrush br(c);
    g.FillPath(&br, &path);
}

void strokeRound(Graphics& g, const RectF& r, REAL radius, const Color& c, REAL width) {
    GraphicsPath path;
    makeRoundRect(path, r, radius);
    Pen pen(c, width);
    g.DrawPath(&pen, &path);
}

void drawChevron(Graphics& g, const RectF& box, bool left, const Color& c, REAL s) {
    REAL cx = box.X + box.Width / 2.0f;
    REAL cy = box.Y + box.Height / 2.0f;
    REAL dx = left ? 1.8f : -1.8f;
    PointF pts[3] = {
        PointF(cx + dx * s, cy - 4.2f * s),
        PointF(cx - dx * s, cy),
        PointF(cx + dx * s, cy + 4.2f * s)
    };
    Pen pen(c, 1.7f * s);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    pen.SetLineJoin(LineJoinRound);
    g.DrawLines(&pen, pts, 3);
}

} // namespace

// ================= CandidateWindow =================
CandidateWindow::CandidateWindow() {}

CandidateWindow::~CandidateWindow() {
    destroy();
    releaseLayer();
    releaseGdiFonts();
    if (measureDC_) { DeleteDC(measureDC_); measureDC_ = nullptr; }
}

bool CandidateWindow::create(HINSTANCE hInst) {
    hInst_ = hInst ? hInst : GetModuleHandleW(nullptr);
    if (!ensureGdiplus()) return false;
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wndProc;
    wc.hInstance = hInst_;
    const wchar_t* cls = wndClassUnique();
    wc.lpszClassName = cls;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    if (!RegisterClassExW(&wc)) {
        if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    }
    hwnd_ = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
        cls, L"", WS_POPUP,
        0, 0, 10, 10, nullptr, nullptr, hInst_, this);
    return hwnd_ != nullptr;
}

void CandidateWindow::destroy() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    visible_ = false;
}

void CandidateWindow::setSettings(double fontScale, int theme) {
    fontScale_ = (fontScale >= 0.8 && fontScale <= 1.7) ? fontScale : 1.0;
    theme_ = (theme >= 0 && theme <= 2) ? theme : 0;
    if (visible_) render();
}

RECT CandidateWindow::moreButtonRect() const {
    RECT r = moreRect_;
    OffsetRect(&r, cardX_ - margin_, cardY_ - margin_);
    return r;
}

bool CandidateWindow::show(int x, int caretTop, int caretBottom,
                           const std::string& code,
                           const std::vector<Candidate>& items) {
    if (!hwnd_) return false;
    // 同一编码下反复 show（用户接着按字母、方向键、翻页键）必须保留当前页码与展开状态，
    // 否则每个按键都被 reset 回第 1 页，键盘翻页和展开等于白做。
    const bool sameCode = visible_ && (code_ == code) && !model_.items.empty();
    code_ = code;
    anchorX_ = x;
    anchorTop_ = caretTop;
    anchorBottom_ = caretBottom;
    if (sameCode) {
        // 保留用户当前的高亮与展开状态；页码由 rebuildPageStarts 按高亮位置重新定位，
        // 这样接着打字母时不会突然跳回第 1 页。
        const int  keepSel      = model_.sel;
        const bool keepExpanded = model_.expanded;
        model_.items = items;
        if ((int)model_.items.size() > CAND_STORE_MAX) model_.items.resize(CAND_STORE_MAX);
        model_.expanded = keepExpanded;
        model_.sel = keepSel;
        if (model_.sel >= (int)model_.items.size())
            model_.sel = model_.items.empty() ? 0 : (int)model_.items.size() - 1;
    } else {
        model_.reset(items);
    }
    rebuildPageStarts();       // 页码与页边界按真实排版算，且把 page 定位到高亮所在页
    hoverKind_ = 0;
    hoverIdx_ = -1;
    tracking_ = false;
    visible_ = true;
    render();
    return sameCode;
}

void CandidateWindow::updateAnchor(int x, int caretTop, int caretBottom) {
    if (anchorX_ == x && anchorTop_ == caretTop && anchorBottom_ == caretBottom) return;
    anchorX_ = x;
    anchorTop_ = caretTop;
    anchorBottom_ = caretBottom;
    if (visible_ && !userMoved_ && !dragging_) render();
}

void CandidateWindow::hide() {
    visible_ = false;
    tracking_ = false;
    dragging_ = false;
    userMoved_ = false;   // 本次输入结束：下次重新跟随光标
    if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
}

void CandidateWindow::refresh() {
    if (visible_) render();
}

bool CandidateWindow::pagePrev() {
    if (!model_.prevPage()) return false;
    hoverIdx_ = -1;
    render();
    return true;
}

bool CandidateWindow::pageNext() {
    if (!model_.nextPage()) return false;
    hoverIdx_ = -1;
    render();
    return true;
}

bool CandidateWindow::moveSel(int dcol, int drow) {
    if (!model_.moveSel(dcol, drow)) return false;
    render();
    return true;
}

bool CandidateWindow::toggleExpand() {
    model_.toggleExpand();
    rebuildPageStarts();       // 每页容量变了，页边界重算（仍停在当前高亮那批候选上）
    hoverIdx_ = -1;
    hoverKind_ = 0;
    render();
    return true;
}

// 排版核心：固定宽度等宽网格，长词按「刚好装得下的整格数」占位。
// 「中华人民共和国」实测 150px → 占 2 格（208px），占完剩下的格子继续给后面的候选；
// 本行剩余格数不够才换行，整行都放不下才独占一行。永远是整格跨，列位置逐像素对齐。
// 渲染（fill=true）与分页预计算（fill=false）共用这一份规则，保证不会分页丢候选。
int CandidateWindow::layoutCells(int start, int n, bool fill, MeasureFonts* mf) {
    const Metrics m = makeMetrics(fontScale_);
    const int slotW    = m.colW;             // 槽位宽（104 * s）
    const int gapL     = R(6 * m.s);
    const int numW     = R(16 * m.s);
    const int gapNum   = R(6 * m.s);
    const int padR     = R(8 * m.s);
    const int maxSlots = model_.cols();      // 一行 5 个槽位
    const int maxRows  = model_.rows();      // 折叠 2 行 / 展开 5 行

    // 测量和绘制用同一套 GDI 字面，量多少就画多少（见 gdiTextWidth 注释）。
    // dc 由调用方一次排版共用，避免每个候选都新建/销毁字体。
    int px = (int)std::lround((REAL)m.candPx);
    WCHAR face[LF_FACESIZE] = {};
    wcsncpy(face, candFaceName(), LF_FACESIZE - 1);

    int count = 0;
    int col = 0, row = 0;
    for (int i = 0; i < n; ++i) {
        const int gi = start + i;
        if (gi < 0 || gi >= (int)model_.items.size()) break;
        const Candidate& c = model_.items[gi];
        const bool bold = (gi == model_.sel);
        int textW = 0;
        if (mf && mf->dc && mf->reg) {
            textW = mf->width(bold, c.text);
        } else {
            textW = gdiTextWidth(face, px, bold, c.text);
        }
        const int need = gapL + numW + gapNum + textW + padR + R(2 * m.s);

        if (need > slotW) {
            int cells = (need + slotW - 1) / slotW;          // 向上取整
            if (cells > maxSlots) cells = maxSlots;          // 单行上限
            if (col + cells > maxSlots) { col = 0; ++row; }   // 本行剩余不够：换行
            if (row >= maxRows) break;
            if (fill) {
                cellIdx_[count] = i;
                cellX_[count]   = col * slotW;
                cellW_[count]   = cells * slotW;
                cellRow_[count] = row;
            }
            ++count;
            col += cells;
            if (col >= maxSlots) { col = 0; ++row; }
            continue;
        }

        if (row >= maxRows) break;
        if (fill) {
            cellIdx_[count] = i;
            cellX_[count]   = col * slotW;
            cellW_[count]   = slotW;
            cellRow_[count] = row;
        }
        ++count;
        if (++col >= maxSlots) { col = 0; ++row; }
    }
    return count;
}

// 按实际排版重算全部页起点，让页码总数准确、翻页不跳候选
void CandidateWindow::rebuildPageStarts() {
    auto& ps = model_.pageStarts;
    ps.clear();
    const int total = (int)model_.items.size();
    const int cap   = model_.pageSize();
    if (total <= 0) { ps.assign(1, 0); model_.page = 0; return; }
    // 整次分页预计算复用常驻 DC/字体，不再每次 show 重建 GDI 字体对象
    const Metrics m = makeMetrics(fontScale_);
    ensureMeasureFonts(m.candPx);
    MeasureFonts mf;
    mf.dc = measureDC_;
    mf.reg = getGdiFont(m.candPx, false);
    mf.bold = getGdiFont(m.candPx, true);

    int start = 0;
    while (start < total && (int)ps.size() < 200) {
        ps.push_back(start);
        int fit = layoutCells(start, std::min(cap, total - start), false, &mf);
        if (fit <= 0) fit = 1;                    // 防御：任何情况下都必须前进
        start += fit;
    }
    if (ps.empty()) ps.assign(1, 0);
    // 定位到「当前高亮所在的页」：翻页时 sel 就等于目标页起点，
    // 展开/折叠时也能停在用户正在看的那一批候选上，不会突然跳回最前面。
    int want = model_.sel;
    int p = 0;
    for (int k = (int)ps.size() - 1; k >= 0; --k) {
        if (want >= ps[k]) { p = k; break; }
    }
    model_.page = p;
    model_.clamp();
}

void CandidateWindow::computeLayout() {
    const Metrics m = makeMetrics(fontScale_);
    margin_ = m.margin;

    const int maxSlots = model_.cols();      // 一行 5 个槽位
    const int maxRows  = model_.rows();      // 折叠 2 行 / 展开 5 行
    const int slotW    = m.colW;
    const int start    = model_.pageStart();
    const int n        = model_.visibleCount();

    ensureMeasureFonts(m.candPx);
    MeasureFonts mf;
    mf.dc = measureDC_;
    mf.reg = getGdiFont(m.candPx, false);
    mf.bold = getGdiFont(m.candPx, true);
    layoutCount_ = layoutCells(start, n, true, &mf);
    model_.shownCount = layoutCount_;        // 回写：翻页按本页真实排入数推进

    // 行数按实际排入的候选决定：只有 3 个候选时不要留一大片空白
    int realRows = 1;
    if (layoutCount_ > 0) realRows = cellRow_[layoutCount_ - 1] + 1;
    if (realRows > maxRows) realRows = maxRows;

    cardW_ = m.padX * 2 + maxSlots * slotW;
    cardH_ = m.headerH + realRows * m.itemH + m.padB;
    winW_ = cardW_ + margin_ * 2;
    winH_ = cardH_ + margin_ * 2;

    // 屏幕工作区定位：默认贴光标下方；同屏内依次尝试上方、右侧、左侧。
    RECT wa = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    POINT pt = { anchorX_, (anchorTop_ + anchorBottom_) / 2 };
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    if (mon && GetMonitorInfoW(mon, &mi)) wa = mi.rcWork;

    const int gap = R(4 * m.s);
    int x = anchorX_;
    int y = anchorBottom_ + gap;

    if (userMoved_) {
        // 用户手动拖过：沿用拖后的位置，只做越界纠正
        x = cardX_;
        y = cardY_;
    } else {
        const bool fitsBelow = (anchorBottom_ + gap + cardH_ <= wa.bottom);
        const bool fitsAbove = (anchorTop_ - gap - cardH_ >= wa.top);
        if (fitsBelow) {
            x = anchorX_;
            y = anchorBottom_ + gap;
        } else if (fitsAbove) {
            x = anchorX_;
            y = anchorTop_ - gap - cardH_;
        } else {
            // 上下都放不下：右侧优先，其次左侧；垂直方向对齐光标中线
            y = anchorTop_ + (anchorBottom_ - anchorTop_ - cardH_) / 2;
            if (anchorX_ + gap + cardW_ <= wa.right) {
                x = anchorX_ + gap;
            } else if (anchorX_ - gap - cardW_ >= wa.left) {
                x = anchorX_ - gap - cardW_;
            } else {
                x = anchorX_;   // 四周都不够：贴光标左边界，后面统一裁剪
            }
        }
    }

    // 最终限制在当前显示器工作区，保证不越界、不跨屏
    if (x + cardW_ > wa.right) x = wa.right - cardW_;
    if (x < wa.left) x = wa.left;
    if (y + cardH_ > wa.bottom) y = wa.bottom - cardH_;
    if (y < wa.top) y = wa.top;
    cardX_ = x;
    cardY_ = y;

    cardRect_ = { 0, 0, cardW_, cardH_ };

    // 「更多 +」胶囊已移除：候选靠 < 1/N > 页码翻看，顶栏右侧只留翻页。
    moreRect_ = { 0, 0, 0, 0 };

    // 页码导航（靠最右）。候选窗上不放菜单按钮——设置入口统一放在系统菜单的「王的五笔设置」。
    prevRect_ = { 0, 0, 0, 0 };
    nextRect_ = { 0, 0, 0, 0 };
    if (model_.pageCount() > 1) {
        int box = m.navBox;
        int by = (m.headerH - box) / 2;
        int nextX = cardW_ - m.padX - box;
        nextRect_ = { nextX, by, nextX + box, by + box };
        // 页码文字宽度按实际位数算：固定 34px 时「4 / 14」会被裁成「4 / 1」
        const std::wstring pg = std::to_wstring(model_.page + 1) + L" / " +
                                std::to_wstring(model_.pageCount());
        int textW = (int)((double)pg.size() * (double)m.pagePx * 0.62) + R(8 * m.s);
        if (textW < m.navText) textW = m.navText;
        int prevX = nextX - textW - box;
        if (prevX < m.padX) prevX = m.padX;
        prevRect_ = { prevX, by, prevX + box, by + box };
    }
}

int CandidateWindow::hitTest(int x, int y, int& outIndex) const {
    outIndex = -1;
    POINT pt = { x - margin_, y - margin_ };
    if (model_.pageCount() > 1) {
        if (model_.page > 0 && PtInRect(&prevRect_, pt)) return 2;
        if (model_.page + 1 < model_.pageCount() && PtInRect(&nextRect_, pt)) return 3;
    }
    const Metrics m = makeMetrics(fontScale_);
    int relX = pt.x - m.padX;
    int relY = pt.y - m.headerH;
    if (relX < 0 || relY < 0) return 0;
    // 等宽网格，按 computeLayout 排好的格子逐个判定（格子→候选要经 cellIdx_ 反查）
    for (int k = 0; k < layoutCount_; ++k) {
        if (relX >= cellX_[k] && relX < cellX_[k] + cellW_[k] &&
            relY >= cellRow_[k] * m.itemH && relY < (cellRow_[k] + 1) * m.itemH) {
            outIndex = model_.pageStart() + cellIdx_[k];
            return 4;
        }
    }
    return 0;
}
void CandidateWindow::setHover(int kind, int idx) {
    if (hoverKind_ == kind && hoverIdx_ == idx) return;
    hoverKind_ = kind;
    hoverIdx_ = idx;
    if (visible_) render();
}

void CandidateWindow::onMouseMove(int x, int y) {
    if (dragging_) return;
    if (!tracking_) {
        TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd_, 0 };
        TrackMouseEvent(&tme);
        tracking_ = true;
    }
    int idx = -1;
    int kind = hitTest(x, y, idx);
    if (kind == 4) setHover(4, idx);
    else setHover(kind, -1);
}

// ================= 渲染缓存与热路径 =================
HFONT CandidateWindow::getGdiFont(int px, bool bold) {
    if (px < 8) px = 8;
    const int key = px * 2 + (bold ? 1 : 0);
    auto it = gdiFonts_.find(key);
    if (it != gdiFonts_.end()) return it->second;
    HFONT hf = CreateFontW(-px, 0, 0, 0, bold ? FW_BOLD : FW_MEDIUM,
                           FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                           candFaceName());
    gdiFonts_[key] = hf;
    return hf;
}

void CandidateWindow::ensureMeasureFonts(int candPx) {
    const std::wstring face = candFaceName();
    if (fontsScale_ != fontScale_ || fontsFace_ != face) {
        releaseGdiFonts();
        fontsScale_ = fontScale_;
        fontsFace_ = face;
    }
    if (!measureDC_) measureDC_ = CreateCompatibleDC(nullptr);
    getGdiFont(candPx, false);
    getGdiFont(candPx, true);
}

void CandidateWindow::releaseGdiFonts() {
    for (auto& kv : gdiFonts_) if (kv.second) DeleteObject(kv.second);
    gdiFonts_.clear();
    sprites_.clear();
}

bool CandidateWindow::ensureLayer(HDC screenDC) {
    if (layerDC_ && layerBits_ && layerW_ == winW_ && layerH_ == winH_) return true;
    releaseLayer();
    if (winW_ <= 0 || winH_ <= 0) return false;
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = winW_;
    bmi.bmiHeader.biHeight = -winH_;   // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        return false;
    }
    HDC dc = CreateCompatibleDC(screenDC);
    if (!dc) { DeleteObject(dib); return false; }
    layerOldBmp_ = SelectObject(dc, dib);
    layerDC_ = dc;
    layerBmp_ = dib;
    layerBits_ = bits;
    layerW_ = winW_;
    layerH_ = winH_;
    return true;
}

void CandidateWindow::releaseLayer() {
    if (layerDC_) {
        if (layerOldBmp_) SelectObject(layerDC_, layerOldBmp_);
        DeleteDC(layerDC_);
    }
    if (layerBmp_) DeleteObject(layerBmp_);
    layerDC_ = nullptr;
    layerBmp_ = nullptr;
    layerOldBmp_ = nullptr;
    layerBits_ = nullptr;
    layerW_ = layerH_ = 0;
    chrome_.clear();
    chromeW_ = chromeH_ = chromeCardW_ = chromeCardH_ = 0;
}

// 只画一次静态外观：柔和阴影 + 圆角卡片底 + 描边。之后每个按键直接 memcpy 复用。
void CandidateWindow::buildChrome() {
    const Metrics m = makeMetrics(fontScale_);
    const bool dark = chromeDark_;
    const Palette pal = makePalette(dark);
    const double s = m.s;
    Bitmap bmp(winW_, winH_, winW_ * 4, PixelFormat32bppPARGB, (BYTE*)layerBits_);
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeNone);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.SetTextContrast(6);
    g.SetCompositingQuality(CompositingQualityHighQuality);
    g.Clear(Color(0, 0, 0, 0));
    g.TranslateTransform((REAL)margin_, (REAL)margin_);

    for (int k = margin_; k >= 1; --k) {
        REAL grow = (REAL)k;
        RectF sr(-grow, -grow + 2.0f * (REAL)s, cardW_ + grow * 2, cardH_ + grow * 2);
        REAL rr = m.radius + grow * 0.7f;
        GraphicsPath sp;
        makeRoundRect(sp, sr, rr);
        int alpha = (int)(26.0 * (1.0 - (double)(k - 1) / std::max(1, margin_)));
        if (dark) alpha = (int)(40.0 * (1.0 - (double)(k - 1) / std::max(1, margin_)));
        SolidBrush sb(Color(std::max(1, alpha), pal.shadow.GetR(), pal.shadow.GetG(), pal.shadow.GetB()));
        g.FillPath(&sb, &sp);
    }
    fillRound(g, RectF(0, 0, (REAL)cardW_, (REAL)cardH_), (REAL)m.radius, pal.card);
    strokeRound(g, RectF(0.5f, 0.5f, (REAL)cardW_ - 1.0f, (REAL)cardH_ - 1.0f),
                (REAL)m.radius, pal.border, 1.0f);
}

void CandidateWindow::restoreCardAlpha() {
    if (!layerBits_ || chrome_.size() != (size_t)winW_ * (size_t)winH_ * 4) return;
    BYTE* work = (BYTE*)layerBits_;
    for (int y = margin_; y < margin_ + cardH_ && y < winH_; ++y) {
        size_t row = (size_t)y * (size_t)winW_ * 4;
        for (int x = margin_; x < margin_ + cardW_ && x < winW_; ++x) {
            size_t i = row + (size_t)x * 4;
            // 只补卡片内部不透明区域（chrome alpha=255）；圆角外的半透明阴影保持原样
            if (chrome_[i + 3] == 255) work[i + 3] = 255;
        }
    }
}

const CandidateWindow::Sprite& CandidateWindow::pillSprite(int w, int h, int radius, unsigned argb) {
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    std::wstring key = L"P|" + std::to_wstring(w) + L"|" + std::to_wstring(h) + L"|" +
                       std::to_wstring(radius) + L"|" + std::to_wstring((unsigned long long)argb);
    auto it = sprites_.find(key);
    if (it != sprites_.end()) return it->second;

    Sprite sp;
    sp.w = w; sp.h = h;
    sp.px.assign((size_t)w * (size_t)h * 4, 0);
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib && bits) {
        {
            Bitmap bmp(w, h, w * 4, PixelFormat32bppPARGB, (BYTE*)bits);
            Graphics g(&bmp);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(PixelOffsetModeNone);
            g.Clear(Color(0, 0, 0, 0));
            fillRound(g, RectF(0, 0, (REAL)w, (REAL)h), (REAL)radius, Color(argb));
        }
        std::memcpy(sp.px.data(), bits, sp.px.size());
    }
    if (dib) DeleteObject(dib);
    auto res = sprites_.emplace(key, std::move(sp));
    return res.first->second;
}

const CandidateWindow::Sprite& CandidateWindow::arrowSprite(bool left, int box, double scale, unsigned argb) {
    if (box < 1) box = 1;
    std::wstring key = L"A|" + std::to_wstring(left ? 1 : 0) + L"|" + std::to_wstring(box) + L"|" +
                       std::to_wstring((int)std::lround(scale * 1000.0)) + L"|" +
                       std::to_wstring((unsigned long long)argb);
    auto it = sprites_.find(key);
    if (it != sprites_.end()) return it->second;

    Sprite sp;
    sp.w = box; sp.h = box;
    sp.px.assign((size_t)box * (size_t)box * 4, 0);
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = box;
    bmi.bmiHeader.biHeight = -box;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib && bits) {
        {
            Bitmap bmp(box, box, box * 4, PixelFormat32bppPARGB, (BYTE*)bits);
            Graphics g(&bmp);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(PixelOffsetModeNone);
            g.Clear(Color(0, 0, 0, 0));
            drawChevron(g, RectF(0, 0, (REAL)box, (REAL)box), left, Color(argb), (REAL)scale);
        }
        std::memcpy(sp.px.data(), bits, sp.px.size());
    }
    if (dib) DeleteObject(dib);
    auto res = sprites_.emplace(key, std::move(sp));
    return res.first->second;
}

void CandidateWindow::blendSprite(const Sprite& sp, int x, int y) {
    if (!layerBits_ || sp.px.empty()) return;
    for (int j = 0; j < sp.h; ++j) {
        int dy = y + j;
        if (dy < 0 || dy >= winH_) continue;
        BYTE* dstRow = (BYTE*)layerBits_ + (size_t)dy * (size_t)winW_ * 4;
        const BYTE* srcRow = sp.px.data() + (size_t)j * (size_t)sp.w * 4;
        for (int i = 0; i < sp.w; ++i) {
            int dx = x + i;
            if (dx < 0 || dx >= winW_) continue;
            const BYTE* src = srcRow + (size_t)i * 4;
            BYTE a = src[3];
            if (a == 0) continue;
            BYTE* dst = dstRow + (size_t)dx * 4;
            if (a == 255) {
                dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = 255;
            } else {
                const int inv = 255 - a;
                dst[0] = (BYTE)std::min(255, (int)src[0] + (int)dst[0] * inv / 255);
                dst[1] = (BYTE)std::min(255, (int)src[1] + (int)dst[1] * inv / 255);
                dst[2] = (BYTE)std::min(255, (int)src[2] + (int)dst[2] * inv / 255);
                dst[3] = 255;
            }
        }
    }
}

void CandidateWindow::drawTextGdi(const std::wstring& t, HFONT hf, unsigned rgb, const RECT& rc, UINT align) {
    if (!layerDC_ || t.empty() || !hf) return;
    HGDIOBJ old = SelectObject(layerDC_, hf);
    SetBkMode(layerDC_, TRANSPARENT);
    SetTextColor(layerDC_, (COLORREF)rgb);
    RECT r = rc;
    DrawTextW(layerDC_, t.c_str(), (int)t.size(), &r,
              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | align);
    SelectObject(layerDC_, old);
}

void CandidateWindow::render() {
    if (!hwnd_ || !visible_) return;
    if (dragging_) return;   // 拖动中不重绘：UpdateLayeredWindow 会把窗口拉回旧坐标
    if (!ensureGdiplus()) return;
    computeLayout();
    const Metrics m = makeMetrics(fontScale_);
    const bool dark = (theme_ == 2) || (theme_ == 0 && systemUsesDarkTheme());
    const Palette pal = makePalette(dark);
    const double s = m.s;

    ensureMeasureFonts(m.candPx);
    HFONT hfCode     = getGdiFont(m.codePx, true);
    HFONT hfCand     = getGdiFont(m.candPx, false);
    HFONT hfCandBold = getGdiFont(m.candPx, true);
    HFONT hfNum      = getGdiFont(m.numPx, false);
    HFONT hfBadge    = getGdiFont(m.badgePx, false);
    HFONT hfPage     = getGdiFont(m.pagePx, false);

    HDC screenDC = GetDC(nullptr);
    if (!screenDC) return;
    if (!ensureLayer(screenDC)) { ReleaseDC(nullptr, screenDC); return; }

    const bool needChrome = chrome_.size() != (size_t)winW_ * (size_t)winH_ * 4 ||
                            chromeW_ != winW_ || chromeH_ != winH_ ||
                            chromeCardW_ != cardW_ || chromeCardH_ != cardH_ ||
                            chromeMargin_ != margin_ || chromeRadius_ != m.radius ||
                            chromeDark_ != dark || chromeScale_ != fontScale_;
    if (needChrome) {
        chromeDark_ = dark;
        chromeScale_ = fontScale_;
        buildChrome();
        chromeW_ = winW_; chromeH_ = winH_;
        chromeCardW_ = cardW_; chromeCardH_ = cardH_;
        chromeMargin_ = margin_; chromeRadius_ = m.radius;
        chrome_.assign((BYTE*)layerBits_, (BYTE*)layerBits_ + (size_t)winW_ * (size_t)winH_ * 4);
    } else {
        std::memcpy(layerBits_, chrome_.data(), chrome_.size());
    }

    auto rgbOf = [](const Color& c) -> unsigned {
        return (unsigned)(c.GetR() | (c.GetG() << 8) | (c.GetB() << 16));
    };
    auto drawText = [&](const std::wstring& t, HFONT hf, const Color& c,
                        const RectF& rc, UINT align) {
        RECT r = { (LONG)std::lround(rc.X) + margin_,
                   (LONG)std::lround(rc.Y) + margin_,
                   (LONG)std::lround(rc.X + rc.Width) + margin_,
                   (LONG)std::lround(rc.Y + rc.Height) + margin_ };
        drawTextGdi(t, hf, rgbOf(c), r, align);
    };

    // ---- 顶栏：编码 ----
    if (!code_.empty()) {
        std::wstring cw(code_.begin(), code_.end());
        drawText(cw, hfCode, pal.code,
                 RectF((REAL)m.padX, -1.0f * (REAL)s, 160.0f * (REAL)s, (REAL)m.headerH), DT_LEFT);
    }

    // ---- 页码导航 ----
    if (model_.pageCount() > 1) {
        auto drawArrowBox = [&](const RECT& rc, bool left, bool enabled, bool hovered) {
            int bx = margin_ + rc.left;
            int by = margin_ + rc.top;
            int bw = rc.right - rc.left;
            int bh = rc.bottom - rc.top;
            if (bw <= 0 || bh <= 0) return;
            if (hovered && enabled) {
                const Sprite& bg = pillSprite(bw, bh, R(m.navBox * 0.5), pal.arrowHoverBg.GetValue());
                blendSprite(bg, bx, by);
            }
            const unsigned argb = enabled ? pal.arrow.GetValue() : pal.arrowDisabled.GetValue();
            const Sprite& ar = arrowSprite(left, bw, s, argb);
            blendSprite(ar, bx, by);
        };
        drawArrowBox(prevRect_, true, model_.page > 0, hoverKind_ == 2);
        drawArrowBox(nextRect_, false, model_.page + 1 < model_.pageCount(), hoverKind_ == 3);

        std::wstring pg = std::to_wstring(model_.page + 1) + L" / " +
                          std::to_wstring(model_.pageCount());
        drawText(pg, hfPage, pal.pageText,
                 RectF((REAL)prevRect_.right, (REAL)prevRect_.top,
                       (REAL)(nextRect_.left - prevRect_.right),
                       (REAL)(prevRect_.bottom - prevRect_.top)), DT_CENTER);
    }

    // 顶栏分隔线
    if (model_.visibleCount() > 0) {
        RECT dr = { margin_ + m.padX, margin_ + m.headerH - 1,
                    margin_ + cardW_ - m.padX, margin_ + m.headerH };
        HBRUSH divBr = CreateSolidBrush((COLORREF)rgbOf(pal.border));
        if (divBr) {
            FillRect(layerDC_, &dr, divBr);
            DeleteObject(divBr);
        }
    }

    // ---- 候选词网格 ----
    const int n = layoutCount_;
    const int start = model_.pageStart();
    const REAL numW = 16.0f * (REAL)s;
    const REAL gapL = 6.0f * (REAL)s;
    const REAL gapNum = 6.0f * (REAL)s;
    const REAL padR = 8.0f * (REAL)s;

    for (int i = 0; i < n; ++i) {
        const int idx = cellIdx_[i];
        const int gi = start + idx;
        const int cellX = m.padX + cellX_[i];
        const int cellW = cellW_[i];
        const int cellY = m.headerH + cellRow_[i] * m.itemH;
        const Candidate& c = model_.items[gi];

        bool selected = (gi == model_.sel);
        bool hovered = (hoverKind_ == 4 && hoverIdx_ == gi);
        if (selected || hovered) {
            int sw = cellW - R(2 * s);
            int sh = m.itemH - R(4 * s);
            if (sw > 0 && sh > 0) {
                const Sprite& bg = pillSprite(sw, sh, R(8 * s),
                                              selected ? pal.selBg.GetValue() : pal.hoverBg.GetValue());
                blendSprite(bg, margin_ + cellX + R(1 * s), margin_ + cellY + R(2 * s));
            }
        }

        std::wstring num;
        if (idx < 9) num = std::to_wstring(idx + 1);
        else if (idx == 9) num = L"0";
        if (!num.empty()) {
            drawText(num, hfNum, selected ? pal.selIndex : pal.index,
                     RectF((REAL)cellX + gapL, (REAL)cellY, numW, (REAL)m.itemH), DT_RIGHT);
        }

        REAL wordX = (REAL)cellX + gapL + numW + gapNum;
        REAL wordW = (REAL)cellX + cellW - padR - wordX;
        Color wc = selected ? pal.selText : (c.custom ? pal.customText : pal.text);
        HFONT wf = selected ? hfCandBold : hfCand;
        RectF wr(wordX, (REAL)cellY, wordW, (REAL)m.itemH);

        bool showBadge = false;
        int textW = 0;
        const REAL badgeW = 15.0f * (REAL)s;
        const REAL badgeGap = 3.0f * (REAL)s;
        if (c.custom) {
            HGDIOBJ oldF = SelectObject(layerDC_, wf);
            SIZE sz = {};
            GetTextExtentPoint32W(layerDC_, c.text.c_str(), (int)c.text.size(), &sz);
            SelectObject(layerDC_, oldF);
            textW = sz.cx;
            showBadge = (REAL)textW + badgeGap + badgeW <= wordW + 1.0f;
        }
        drawText(c.text, wf, wc, wr, DT_LEFT);
        if (showBadge) {
            REAL bx = wordX + (REAL)textW + badgeGap;
            REAL bh = 15.0f * (REAL)s;
            REAL by = (REAL)cellY + ((REAL)m.itemH - bh) / 2.0f;
            const Sprite& bg = pillSprite(R(badgeW), R(bh), R(4 * s), pal.badgeBg.GetValue());
            blendSprite(bg, margin_ + R(bx), margin_ + R(by));
            drawText(L"新", hfBadge, selected ? pal.selText : pal.badgeText,
                     RectF(bx, by - 0.5f, badgeW, bh), DT_CENTER);
        }
    }

    restoreCardAlpha();

    POINT ptDst = { cardX_ - margin_, cardY_ - margin_ };
    SIZE sz = { winW_, winH_ };
    POINT ptSrc = { 0, 0 };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(hwnd_, screenDC, &ptDst, &sz, layerDC_, &ptSrc, 0, &bf, ULW_ALPHA);

    ReleaseDC(nullptr, screenDC);
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
}

LRESULT CALLBACK CandidateWindow::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    CandidateWindow* self = nullptr;
    if (msg == WM_CREATE) {
        self = (CandidateWindow*)((CREATESTRUCT*)lp)->lpCreateParams;
        SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)self);
    } else {
        self = (CandidateWindow*)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_MOUSEMOVE:
        self->onMouseMove((short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    case WM_MOUSELEAVE:
        self->tracking_ = false;
        self->setHover(0, -1);
        return 0;
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(lp);
        int y = (short)HIWORD(lp);
        int idx = -1;
        int kind = self->hitTest(x, y, idx);
        if (kind == 1) {
            self->toggleExpand();
        } else if (kind == 2) {
            self->pagePrev();
        } else if (kind == 3) {
            self->pageNext();
        } else if (kind == 4) {
            auto cb = self->onPick;
            if (cb) cb(idx);
        } else {
            // 顶栏（「王 + 编码」那一行）左键可拖动候选窗，行为对齐微软五笔
            const Metrics m = makeMetrics(self->fontScale_);
            int cx = x - self->margin_;
            int cy = y - self->margin_;
            if (cx >= 0 && cx < self->cardW_ && cy >= 0 && cy < m.headerH) {
                self->dragging_ = true;
                ReleaseCapture();
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            }
        }
        return 0;
    }
    case WM_EXITSIZEMOVE: {
        // 拖动结束：记住拖后的位置，本次输入会话内不再跟着光标跳回去
        self->dragging_ = false;
        RECT r = { 0, 0, 0, 0 };
        if (GetWindowRect(hwnd, &r)) {
            int nx = r.left + self->margin_;
            int ny = r.top  + self->margin_;
            if (nx != self->cardX_ || ny != self->cardY_) {
                self->cardX_ = nx;
                self->cardY_ = ny;
                self->userMoved_ = true;
            }
        }
        self->render();
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (delta > 0) self->pagePrev(); else if (delta < 0) self->pageNext();
        return 0;
    }
    // 右键不弹菜单，候选窗上也不再放菜单按钮：
    // 设置入口统一走系统菜单里的「王的五笔设置」（开始菜单/桌面快捷方式 + 系统的语言选项）。
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}
