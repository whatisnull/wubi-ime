#!/bin/bash
# 编译并运行候选窗离屏渲染工具（只出图，不安装输入法）
# 用法：./platform/macos/tools/render_candidate.sh [输出目录]
set -euo pipefail

cd "$(dirname "$0")/../../.."
ROOT="$(pwd)"
OUT="${1:-docs/images}"
BIN="build/render_candidate"

SRC="platform/macos"
COMPAT="${SRC}/compat"

mkdir -p build "$OUT"

echo "== 编译渲染工具"
clang++ -std=c++17 -fobjc-arc -O2 -Wall -Wextra \
    -Wno-unused-variable -Wno-unused-parameter \
    -mmacosx-version-min=10.15 \
    -I "$COMPAT" -I src -I "$SRC" \
    -framework Cocoa -framework CoreText \
    -o "$BIN" \
    "$SRC/tools/render_candidate.mm" "$SRC/CandidatePanel.mm" \
    "$SRC/settings_mac.cpp" \
    src/core.cpp src/dict.cpp src/ranker.cpp src/model.cpp \
    src/learner.cpp src/discovery.cpp src/pinyin.cpp

echo "== 渲染"
"./$BIN" "$ROOT" "$OUT"

echo ""
echo "== 产物"
ls -lh "$OUT"/*.png | awk '{print $9, $5}'
