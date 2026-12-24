#!/usr/bin/env python3
"""给当前 tag 的 Release 兜底补一段 macOS 说明。

背景：Windows 流水线用完整 body 模板覆盖式写入，正常情况下它的模板里已经含
`### macOS` 段，脚本会直接跳过。只有出现「macOS 段缺失」（例如 Windows 流水线
没跑成、或模板改了没同步）时才真正补写，避免两个流水线互相覆盖。

设计要点：
- 只用标准库，macOS runner 自带 python3，无需装 gh。
- 幂等：body 里已含 `### macOS` 就退出 0。
- Release 还没创建时（并发下常见）会重试，而不是直接失败。
- 所有失败都打印 HTTP 状态码与响应体，避免再次出现「只看到 404 不知道原因」。

用法：
    GITHUB_REPOSITORY=owner/repo GITHUB_REF_NAME=v1.2.3 GH_TOKEN=xxx \
        python3 .github/scripts/macos_release_notes.py 1.2.3
"""
import json
import os
import sys
import time
import urllib.error
import urllib.request

RETRIES = int(os.environ.get("NOTES_RETRIES", "5"))
RETRY_WAIT = int(os.environ.get("NOTES_RETRY_WAIT", "30"))


def build_notes(ver: str) -> str:
    return f"""### macOS v{ver}（Beta，通用二进制，未签名）

- `WangWubi86-{ver}-macos.dmg` — 推荐，双击挂载后运行里面的 pkg
- `WangWubi86-{ver}-macos.pkg` — 直接安装（装到 `/Library/Input Methods`）

Intel 与 Apple Silicon（M 系列）共用同一份包，各自原生运行，不依赖 Rosetta。

未做 Developer ID 签名与公证，首次打开会提示「无法验证开发者」：**右键点 pkg →「打开」→ 确认打开**。

安装后在「系统设置 → 键盘 → 文字输入 → 编辑 → +」里选「王的五笔」添加。

卸载：`sudo "/Library/Input Methods/WangWubi86.app/Contents/Resources/uninstall.sh"`
"""


def main() -> int:
    ver = sys.argv[1] if len(sys.argv) > 1 else ""
    repo = os.environ.get("GITHUB_REPOSITORY", "")
    tag = os.environ.get("GITHUB_REF_NAME", "")
    tok = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN") or ""

    if not ver:
        print("缺少版本号参数")
        return 2
    if not repo or not tag:
        print(f"缺少仓库或标签信息（repo={repo!r} tag={tag!r}），跳过")
        return 0
    if not tok:
        print("缺少 GH_TOKEN，跳过")
        return 0

    base = f"https://api.github.com/repos/{repo}"
    by_tag = f"{base}/releases/tags/{tag}"
    print(f"仓库={repo} 标签={tag} 版本={ver}")

    # 注意：GitHub 只允许 PATCH /releases/{id}，按 tag 的端点仅支持 GET。
    # 之前直接 PATCH /releases/tags/{tag} 一直 404，就是这个原因。
    def call(url: str, method: str = "GET", payload=None):
        req = urllib.request.Request(url, method=method)
        req.add_header("Authorization", f"Bearer {tok}")
        req.add_header("Accept", "application/vnd.github+json")
        if payload is not None:
            req.data = json.dumps(payload).encode("utf-8")
            req.add_header("Content-Type", "application/json")
        with urllib.request.urlopen(req, timeout=60) as resp:
            return json.loads(resp.read().decode("utf-8"))

    rel = None
    for attempt in range(1, RETRIES + 1):
        try:
            rel = call(by_tag)
            break
        except urllib.error.HTTPError as e:
            detail = e.read().decode("utf-8", "replace")[:300]
            print(f"读取 Release 失败 HTTP {e.code}: {detail}")
            if e.code == 404 and attempt < RETRIES:
                print(f"  Release 可能尚未创建，{RETRY_WAIT}s 后重试（{attempt}/{RETRIES}）")
                time.sleep(RETRY_WAIT)
                continue
            return 1

    if rel is None:
        print("始终取不到 Release，放弃")
        return 1

    rid = rel.get("id")
    if not rid:
        print("响应里没有 release id，放弃")
        return 1
    by_id = f"{base}/releases/{rid}"
    print(f"release id={rid}")

    if rel.get("draft"):
        print("注意：该 Release 仍是草稿（draft），按 tag 访问会 404，先发布它")
        try:
            rel = call(by_id, "PATCH", {"draft": False})
            print("已取消草稿状态")
        except urllib.error.HTTPError as e:
            print(f"发布草稿失败 HTTP {e.code}: {e.read().decode('utf-8', 'replace')[:300]}")
            return 1

    body = rel.get("body") or ""
    if "### macOS" in body:
        print("发布说明已含 macOS 段，跳过")
        return 0

    add = build_notes(ver)
    if os.environ.get("NOTES_DRY_RUN") == "1":
        print("--- 干跑：未写入，将追加的内容如下 ---")
        print(add)
        return 0

    new_body = (body.rstrip() + "\n\n" + add) if body.strip() else add
    try:
        call(by_id, "PATCH", {"body": new_body})
    except urllib.error.HTTPError as e:
        print(f"写入失败 HTTP {e.code}: {e.read().decode('utf-8', 'replace')[:300]}")
        return 1

    print("已补充 macOS 说明")
    return 0


if __name__ == "__main__":
    sys.exit(main())
