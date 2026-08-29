#!/usr/bin/env python3
"""C++ のコメントだけを Codex に見直させる。

    python tools/polish_comments.py <file> [<file> ...]

ファイル全文を書き直させると、長いファイルでは Codex が途中までしか返せず、
コードごと欠ける。ここではコメントの塊だけを抜き出して番号を振り、前後の
コードを文脈として添えて渡す。返ってくるのは番号と新しい文だけなので、
コードには触れようがない。

規約: コメントは既定で書かない。読み手が命名と周辺のコードから得られない
ものを持っているときだけ、その場所を勝ち取る。
"""
import io
import os
import re
import subprocess
import sys

CODEX = os.path.expandvars(r"%APPDATA%\npm\codex.cmd")

TASK_HEAD = """次の C++ のコメントを見直してください。**コメントの文面だけ**を返します。
コードは渡していないので触れません。

## 方針

このリポジトリの規約は「コメントは既定で書かない。読み手が命名と周辺のコードから
得られないものを持っているときだけ、その場所を勝ち取る」です。

消すもの。
- コードを読めば分かることの言い換え
- その言語や分野の一般常識
- 参照先に既に書いてある説明の繰り返し
- 開発の経緯や過去の試行の記録（「最初はこうしていた」「実測した」など）
- 段落を締めるためだけの一文

残すもの。
- なぜその値・順序・方法を選んだのかという判断の理由
- コードを読んでも気づけない制約や前提（呼び出し順、符号の向き、上限）
- その場所固有の約束事
- 手法・アルゴリズム・出典・データの表し方の名指し
  （例「El-Tetris 方式」「6×6 ブロックへ畳む」「中心セルで代表」）。
  これは言い換えではなく、コードからは読み取れない情報
- ファイル先頭の 1 行（そのファイルが何かを名指すもの）。
  `.cpp` は実装、`.hpp` は宣言。ここを取り違えないこと
- 長い関数の中の見出し（`// ── Phase B: ... ──` のような区切り）。
  これは説明ではなく道しるべなので、短くはしても消さない
- そのファイルが扱う対象の列挙（「キーボード、XInput、SDL、マウス」など）と、
  関連する別ファイルの名指し
- 具体的な数値と、段階の並び（「36 秒（1.0 → 0.45）」「固体 → ゼリー → 液体」）。
  値や順序はコードのどこか 1 か所にしか無いことが多く、消すと追えなくなる

残すものは短くします。1 つの事実に 1 文。同じ密度で全部に付けないこと。

**迷ったら消さずに短くしてください。** 消して失われる情報は取り戻せませんが、
長いだけのコメントは次に読む人が削れます。

## 制約

- 日本語。文末は常体。ダッシュ（— – --）と絵文字を使わない
- 数字と日本語の間、英単語と日本語の間には半角スペースを 1 つ入れる
- 行頭の `//` `///` や字下げは付けずに、文面だけを書く
- 複数行のコメントは改行をそのまま含めてよい
- Doxygen のタグ（@param @brief @details @file）は、今あるものだけ使う

## 出力の形

`<番号>: <新しい文面>` を 1 行 1 件で返してください。
消すべきものは `<番号>: (削除)` と書いてください。
変えないほうがよいものは `<番号>: (そのまま)` と書いてください。
複数行の文面は 2 行目以降を半角スペース 4 つで字下げしてください。
前置きも説明も要りません。

## 対象

"""


def extract_blocks(lines):
    """連続する行コメントを 1 つの塊として拾う。ブロックコメントも 1 つ。

    戻り値は (開始行, 終了行, 字下げ, 記号, 本文行のリスト)。
    """
    blocks = []
    i = 0
    while i < len(lines):
        s = lines[i].strip()
        if s.startswith("/*"):
            start = i
            while i < len(lines) and "*/" not in lines[i]:
                i += 1
            blocks.append((start, i, re.match(r"\s*", lines[start]).group(0), "/*",
                           lines[start:i + 1]))
            i += 1
            continue
        m = re.match(r"(\s*)(///|//)(.*)", lines[i])
        if m and not _is_trailing(lines[i]):
            start = i
            indent, mark = m.group(1), m.group(2)
            body = []
            while i < len(lines):
                m2 = re.match(r"(\s*)(///|//)(.*)", lines[i])
                if not m2 or m2.group(1) != indent or m2.group(2) != mark:
                    break
                body.append(m2.group(3).strip())
                i += 1
            blocks.append((start, i - 1, indent, mark, body))
            continue
        i += 1
    return blocks


def _is_trailing(line):
    """行末コメントか。コードの右に付くものは対象にしない（幅が限られる）。"""
    idx = line.find("//")
    return idx > 0 and line[:idx].strip() != ""


def ask_codex(items):
    task = TASK_HEAD
    for n, (ctx, body) in enumerate(items):
        task += f"\n--- {n}\n文脈:\n{ctx}\n現在:\n{body}\n"
    r = subprocess.run([CODEX, "exec", "--sandbox", "read-only", "--skip-git-repo-check", "-"],
                       input=task, capture_output=True, text=True,
                       encoding="utf-8", errors="replace")
    return r.stdout or ""


def parse_reply(text, count):
    out = {}
    cur = None
    for line in text.splitlines():
        m = re.match(r"^(\d+):\s?(.*)$", line)
        if m and int(m.group(1)) < count:
            cur = int(m.group(1))
            out[cur] = [m.group(2)]
        elif cur is not None and line.startswith("    "):
            out[cur].append(line[4:])
        elif line.strip() == "":
            cur = None
    return {k: "\n".join(v).rstrip() for k, v in out.items()}


def polish(path):
    lines = io.open(path, encoding="utf-8").read().splitlines()
    blocks = extract_blocks(lines)
    if not blocks:
        print(f"SKIP {os.path.basename(path)}: コメントなし")
        return True

    items = []
    for start, end, indent, mark, body in blocks:
        before = "\n".join(lines[max(0, start - 2):start]) or "(ファイル先頭)"
        after = "\n".join(lines[end + 1:end + 3]) or "(ファイル末尾)"
        text = "\n".join(body) if mark != "/*" else "\n".join(body)
        items.append((f"{before}\n<<ここ>>\n{after}", text))

    reply = parse_reply(ask_codex(items), len(items))
    if not reply:
        print(f"FAIL {os.path.basename(path)}: 返答が読めない")
        return False

    out, changed, removed = [], 0, 0
    consumed = {}
    for n, (start, end, indent, mark, body) in enumerate(blocks):
        consumed[start] = (end, n, indent, mark)
    i = 0
    while i < len(lines):
        if i not in consumed:
            out.append(lines[i])
            i += 1
            continue
        end, n, indent, mark = consumed[i]
        new = reply.get(n)
        if new is None or new == "(そのまま)":
            out.extend(lines[i:end + 1])
        elif new == "(削除)":
            removed += 1
        elif mark == "/*":
            out.extend(lines[i:end + 1]) # ブロックコメントは形が壊れやすいので触らない
        else:
            changed += 1
            for ln in new.split("\n"):
                out.append(f"{indent}{mark} {ln}".rstrip())
        i = end + 1

    io.open(path, "w", encoding="utf-8", newline="\n").write("\n".join(out) + "\n")
    print(f"OK   {os.path.basename(path)}: {len(blocks)} 箇所 → 書き換え {changed} / 削除 {removed}")
    return True


if __name__ == "__main__":
    results = [polish(p) for p in sys.argv[1:]]  # 1 つ失敗しても残りは続ける
    sys.exit(0 if all(results) else 1)
