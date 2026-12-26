#pragma once
// ============================================================================
// macOS 兼容垫片 —— 仅用于让 src/ 里与平台无关的共享逻辑（词库/排序/学习/
// 按键状态机）在 macOS 上原样编译，**不参与 Windows 构建**。
//
// 设计约束（必须遵守，否则词库索引会和 Windows 版不一致）：
//   1. macOS 的 wchar_t 是 4 字节（UTF-32），Windows 是 2 字节（UTF-16）。
//      本垫片故意让 utf8<->wchar 转换**模拟 Windows 的 UTF-16 语义**：
//      非 BMP 码点（词库里 185 个 emoji 词条）在这里拆成代理对存储，
//      与 Windows 侧的内存表示逐字节等价，于是查词/判重/用户词典全部一致。
//   2. 只在真正需要上屏/显示时才把代理对合并回单个码点（UI 层负责）。
//   3. 不追求 Win32 完整性：只实现共享逻辑实际用到的符号。
// ============================================================================

#ifndef WUBI_MACOS_COMPAT_WINDOWS_H
#define WUBI_MACOS_COMPAT_WINDOWS_H

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <chrono>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

// ---------------- 基础类型 ----------------
typedef uint8_t   BYTE;
typedef uint16_t  WORD;
typedef uint32_t  DWORD;
typedef int32_t   LONG;
typedef uint32_t  ULONG;
typedef uintptr_t ULONG_PTR;
#ifndef __OBJC__
// Objective-C 的运行时已经定义了 BOOL（signed char），.mm 文件里不能重复定义
typedef int32_t   BOOL;
#endif
typedef unsigned int UINT;
typedef wchar_t   WCHAR;
typedef wchar_t*  LPWSTR;
typedef const wchar_t* LPCWSTR;
typedef char*     LPSTR;
typedef const char* LPCSTR;

#ifndef TRUE
#define TRUE  1
#endif
#ifndef FALSE
#define FALSE 0
#endif

#ifndef CP_UTF8
#define CP_UTF8 65001
#endif
#ifndef MB_ERR_INVALID_CHARS
#define MB_ERR_INVALID_CHARS 0x00000008
#endif
#ifndef WC_ERR_INVALID_CHARS
#define WC_ERR_INVALID_CHARS 0x00000080
#endif

// ---------------- COM 外壳类型（仅为了让 common.h 的 static const 能编译） ----------------
// macOS 侧不使用这些 GUID（IMK 用 bundle id，不走 COM 注册）。
typedef struct _GUID {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
} GUID;
typedef GUID CLSID;
typedef uint16_t LANGID;

// ---------------- 按键虚拟码（与 Win32 数值完全一致） ----------------
// 必须一字不差地照抄 Win32 的取值：引擎状态机（core.cpp）里的 punctFor /
// isWubiLetter 等逻辑按这些常量分支，数值错了标点和简码行为就会变。
#define VK_BACK     0x08
#define VK_TAB      0x09
#define VK_RETURN   0x0D
#define VK_SHIFT    0x10
#define VK_CONTROL  0x11
#define VK_MENU     0x12
#define VK_CAPITAL  0x14
#define VK_ESCAPE   0x1B
#define VK_SPACE    0x20
#define VK_PRIOR    0x21
#define VK_NEXT     0x22
#define VK_LEFT     0x25
#define VK_UP       0x26
#define VK_RIGHT    0x27
#define VK_DOWN     0x28
#define VK_LWIN     0x5B
#define VK_RWIN     0x5C
#define VK_APPS     0x5D
#define VK_NUMLOCK  0x90
#define VK_SCROLL   0x91
#define VK_LSHIFT   0xA0
#define VK_RSHIFT   0xA1
#define VK_LCONTROL 0xA2
#define VK_RCONTROL 0xA3
#define VK_LMENU    0xA4
#define VK_RMENU    0xA5
#define VK_OEM_1    0xBA
#define VK_OEM_PLUS 0xBB
#define VK_OEM_COMMA 0xBC
#define VK_OEM_MINUS 0xBD
#define VK_OEM_PERIOD 0xBE
#define VK_OEM_2    0xBF
#define VK_OEM_3    0xC0
#define VK_OEM_4    0xDB
#define VK_OEM_5    0xDC
#define VK_OEM_6    0xDD
#define VK_OEM_7    0xDE
#define VK_OEM_8    0xDF
#define VK_PROCESSKEY 0xE5
#define VK_PACKET   0xE7

// ---------------- UTF-8 <-> 宽字符（模拟 Windows UTF-16 语义） ----------------

namespace wubi_compat {

// 4 字节 UTF-8 序列 -> 代理对（与 Windows 的 wchar_t 表示完全一致）
inline void pushCodePoint(std::wstring& out, unsigned cpv) {
    if (cpv > 0xFFFFu) {
        cpv -= 0x10000u;
        out.push_back((wchar_t)(0xD800u + (cpv >> 10)));
        out.push_back((wchar_t)(0xDC00u + (cpv & 0x3FFu)));
    } else {
        out.push_back((wchar_t)cpv);
    }
}

// 把代理对还原成码点；不是代理对则原样返回。
// outLen: 1 = 单码点，2 = 消耗了两个 wchar_t
inline unsigned peekCodePoint(const wchar_t* w, size_t n, size_t i, int& outLen) {
    outLen = 1;
    unsigned c = (unsigned)w[i];
    if (c >= 0xD800u && c <= 0xDBFFu && i + 1 < n) {
        unsigned lo = (unsigned)w[i + 1];
        if (lo >= 0xDC00u && lo <= 0xDFFFu) {
            outLen = 2;
            return 0x10000u + ((c - 0xD800u) << 10) + (lo - 0xDC00u);
        }
    }
    return c;
}

inline std::wstring utf8ToUtf16(const char* src, size_t n) {
    std::wstring out;
    out.reserve(n);
    size_t i = 0;
    while (i < n) {
        unsigned char c = (unsigned char)src[i];
        unsigned cpv = 0;
        size_t adv = 1;
        if (c < 0x80) {
            cpv = c;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < n) {
            cpv = ((unsigned)(c & 0x1Fu) << 6) | ((unsigned char)src[i + 1] & 0x3Fu);
            adv = 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < n) {
            cpv = ((unsigned)(c & 0x0Fu) << 12) |
                  (((unsigned char)src[i + 1] & 0x3Fu) << 6) |
                  ((unsigned char)src[i + 2] & 0x3Fu);
            adv = 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < n) {
            cpv = ((unsigned)(c & 0x07u) << 18) |
                  (((unsigned char)src[i + 1] & 0x3Fu) << 12) |
                  (((unsigned char)src[i + 2] & 0x3Fu) << 6) |
                  ((unsigned char)src[i + 3] & 0x3Fu);
            adv = 4;
        } else {
            ++i;   // 非法字节跳过（与 dict.cpp 的 appendUtf8 一致）
            continue;
        }
        i += adv;
        pushCodePoint(out, cpv);
    }
    return out;
}

inline std::string utf16ToUtf8(const wchar_t* src, size_t n) {
    std::string out;
    out.reserve(n);
    size_t i = 0;
    while (i < n) {
        int adv = 1;
        unsigned cpv = peekCodePoint(src, n, i, adv);
        i += (size_t)adv;
        if (cpv < 0x80) {
            out.push_back((char)cpv);
        } else if (cpv < 0x800) {
            out.push_back((char)(0xC0 | (cpv >> 6)));
            out.push_back((char)(0x80 | (cpv & 0x3F)));
        } else if (cpv < 0x10000) {
            out.push_back((char)(0xE0 | (cpv >> 12)));
            out.push_back((char)(0x80 | ((cpv >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cpv & 0x3F)));
        } else {
            out.push_back((char)(0xF0 | (cpv >> 18)));
            out.push_back((char)(0x80 | ((cpv >> 12) & 0x3F)));
            out.push_back((char)(0x80 | ((cpv >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cpv & 0x3F)));
        }
    }
    return out;
}

} // namespace wubi_compat

// 与 Win32 签名对齐：返回写入的 wchar_t 个数（需要时不含结尾 0）
inline int MultiByteToWideChar(UINT cp, DWORD /*flags*/, const char* src, int srcLen,
                               wchar_t* dst, int dstLen) {
    if (!src || cp != CP_UTF8) return 0;
    const size_t n = (srcLen < 0) ? std::strlen(src) : (size_t)srcLen;
    const std::wstring tmp = wubi_compat::utf8ToUtf16(src, n);
    const int need = (int)tmp.size();
    if (!dst || dstLen <= 0) return need;
    const int copy = (need < dstLen) ? need : dstLen;
    std::memcpy(dst, tmp.data(), (size_t)copy * sizeof(wchar_t));
    return copy;
}

inline int WideCharToMultiByte(UINT cp, DWORD /*flags*/, const wchar_t* src, int srcLen,
                               char* dst, int dstLen, const char* /*defChar*/,
                               int* usedDefault) {
    if (usedDefault) *usedDefault = 0;
    if (!src || cp != CP_UTF8) return 0;
    const size_t n = (srcLen < 0) ? std::wcslen(src) : (size_t)srcLen;
    const std::string tmp = wubi_compat::utf16ToUtf8(src, n);
    const int need = (int)tmp.size();
    if (!dst || dstLen <= 0) return need;
    const int copy = (need < dstLen) ? need : dstLen;
    std::memcpy(dst, tmp.data(), (size_t)copy);
    return copy;
}

// 单调毫秒时钟，替代 GetTickCount64（新词发现的 6 秒窗口用它）
inline unsigned long long GetTickCount64() {
    using namespace std::chrono;
    return (unsigned long long)duration_cast<milliseconds>(
               steady_clock::now().time_since_epoch()).count();
}

// ---------------- 窗口/图形句柄类型 ----------------
// candidate.h 里声明了 CandidateWindow（真正的 Win32 候选窗）。macOS 版候选窗
// 是 Cocoa 重写的，不编译 candidate.cpp；但 candidate.h 会被 model.cpp 拉进来，
// 所以这些类型必须能过编译。指向不完整类型的指针即可，绝不使用。
struct RECT  { LONG left, top, right, bottom; };
struct POINT { LONG x, y; };
struct SIZE  { LONG cx, cy; };
typedef void*     HINSTANCE;
typedef void*     HWND;
typedef void*     HDC;
typedef void*     HANDLE;
typedef void*     HBITMAP;
typedef void*     HFONT;
typedef void*     HGDIOBJ;
typedef intptr_t  LRESULT;
typedef intptr_t  LPARAM;
typedef uintptr_t WPARAM;
#ifndef CALLBACK
#define CALLBACK
#endif

// ---------------- 文件系统（learner.cpp 建用户词典目录用） ----------------
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#define FILE_ATTRIBUTE_DIRECTORY 0x00000010
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define MOVEFILE_REPLACE_EXISTING 0x00000001u

inline DWORD GetFileAttributesW(const wchar_t* path) {
    if (!path) return INVALID_FILE_ATTRIBUTES;
    const std::string p = wubi_compat::utf16ToUtf8(path, std::wcslen(path));
    struct stat st;
    if (::stat(p.c_str(), &st) != 0) return INVALID_FILE_ATTRIBUTES;
    return (st.st_mode & S_IFDIR) ? FILE_ATTRIBUTE_DIRECTORY : 0;
}

inline BOOL CreateDirectoryW(const wchar_t* path, void* /*sa*/) {
    if (!path) return FALSE;
    const std::string p = wubi_compat::utf16ToUtf8(path, std::wcslen(path));
    return ::mkdir(p.c_str(), 0755) == 0 ? TRUE : FALSE;
}

// 词库缓存与用户词典的"原子替换"用：先写 .tmp 再 rename 覆盖。
inline BOOL DeleteFileW(const wchar_t* path) {
    if (!path) return FALSE;
    const std::string p = wubi_compat::utf16ToUtf8(path, std::wcslen(path));
    return ::unlink(p.c_str()) == 0 ? TRUE : FALSE;
}

inline BOOL MoveFileExW(const wchar_t* from, const wchar_t* to, DWORD /*flags*/) {
    if (!from || !to) return FALSE;
    const std::string a = wubi_compat::utf16ToUtf8(from, std::wcslen(from));
    const std::string b = wubi_compat::utf16ToUtf8(to, std::wcslen(to));
    return ::rename(a.c_str(), b.c_str()) == 0 ? TRUE : FALSE;
}

#endif // WUBI_MACOS_COMPAT_WINDOWS_H
