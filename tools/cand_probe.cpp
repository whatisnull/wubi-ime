// 候选窗 UI 自检 + 截图：
// 1) CandidateModel 分页/展开/方向键/选词槽位单元测试；2) settings.ini 读写；
// 3) GDI+ 分层候选窗渲染、点击「更多 +」/点击候选命中测试；
// 4) 在模拟记事本背景窗上合成截图（浅色折叠 / 浅色展开 / 深色 / 大字号）。
#include "pch.h"
#include "../src/candidate.h"
#include "../src/settings.h"
#include <cstdio>
#include <string>
#include <vector>
#include <gdiplus.h>

using namespace Gdiplus;

static int g_pass = 0, g_fail = 0;
static void check(const char* name, bool ok, const std::wstring& detail = L"") {
    if (ok) { ++g_pass; printf("[OK]   %s\n", name); }
    else {
        ++g_fail;
        printf("[FAIL] %s", name);
        if (!detail.empty()) {
            int n = WideCharToMultiByte(CP_UTF8, 0, detail.c_str(), -1, nullptr, 0, nullptr, nullptr);
            std::string u(n > 0 ? n - 1 : 0, '\0');
            if (n > 1) WideCharToMultiByte(CP_UTF8, 0, detail.c_str(), -1, &u[0], n, nullptr, nullptr);
            printf("  (%s)", u.c_str());
        }
        printf("\n");
    }
}

static RECT g_bgRect = {};
static HWND g_bgHwnd = nullptr;

static void saveScreenBmp(const wchar_t* path) {
    int w = g_bgRect.right - g_bgRect.left;
    int h = g_bgRect.bottom - g_bgRect.top;
    HDC sdc = GetDC(nullptr);
    HDC mdc = CreateCompatibleDC(sdc);
    HBITMAP bmp = CreateCompatibleBitmap(sdc, w, h);
    HGDIOBJ old = SelectObject(mdc, bmp);
    BitBlt(mdc, 0, 0, w, h, sdc, g_bgRect.left, g_bgRect.top, SRCCOPY);
    SelectObject(mdc, old);

    BITMAPINFOHEADER bi = {};
    bi.biSize = sizeof(bi);
    bi.biWidth = w;
    bi.biHeight = -h;
    bi.biPlanes = 1;
    bi.biBitCount = 32;
    bi.biCompression = BI_RGB;
    std::vector<BYTE> buf((size_t)w * h * 4);
    GetDIBits(mdc, bmp, 0, h, buf.data(), (BITMAPINFO*)&bi, 0);
    DeleteObject(bmp);
    DeleteDC(mdc);
    ReleaseDC(nullptr, sdc);

    FILE* f = _wfopen(path, L"wb");
    if (!f) return;
    BITMAPFILEHEADER fh = {};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(bi);
    fh.bfSize = fh.bfOffBits + (DWORD)buf.size();
    fwrite(&fh, sizeof(fh), 1, f);
    fwrite(&bi, sizeof(bi), 1, f);
    fwrite(buf.data(), 1, buf.size(), f);
    fclose(f);
}

static void paintBackdrop(HDC hdc, int W, int H, const std::wstring& preedit) {
    HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
    RECT rc = { 0, 0, W, H };
    FillRect(hdc, &rc, white);
    DeleteObject(white);

    SetBkMode(hdc, TRANSPARENT);
    HFONT fTitle = CreateFontW(-28, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei");
    HFONT fBody = CreateFontW(-18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei");
    HFONT fSmall = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei");

    auto text = [&](HFONT f, COLORREF col, int x, int y, const wchar_t* s) {
        HFONT old = (HFONT)SelectObject(hdc, f);
        SetTextColor(hdc, col);
        RECT r = { x, y, W - 30, y + 60 };
        DrawTextW(hdc, s, -1, &r, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(hdc, old);
    };

    text(fSmall, RGB(120, 130, 145), 40, 26, L"记事本  ·  五笔86 自研版输入预览");
    HPEN sep = CreatePen(PS_SOLID, 1, RGB(228, 233, 240));
    HGDIOBJ oldPen = SelectObject(hdc, sep);
    MoveToEx(hdc, 40, 58, nullptr);
    LineTo(hdc, W - 40, 58);
    SelectObject(hdc, oldPen);
    DeleteObject(sep);

    text(fTitle, RGB(22, 30, 44), 40, 78, L"五笔86 自研版");
    text(fBody, RGB(80, 90, 106), 40, 130, L"在任意应用中直接输入编码，编码会以蓝色下划线显示在光标处：");

    // 预编辑编码（模拟 TSF composition：蓝色文字 + 蓝色下划线）
    int px = 40, py = 172;
    text(fBody, RGB(37, 99, 235), px, py, preedit.c_str());
    SIZE sz = {};
    HGDIOBJ oldF = SelectObject(hdc, fBody);
    GetTextExtentPoint32W(hdc, preedit.c_str(), (int)preedit.size(), &sz);
    SelectObject(hdc, oldF);
    HPEN underline = CreatePen(PS_SOLID, 2, RGB(37, 99, 235));
    oldPen = SelectObject(hdc, underline);
    MoveToEx(hdc, px, py + 28, nullptr);
    LineTo(hdc, px + sz.cx, py + 28);
    SelectObject(hdc, oldPen);
    DeleteObject(underline);

    text(fSmall, RGB(140, 150, 164), 40, 420, L"空格上屏首选  ·  1~9 数字选词  ·  0 选第 10 个  ·  方向键移动高亮  ·  PgUp/PgDn 或 -/= 翻页");
    text(fSmall, RGB(140, 150, 164), 40, 452, L"点「更多 +」展开更多候选，鼠标点选候选词直接上屏；常用词会随使用自动前移。");

    DeleteObject(fTitle);
    DeleteObject(fBody);
    DeleteObject(fSmall);
}

static LRESULT CALLBACK bgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        HGDIOBJ old = SelectObject(mem, bmp);
        paintBackdrop(mem, rc.right, rc.bottom, L"khlg");
        BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    setvbuf(stdout, nullptr, _IONBF, 0);

    // ---------- CandidateModel ----------
    CandidateModel m;
    std::vector<Candidate> items30, items8, items41, items60;
    for (int i = 0; i < 30; ++i) items30.push_back({ L"词" + std::to_wstring(i + 1), 100.0 - i, i == 3 });
    for (int i = 0; i < 8; ++i) items8.push_back({ L"少" + std::to_wstring(i + 1), 100.0 - i, false });
    for (int i = 0; i < 41; ++i) items41.push_back({ L"多" + std::to_wstring(i + 1), 200.0 - i, false });
    for (int i = 0; i < 60; ++i) items60.push_back({ L"满" + std::to_wstring(i + 1), 300.0 - i, false });

    m.reset(items30);
    check("模型：30 条折叠每页 10 个 / 共 3 页 / 可展开",
          m.pageSize() == 10 && m.pageCount() == 3 && m.visibleCount() == 10 &&
          m.sel == 0 && m.page == 0 && !m.expanded && m.canExpand());
    check("模型：自造新词标记保留", m.items[3].custom && !m.items[2].custom);

    m.reset(items8);
    check("模型：8 条只有 1 页且不可展开",
          m.pageSize() == 10 && m.pageCount() == 1 && !m.canExpand() && !m.canPage());

    m.reset(items41);
    check("模型：41 条折叠 5 页", m.pageCount() == 5 && m.canPage());
    m.nextPage();
    check("模型：下一页后选中页首第 11 个",
          m.page == 1 && m.sel == 10 && m.pageStart() == 10 && m.visibleCount() == 10);
    m.nextPage(); m.nextPage(); m.nextPage();
    check("模型：翻到最后一页（第 5 页仅 1 个）",
          m.page == 4 && m.sel == 40 && m.visibleCount() == 1 && !m.nextPage());
    m.prevPage();
    check("模型：上一页回到第 4 页页首", m.page == 3 && m.sel == 30 && m.visibleCount() == 10);

    m.reset(items41);
    m.sel = 12; m.page = 1;
    m.toggleExpand();
    check("模型：展开后每页 25 个 / 2 页，选中项保持可见",
          m.expanded && m.pageSize() == 25 && m.pageCount() == 2 && m.page == 0 && m.sel == 12);
    m.toggleExpand();
    check("模型：收起后回到每页 10 个并回到选中项所在页",
          !m.expanded && m.pageSize() == 10 && m.page == 1 && m.sel == 12);

    m.reset(items41);
    m.page = 1; m.sel = 10;   // 第 2 页页首
    m.moveSel(-1, 0);
    check("模型：方向键跨页回退（第 11 个 -> 第 10 个，翻回第 1 页）",
          m.sel == 9 && m.page == 0);
    m.moveSel(0, 1);
    check("模型：方向键下移一行（+5）并进入第 2 页", m.sel == 14 && m.page == 1);
    m.moveSel(0, -1);
    check("模型：方向键上移一行（-5）并回到第 1 页", m.sel == 9 && m.page == 0);
    m.reset(items30);
    check("模型：第 1 个继续左移保持不动", !m.moveSel(-1, 0) && m.sel == 0);
    check("模型：pickSlot(9) 选中第 10 个", m.pickSlot(9) && m.sel == 9);
    check("模型：pickSlot 越界返回 false", !m.pickSlot(10) && !m.pickSlot(-1));

    m.reset(items60);
    check("模型：候选过多截断到 50 条", m.items.size() == 50 && m.pageCount() == 5);

    // ---------- settings.ini ----------
    {
        std::wstring dir = L"tools\\_ui_tmp";
        CreateDirectoryW(dir.c_str(), nullptr);
        std::wstring ini = dir + L"\\settings.ini";
        UiSettings s;
        s.fontScale = 1.3;
        s.theme = 2;
        bool saved = saveUiSettings(ini, s);
        UiSettings back = loadUiSettings(ini);
        check("设置：settings.ini 写入与读回（130% / 深色）",
              saved && back.fontScale > 1.29 && back.fontScale < 1.31 && back.theme == 2);
        UiSettings bad;
        bad.fontScale = 9.0;
        bad.theme = 99;
        saveUiSettings(ini, bad);
        UiSettings clamped = loadUiSettings(ini);
        check("设置：倍率夹在 160%，未知主题回退跟随系统",
              clamped.fontScale > 1.59 && clamped.fontScale < 1.61 && clamped.theme == 0);
        DeleteFileW(ini.c_str());
        RemoveDirectoryW(dir.c_str());
    }

    // ---------- 窗口渲染与鼠标命中 ----------
    GdiplusStartupInput gi;
    ULONG_PTR token = 0;
    GdiplusStartup(&token, &gi, nullptr);

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = bgProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"WubiUiPreviewBackdrop";
    RegisterClassExW(&wc);
    DWORD bgStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    RECT brc = { 0, 0, 900, 520 };
    AdjustWindowRectEx(&brc, bgStyle, FALSE, WS_EX_TOPMOST);
    g_bgHwnd = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"记事本 · 五笔86 输入预览", bgStyle,
                               40, 40, brc.right - brc.left, brc.bottom - brc.top,
                               nullptr, nullptr, hInst, nullptr);
    ShowWindow(g_bgHwnd, SW_SHOW);
    UpdateWindow(g_bgHwnd);
    RECT crc;
    GetClientRect(g_bgHwnd, &crc);
    POINT org = { 0, 0 };
    ClientToScreen(g_bgHwnd, &org);
    g_bgRect = { org.x, org.y, org.x + crc.right, org.y + crc.bottom };
    Sleep(150);

    POINT clientOrigin = { 0, 0 };
    ClientToScreen(g_bgHwnd, &clientOrigin);
    // 预编辑位置与 paintBackdrop 中一致：客户区 (36,168)，编码 4 个字符约 40px 宽
    int caretX = clientOrigin.x + 40 + 44;
    int caretTop = clientOrigin.y + 168;
    int caretBottom = clientOrigin.y + 168 + 28;

    CandidateWindow cw;
    check("候选窗：创建成功", cw.create(hInst));
    std::vector<Candidate> candItems;
    const wchar_t* words[] = {
        L"中国", L"跨国", L"跑车", L"中", L"国", L"人", L"人民", L"民国",
        L"中华", L"华人", L"国家", L"家国", L"国庆", L"庆祝", L"祝词",
        L"词汇", L"汇合", L"合同", L"同学", L"学习", L"习惯", L"惯例", L"例子",
        L"子女", L"女儿", L"儿子", L"子孙", L"孙子", L"士兵", L"兵马"
    };
    for (int i = 0; i < 30; ++i) candItems.push_back({ words[i], 100.0 - i, i == 5 });
    int picked = -1;
    cw.onPick = [&](int idx) { picked = idx; };

    // 浅色折叠
    cw.setSettings(1.0, 1);
    cw.show(caretX, caretTop, caretBottom, "khlg", candItems);
    Sleep(350);
    saveScreenBmp(L"tools/shot_light_collapsed.bmp");
    check("候选窗：折叠显示 10 个", cw.model().visibleCount() == 10 && !cw.model().expanded);

    // 鼠标点击「更多 +」
    RECT mr = cw.moreButtonRect();
    HWND candHwnd = FindWindowW(L"WubiCandidateWindow", nullptr);
    POINT mp = { mr.left + (mr.right - mr.left) / 2, mr.top + (mr.bottom - mr.top) / 2 };
    ScreenToClient(candHwnd, &mp);
    SendMessageW(candHwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(mp.x, mp.y));
    Sleep(350);
    saveScreenBmp(L"tools/shot_light_expanded.bmp");
    check("候选窗：点击「更多 +」展开为每页 25 个",
          cw.model().expanded && cw.model().visibleCount() == 25);

    // 鼠标点击第 2 个候选（展开状态：行 0 列 1）
    // 位置：卡片内 (padX + colW + colW/2, headerH + itemH/2) + margin
    {
        double scale = 1.0;
        HDC dc = GetDC(nullptr);
        int dpi = GetDeviceCaps(dc, LOGPIXELSX);
        ReleaseDC(nullptr, dc);
        scale = dpi / 96.0;
        int margin = (int)(12 * scale + 0.5);
        int lx = margin + (int)((12 + 104 + 52) * scale + 0.5);
        int ly = margin + (int)((36 + 18) * scale + 0.5);
        SendMessageW(candHwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(lx, ly));
        check("候选窗：点击候选命中第 2 项（索引 1）", picked == 1, L"picked=" + std::to_wstring(picked));
    }

    // 浅色收起态再展示，用于深色/大字号截图
    cw.setSettings(1.0, 2);
    cw.show(caretX, caretTop, caretBottom, "khlg", candItems);
    Sleep(350);
    saveScreenBmp(L"tools/shot_dark_collapsed.bmp");

    // 翻页交互：41 条 -> 5 页
    std::vector<Candidate> pageItems;
    for (int i = 0; i < 41; ++i) pageItems.push_back({ L"候" + std::to_wstring(i + 1), 100.0 - i, false });
    cw.setSettings(1.0, 1);
    cw.show(caretX, caretTop, caretBottom, "cccc", pageItems);
    bool okPage = cw.pageNext() && cw.model().page == 1 && cw.pageStart() == 10;
    okPage = okPage && cw.pagePrev() && cw.model().page == 0;
    check("候选窗：翻页按钮/翻页键切换页并重置页首高亮", okPage);

    cw.setSettings(1.3, 1);
    cw.show(caretX, caretTop, caretBottom, "khlg", candItems);
    Sleep(350);
    saveScreenBmp(L"tools/shot_large_collapsed.bmp");
    check("候选窗：130% 字号设置生效不崩溃", cw.isVisible());

    cw.destroy();
    DestroyWindow(g_bgHwnd);
    GdiplusShutdown(token);

    printf("\n=== ui_test: %d passed, %d failed ===\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
