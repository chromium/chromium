#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Resolves the Knowledge Base rules and domain skills that apply to a diff.

Reads `DIR_METADATA`, `COMMON_METADATA`, and their `mixins` directly from the
local gclient Git checkout of Chromium, without requiring `dirmd`. Non-Git
checkouts are not supported. Accepts both plain unified diffs (`git diff`) and
Gerrit's line-numbered diff format.

Writes one or more KB files, each containing the checkout header, a share of
the compact rule index, and the diff (the first one also lists the applicable
domain skills). Used by `code-review-core` and workflow skills that call it
for checkout detection.
"""

from __future__ import annotations

import argparse
import collections
from collections.abc import Sequence
import io
import math
import os
import pathlib
import re
import subprocess
import sys
from typing import Any

import yaml

DIR_METADATA_FILENAME = "DIR_METADATA"
COMMON_METADATA_FILENAME = "COMMON_METADATA"
NO_KB_RULES_MSG = "No Knowledge Base rules matched."
GIT_QUERY_TIMEOUT_SECONDS = 60
IOS_PATH_PREFIX = "ios/"
STDIN_PATH = "-"
# Where reviewers should read code that the diff does not change.
LOCAL_FILES_LOCAL = "local"  # The checkout holds the change under review.
LOCAL_FILES_MAIN = "main"  # The change comes from elsewhere (e.g. Gerrit).
# The diff's repository is not in this checkout (for example a Gerrit project
# that is not nested in Chromium), so its paths cannot be resolved locally.
LOCAL_FILES_REMOTE = "remote"
# `ref:<sha>`: the change is one commit of this checkout, which may not be the
# checked-out one.
LOCAL_FILES_REF_PREFIX = "ref:"
LOCAL_FILES_MODES = (LOCAL_FILES_LOCAL, LOCAL_FILES_MAIN, LOCAL_FILES_REMOTE)
_COMMIT_REF_RE = re.compile(r"^[0-9a-fA-F]{7,64}$")
# Diffs of repositories nested in the Chromium checkout use paths relative to
# that repository; this prefix maps them to paths relative to the Chromium root.
NO_PATH_PREFIX = ""
# A single KB Checker verifying hundreds of rules runs short of context and
# checks each rule less carefully, so larger rule sets are split across KB
# files of at most this many rules, one KB Checker each. A quarter of recent
# iOS commits match more than 60 rules (up to about 140).
MAX_RULES_PER_KB_FILE = 60

# The iOS Knowledge Base is opt-in per directory (a `mixins:` line in each
# feature's `DIR_METADATA`), so most of `//ios/chrome` does not import it.
# Reviews driven by this script deliberately apply it to every `ios/` diff.
# Update these paths when the KB moves to `//ios/agents/knowledge_base/`
# (crbug.com/576358854); that path does not exist yet and is listed to stay
# consistent with crrev.com/c/8635090.
FORCED_IOS_KB_METADATA = (
    pathlib.PurePosixPath("ios/chrome/browser/intelligence/kb")
    / COMMON_METADATA_FILENAME,
    pathlib.PurePosixPath("ios/agents/knowledge_base")
    / COMMON_METADATA_FILENAME,
    pathlib.PurePosixPath("agents/knowledge_base/rules/ios")
    / COMMON_METADATA_FILENAME,
)

# Text format strings may use double or single quotes.
_STRING_LITERAL = r'"(?:[^"\\]|\\.)*"|\'(?:[^\'\\]|\\.)*\''
_BLOCK_TOKEN_RE = re.compile(
    rf"{_STRING_LITERAL}|\bcapability_groups\s*:?\s*\{{|[{{}}]"
)
_FIELD_TOKEN_RE = re.compile(
    rf"(?P<string>{_STRING_LITERAL})|(?P<open>\[)|(?P<close>\])|(?P<comma>,)"
    r"|(?P<field>[A-Za-z0-9_]+)\s*:"
)
_GIT_DIFF_HEADER_RE = re.compile(r"^diff --git a/(?:.+) b/(.+)$")
_UNIFIED_HUNK_RE = re.compile(r"^@@ -\d+(?:,(\d+))? \+\d+(?:,(\d+))? @@")
_GERRIT_ADDED_LINE_RE = re.compile(r"^\s*\d*\|\s*\d+\|\+(.*)$")
# Gerrit line-numbered context lines (`old|new| text`) and changed lines
# (`   |new|+text` or `old|   |-text`).
_GERRIT_CONTEXT_LINE_RE = re.compile(r"^\s*\d+\|\s*\d+\|( |$)")
_GERRIT_CHANGED_LINE_RE = re.compile(r"^\s*(?:\d+\|\s*\||\|\s*\d+\|)[-+]")
# Context lines kept around each change in the KB file's diff. The KB Checker
# compares only changed lines against rule summaries, so the wider context that
# workflows give reviewers would only add tokens.
KB_DIFF_CONTEXT_LINES = 3

_METADATA_CACHE: dict[
    pathlib.Path, tuple[list[str], list[dict[str, Any]], set[str], set[str]]
] = {}


def _is_chromium_root(path: pathlib.Path) -> bool:
    """Returns whether `path` is a Chromium `src` root with in-tree KB rules."""
    return (path / DIR_METADATA_FILENAME).is_file() and (
        path / "agents" / "knowledge_base"
    ).is_dir()


def check_git_checkout(repo_root: pathlib.Path) -> pathlib.Path:
    """Returns `repo_root`, or exits if it is not a Git checkout.

    Non-Git checkouts are not supported: without `.git`, local files cannot be
    compared with `origin/main` or read at a given commit.
    """
    if not (repo_root / ".git").exists():
        raise SystemExit(
            f"`{repo_root}` is not a Git checkout; run the review from a"
            " gclient Git checkout."
        )
    return repo_root


def detect_checkout(start_dir: pathlib.Path | None = None) -> pathlib.Path:
    """Returns the Chromium `src` root of the Git checkout around `start_dir`.

    Handles starting from inside `src/` or from the gclient root (`.gclient` +
    `src/`). Never falls back silently: a wrong root yields empty KB matches and
    misleading local paths.
    """
    cwd = (start_dir or pathlib.Path.cwd()).resolve()
    for candidate in [cwd, *cwd.parents]:
        if _is_chromium_root(candidate):
            return check_git_checkout(candidate)
        if _is_chromium_root(candidate / "src"):
            return check_git_checkout(candidate / "src")
    raise SystemExit(
        f"Could not find a Chromium checkout from `{cwd}`; pass --repo-root."
    )


def _run_git_query(repo_root: pathlib.Path, *git_args: str) -> str:
    """Runs a read-only `git` query in `repo_root` and returns its stdout."""
    return subprocess.run(
        ["git", "-C", str(repo_root), *git_args],
        capture_output=True,
        text=True,
        check=True,
        timeout=GIT_QUERY_TIMEOUT_SECONDS,
    ).stdout.strip()


def parse_local_files_mode(value: str) -> str:
    """Validates a `--local-files` value: a fixed mode or `ref:<sha>`."""
    if value in LOCAL_FILES_MODES:
        return value
    if value.startswith(LOCAL_FILES_REF_PREFIX) and _COMMIT_REF_RE.match(
        value[len(LOCAL_FILES_REF_PREFIX) :]
    ):
        return value
    raise argparse.ArgumentTypeError(
        f"invalid value `{value}`; use one of {', '.join(LOCAL_FILES_MODES)} or"
        f" `{LOCAL_FILES_REF_PREFIX}<commit sha>`"
    )


def _head_matches_origin_main(git_root: pathlib.Path) -> bool:
    """Returns whether `HEAD` and `origin/main` resolve to the same commit."""
    try:
        head = _run_git_query(git_root, "rev-parse", "HEAD")
        origin_main = _run_git_query(git_root, "rev-parse", "origin/main")
    except (subprocess.SubprocessError, OSError):
        return False
    return bool(head) and head == origin_main


def describe_local_files(
    repo_root: pathlib.Path,
    mode: str = LOCAL_FILES_MAIN,
    repository_root: pathlib.Path | None = None,
) -> str:
    """Tells reviewers where to read code that the diff does not change.

    In `LOCAL_FILES_LOCAL` mode the checkout holds the change, so local files
    are the right source. In `LOCAL_FILES_MAIN` mode the change comes from
    elsewhere, and the checkout may be on a feature branch or carry unrelated
    edits. Git state is read from `repository_root` (the diff's repository,
    which is a separate Git repository for nested sub-repositories).
    """
    git_root = repository_root or repo_root
    if mode == LOCAL_FILES_LOCAL:
        return (
            "the checkout contains the change under review; read files locally"
        )
    if mode == LOCAL_FILES_REMOTE:
        return (
            "this repository is not in the local checkout, so no Knowledge Base"
            " rules were resolved; read unchanged code via Gerrit or Code"
            " Search, not local files"
        )
    if mode.startswith(LOCAL_FILES_REF_PREFIX):
        sha = mode[len(LOCAL_FILES_REF_PREFIX) :]
        return (
            f"the change is commit `{sha}`; read files with"
            f" `git -C {git_root} show {sha}:<path>`, not from the working tree"
        )
    try:
        branch = _run_git_query(git_root, "rev-parse", "--abbrev-ref", "HEAD")
        # Ignore submodule pointers: local commits or edits inside a nested
        # repository do not dirty the outer checkout's own files, and nested
        # repositories check their own `git_root`.
        dirty = _run_git_query(
            git_root,
            "--no-optional-locks",
            "status",
            "--porcelain",
            "--untracked-files=no",
            "--ignore-submodules=all",
        )
    except (subprocess.SubprocessError, OSError):
        return (
            "unknown; read unchanged code via `git show origin/main:<path>` or"
            " Code Search"
        )
    if not dirty:
        if branch == "main":
            return "clean `main`; read files locally"
        if _head_matches_origin_main(git_root):
            return "clean `origin/main`; read files locally"
    changes_note = " with local changes" if dirty else ""
    return (
        f"on `{branch}`{changes_note}; read unchanged code via"
        " `git show origin/main:<path>` or Code Search, not local files"
    )


def _unescape_textproto_str(raw_literal: str) -> str:
    """Unescapes the body of a quoted textproto string literal."""
    chars: list[str] = []
    i = 0
    while i < len(raw_literal):
        if raw_literal[i] == "\\" and i + 1 < len(raw_literal):
            nxt = raw_literal[i + 1]
            if nxt in ('"', "'", "\\", "/"):
                chars.append(nxt)
            elif nxt == "n":
                chars.append("\n")
            elif nxt == "t":
                chars.append("\t")
            else:
                chars.append("\\" + nxt)
            i += 2
        else:
            chars.append(raw_literal[i])
            i += 1
    return "".join(chars)


def _strip_textproto_comments(text: str) -> str:
    """Strips `#` comments outside quoted string literals."""
    stripped_lines: list[str] = []
    for line in text.splitlines():
        quote_char = ""
        escaped = False
        cut_index = len(line)
        for idx, ch in enumerate(line):
            if escaped:
                escaped = False
                continue
            if ch == "\\":
                escaped = True
                continue
            if ch in ('"', "'"):
                if not quote_char:
                    quote_char = ch
                elif ch == quote_char:
                    quote_char = ""
            elif ch == "#" and not quote_char:
                cut_index = idx
                break
        stripped_lines.append(line[:cut_index])
    return "\n".join(stripped_lines)


def _capability_group_spans(text: str) -> list[tuple[int, int, int, int]]:
    """Finds `capability_groups { ... }` blocks with quote-aware matching.

    Returns:
      `(outer_start, inner_start, inner_end, outer_end)` offsets per block.
    """
    spans: list[tuple[int, int, int, int]] = []
    depth = 0
    outer_start = inner_start = -1
    for token_match in _BLOCK_TOKEN_RE.finditer(text):
        token = token_match.group(0)
        if token.startswith(('"', "'")):
            continue
        if token.endswith("{"):
            if token.startswith("capability_groups") and inner_start < 0:
                outer_start, inner_start = (
                    token_match.start(),
                    token_match.end(),
                )
                depth = 1
            elif inner_start >= 0:
                depth += 1
        elif token == "}" and inner_start >= 0:
            depth -= 1
            if depth == 0:
                spans.append(
                    (
                        outer_start,
                        inner_start,
                        token_match.start(),
                        token_match.end(),
                    )
                )
                outer_start = inner_start = -1
    return spans


def _extract_capability_group_blocks(text: str) -> list[str]:
    """Extracts the bodies of `capability_groups { ... }` blocks."""
    return [
        text[inner:end] for _, inner, end, _ in _capability_group_spans(text)
    ]


def _strip_capability_group_blocks(text: str) -> str:
    """Removes `capability_groups { ... }` blocks, keeping enclosing fields.

    Top-level fields such as `mixins` and `exclude_rules` live outside the
    groups (`exclude_rules` sits inside `agentic_review { ... }`), so the groups
    are removed rather than keeping only depth-0 tokens.
    """
    pieces: list[str] = []
    last = 0
    for outer_start, _, _, outer_end in _capability_group_spans(text):
        pieces.append(text[last:outer_start])
        last = outer_end
    pieces.append(text[last:])
    return "".join(pieces)


def _read_string(tokens: list[re.Match[str]], i: int) -> tuple[str | None, int]:
    """Reads adjacent string tokens starting at `i` as one concatenated value.

    Returns:
      `(value, next_index)`, with `value` set to `None` if `tokens[i]` is not a
      string.
    """
    parts: list[str] = []
    while i < len(tokens) and tokens[i].group("string") is not None:
        parts.append(_unescape_textproto_str(tokens[i].group("string")[1:-1]))
        i += 1
    return ("".join(parts) if parts else None), i


def _extract_textproto_fields(text: str) -> dict[str, list[str]]:
    """Extracts `field: "..."` and `field: ["...", ...]` from textproto.

    Strings may be single- or double-quoted, and adjacent strings are
    concatenated (`field: "foo " "bar"` is `foo bar`), as in protobuf text
    format.
    """
    fields: dict[str, list[str]] = {}
    tokens = list(_FIELD_TOKEN_RE.finditer(text))
    i = 0
    while i < len(tokens):
        field_name = tokens[i].group("field")
        i += 1
        if not field_name:
            continue
        field_values = fields.setdefault(field_name, [])
        value, i = _read_string(tokens, i)
        if value is not None:
            field_values.append(value)
            continue
        if i < len(tokens) and tokens[i].group("open") is not None:
            i += 1
            while i < len(tokens) and tokens[i].group("close") is None:
                value, next_i = _read_string(tokens, i)
                if value is not None:
                    field_values.append(value)
                    i = next_i
                else:
                    i += 1
            i += 1
    return fields


def _repo_path(repo_root: pathlib.Path, rel_path: str) -> pathlib.Path | None:
    """Joins a metadata path to `repo_root`, or returns `None` if it escapes.

    Metadata paths may be written source-absolute (`//ios/...`); without
    stripping the slashes, `pathlib` would discard `repo_root`.
    """
    joined = pathlib.Path(os.path.normpath(repo_root / rel_path.lstrip("/")))
    if not joined.is_relative_to(repo_root):
        print(
            f"Warning: skipping metadata path outside the checkout: {rel_path}",
            file=sys.stderr,
        )
        return None
    return joined


def _compile_regex_patterns(patterns: Sequence[str]) -> list[re.Pattern[str]]:
    """Compiles regex patterns, skipping any malformed expressions safely."""
    compiled: list[re.Pattern[str]] = []
    for pattern in patterns:
        try:
            compiled.append(re.compile(pattern))
        except re.error as err:
            print(
                f"Warning: skipping invalid regex {pattern!r}: {err}",
                file=sys.stderr,
            )
    return compiled


def _parse_metadata_file(
    metadata_path: pathlib.Path,
) -> tuple[list[str], list[dict[str, Any]], set[str], set[str]]:
    """Parses a `DIR_METADATA` or `COMMON_METADATA` file with caching."""
    if metadata_path in _METADATA_CACHE:
        return _METADATA_CACHE[metadata_path]
    if not metadata_path.is_file():
        empty: tuple[list[str], list[dict[str, Any]], set[str], set[str]] = (
            [],
            [],
            set(),
            set(),
        )
        _METADATA_CACHE[metadata_path] = empty
        return empty

    raw_text = _strip_textproto_comments(
        metadata_path.read_text(encoding="utf-8", errors="replace")
    )
    top_fields = _extract_textproto_fields(
        _strip_capability_group_blocks(raw_text)
    )
    mixins = top_fields.get("mixins", [])
    exclude_skills = {
        p.lstrip("/") for p in top_fields.get("exclude_skills", [])
    }
    exclude_rules = {p.lstrip("/") for p in top_fields.get("exclude_rules", [])}
    groups: list[dict[str, Any]] = []
    for group_block in _extract_capability_group_blocks(raw_text):
        group_fields = _extract_textproto_fields(group_block)
        groups.append(
            {
                "path_expression": _compile_regex_patterns(
                    group_fields.get("path_expression", [])
                ),
                "path_expression_exclusion": _compile_regex_patterns(
                    group_fields.get("path_expression_exclusion", [])
                ),
                "content_patterns": _compile_regex_patterns(
                    group_fields.get("content_patterns", [])
                ),
                "rules": {p.lstrip("/") for p in group_fields.get("rules", [])},
                "skills": {
                    p.lstrip("/")
                    for p in group_fields.get("review_capability_skills", [])
                },
            }
        )

    parsed_metadata = (mixins, groups, exclude_skills, exclude_rules)
    _METADATA_CACHE[metadata_path] = parsed_metadata
    return parsed_metadata


def parse_diff_added_lines(diff_text: str) -> dict[str, list[str]]:
    """Parses a raw or line-numbered diff into `{file_path: [added_lines]}`.

    In plain unified diffs, the line counts of each `@@ -a,b +c,d @@` header
    delimit the hunk, so removed lines that begin with `-- ` (or added lines
    that begin with `++ `) are never mistaken for `---`/`+++` file headers.
    Gerrit's line-numbered format prefixes content with line numbers, so its
    headers are unambiguous. Files that only appear in `diff --git` or
    `rename to` lines (pure renames, mode changes, binary files) are listed
    without added lines.
    """
    added_by_path: dict[str, list[str]] = {}
    current_path: str | None = None
    old_remaining = 0
    new_remaining = 0
    lines = diff_text.splitlines()
    idx = 0
    while idx < len(lines):
        raw_line = lines[idx]
        idx += 1
        if old_remaining > 0 or new_remaining > 0:
            if raw_line.startswith("+"):
                new_remaining -= 1
                if current_path is not None:
                    added_by_path[current_path].append(raw_line[1:])
            elif raw_line.startswith("-"):
                old_remaining -= 1
            elif not raw_line.startswith(
                "\\"
            ):  # "\ No newline at end of file".
                old_remaining -= 1
                new_remaining -= 1
            continue
        git_header_match = _GIT_DIFF_HEADER_RE.match(raw_line)
        if git_header_match:
            current_path = None
            added_by_path.setdefault(git_header_match.group(1), [])
            continue
        if raw_line.startswith("rename to "):
            added_by_path.setdefault(
                raw_line.removeprefix("rename to ").strip(), []
            )
            continue
        hunk_match = _UNIFIED_HUNK_RE.match(raw_line)
        if hunk_match:
            old_remaining = int(hunk_match.group(1) or 1)
            new_remaining = int(hunk_match.group(2) or 1)
            continue
        next_line = lines[idx] if idx < len(lines) else ""
        if raw_line.startswith("--- ") and next_line.startswith("+++ "):
            old_path = raw_line.removeprefix("--- ").strip().removeprefix("a/")
            new_path = next_line.removeprefix("+++ ").strip().removeprefix("b/")
            if new_path == "/dev/null":
                if old_path != "/dev/null":
                    added_by_path.setdefault(old_path, [])
                current_path = None
            else:
                current_path = new_path
                added_by_path.setdefault(current_path, [])
            idx += 1
            continue
        if current_path is None:
            continue
        if raw_line.startswith("+"):
            added_by_path[current_path].append(raw_line[1:])
            continue
        line_match = _GERRIT_ADDED_LINE_RE.match(raw_line)
        if line_match:
            added_by_path[current_path].append(line_match.group(1))
    return added_by_path


def _parse_frontmatter(markdown_content: str) -> dict[str, Any]:
    """Extracts YAML frontmatter dictionary from a Markdown string."""
    if not markdown_content.lstrip().startswith("---"):
        return {}
    parts = markdown_content.lstrip().split("---", 2)
    if len(parts) < 3:
        return {}
    try:
        frontmatter = yaml.safe_load(parts[1])
        if isinstance(frontmatter, dict):
            return frontmatter
    except yaml.YAMLError:
        pass
    return {}


def _extract_rule_summary(
    markdown_content: str, frontmatter: dict[str, Any]
) -> str:
    """Returns the frontmatter `description` or first `**Rule.**` paragraph."""
    desc = " ".join(str(frontmatter.get("description", "")).split())
    if desc:
        return desc
    stripped = markdown_content.lstrip()
    if stripped.startswith("---"):
        parts = stripped.split("---", 2)
        body = parts[2] if len(parts) >= 3 else markdown_content
    else:
        body = markdown_content
    paragraphs = [p.strip() for p in re.split(r"\n\s*\n", body) if p.strip()]
    for para in paragraphs:
        if para.startswith("#"):
            continue
        cleaned = re.sub(r"^\*\*Rule\.\*\*\s*", "", para)
        return " ".join(cleaned.split())
    return ""


def _group_matches_diff(
    group: dict[str, Any], added_by_path: dict[str, list[str]]
) -> bool:
    """Returns whether a `capability_groups` entry matches `added_by_path`."""
    for file_path, added_lines in added_by_path.items():
        if group["path_expression"] and not any(
            rx.fullmatch(file_path) for rx in group["path_expression"]
        ):
            continue
        if any(
            rx.fullmatch(file_path) for rx in group["path_expression_exclusion"]
        ):
            continue
        if group["content_patterns"] and not any(
            rx.search(line)
            for rx in group["content_patterns"]
            for line in added_lines
        ):
            continue
        return True
    return False


def _resolve_directory_capabilities(
    repo_root: pathlib.Path,
    parent_dir: pathlib.PurePosixPath,
    dir_added: dict[str, list[str]],
    include_forced: bool,
) -> tuple[set[str], set[str]]:
    """Resolves `(rules, skills)` for files sharing `parent_dir`."""
    queue: collections.deque[pathlib.Path] = collections.deque(
        [repo_root / DIR_METADATA_FILENAME]
    )
    cur = pathlib.PurePosixPath(".")
    for part in parent_dir.parts:
        cur = cur / part
        queue.append(repo_root / cur / DIR_METADATA_FILENAME)

    if include_forced and any(
        path.startswith(IOS_PATH_PREFIX) for path in dir_added
    ):
        queue.extend(repo_root / rel for rel in FORCED_IOS_KB_METADATA)

    visited: set[pathlib.Path] = set()
    matched_rules: set[str] = set()
    matched_skills: set[str] = set()
    exclude_rules: set[str] = set()
    exclude_skills: set[str] = set()

    while queue:
        meta_path = queue.popleft()
        if meta_path in visited or not meta_path.is_file():
            continue
        visited.add(meta_path)
        mixins, groups, file_excl_skills, file_excl_rules = (
            _parse_metadata_file(meta_path)
        )
        exclude_skills.update(file_excl_skills)
        exclude_rules.update(file_excl_rules)
        for mixin_rel in mixins:
            mixin_path = _repo_path(repo_root, mixin_rel)
            if mixin_path is not None:
                queue.append(mixin_path)

        for group in groups:
            if _group_matches_diff(group, dir_added):
                matched_rules.update(group["rules"])
                matched_skills.update(group["skills"])

    return matched_rules - exclude_rules, matched_skills - exclude_skills


def resolve_capabilities(
    repo_root: pathlib.Path,
    added_by_path: dict[str, list[str]],
    include_forced: bool = True,
) -> tuple[set[str], set[str]]:
    """Returns the `(rules, skills)` that apply to `added_by_path`.

    Follows the `DIR_METADATA` ancestor chain and its `mixins` per parent
    directory (matching `dirmd`), so directory-scoped rules and exclusions do
    not leak across unrelated directories in multi-directory CLs.
    `COMMON_METADATA` is only loaded when referenced via `mixins:` (or
    `FORCED_IOS_KB_METADATA` for `ios/` files when `include_forced` is set).
    """
    if not added_by_path:
        return set(), set()

    by_dir: dict[pathlib.PurePosixPath, dict[str, list[str]]] = (
        collections.defaultdict(dict)
    )
    for rel_path, added_lines in added_by_path.items():
        by_dir[pathlib.PurePosixPath(rel_path).parent][rel_path] = added_lines

    all_rules: set[str] = set()
    all_skills: set[str] = set()
    for parent_dir, dir_added in by_dir.items():
        dir_rules, dir_skills = _resolve_directory_capabilities(
            repo_root, parent_dir, dir_added, include_forced
        )
        all_rules.update(dir_rules)
        all_skills.update(dir_skills)

    return all_rules, all_skills


def normalize_path_prefix(path_prefix: str) -> str:
    """Returns `path_prefix` without a leading `/` and with one trailing `/`."""
    stripped = path_prefix.strip().strip("/")
    return f"{stripped}/" if stripped else NO_PATH_PREFIX


def _resolve_diff(
    repo_root: pathlib.Path, diff_text: str, path_prefix: str
) -> tuple[set[str], set[str]]:
    """Resolves `(rules, skills)` for `diff_text`, or empty sets if none apply.

    `path_prefix` is prepended to every diff path before matching, so diffs of
    nested repositories resolve against the Chromium root's metadata.
    """
    if not repo_root.is_dir() or not diff_text.strip():
        return set(), set()
    prefix = normalize_path_prefix(path_prefix)
    added_by_path = {
        f"{prefix}{path}": lines
        for path, lines in parse_diff_added_lines(diff_text).items()
    }
    if not added_by_path:
        return set(), set()
    return resolve_capabilities(repo_root, added_by_path)


def _format_skills(repo_root: pathlib.Path, matched_skills: set[str]) -> str:
    """Formats the applicable domain review skills, or "" if there are none."""
    if not matched_skills:
        return ""
    skills_buffer = io.StringIO()
    print("## Applicable Domain Review Skills\n", file=skills_buffer)
    for skill_rel in sorted(matched_skills):
        skill_full = _repo_path(repo_root, skill_rel)
        if skill_full is None:
            continue
        frontmatter: dict[str, Any] = {}
        if skill_full.is_file():
            frontmatter = _parse_frontmatter(
                skill_full.read_text(encoding="utf-8", errors="replace")
            )
        skill_name = frontmatter.get(
            "name", pathlib.PurePosixPath(skill_rel).parent.name
        )
        print(f"### {skill_name}", file=skills_buffer)
        print(f"- Path: `{skill_full}`", file=skills_buffer)
        skill_desc = frontmatter.get("description")
        if skill_desc:
            print(
                f"- Description: {str(skill_desc).strip()}",
                file=skills_buffer,
            )
        print(file=skills_buffer)
    return skills_buffer.getvalue().strip()


def _format_rule_entries(
    repo_root: pathlib.Path, matched_rules: set[str]
) -> list[str]:
    """Returns one summary line per matched rule, sorted by rule path."""
    entries: list[str] = []
    for rule_rel in sorted(matched_rules):
        rule_full = _repo_path(repo_root, rule_rel)
        if rule_full is None:
            continue
        frontmatter: dict[str, Any] = {}
        raw_rule_md = ""
        if rule_full.is_file():
            raw_rule_md = rule_full.read_text(
                encoding="utf-8", errors="replace"
            )
            frontmatter = _parse_frontmatter(raw_rule_md)
        rule_id = frontmatter.get("name", pathlib.PurePosixPath(rule_rel).stem)
        severity = frontmatter.get("severity", "should_fix")
        rubric = frontmatter.get("rubric", "general")
        desc = _extract_rule_summary(raw_rule_md, frontmatter)
        entries.append(
            f"- **[{rule_id}]** (`{severity}`, `{rubric}`): {desc}"
            f" — Path: `{rule_full}`"
        )
    return entries


def _format_rules_index(
    entries: list[str], total: int, part: int = 1, parts: int = 1
) -> str:
    """Formats `entries` as the rule index of KB file `part` of `parts`."""
    if not entries:
        return NO_KB_RULES_MSG
    scope = f"{total} matched"
    if parts > 1:
        scope += f"; part {part} of {parts} with {len(entries)} rules"
    return "\n".join(
        [
            f"## Applicable Knowledge Base Rules ({scope})",
            "",
            "Each entry below shows the YAML frontmatter summary (`[rule_id]`,"
            " `severity`, `rubric`, and `description`) and the full file path."
            " Read a rule's file to verify its full rule text, rationale, and"
            " `Bad`/`Good` examples before reporting a violation.",
            "",
            *entries,
        ]
    )


def trim_diff_context(
    diff_text: str, max_context: int = KB_DIFF_CONTEXT_LINES
) -> str:
    """Keeps at most `max_context` context lines around each change.

    Only Gerrit's line-numbered format is trimmed: every line carries its line
    numbers, so dropped lines stay visible as gaps. Plain unified diffs are
    returned unchanged, because dropping lines would invalidate their `@@` line
    counts, and local diffs already use Git's default context.
    """
    if any(_UNIFIED_HUNK_RE.match(line) for line in diff_text.splitlines()):
        return diff_text

    def kept(
        run: list[str], after_change: bool, before_change: bool
    ) -> list[str]:
        head = max_context if after_change else 0
        tail = max_context if before_change else 0
        if head + tail >= len(run):
            return run
        return run[:head] + run[len(run) - tail :]

    out: list[str] = []
    run: list[str] = []
    after_change = False
    for line in diff_text.splitlines():
        if _GERRIT_CONTEXT_LINE_RE.match(line):
            run.append(line)
            continue
        is_change = bool(_GERRIT_CHANGED_LINE_RE.match(line))
        out.extend(kept(run, after_change, is_change))
        run = []
        out.append(line)
        after_change = is_change
    out.extend(kept(run, after_change, False))
    trailing_newline = "\n" if diff_text.endswith("\n") else ""
    return "\n".join(out) + trailing_newline


def checkout_header_lines(
    repo_root: pathlib.Path,
    local_files_mode: str,
    path_prefix: str = NO_PATH_PREFIX,
) -> list[str]:
    """Returns the header lines telling reviewers where to read code.

    `Repository Root` is the directory the diff paths are relative to; it
    differs from `Local Checkout` for nested repositories.
    """
    prefix = normalize_path_prefix(path_prefix)
    repository_root = repo_root / prefix if prefix else repo_root
    local_files = describe_local_files(
        repo_root, local_files_mode, repository_root
    )
    return [
        f"- **Local Checkout**: `{repo_root}`",
        f"- **Repository Root**: `{repository_root}`",
        f"- **Local Files**: {local_files}",
    ]


def _split_balanced(entries: list[str], max_per_part: int) -> list[list[str]]:
    """Splits `entries` into the fewest parts of at most `max_per_part` entries.

    Parts are balanced so sizes differ by at most 1 (e.g. 61 entries with a
    limit of 60 become 31 + 30, and 121 become 41 + 40 + 40), giving every KB
    Checker a similar amount of work. An empty list gives one empty part, so a
    KB file is always written.
    """
    if max_per_part < 1:
        raise ValueError(f"max_per_part must be >= 1, got {max_per_part}")
    parts = max(1, math.ceil(len(entries) / max_per_part))
    base, extra = divmod(len(entries), parts)
    chunks: list[list[str]] = []
    start = 0
    for idx in range(parts):
        end = start + base + (1 if idx < extra else 0)
        chunks.append(entries[start:end])
        start = end
    return chunks


def render_kb_files(
    repo_root: pathlib.Path,
    diff_text: str,
    title: str,
    local_files_mode: str = LOCAL_FILES_MAIN,
    path_prefix: str = NO_PATH_PREFIX,
    max_rules_per_file: int = MAX_RULES_PER_KB_FILE,
) -> tuple[list[str], int, list[str], list[str]]:
    """Renders one KB file per `max_rules_per_file` matched rules.

    Every KB file holds the checkout header, its share of the rule index, and
    the trimmed diff, so each KB Checker can work on one file alone. The domain
    skills are listed in the first file only; the reviewer gets them from
    stdout.

    In `LOCAL_FILES_REMOTE` mode no rules are resolved: the diff's paths do not
    exist under `repo_root`, so its metadata would be the wrong one.

    Returns:
      A tuple `(kb_markdowns, matched_rules_count, skill_paths, header_lines)`;
      `kb_markdowns` has at least one entry.
    """
    matched_rules: set[str] = set()
    matched_skills: set[str] = set()
    if local_files_mode != LOCAL_FILES_REMOTE:
        matched_rules, matched_skills = _resolve_diff(
            repo_root, diff_text, path_prefix
        )
    entries = _format_rule_entries(repo_root, matched_rules)
    skills_md = _format_skills(repo_root, matched_skills)
    skill_paths = re.findall(r"^- Path: `([^`]+)`$", skills_md, re.MULTILINE)
    header_lines = checkout_header_lines(
        repo_root, local_files_mode, path_prefix
    )
    diff_section = ["## Diff", "```diff", trim_diff_context(diff_text), "```"]
    chunks = _split_balanced(entries, max_rules_per_file)
    kb_markdowns: list[str] = []
    for part, chunk in enumerate(chunks, start=1):
        kb_lines = [
            f"# Knowledge Base Capabilities: {title}",
            *header_lines,
            f"- **Matched Rules**: {len(entries)}",
            "",
            _format_rules_index(chunk, len(entries), part, len(chunks)),
            "",
        ]
        if skills_md and part == 1:
            kb_lines.extend([skills_md, ""])
        kb_markdowns.append("\n".join(kb_lines + diff_section))
    return kb_markdowns, len(entries), skill_paths, header_lines


def kb_file_paths(out_path: pathlib.Path, count: int) -> list[pathlib.Path]:
    """Returns `out_path` for one KB file, else `<stem>_<n><suffix>` paths."""
    if count == 1:
        return [out_path]
    return [
        out_path.with_name(f"{out_path.stem}_{n}{out_path.suffix}")
        for n in range(1, count + 1)
    ]


def _remove_previous_kb_files(out_path: pathlib.Path) -> None:
    """Removes KB files of a previous run so no stale part is picked up.

    Only `out_path` and the `<stem>_<n><suffix>` names written by
    `kb_file_paths` are removed.
    """
    out_path.unlink(missing_ok=True)
    part_re = re.compile(
        rf"{re.escape(out_path.stem)}_[1-9]\d*{re.escape(out_path.suffix)}"
    )
    for stale in out_path.parent.iterdir():
        if part_re.fullmatch(stale.name) and not stale.is_dir():
            stale.unlink()


def main() -> int:
    """Parses CLI arguments and writes the KB file(s) for a diff."""
    parser = argparse.ArgumentParser(
        description="Resolve Knowledge Base rules and domain skills for a diff."
    )
    parser.add_argument(
        "--diff",
        required=True,
        help=(
            "Path to a unified or Gerrit line-numbered diff, or `-` for stdin."
        ),
    )
    parser.add_argument(
        "--out",
        required=True,
        help=(
            "Path of the KB markdown file to write. When more than"
            f" {MAX_RULES_PER_KB_FILE} rules match, `<stem>_1<suffix>`,"
            " `<stem>_2<suffix>`, ... are written instead."
        ),
    )
    parser.add_argument(
        "--repo-root",
        default=None,
        help=(
            "Chromium `src` root of a gclient Git checkout (auto-detected from"
            " the cwd if omitted)."
        ),
    )
    parser.add_argument(
        "--title", default="local changes", help="Title for the KB file header."
    )
    parser.add_argument(
        "--path-prefix",
        default=NO_PATH_PREFIX,
        help=(
            "Path of the diff's repository relative to the Chromium root, for"
            " repositories nested in it."
        ),
    )
    parser.add_argument(
        "--local-files",
        required=True,
        type=parse_local_files_mode,
        help=(
            "`local` when the checkout contains the change under review (local"
            " review); `ref:<sha>` when the change is one commit of this"
            " checkout; `main` when the diff comes from elsewhere (e.g."
            " Gerrit); `remote` when the diff's repository is not in this"
            " checkout."
        ),
    )
    args = parser.parse_args()

    if args.diff == STDIN_PATH:
        diff_text = sys.stdin.read()
    else:
        diff_text = pathlib.Path(args.diff).read_text(
            encoding="utf-8", errors="replace"
        )
    if args.repo_root:
        repo_root = check_git_checkout(pathlib.Path(args.repo_root).resolve())
    else:
        repo_root = detect_checkout()

    kb_markdowns, matched_count, skill_paths, header_lines = render_kb_files(
        repo_root,
        diff_text,
        args.title,
        args.local_files,
        args.path_prefix,
    )
    out_path = pathlib.Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    _remove_previous_kb_files(out_path)
    paths = kb_file_paths(out_path, len(kb_markdowns))
    for path, kb_text in zip(paths, kb_markdowns):
        path.write_text(kb_text, encoding="utf-8")
    print(f"Matched {matched_count} KB rules in {len(paths)} KB file(s).")
    # Each `KB file:` line gets its own KB Checker.
    if matched_count:
        for path in paths:
            print(f"KB file: {path}")
    # Reviewers use these instead of reading the rule index in the KB files.
    for line in header_lines:
        print(line)
    for skill_path in skill_paths:
        print(f"Domain skill: {skill_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
