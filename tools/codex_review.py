#!/usr/bin/env python3
"""変更点を Codex に読ませ、気づいたことを挙げさせる。直させない。

    python tools/codex_review.py [<git の範囲>]      既定は直近のコミット
    python tools/codex_review.py --staged
    python tools/codex_review.py --files a.cpp b.cpp

**このツールはコードを書き換えない。** 指摘を出すだけにしてある。
見つけた側が直すと、その修正を誰も見ないまま入ってしまう。別のモデルに
読ませる価値は「こちらの思い込みを共有していないこと」なので、
判断と修正はこちら側に残す。

指摘はそのまま信じない。もっともらしいが的外れなものが混ざる。
動かして確かめてから直す（tools/check_replay.py）。
"""
import argparse
import os
import subprocess
import sys

CODEX = os.path.expandvars(r"%APPDATA%\npm\codex.cmd")
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

TASK = """次の変更を読んで、気づいたことを挙げてください。**直さないでください。**
指摘だけを返します。

## 見てほしいこと

優先度の高い順です。

1. **この差分だけでは見えない前提に依存していないか。**
   条件が別の場所の更新順に依存している、呼ぶ順番が変わると壊れる、
   同じ値を 2 か所で計算していてどちらかがずれる、など。
   実際にこの種の不具合を出したことがあるので、ここを一番厚く見てください。
2. **境界の値で壊れないか。** 0 個、1 個、上限、空、負、同時発生。
3. **消し忘れ・書き換え漏れ。** 片方だけ直した対、使われなくなった変数、
   宣言と実装で食い違う名前。
4. **読み手が誤解する命名。** 中身と名前が合っていないもの。

以下は**指摘しないでください**（この作業では扱いません）。
- 好みの範囲の書き方（早期 return にするか、auto を使うか など）
- コメントの文面
- 一般論としてのパフォーマンス（実測していない推測）

## 出力の形

見つかったものだけを、次の形で 1 件 1 ブロックで返してください。
確信が持てないものには「推測」と明記してください。

```
[ファイル:行あたり] 一行の要約
  何が起きるか: <どういう入力・状態で、何が壊れるか>
  根拠: <差分のどこを見てそう考えたか>
```

何も見つからなければ `指摘なし` とだけ返してください。
点数や総評は要りません。

## 変更

"""


def run(cmd):
    return subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True,
                          encoding="utf-8", errors="replace").stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("range", nargs="?", default="HEAD~1..HEAD")
    ap.add_argument("--staged", action="store_true")
    ap.add_argument("--files", nargs="*")
    args = ap.parse_args()

    if args.files:
        diff = run(["git", "diff", "HEAD", "--"] + args.files)
        what = " ".join(args.files)
    elif args.staged:
        diff = run(["git", "diff", "--cached"])
        what = "ステージ済みの変更"
    else:
        diff = run(["git", "diff", args.range])
        what = args.range

    if not diff.strip():
        print(f"差分がない: {what}")
        return 0
    # 生成物とシェーダのデータは読ませても意味が薄い
    print(f"{what}: {len(diff.splitlines())} 行の差分を渡す")

    r = subprocess.run([CODEX, "exec", "--sandbox", "read-only",
                        "--skip-git-repo-check", "-"],
                       input=TASK + diff, capture_output=True, text=True,
                       encoding="utf-8", errors="replace")
    out = (r.stdout or "").strip()
    if not out:
        print("返答なし", (r.stderr or "")[:400], file=sys.stderr)
        return 1
    print(out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
