#pragma once
// macOS 兼容垫片：src/common.h 会 include <objbase.h>（Windows COM 基础头）。
// 共享逻辑不使用 COM，这里只把类型定义转发过来。
#include "windows.h"
