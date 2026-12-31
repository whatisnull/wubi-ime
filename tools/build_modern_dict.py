#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""生成现代常用词补充词表 data/wubi86_modern.txt。

流程：
  1. 从白霜拼音（rime-frost）base.dict.yaml 取现代常用词（需在 jieba 词典中且词性为实词，
     避免把“的时候/我觉得”这类句子碎片收进来）；
  2. 从 rime-frost exthot.dict.yaml 取近年网络热词；
  3. 合并人工种子表 data/modern_seed.txt（补齐两处都漏掉的词，如“傲娇/摆烂/显眼包”）
  4. 用主词库中的单字全码按五笔86 词组规则生成编码：
       二字词：各取前 2 码；三字词：前两字各第 1 码 + 末字前 2 码；四字词：各取第 1 码。
  输出：文本<TAB>编码<TAB>权重（权重按词频对数映射到 11~25，种子词固定 18）。

用法（维护者）：
  pip install jieba
  python3 tools/build_modern_dict.py
可选参数：
  --base / --hot 指定本地 rime-frost yaml（不传则从 GitHub 下载到缓存目录）
  --jieba 指定 jieba dict.txt（不传则从已安装的 jieba 包定位）
  --out 默认 data/wubi86_modern.txt
"""
import argparse
import math
import os
import sys
import tempfile
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
BASE_URL = 'https://raw.githubusercontent.com/gaboolic/rime-frost/master/cn_dicts/base.dict.yaml'
HOT_URL = 'https://raw.githubusercontent.com/gaboolic/rime-frost/master/cn_dicts_cell/exthot.dict.yaml'
CONTENT_POS = {'n', 'nz', 'v', 'vn', 'a', 'ad', 'an', 'i', 'l', 'j', 's', 'b', 'z', 'g'}


def is_cn_word(w, min_len=2, max_len=4):
    return min_len <= len(w) <= max_len and all('\u4e00' <= c <= '\u9fff' for c in w)


def parse_rime(path):
    out = {}
    body = False
    with open(path, 'r', encoding='utf-8', errors='ignore') as f:
        for line in f:
            s = line.strip()
            if s == '...':
                body = True
                continue
            if not body or not s or s.startswith('#'):
                continue
            p = s.split('\t')
            if len(p) < 2:
                continue
            w = p[0].strip()
            if not is_cn_word(w):
                continue
            try:
                wt = int(float(p[2])) if len(p) >= 3 and p[2].strip() else 0
            except ValueError:
                wt = 0
            out[w] = max(out.get(w, 0), wt)
    return out


def ensure_source(path, url):
    if path and os.path.exists(path):
        return path
    cache = os.path.join(ROOT, 'data', '.cache')
    os.makedirs(cache, exist_ok=True)
    dst = os.path.join(cache, os.path.basename(url))
    if not os.path.exists(dst) or os.path.getsize(dst) < 1000000:
        print(f'  下载 {url}')
        urllib.request.urlretrieve(url, dst)
    return dst


def parse_jieba(path):
    out = {}
    with open(path, 'r', encoding='utf-8', errors='ignore') as f:
        for line in f:
            p = line.split()
            if len(p) >= 3:
                out[p[0]] = p[2]
    return out


def load_singles(wubi_path):
    singles = {}
    sfreq = {}
    existing = set()
    with open(wubi_path, 'r', encoding='utf-8') as f:
        for line in f:
            if line.startswith('#'):
                continue
            p = line.rstrip('\n').split('\t')
            if len(p) < 3:
                continue
            w, code = p[0], p[1]
            existing.add(w)
            if len(w) != 1 or not code or not code.isalpha():
                continue
            try:
                wt = int(float(p[2]))
            except ValueError:
                wt = 0
            cur = singles.get(w, '')
            if (not cur or (len(code) > len(cur) and code.startswith(cur))
                    or (len(code) == len(cur) and wt > sfreq.get(w, -1))):
                singles[w] = code
                sfreq[w] = wt
    return singles, existing


def phrase_code(word, singles):
    cs = [singles.get(ch, '') for ch in word]
    if any(not c for c in cs):
        return ''
    n = len(word)
    if n == 2:
        if any(len(c) < 2 for c in cs):
            return ''
        return cs[0][:2] + cs[1][:2]
    if n == 3:
        if len(cs[2]) < 2:
            return ''
        return cs[0][0] + cs[1][0] + cs[2][:2]
    if n == 4:
        return ''.join(c[0] for c in cs)
    return ''


def base_weight(wt):
    # 100 -> ~11, 500 -> 14, 2000 -> 16, 10000 -> 18，避免压过原有高频常用词
    return 10 + int(3.0 * math.log10(max(wt, 1) / 50.0 + 1.0))


def hot_weight(wt):
    # 热词本身数量少，给 12~22
    return 12 + min(10, int(2.0 * math.log10(max(wt, 0) + 1.0)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--base', default='')
    ap.add_argument('--hot', default='')
    ap.add_argument('--jieba', default='')
    ap.add_argument('--seed', default=os.path.join(ROOT, 'data', 'modern_seed.txt'))
    ap.add_argument('--wubi', default=os.path.join(ROOT, 'data', 'wubi86.txt'))
    ap.add_argument('--out', default=os.path.join(ROOT, 'data', 'wubi86_modern.txt'))
    ap.add_argument('--min-base-weight', type=int, default=100)
    ap.add_argument('--min-hot-weight', type=int, default=5)
    ap.add_argument('--include-existing', action='store_true',
                    help='连主词库已有的词也输出（调试用）')
    args = ap.parse_args()

    if args.jieba:
        jieba_path = args.jieba
    else:
        try:
            import jieba  # noqa: F401
            jieba_path = os.path.join(os.path.dirname(jieba.__file__), 'dict.txt')
        except ImportError:
            print('缺少 jieba：pip install jieba，或用 --jieba 指定 dict.txt', file=sys.stderr)
            return 1

    base_path = ensure_source(args.base, BASE_URL)
    hot_path = ensure_source(args.hot, HOT_URL)
    singles, existing = load_singles(args.wubi)
    base = parse_rime(base_path)
    hot = parse_rime(hot_path)
    pos = parse_jieba(jieba_path)

    candidates = {}  # word -> (weight, source)
    for w, wt in base.items():
        if wt >= args.min_base_weight and w in pos and pos[w] in CONTENT_POS:
            candidates[w] = (base_weight(wt), 'base')
    for w, wt in hot.items():
        if wt >= args.min_hot_weight:
            weight = hot_weight(wt)
            if weight > candidates.get(w, (0, ''))[0]:
                candidates[w] = (weight, 'hot')

    seed_n = 0
    if os.path.exists(args.seed):
        with open(args.seed, 'r', encoding='utf-8') as f:
            for line in f:
                w = line.strip()
                if not w or w.startswith('#') or not is_cn_word(w):
                    continue
                candidates[w] = (max(18, candidates.get(w, (0, ''))[0]), 'seed')
                seed_n += 1

    rows = []
    skipped = 0
    reused = 0
    for w, (wt, src) in candidates.items():
        if not args.include_existing and w in existing:
            reused += 1
            continue
        code = phrase_code(w, singles)
        if not code:
            skipped += 1
            continue
        rows.append((code, -wt, w, wt))
    rows.sort()
    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, 'w', encoding='utf-8', newline='\n') as f:
        f.write('# wubi86 modern supplement | text\tcode\tweight\n')
        f.write('# source: rime-frost base+exthot (GPL-3.0), jieba pos filter (MIT), modern_seed (project)\n')
        for code, _, w, wt in rows:
            f.write(f'{w}\t{code}\t{wt}\n')
    print(f'baseline={len(base)} hot={len(hot)} candidates={len(candidates)} seed={seed_n} '
          f'already={reused} output={len(rows)} skipped={skipped} -> {args.out}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
