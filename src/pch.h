#pragma once
// 预编译头：使用 MinGW 官方适配的 TSF 头(msctf.h) + 轻量 COM 智能指针
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <windows.h>
#include <objbase.h>
#include <unknwn.h>
#include <cstdarg>
#include <cstdio>
#include "msctf.h"
#include "com_ptr.h"
