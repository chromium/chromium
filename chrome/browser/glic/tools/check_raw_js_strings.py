#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Checks (and optionally fixes) multi-line JS strings in C++ files.

Enforces the style convention:
  In a C++ file, use `R"js(...)js"` raw string literals for JS code that is
  longer than one line.

Tagging raw strings with `js` enables editor and CodeSearch syntax
highlighting, whereas `R"(...)"` and concatenated `"..."` literals do not.

Detection relies purely on the string literal text (and raw string delimiter),
not surrounding C++ function/variable names, favoring low false positives over
catching every obscure snippet.

Can be run standalone from the command line on files or directories (with
optional `--fix`), or invoked from chrome/browser/glic/PRESUBMIT.py.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import json
import os
from pathlib import Path
import re
import sys
import textwrap

CPP_EXTENSIONS = ('.cc', '.h', '.mm')

# Raw string delimiters that mean JS. Only lowercase 'js' is valid; other
# variants (e.g. 'JS', 'Js', 'javascript') are flagged.
JS_RAW_DELIMITERS_LOWER = frozenset({'js', 'javascript'})

# Content exclusion patterns (clearly non-JS).
_RX_HTML_START = re.compile(
  r'^\s*(?:<!DOCTYPE\b|<!--|<(?:\?xml|html|head|body|div|span|p|script|style|'
  r'svg|iframe|input|button|form|table|thead|tbody|tr|td|th|section|main|'
  r'header|footer|nav|article|aside|a|img|meta|link|title|h[1-6]|ul|ol|li|'
  r'label|select|option|textarea|canvas|video|audio|br|hr|pre|code|strong|em|'
  r'b|i)\b)',
  re.IGNORECASE,
)
_RX_DATA_URL_OR_HTTP_START = re.compile(
  r'^\s*(?:data:[a-zA-Z0-9.+/-]+[,;]|HTTP/\d)',
  re.IGNORECASE,
)
_RX_ANNOTATION_CONTENT = re.compile(r'\bsemantics\s*\{.*\bpolicy\s*\{', re.S)
_RX_JSON_PLACEHOLDER = re.compile(
  r'(?<=[:\[,\s])(?:%[0-9.*-]*[diuxXeEfFgGs]|\$\d+)(?=[,\]\}\s])'
)
# Matches strings starting with a multi-word English sentence (e.g. assertion
# prose like "The Glic panel failed to ... document.hasFocus().").
_RX_ENGLISH_PROSE_START = re.compile(
  r'^\s*[A-Z][a-z]+(?: [A-Za-z][a-z]*){4,}\b'
)
_RX_NOCHECK = re.compile(r'//\s*nocheck\b', re.IGNORECASE)

# Unambiguous JavaScript syntax signals (avoiding prose false positives like
# `"failed to read document.cookie: "` or `"await the response"`).
_RX_STRONG_JS_SYNTAX = re.compile(
  r'(?:'
  # Arrow function: `() => ...`, `el => ...`, `(a, b) => ...`
  r'(?:\)|[A-Za-z_$][\w$]*)\s*=>\s*[\{\(\w\'\"`!\[]'
  # Function expression/declaration: `function(` / `async function foo(`
  r'|\b(?:async\s+)?function\s*(?:[A-Za-z_$][\w$]*)?\s*\('
  # JS variable declaration: `const x =`, `let x =`, `var x =`
  r'|\b(?:const|let|var)\s+(?:[A-Za-z_$][\w$]*|\{[^}]+\}|\[[^\]]+\])\s*='
  # DOM / browser globals with call, assignment, or chained access
  r'|\b(?:document|window|navigator)\.[A-Za-z_$][\w$]*'
  r'(?:\s*[=(]|\.[A-Za-z_$]|\?\.)'
  # Common DOM methods called with `(`
  r'|\??\.(?:querySelector(?:All)?|getElementById|getElementsBy\w+'
  r'|addEventListener|removeEventListener|dispatchEvent|createElement'
  r'|appendChild|scrollIntoView|getBoundingClientRect|setAttribute'
  r'|getAttribute|replaceState|pushState)\s*\('
  # `shadowRoot` access (JS/WebComponents specific)
  r'|\??\.shadowRoot\b'
  # `new Promise(`
  r'|\bnew\s+Promise\s*\('
  # `await` followed by a JS call, member chain, `new`, or paren expr
  r'|\bawait\s+(?:[A-Za-z_$][\w$]*(?:\??\.|\()|new\s+|\()'
  # Strict JS equality operators
  r'|[!=]=='
  r')'
)

# Structural multi-line JS signals for concatenated "..." literals.
_RX_JS_BLOCK_OPENER = re.compile(
  r'(?:=>\s*\{|\bfunction\b[^{;\n]*\{|\b(?:if|else|for|while|try|catch|'
  r'finally|switch)\b[^{;\n]*\{)'
)
_RX_CLOSING_ONLY_SEGMENT = re.compile(r'^\s*[\}\]\);,]+\s*$')
_RX_LEADING_INDENT = re.compile(r'^(?: {2,}|\t)\S')

# JS `[no LineTerminator here]` hazards when joining concatenated C++ segments.
_RX_ASI_HAZARD_END = re.compile(
  r'(?:\b(?:return|throw|break|continue|yield|async))\s*$'
)
_RX_ASI_HAZARD_START = re.compile(r'^\s*(?:=>|\+\+|--)')


@dataclass(frozen=True)
class StringSegment:
  """A single quoted C++ string token."""

  start_line: int
  end_line: int
  start_offset: int
  end_offset: int
  raw_text: str
  content: str


@dataclass(frozen=True)
class CppStringLiteral:
  """A raw string literal or a run of adjacent concatenated string literals."""

  is_raw: bool
  delimiter: str  # Only meaningful when is_raw=True.
  segments: tuple[StringSegment, ...]

  @property
  def start_line(self) -> int:
    return self.segments[0].start_line

  @property
  def end_line(self) -> int:
    return self.segments[-1].end_line

  @property
  def start_offset(self) -> int:
    return self.segments[0].start_offset

  @property
  def end_offset(self) -> int:
    return self.segments[-1].end_offset

  @property
  def line_span(self) -> int:
    return self.end_line - self.start_line + 1

  @property
  def content(self) -> str:
    return ''.join(seg.content for seg in self.segments)


@dataclass(frozen=True)
class Violation:
  """A style violation found in a C++ file."""

  path: str
  start_line: int
  end_line: int
  kind: str  # 'wrong_raw_delimiter', 'untagged_raw_js', 'concatenated_js'
  message: str
  snippet: str = ''
  literal: CppStringLiteral | None = None


def _unescape_cpp_string(inner: str) -> str:
  """Best-effort unescaping of a normal C++ string literal body."""
  out: list[str] = []
  i = 0
  n = len(inner)
  simple = {
    'n': '\n',
    'r': '\r',
    't': '\t',
    '\\': '\\',
    '"': '"',
    "'": "'",
    '0': '\0',
  }
  while i < n:
    ch = inner[i]
    if ch == '\\' and i + 1 < n:
      nxt = inner[i + 1]
      if nxt in simple:
        out.append(simple[nxt])
        i += 2
        continue
      if nxt == '\n':
        i += 2
        continue
    out.append(ch)
    i += 1
  return ''.join(out)


def _has_only_safe_escapes_for_raw_string(inner: str) -> bool:
  """Returns True if `inner` escapes convert losslessly to a raw string."""
  i = 0
  n = len(inner)
  safe = frozenset(('n', 't', '\\', '"', "'", '\n'))
  while i < n:
    if inner[i] == '\\':
      if i + 1 >= n or inner[i + 1] not in safe:
        return False
      i += 2
      continue
    i += 1
  return True


def _extract_encoding_prefix(raw_text: str, is_raw: bool) -> str:
  """Returns the C++ string encoding prefix ('', 'u8', 'u', 'U', or 'L')."""
  marker = 'R"' if is_raw else '"'
  idx = raw_text.find(marker)
  return raw_text[:idx] if idx > 0 else ''


def _match_raw_string_prefix(text: str, pos: int) -> tuple[int, str] | None:
  """If text[pos:] starts a C++ raw string literal, return (body_start, delim).

  Handles optional encoding prefixes (u8, u, U, L) before R"delim(...".
  """
  n = len(text)
  i = pos
  if text.startswith('u8R"', i):
    i += 4
  elif (
    i + 2 < n and text[i] in ('u', 'U', 'L') and text.startswith('R"', i + 1)
  ):
    i += 3
  elif text.startswith('R"', i):
    i += 2
  else:
    return None

  # Make sure the prefix isn't the tail of an identifier (e.g. FOO_R"...").
  if pos > 0 and (text[pos - 1].isalnum() or text[pos - 1] == '_'):
    return None

  # Delimiter is up to 16 chars before '(', no whitespace, backslash, or parens.
  paren_idx = text.find('(', i, min(n, i + 17))
  if paren_idx == -1:
    return None
  delim = text[i:paren_idx]
  if any(c in ' \t\r\n\\()' for c in delim):
    return None
  return paren_idx + 1, delim


def _match_normal_string_prefix(text: str, pos: int) -> int | None:
  """If text[pos:] starts a normal C++ string literal, return quote index."""
  n = len(text)
  if text[pos] == '"':
    return pos
  if pos > 0 and (text[pos - 1].isalnum() or text[pos - 1] == '_'):
    return None
  if text.startswith('u8"', pos):
    return pos + 2
  if pos + 1 < n and text[pos] in ('u', 'U', 'L') and text[pos + 1] == '"':
    return pos + 1
  return None


def extract_cpp_string_literals(text: str) -> list[CppStringLiteral]:
  """Lexes a C++ file and returns all raw and concatenated string literals."""
  literals: list[CppStringLiteral] = []
  n = len(text)
  i = 0
  line = 1

  pending_normal: list[StringSegment] = []

  def flush_pending() -> None:
    if pending_normal:
      literals.append(
        CppStringLiteral(
          is_raw=False,
          delimiter='',
          segments=tuple(pending_normal),
        )
      )
      pending_normal.clear()

  while i < n:
    ch = text[i]

    # Whitespace preserves adjacent string literal concatenation.
    if ch in ' \t\r\n':
      if ch == '\n':
        line += 1
      i += 1
      continue

    # Line comment preserves adjacent string literal concatenation.
    if ch == '/' and i + 1 < n and text[i + 1] == '/':
      nl = text.find('\n', i + 2)
      if nl == -1:
        break
      line += 1
      i = nl + 1
      continue

    # Block comment preserves adjacent string literal concatenation.
    if ch == '/' and i + 1 < n and text[i + 1] == '*':
      end = text.find('*/', i + 2)
      if end == -1:
        break
      line += text.count('\n', i, end + 2)
      i = end + 2
      continue

    # Preprocessor directive line breaks concatenation and is skipped.
    if ch == '#':
      line_start = text.rfind('\n', 0, i) + 1
      if text[line_start:i].strip() == '':
        flush_pending()
        while i < n:
          nl = text.find('\n', i)
          if nl == -1:
            i = n
            break
          continued = nl > 0 and text[nl - 1] == '\\'
          line += 1
          i = nl + 1
          if not continued:
            break
        continue

    # Raw string literal.
    raw_match = _match_raw_string_prefix(text, i)
    if raw_match is not None:
      flush_pending()
      body_start, delim = raw_match
      closing = f'){delim}"'
      close_idx = text.find(closing, body_start)
      if close_idx == -1:
        break
      end_offset = close_idx + len(closing)
      start_line = line
      end_line = start_line + text.count('\n', i, end_offset)
      seg = StringSegment(
        start_line=start_line,
        end_line=end_line,
        start_offset=i,
        end_offset=end_offset,
        raw_text=text[i:end_offset],
        content=text[body_start:close_idx],
      )
      literals.append(
        CppStringLiteral(is_raw=True, delimiter=delim, segments=(seg,))
      )
      line = end_line
      i = end_offset
      continue

    # Normal string literal.
    quote_idx = _match_normal_string_prefix(text, i)
    if quote_idx is not None:
      start_offset = i
      start_line = line
      j = quote_idx + 1
      while j < n:
        c = text[j]
        if c == '\\' and j + 1 < n:
          if text[j + 1] == '\n':
            line += 1
          j += 2
          continue
        if c == '"':
          j += 1
          break
        if c == '\n':
          line += 1
        j += 1
      inner = text[quote_idx + 1 : j - 1] if j > quote_idx + 1 else ''
      pending_normal.append(
        StringSegment(
          start_line=start_line,
          end_line=line,
          start_offset=start_offset,
          end_offset=j,
          raw_text=text[start_offset:j],
          content=_unescape_cpp_string(inner),
        )
      )
      i = j
      continue

    # Any other token breaks adjacent string concatenation.
    flush_pending()

    # Character literal (skip C++14 digit separators like 1'000).
    if ch == "'":
      prev = text[i - 1] if i > 0 else ''
      nxt = text[i + 1] if i + 1 < n else ''
      is_u8_prefix = (
        i >= 2
        and text[i - 2 : i] == 'u8'
        and (i == 2 or not (text[i - 3].isalnum() or text[i - 3] == '_'))
      )
      hex_digits = '0123456789abcdefABCDEF'
      if (
        not is_u8_prefix
        and prev
        and nxt
        and prev in hex_digits
        and nxt in hex_digits
      ):
        i += 1
        continue
      j = i + 1
      while j < n:
        c = text[j]
        if c == '\\' and j + 1 < n:
          if text[j + 1] == '\n':
            line += 1
          j += 2
          continue
        if c == "'":
          j += 1
          break
        if c == '\n':
          line += 1
          j += 1
          break
        j += 1
      i = j
      continue

    i += 1

  flush_pending()
  return literals


def _looks_like_json(content: str) -> bool:
  """Returns True if content is valid JSON (or a printf-templated JSON)."""
  stripped = content.strip()
  if not stripped or stripped[0] not in ('{', '['):
    return False
  try:
    json.loads(stripped, strict=False)
    return True
  except ValueError:
    pass
  # Retry after replacing unquoted printf / JsReplace placeholders (e.g. %d).
  substituted = _RX_JSON_PLACEHOLDER.sub('0', stripped)
  if substituted != stripped:
    try:
      json.loads(substituted, strict=False)
      return True
    except ValueError:
      pass
  return False


def _looks_like_non_js_content(content: str) -> bool:
  """Returns True if content is clearly HTML, JSON, HTTP, data URL, or proto."""
  stripped = content.strip()
  if not stripped:
    return True
  if _RX_HTML_START.match(stripped):
    return True
  if _RX_DATA_URL_OR_HTTP_START.match(stripped):
    return True
  if _RX_ANNOTATION_CONTENT.search(stripped):
    return True
  if _RX_ENGLISH_PROSE_START.match(stripped):
    return True
  if _looks_like_json(stripped):
    return True
  return False


def _looks_like_js_content(content: str) -> bool:
  """Returns True if string content unambiguously looks like JavaScript."""
  if _looks_like_non_js_content(content):
    return False
  return bool(_RX_STRONG_JS_SYNTAX.search(content))


def _count_semicolons_outside_quotes(js: str) -> int:
  """Counts `;` characters outside JS single/double/backtick quotes.

  Strips leading `;` separators (common in StrCat fragments like
  `base::StrCat({kRootJs, "; root.click();"})`) so they aren't counted as a
  separate statement.
  """
  js = js.lstrip(' \t\r\n;')
  count = 0
  in_quote: str | None = None
  i = 0
  n = len(js)
  while i < n:
    ch = js[i]
    if in_quote:
      if ch == '\\':
        i += 2
        continue
      if ch == in_quote:
        in_quote = None
    else:
      if ch in ("'", '"', '`'):
        in_quote = ch
      elif ch == ';':
        count += 1
    i += 1
  return count


def _is_logically_multiline_concat_js(lit: CppStringLiteral) -> bool:
  """Returns True if a concatenated "..." JS literal should use R"js(...)js".

  Distinguishes genuine multi-line JS blocks / multi-statement snippets from
  short 2-line single-expression strings wrapped solely for the 80-column limit.
  """
  if lit.line_span <= 1:
    return False

  content = lit.content

  # 1. Explicit newline inside the string.
  if '\n' in content:
    return True

  # 2. Indented continuation segments (e.g. `"function f() {" "  g();" "}"`).
  for seg in lit.segments[1:]:
    if _RX_LEADING_INDENT.match(seg.content):
      return True

  # 3. Closing-only segment on 3+ line strings
  # (e.g. `"function f() {" "g();" "}"`).
  if lit.line_span >= 3:
    for seg in lit.segments[1:]:
      if _RX_CLOSING_ONLY_SEGMENT.match(seg.content):
        return True

  # 4. JS block opener (function / arrow block / control flow) spanning >1 line.
  if _RX_JS_BLOCK_OPENER.search(content):
    return True

  # 5. Multiple JS statements.
  if _count_semicolons_outside_quotes(content) >= 2:
    return True

  # 6. Long wrapped expressions (4+ lines).
  if lit.line_span >= 4:
    return True

  return False


def _has_nocheck_comment(
  lines: list[str], start_line: int, end_line: int
) -> bool:
  """Returns True if `// nocheck` suppresses this literal."""
  first = max(1, start_line - 1)
  last = min(len(lines), end_line)
  return any(_RX_NOCHECK.search(lines[ln - 1]) for ln in range(first, last + 1))


def _all_segments_raw_safe(lit: CppStringLiteral) -> bool:
  """Returns True if every normal-string segment converts losslessly to raw."""
  for seg in lit.segments:
    quote_idx = seg.raw_text.find('"')
    inner = seg.raw_text[quote_idx + 1 : -1]
    if not _has_only_safe_escapes_for_raw_string(inner):
      return False
  return True


def check_cpp_content(
  path: str,
  text: str,
  changed_lines: set[int] | None = None,
  strict_all_multiline: bool = False,
) -> list[Violation]:
  """Checks C++ source text for multi-line JS string literal violations.

  Args:
    path: Display path of the file.
    text: Full C++ file contents.
    changed_lines: Optional set of 1-based line numbers modified in a CL. When
      provided, only violations overlapping at least one changed line are
      returned.
    strict_all_multiline: If True, also flag 2-3 line wrapped single-expression
      concatenated JS strings.
  """
  violations: list[Violation] = []
  lines = text.splitlines()
  literals = extract_cpp_string_literals(text)

  for lit in literals:
    if changed_lines is not None:
      if not any(lit.start_line <= ln <= lit.end_line for ln in changed_lines):
        continue

    if _has_nocheck_comment(lines, lit.start_line, lit.end_line):
      continue

    # Literals containing `)js"` cannot be written with the `R"js(...)js"` tag.
    if ')js"' in lit.content:
      continue

    if lit.is_raw:
      delim_lower = lit.delimiter.lower()
      # Case 1a: Non-standard JS delimiter (e.g. R"JS(...)JS", R"Js(...)Js", or
      # R"javascript(...)javascript"). Only lowercase R"js(...)js" is accepted.
      if delim_lower in JS_RAW_DELIMITERS_LOWER:
        if lit.delimiter != 'js':
          violations.append(
            Violation(
              path=path,
              start_line=lit.start_line,
              end_line=lit.end_line,
              kind='wrong_raw_delimiter',
              message=(
                f'Use lowercase R"js(...)js" instead of '
                f'R"{lit.delimiter}(...){lit.delimiter}" so editors and '
                f'CodeSearch highlight embedded JavaScript.'
              ),
              snippet=lit.segments[0].raw_text.splitlines()[0],
              literal=lit,
            )
          )
        continue

      # Case 1b: Multi-line untagged R"(...)" containing JS.
      if (
        lit.delimiter == ''
        and lit.line_span > 1
        and _looks_like_js_content(lit.content)
      ):
        violations.append(
          Violation(
            path=path,
            start_line=lit.start_line,
            end_line=lit.end_line,
            kind='untagged_raw_js',
            message=(
              'Use R"js(...)js" instead of R"(...)" for multi-line '
              'JavaScript so editors and CodeSearch highlight it.'
            ),
            snippet=lit.segments[0].raw_text.splitlines()[0],
            literal=lit,
          )
        )
    else:
      # Case 2: Multi-line concatenated "..." JS string.
      if lit.line_span <= 1:
        continue
      if not _all_segments_raw_safe(lit):
        continue
      if not _looks_like_js_content(lit.content):
        continue
      if strict_all_multiline or _is_logically_multiline_concat_js(lit):
        violations.append(
          Violation(
            path=path,
            start_line=lit.start_line,
            end_line=lit.end_line,
            kind='concatenated_js',
            message=(
              'Use a R"js(...)js" raw string literal instead of '
              'multi-line concatenated string literals for JavaScript.'
            ),
            snippet=lit.segments[0].raw_text,
            literal=lit,
          )
        )

  return violations


_JS_REGEX_PRECEDING_KEYWORDS = frozenset(
  {
    'await',
    'case',
    'delete',
    'do',
    'else',
    'in',
    'instanceof',
    'new',
    'of',
    'return',
    'throw',
    'typeof',
    'void',
    'yield',
  }
)
_JS_REGEX_PRECEDING_CHARS = frozenset('([{,;:?=!&|^~+-*%<>')


@dataclass
class _JsScanState:
  """Minimal JS lexer state tracked across concatenated C++ string segments."""

  in_quote: str | None = None
  in_block_comment: bool = False
  in_regex: bool = False
  in_regex_class: bool = False
  can_start_regex: bool = True

  @property
  def in_literal_or_comment(self) -> bool:
    return self.in_quote is not None or self.in_block_comment or self.in_regex


def _advance_js_state(segment: str, state: _JsScanState) -> None:
  """Advances minimal JS string/comment/regex state across `segment`."""
  i = 0
  n = len(segment)
  while i < n:
    ch = segment[i]
    if state.in_block_comment:
      if ch == '*' and i + 1 < n and segment[i + 1] == '/':
        state.in_block_comment = False
        i += 2
        continue
      i += 1
      continue
    if state.in_quote is not None:
      if ch == '\\':
        i += 2
        continue
      if ch == state.in_quote:
        state.in_quote = None
        state.can_start_regex = False
      i += 1
      continue
    if state.in_regex:
      if ch == '\\':
        i += 2
        continue
      if state.in_regex_class:
        if ch == ']':
          state.in_regex_class = False
      else:
        if ch == '[':
          state.in_regex_class = True
        elif ch == '/':
          state.in_regex = False
          state.can_start_regex = False
      i += 1
      continue

    if ch in ' \t\r\n':
      i += 1
      continue
    if ch == '/' and i + 1 < n and segment[i + 1] == '*':
      state.in_block_comment = True
      i += 2
      continue
    if ch == '/' and i + 1 < n and segment[i + 1] == '/':
      nl = segment.find('\n', i + 2)
      if nl == -1:
        break
      i = nl + 1
      continue
    if ch == '/' and state.can_start_regex:
      state.in_regex = True
      state.in_regex_class = False
      i += 1
      continue
    if ch in ("'", '"', '`'):
      state.in_quote = ch
      i += 1
      continue

    if ch.isalpha() or ch in '_$':
      j = i + 1
      while j < n and (segment[j].isalnum() or segment[j] in '_$'):
        j += 1
      ident = segment[i:j]
      state.can_start_regex = ident in _JS_REGEX_PRECEDING_KEYWORDS
      i = j
      continue

    if ch.isdigit():
      j = i + 1
      while j < n and (segment[j].isalnum() or segment[j] in '._'):
        j += 1
      state.can_start_regex = False
      i = j
      continue

    if ch == '}' or ch in _JS_REGEX_PRECEDING_CHARS:
      state.can_start_regex = True
    else:
      state.can_start_regex = False
    i += 1


_JS_MULTI_CHAR_OP_PAIRS = frozenset(
  {
    '?.',
    '??',
    '==',
    '!=',
    '<=',
    '>=',
    '=>',
    '&&',
    '||',
    '++',
    '--',
    '**',
    '<<',
    '>>',
    '+=',
    '-=',
    '*=',
    '/=',
    '%=',
    '&=',
    '|=',
    '^=',
    '..',
  }
)


def _can_insert_newline_between(
  prev_text: str,
  next_text: str,
  state: _JsScanState,
) -> bool:
  """Returns True if inserting `\n` between two JS segments is syntax-safe."""
  if state.in_literal_or_comment:
    return False
  prev_stripped = prev_text.rstrip(' \t')
  next_stripped = next_text.lstrip(' \t')
  if not prev_stripped or not next_stripped:
    return True
  # Never split an identifier/number/keyword or multi-char operator mid-token
  # (e.g. `?.` split across `"...shadowRoot?" ".querySelector(...)"`).
  if (prev_text[-1].isalnum() or prev_text[-1] in '_$') and (
    next_text[0].isalnum() or next_text[0] in '_$'
  ):
    return False
  if (prev_text[-1] + next_text[0]) in _JS_MULTI_CHAR_OP_PAIRS:
    return False
  # Respect JS `[no LineTerminator here]` grammar productions.
  if _RX_ASI_HAZARD_END.search(prev_stripped):
    return False
  if _RX_ASI_HAZARD_START.match(next_stripped):
    return False
  return True


def _mask_cpp_strings_and_comments(text: str) -> str:
  """Replaces C++ string literals, char literals, and comments with spaces."""
  chars = list(text)
  for lit in extract_cpp_string_literals(text):
    for seg in lit.segments:
      for idx in range(seg.start_offset, seg.end_offset):
        if chars[idx] != '\n':
          chars[idx] = ' '
  masked = ''.join(chars)
  masked = re.sub(
    r'//[^\n]*|/\*.*?\*/',
    lambda m: re.sub(r'[^\n]', ' ', m.group(0)),
    masked,
    flags=re.S,
  )
  masked = re.sub(
    r"(?:u8|[uUL])?'(?:\\.|[^'\\\n])*'",
    lambda m: ' ' * len(m.group(0)),
    masked,
  )
  return masked


def _is_adjacent_to_cpp_string_concat(
  masked_text: str, lit: CppStringLiteral
) -> bool:
  """Returns True if `lit` sits inside a C++ `+` or `{..., ...}` concat."""
  before = masked_text[: lit.start_offset].rstrip()
  after = masked_text[lit.end_offset :].lstrip()
  if before.endswith('+') or after.startswith('+'):
    return True
  # First element of an initializer list like `base::StrCat({lit, ...})`.
  if before.endswith('{') and after.startswith(','):
    return True
  # Subsequent element of an initializer list like `base::StrCat({a, lit, b})`.
  if before.endswith(',') and after.startswith((',', '}')):
    paren_depth = 0
    brace_depth = 0
    for ch in reversed(before[:-1]):
      if ch == ')':
        paren_depth += 1
      elif ch == '(':
        if paren_depth == 0:
          return False
        paren_depth -= 1
      elif ch == '}':
        brace_depth += 1
      elif ch == '{':
        if brace_depth == 0 and paren_depth == 0:
          return True
        if brace_depth > 0:
          brace_depth -= 1
      elif ch == ';' and paren_depth == 0 and brace_depth == 0:
        return False
  return False


def _get_statement_indent(text: str, offset: int) -> str:
  """Returns a clean base indentation for closing `)js"` at `offset`."""
  line_start = text.rfind('\n', 0, offset) + 1
  line_prefix = text[line_start:offset]
  leading_spaces = len(line_prefix) - len(line_prefix.lstrip(' '))
  # If the literal sits on a deeply aligned continuation line (e.g. 24 spaces
  # inside a call), use a sensible indent capped at the line's leading spaces.
  return ' ' * leading_spaces


def _build_fixed_literal(
  text: str,
  violation: Violation,
  masked_text: str | None = None,
) -> tuple[str | None, str | None]:
  """Builds a safe R"js(...)js" replacement for `violation`.

  Returns `(replacement_text, skip_reason)`. Exactly one is non-None.
  """
  lit = violation.literal
  if lit is None:
    return None, 'missing literal metadata'

  if lit.is_raw:
    enc = _extract_encoding_prefix(lit.segments[0].raw_text, is_raw=True)
    body = lit.content
    if ')js"' in body:
      return None, 'raw string body already contains )js"'
    return f'{enc}R"js({body})js"', None

  # Concatenated normal string literals.
  # 1. Check encoding prefix compatibility across all segments.
  prefixes = {
    _extract_encoding_prefix(seg.raw_text, is_raw=False) for seg in lit.segments
  }
  non_empty_prefixes = {p for p in prefixes if p}
  if len(non_empty_prefixes) > 1:
    return None, f'mixed string encoding prefixes: {sorted(non_empty_prefixes)}'
  enc = next(iter(non_empty_prefixes), '')

  # 2. Ensure there are no comments between concatenated segments.
  for prev_seg, next_seg in zip(lit.segments, lit.segments[1:]):
    gap = text[prev_seg.end_offset : next_seg.start_offset]
    if gap.strip():
      return None, 'comment between concatenated string segments'

  # 3. Verify all escapes are lossless in a raw string.
  if not _all_segments_raw_safe(lit):
    return None, 'contains escape sequence that cannot safely convert to raw'

  # 4. Skip fragments inside C++ string concatenations (`base::StrCat({...})`
  # or `+`), since wrapping a fragment in newlines/indentation can break ASI,
  # split tokens, or insert newlines inside JS string literals.
  raw_concat = lit.content
  if ')js"' in raw_concat:
    return None, 'content contains )js" delimiter'

  if masked_text is None:
    masked_text = _mask_cpp_strings_and_comments(text)
  if _is_adjacent_to_cpp_string_concat(masked_text, lit):
    return None, 'JS fragment in C++ string concatenation'

  close_indent = _get_statement_indent(text, lit.start_offset)
  body_indent = close_indent + '  '

  if '\n' in raw_concat:
    # Already has explicit newlines — keep exact line structure.
    if '`' in raw_concat:
      # Template literals may contain significant leading whitespace; avoid
      # altering internal indentation.
      body = raw_concat
      if not body.startswith('\n'):
        body = '\n' + body
      if not body.endswith('\n'):
        body = body + '\n'
      return f'{enc}R"js({body}{close_indent})js"', None

    trimmed = raw_concat.strip('\n')
    dedented = textwrap.dedent(trimmed)
    lines = [
      (body_indent + ln.rstrip(' \t')) if ln.strip() else ''
      for ln in dedented.splitlines()
    ]
    return f'{enc}R"js(\n' + '\n'.join(lines) + f'\n{close_indent})js"', None

  # No explicit newlines: join segments with newlines only where JS-safe.
  state = _JsScanState()
  built_lines: list[str] = [lit.segments[0].content]
  _advance_js_state(lit.segments[0].content, state)

  for seg in lit.segments[1:]:
    prev_line = built_lines[-1]
    if _can_insert_newline_between(prev_line, seg.content, state):
      built_lines[-1] = prev_line.rstrip(' \t')
      # Keep author's explicit indentation (2+ spaces); trim a single
      # separator space if present.
      nxt = seg.content
      if nxt.startswith(' ') and not nxt.startswith('  '):
        nxt = nxt[1:]
      built_lines.append(nxt)
    else:
      built_lines[-1] = prev_line + seg.content
    _advance_js_state(seg.content, state)

  if state.in_literal_or_comment:
    return None, 'unclosed JS string, regex, or comment'

  joined = '\n'.join(built_lines)
  if ')js"' in joined:
    return None, 'joined content contains )js" delimiter'

  # Normalize common indentation and indent cleanly inside R"js(...)js".
  if '`' in joined:
    indented_lines = [
      (body_indent + ln.rstrip(' \t')) if ln.strip() else ''
      for ln in built_lines
    ]
  else:
    dedented = textwrap.dedent(joined)
    indented_lines = [
      (body_indent + ln.rstrip(' \t')) if ln.strip() else ''
      for ln in dedented.splitlines()
    ]

  return (
    f'{enc}R"js(\n' + '\n'.join(indented_lines) + f'\n{close_indent})js"',
    None,
  )


def fix_cpp_content(
  path: str,
  text: str,
  changed_lines: set[int] | None = None,
  strict_all_multiline: bool = False,
) -> tuple[str, int, list[tuple[Violation, str]]]:
  """Fixes multi-line JS string literal violations in `text`.

  Returns `(new_text, fixed_count, skipped)` where `skipped` is a list of
  `(violation, reason)` pairs that could not be safely auto-fixed.
  """
  violations = check_cpp_content(
    path,
    text,
    changed_lines=changed_lines,
    strict_all_multiline=strict_all_multiline,
  )
  if not violations:
    return text, 0, []

  masked_text = (
    _mask_cpp_strings_and_comments(text)
    if any(not (v.literal and v.literal.is_raw) for v in violations)
    else None
  )
  replacements: list[tuple[int, int, str]] = []
  skipped: list[tuple[Violation, str]] = []

  for v in violations:
    replacement, skip_reason = _build_fixed_literal(
      text, v, masked_text=masked_text
    )
    if replacement is None:
      skipped.append((v, skip_reason or 'unsafe to auto-fix'))
      continue
    assert v.literal is not None
    replacements.append(
      (v.literal.start_offset, v.literal.end_offset, replacement)
    )

  # Apply replacements from back to front so earlier offsets remain valid.
  new_text = text
  for start_off, end_off, repl in sorted(
    replacements, key=lambda r: r[0], reverse=True
  ):
    new_text = new_text[:start_off] + repl + new_text[end_off:]

  return new_text, len(replacements), skipped


def _format_line_ranges(violations: list[Violation]) -> str:
  """Formats violation spans as compact `start-end,start-end` CLI specifier."""
  ranges = []
  for v in violations:
    ranges.append(
      f'{v.start_line}'
      if v.start_line == v.end_line
      else f'{v.start_line}-{v.end_line}'
    )
  return ','.join(ranges)


def CheckRawJsStrings(input_api, output_api):
  """PRESUBMIT entry point for chrome/browser/glic/PRESUBMIT.py."""

  def file_filter(affected_file):
    return input_api.FilterSourceFile(
      affected_file,
      files_to_check=[r'^chrome/browser/glic/.*\.(cc|h|mm)$'],
    )

  items: list[str] = []
  fix_targets: list[str] = []
  for f in input_api.AffectedFiles(
    include_deletes=False, file_filter=file_filter
  ):
    path = f.LocalPath().replace('\\', '/')
    text = '\n'.join(f.NewContents())
    changed_lines = {line_num for line_num, _ in f.ChangedContents()}
    file_violations = check_cpp_content(path, text, changed_lines=changed_lines)
    if file_violations:
      fix_targets.append(f'{path}:{_format_line_ranges(file_violations)}')
    for v in file_violations:
      loc = (
        f'{v.path}:{v.start_line}'
        if v.start_line == v.end_line
        else f'{v.path}:{v.start_line}-{v.end_line}'
      )
      items.append(f'{loc}: {v.message}')

  if not items:
    return []

  fix_cmd = (
    'python3 chrome/browser/glic/tools/check_raw_js_strings.py --fix '
    + ' '.join(fix_targets)
  )
  return [
    output_api.PresubmitError(
      'Multi-line JavaScript in C++ files must use R"js(...)js" raw '
      'string literals for syntax highlighting and readability. Add '
      '"// nocheck" to suppress false positives. You can auto-fix with:\n  '
      + fix_cmd,
      items=items,
    )
  ]


_RX_PATH_WITH_LINES = re.compile(r'^(.*):(\d+(?:-\d+)?(?:,\d+(?:-\d+)?)*)$')


def _parse_path_spec(raw_spec: str) -> tuple[Path, set[int] | None]:
  """Parses `path` or `path:start-end,line` into `(Path, line_set | None)`."""
  p = Path(raw_spec)
  if p.exists():
    return p, None
  m = _RX_PATH_WITH_LINES.match(raw_spec)
  if not m:
    return p, None
  line_set: set[int] = set()
  for part in m.group(2).split(','):
    if '-' in part:
      start_s, end_s = part.split('-', 1)
      line_set.update(range(int(start_s), int(end_s) + 1))
    else:
      line_set.add(int(part))
  return Path(m.group(1)), line_set


def _iter_cpp_targets(
  raw_specs: list[str], include_internal: bool
) -> list[tuple[Path, set[int] | None]]:
  """Collects `(Path, optional_line_filter)` targets from CLI arguments."""
  result: list[tuple[Path, set[int] | None]] = []
  for raw_spec in raw_specs:
    p, line_set = _parse_path_spec(raw_spec)
    if p.is_file():
      if p.suffix in CPP_EXTENSIONS:
        result.append((p, line_set))
    elif p.is_dir():
      for root, dirs, files in os.walk(p):
        dirs[:] = sorted(
          d
          for d in dirs
          if d != '.git'
          and (include_internal or not (Path(root) / d / '.git').exists())
        )
        for fname in sorted(files):
          if fname.endswith(CPP_EXTENSIONS):
            result.append((Path(root) / fname, None))
  return result


def main(argv: list[str] | None = None) -> int:
  parser = argparse.ArgumentParser(
    description=(
      'Check (or fix) C++ files for multi-line JS not using R"js(...)js".'
    )
  )
  parser.add_argument(
    'paths',
    nargs='+',
    help='Files (optionally path:start-end,...) or directories to check.',
  )
  parser.add_argument(
    '--fix',
    action='store_true',
    help='Rewrite violations in-place using R"js(...)js" where safe.',
  )
  parser.add_argument(
    '--strict-all-multiline',
    action='store_true',
    help='Also flag 2-3 line wrapped single-expression JS strings.',
  )
  parser.add_argument(
    '--include-internal',
    action='store_true',
    help='Descend into nested git repositories (e.g. e2e_test/internal).',
  )
  parser.add_argument(
    '--json',
    action='store_true',
    help='Emit violations as JSON (check mode only).',
  )
  args = parser.parse_args(argv)

  targets = _iter_cpp_targets(
    args.paths, include_internal=args.include_internal
  )

  if args.fix:
    total_fixed = 0
    total_skipped = 0
    modified_files = 0
    for fpath, line_filter in targets:
      try:
        text = fpath.read_text(encoding='utf-8')
      except (OSError, UnicodeDecodeError) as e:
        print(f'Warning: could not read {fpath}: {e}', file=sys.stderr)
        continue
      new_text, fixed_count, skipped = fix_cpp_content(
        str(fpath),
        text,
        changed_lines=line_filter,
        strict_all_multiline=args.strict_all_multiline,
      )
      if fixed_count > 0 and new_text != text:
        fpath.write_text(new_text, encoding='utf-8')
        modified_files += 1
        total_fixed += fixed_count
        print(f'Fixed {fixed_count} violation(s) in {fpath}')
      for v, reason in skipped:
        total_skipped += 1
        print(
          f'Skipped {v.path}:{v.start_line}-{v.end_line}: {reason}',
          file=sys.stderr,
        )
    print(
      f'\nFixed {total_fixed} violation(s) across {modified_files} file(s)'
      f' ({total_skipped} skipped).',
      file=sys.stderr,
    )
    return 1 if total_skipped else 0

  all_violations: list[Violation] = []
  for fpath, line_filter in targets:
    try:
      text = fpath.read_text(encoding='utf-8')
    except (OSError, UnicodeDecodeError) as e:
      print(f'Warning: could not read {fpath}: {e}', file=sys.stderr)
      continue
    all_violations.extend(
      check_cpp_content(
        str(fpath),
        text,
        changed_lines=line_filter,
        strict_all_multiline=args.strict_all_multiline,
      )
    )

  if args.json:
    print(
      json.dumps(
        [
          {
            'path': v.path,
            'start_line': v.start_line,
            'end_line': v.end_line,
            'kind': v.kind,
            'message': v.message,
            'snippet': v.snippet,
          }
          for v in all_violations
        ],
        indent=2,
      )
    )
  else:
    for v in all_violations:
      print(f'{v.path}:{v.start_line}-{v.end_line} [{v.kind}]: {v.snippet}')
    print(
      f'\nChecked {len(targets)} files, found {len(all_violations)} '
      'violations.',
      file=sys.stderr,
    )

  return 1 if all_violations else 0


if __name__ == '__main__':
  sys.exit(main())
