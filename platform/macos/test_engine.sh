#!/bin/bash
# 王的五笔 86 —— 引擎命令行冒烟测试（不含任何 UI）
# 只编本机架构并运行，用于验证「词库加载 + 按键状态机 + 候选排序」在这台机器上正常。
# CI 里在 Apple Silicon runner 上跑它，就是为了证明 arm64 分支真的能跑，而不是只有 x86_64 能跑。
#
# 用法: ./platform/macos/test_engine.sh
set -euo pipefail

cd "$(dirname "$0")/../.."

ARCH="$(uname -m)"
OUT="build/test_engine_${ARCH}"

echo "== 机器架构: $ARCH  系统: $(sw_vers -productVersion)"
mkdir -p build

echo "== 编译测试程序"
clang++ -std=c++17 -O2 -arch "$ARCH" -mmacosx-version-min=10.15 \
    -I platform/macos/compat -I src \
    -framework CoreFoundation \
    -o "$OUT" \
    platform/macos/test_engine.cpp platform/macos/settings_mac.cpp \
    src/core.cpp src/dict.cpp src/ranker.cpp src/model.cpp \
    src/learner.cpp src/discovery.cpp src/pinyin.cpp

echo "== 二进制架构: $(lipo -archs "$OUT")"
echo "== 运行冒烟测试"
"$OUT" .
