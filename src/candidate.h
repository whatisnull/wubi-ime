#pragma once
#include "common.h"
#include <functional>
#include <map>
#include <string>
#include <vector>

// ---------- 候选列表状态模型（与绘制解耦，便于单元测试） ----------
// 每行 5 个；折叠每页 2 行(10 个)，展开每页 5 行(25 个)；最多保留 50 个候选。
struct CandidateModel {
    std::vector<Candidate> items;
    int  sel      = 0;      // 全局选中下标
    int  page     = 0;      // 当前页（0 起）
    bool expanded = false;

    // 每页起始的全局下标。不能再用 page * pageSize 推算：
    // 长词占两格时一页只排得下 9 个，按格数算会把中间那个候选永久跳过。
    std::vector<int> pageStarts = { 0 };
    // 当前页实际排入了几个（渲染时回写，翻页按它推进；0 表示未算过）
    int  shownCount = 0;

    void reset(const std::vector<Candidate>& newItems, int selIdx = 0);

    int  cols() const { return CAND_COLS; }
    int  rows() const { return expanded ? CAND_ROWS_EXPANDED : CAND_ROWS_COLLAPSED; }
    int  pageSize() const { return cols() * rows(); }
    int  pageCount() const { return pageStarts.empty() ? 1 : (int)pageStarts.size(); }
    int  pageStart() const {
        return (page >= 0 && page < (int)pageStarts.size()) ? pageStarts[page] : 0;
    }
    int  visibleCount() const {
        int n = (int)items.size() - pageStart();
        return n < 0 ? 0 : (n > pageSize() ? pageSize() : n);
    }
    bool canExpand() const { return (int)items.size() > CAND_COLLAPSED_MAX; }
    bool canPage() const { return pageCount() > 1; }
    int  currentIndex() const { return sel; }

    void clamp();
    bool toggleExpand();
    bool nextPage();
    bool prevPage();
    bool moveSel(int dcol, int drow);   // 网格移动（自动翻页）
    bool pickSlot(int slot);            // 选择当前页第 slot 个（0 起），成功返回 true
};

struct MeasureFonts;

// ---------- 现代候选窗口（GDI+ 分层窗口：抗锯齿圆角、阴影、DPI 自适应、深浅主题） ----------
class CandidateWindow {
public:
    CandidateWindow();
    ~CandidateWindow();

    bool create(HINSTANCE hInst);
    void destroy();

    // 外观设置（scale 为字号倍率 1.0 标准；theme 0=跟随系统 1=浅色 2=深色）
    void setSettings(double fontScale, int theme);

    // 显示候选（caretTop/caretBottom 为文本光标矩形的上下沿）。
    // 同一个编码重复调用时保留用户当前的页码与展开状态；编码变了才回到折叠第 1 页。
    // 返回 true 表示「同一编码的刷新」，调用方据此决定是否覆盖选中位置。
    bool show(int x, int caretTop, int caretBottom, const std::string& code,
              const std::vector<Candidate>& items);
    // 光标矩形稍后才拿到（异步编辑会话）：更新锚点并在未手动拖动时重新贴光标定位
    void updateAnchor(int x, int caretTop, int caretBottom);

    void hide();
    void refresh();                 // 设置/主题变化后重绘
    bool isVisible() const { return visible_; }

    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    // 点击候选词时回调（参数为全局候选下标，0 起）
    std::function<void(int)> onPick;

    // 键盘/鼠标交互（操作 model）
    CandidateModel&       model()       { return model_; }
    const CandidateModel& model() const { return model_; }
    bool pagePrev();
    bool pageNext();
    bool moveSel(int dcol, int drow);
    bool toggleExpand();
    int  currentIndex() const { return model_.currentIndex(); }
    int  pageStart()    const { return model_.pageStart(); }
    int  itemsCount()   const { return (int)model_.items.size(); }
    int  pageCount()    const { return model_.pageCount(); }

    // 供自检程序定位按钮（窗口客户区坐标）
    RECT moreButtonRect() const;
    int  shadowMargin() const { return margin_; }

private:
    void render();
    void computeLayout();
    // ---- 渲染资源缓存（按每键热路径优化）----
    // 候选窗每按一个键都会重画：背景阴影/圆角/描边用 GDI+ 预渲染一次并缓存，
    // 之后每键只做 memcpy + GDI 画字 + UpdateLayeredWindow，避免每键重建字体/阴影。
    struct Sprite { int w = 0, h = 0; std::vector<BYTE> px; };
    HDC    measureDC_ = nullptr;
    std::map<int, HFONT> gdiFonts_;
    double fontsScale_ = -1.0;
    std::wstring fontsFace_;
    HFONT  getGdiFont(int px, bool bold);
    void   ensureMeasureFonts(int candPx);
    void   releaseGdiFonts();

    HDC     layerDC_ = nullptr;
    HBITMAP layerBmp_ = nullptr;
    HGDIOBJ layerOldBmp_ = nullptr;
    void*   layerBits_ = nullptr;
    int     layerW_ = 0, layerH_ = 0;
    bool    ensureLayer(HDC screenDC);
    void    releaseLayer();

    std::vector<BYTE> chrome_;
    int  chromeW_ = 0, chromeH_ = 0, chromeCardW_ = 0, chromeCardH_ = 0;
    int  chromeMargin_ = 0, chromeRadius_ = 0;
    bool chromeDark_ = false;
    double chromeScale_ = 0.0;
    void buildChrome();
    void restoreCardAlpha();

    std::map<std::wstring, Sprite> sprites_;
    const Sprite& pillSprite(int w, int h, int radius, unsigned argb);
    const Sprite& arrowSprite(bool left, int box, double scale, unsigned argb);
    void blendSprite(const Sprite& sp, int x, int y);
    void drawTextGdi(const std::wstring& t, HFONT hf, unsigned rgb, const RECT& rc, UINT align);
    // 排版核心：从 start 开始最多排 n 个候选，返回实际排入几个。
    // fill=true 时填充 cellIdx_/cellX_/cellW_/cellRow_（渲染用）；
    // fill=false 时只数个数（分页预计算用）。两条路径必须共用同一套规则，
    // 否则会出现「渲染只放 9 个、分页却按 10 个切」而丢候选。
    int  layoutCells(int start, int n, bool fill, MeasureFonts* mf);
    void rebuildPageStarts();                        // 按实际排版重算所有页起点
    int  hitTest(int x, int y, int& outIndex) const;  // 2=上一页 3=下一页 4=候选 0=无
    void onMouseMove(int x, int y);
    void setHover(int kind, int idx);

    HINSTANCE      hInst_ = nullptr;
    HWND           hwnd_  = nullptr;
    CandidateModel model_;
    std::string    code_;

    // 锚点（屏幕坐标）：候选窗出现在光标下方，放不下时翻到光标上方
    int  anchorX_ = 0, anchorTop_ = 0, anchorBottom_ = 0;
    int  cardX_ = 0, cardY_ = 0, cardW_ = 0, cardH_ = 0;
    int  winW_ = 0, winH_ = 0, margin_ = 0;
    RECT moreRect_ = {}, prevRect_ = {}, nextRect_ = {};   // 卡片内部坐标
    RECT cardRect_ = {};                                   // 卡片内部坐标

    int  hoverKind_ = 0;   // 0 无 1 更多 2 上一页 3 下一页 4 候选
    int  hoverIdx_  = -1;

    // 卡片宽度钉死（CAND_COLS 个等宽槽位），候选一律一格一个、绝不跨格，
    // 保证两行的列位置严格对齐。一格放不下完整文字的候选本页不排它（不截断）。
    int  cellIdx_[CAND_EXPANDED_MAX] = {};  // 该格对应的候选在页内的索引
    int  cellX_[CAND_EXPANDED_MAX] = {};    // 格子左边界（相对 padX）
    int  cellW_[CAND_EXPANDED_MAX] = {};    // 格子宽度（恒等于一个槽位）
    int  cellRow_[CAND_EXPANDED_MAX] = {};  // 所在行
    int  layoutCount_ = 0;                  // 本页实际排入的格数（放不下的候选会跳过）
    bool tracking_  = false;
    bool visible_   = false;
    bool userMoved_ = false;  // 用户手动拖过位置：本次输入会话内保持，不再跟光标
    bool dragging_  = false;  // 正在拖动（拖动期间禁止重绘，否则窗口被拉回原位）
    double fontScale_ = 1.0;
    int    theme_     = 0;
};
