#!/usr/bin/env python3
"""Fetch upstream Wanxiang / rime-schema-compare benchmark corpora and build a LibIME TSV test set.

Sentence splitting and filtering follow `gaboolic/rime-schema-compare` (`text_pipeline.py`):
- Split by line, then split by quotes and Chinese/ASCII punctuation (preserving decimal dots like 68.4).
- Drop segments containing `、` or `《` / `》`.
- Keep pure BMP Hanzi (`^[\\u4e00-\\u9fff]+$`) segments with length >= 5.
- Convert each sentence to contiguous lowercase pinyin via `pypinyin` (using `v` for `ü`, matching LibIME).
"""

from __future__ import annotations

import argparse
import random
import re
import urllib.request
from pathlib import Path
from typing import Dict, List, Tuple

from pypinyin import Style, lazy_pinyin

WANXIANG_CORPUS_BASE = (
    "https://raw.githubusercontent.com/amzxyz/rime-wanxiang-data/wanxiang/"
    "tools/benchmark/rime-schema-compare/data/corpus"
)
GABOOLIC_CORPUS_BASE = (
    "https://raw.githubusercontent.com/gaboolic/rime-schema-compare/main/data/corpus"
)

CORPORA: List[Tuple[str, str, str, bool]] = [
    # (category, filename, url, sample_if_large)
    ("wanxiang_curated", "base.txt", f"{WANXIANG_CORPUS_BASE}/base.txt", False),
    ("wanxiang_curated", "news.txt", f"{WANXIANG_CORPUS_BASE}/news.txt", False),
    ("wanxiang_curated", "novel.txt", f"{WANXIANG_CORPUS_BASE}/novel.txt", False),
    ("wanxiang_curated", "prose.txt", f"{WANXIANG_CORPUS_BASE}/prose.txt", False),
    ("wanxiang_curated", "tech.txt", f"{WANXIANG_CORPUS_BASE}/tech.txt", False),
    ("wanxiang_baidu_qa", "baidu_questions_answers_10M.txt", f"{WANXIANG_CORPUS_BASE}/baidu_questions_answers_10M.txt", True),
    ("wanxiang_output_5m", "output_5M.txt", f"{WANXIANG_CORPUS_BASE}/output_5M.txt", True),
    ("zhihu_2026_11", "zhihu_hotlist_2026-11-18.txt", f"{GABOOLIC_CORPUS_BASE}/zhihu_hotlist_2026-11-18.txt", False),
    ("articles_2026_12", "public_articles_2026-12-07.txt", f"{GABOOLIC_CORPUS_BASE}/public_articles_2026-12-07.txt", False),
]

_OPEN_CQ = "\u201c"
_CLOSE_CQ = "\u201d"
_QUOTE_EDGE_RE = re.compile(r'^[\s"“”‘’]+|[\s"“”‘’]+$')
_DUNHAO_OR_SHUMINGHAO_RE = re.compile(r"[、]|《|》")
_HANZI_ONLY_RE = re.compile(r"^[\u4e00-\u9fff]+$")
_PINYIN_ONLY_RE = re.compile(r"^[a-z]+$")
MIN_EVAL_HANZI_CHARS = 5


def _is_decimal_dot(s: str, i: int) -> bool:
    if i <= 0 or i + 1 >= len(s) or s[i] != ".":
        return False
    return s[i - 1].isdigit() and s[i + 1].isdigit()


def _split_line_by_punctuation(line: str) -> List[str]:
    n = len(line)
    parts: List[str] = []
    start = 0
    depth = 0
    i = 0

    def emit_before(delimiter_at: int) -> None:
        nonlocal start
        seg = line[start:delimiter_at].strip()
        if seg:
            seg = _QUOTE_EDGE_RE.sub("", seg).strip()
            if seg:
                parts.append(seg)
        start = delimiter_at + 1

    while i < n:
        c = line[i]
        if depth == 0 and c in "：:" and i + 1 < n and line[i + 1] == _OPEN_CQ:
            emit_before(i)
            j = i + 2
            while j < n and line[j].isspace():
                j += 1
            start = j
            depth = 1
            i = j
            continue

        if c == _OPEN_CQ:
            if depth == 0:
                emit_before(i)
                depth = 1
            else:
                depth += 1
                start = i + 1
            i += 1
            continue

        if c == _CLOSE_CQ:
            emit_before(i)
            depth = max(0, depth - 1)
            i += 1
            continue

        if c in "，,。" or (c == "." and not _is_decimal_dot(line, i)):
            emit_before(i)

        i += 1

    tail = line[start:].strip()
    if tail:
        tail = _QUOTE_EDGE_RE.sub("", tail).strip()
        if tail:
            parts.append(tail)
    return parts


def extract_eval_sentences(text: str) -> List[str]:
    out: List[str] = []
    for raw in text.splitlines():
        line = raw.strip()
        if not line:
            continue
        for seg in _split_line_by_punctuation(line):
            if _DUNHAO_OR_SHUMINGHAO_RE.search(seg):
                continue
            s = seg.strip()
            if len(s) >= MIN_EVAL_HANZI_CHARS and _HANZI_ONLY_RE.fullmatch(s):
                out.append(s)
    return out


def download_if_missing(url: str, dst: Path) -> None:
    if dst.exists() and dst.stat().st_size > 0:
        return
    dst.parent.mkdir(parents=True, exist_ok=True)
    tmp = dst.with_suffix(dst.suffix + ".tmp")
    print(f"Downloading {url} -> {dst}")
    req = urllib.request.Request(url, headers={"User-Agent": "fcitx5-wanxiang-lm-bench/1.0"})
    with urllib.request.urlopen(req, timeout=60) as resp, open(tmp, "wb") as f:
        while True:
            chunk = resp.read(1 << 16)
            if not chunk:
                break
            f.write(chunk)
    tmp.replace(dst)


def main() -> None:
    parser = argparse.ArgumentParser(description="Fetch upstream benchmark corpora and build TSV test set.")
    parser.add_argument("--raw-dir", default="data/bench/raw", help="Cache directory for raw corpus files")
    parser.add_argument("--out", default="data/bench/wanxiang_benchmark.tsv", help="Output TSV file path")
    parser.add_argument("--max-large", type=int, default=2000, help="Deterministic sample cap per large corpus")
    parser.add_argument("--seed", type=int, default=42, help="Random seed for deterministic sampling")
    args = parser.parse_args()

    raw_dir = Path(args.raw_dir)
    out_path = Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)

    by_cat: Dict[str, List[str]] = {}
    for cat, fname, url, is_large in CORPORA:
        path = raw_dir / fname
        download_if_missing(url, path)
        text = path.read_text(encoding="utf-8", errors="ignore")
        sents = extract_eval_sentences(text)
        if is_large and args.max_large > 0 and len(sents) > args.max_large:
            rng = random.Random(args.seed)
            indices = sorted(rng.sample(range(len(sents)), args.max_large))
            sents = [sents[i] for i in indices]
        by_cat.setdefault(cat, []).extend(sents)

    total_sents = 0
    total_chars = 0
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("# category\tpinyin\texpected\n")
        for cat, sents in by_cat.items():
            cat_sents = 0
            cat_chars = 0
            for sent in sents:
                py = "".join(lazy_pinyin(sent, style=Style.NORMAL, errors="ignore")).lower()
                if not py or not _PINYIN_ONLY_RE.fullmatch(py):
                    continue
                f.write(f"{cat}\t{py}\t{sent}\n")
                cat_sents += 1
                cat_chars += len(sent)
            total_sents += cat_sents
            total_chars += cat_chars
            print(f"  [{cat}] {cat_sents} sentences, {cat_chars} hanzi chars")

    print(f"Wrote {total_sents} total sentences ({total_chars} chars) -> {out_path}")


if __name__ == "__main__":
    main()
