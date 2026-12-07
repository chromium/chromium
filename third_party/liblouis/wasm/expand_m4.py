#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Expands the m4 templates of liblouis braille tables.

Upstream generates some braille tables (e.g. nl-NL-g0.utb) at build time with
`m4 -G <table>.in > <table>`. m4 is not part of the Chromium build, so this
module implements the subset of `m4 -G` that the templates use:

- comments (`#` to the end of the line), which are copied without expansion,
- quoted strings, and changequote() with two non-empty quotes,
- dnl,
- define() of macros that use $0 to $9 in their body,
- calls of the defined macros, with or without arguments.

Any other m4 builtin that `m4 -G` would expand at that point raises M4Error,
so a template can never be expanded differently from upstream silently.

Usage: expand_m4.py <template> prints the expansion, like `m4 -G <template>`.
"""

import re
import string
import sys

# Builtins that `m4 -G` expands even when they are not followed by '('.
_BUILTINS_WITHOUT_ARGS = frozenset([
    'changecom',
    'changequote',
    'divert',
    'divnum',
    'dnl',
    'dumpdef',
    'm4exit',
    'sysval',
    'traceoff',
    'traceon',
    'undivert',
    'unix',
])

# Builtins that `m4 -G` expands only when they are followed by '('.
_BUILTINS_WITH_ARGS = frozenset([
    'decr',
    'define',
    'defn',
    'errprint',
    'eval',
    'ifdef',
    'ifelse',
    'include',
    'incr',
    'index',
    'len',
    'm4wrap',
    'maketemp',
    'mkstemp',
    'popdef',
    'pushdef',
    'shift',
    'sinclude',
    'substr',
    'syscmd',
    'translit',
    'undefine',
])

_NAME_START = frozenset(string.ascii_letters + '_')
_NAME_CHARS = _NAME_START | frozenset(string.digits)
_WHITESPACE = frozenset(' \t\n\r\f\v')
# `m4 -G` reads a single digit after '$': $19 is $1 followed by 9.
_PARAMETER_RE = re.compile(r'\$([0-9#*@])')


class M4Error(Exception):
  pass


class _Expander:

  def __init__(self, text):
    # Expansions are pushed back in front of the unread input and rescanned,
    # as m4 does.
    self._text = text
    self._pos = 0
    self._lquote = '`'
    self._rquote = "'"
    self._macros = {}

  def expand(self):
    out = []
    while True:
      token = self._next_token()
      if token is None:
        return ''.join(out)
      kind, value = token
      out.append(self._expand_name(value) if kind == 'name' else value)

  def _push_back(self, text):
    self._text = text + self._text[self._pos:]
    self._pos = 0

  def _context(self):
    return repr(self._text[self._pos:self._pos + 60])

  def _next_token(self):
    """Returns the next (kind, value) token, or None at the end of input.

    A 'string' token's value is the quoted text without the outer quotes.
    """
    text = self._text
    pos = self._pos
    if pos >= len(text):
      return None
    c = text[pos]
    if c == '#':
      end = text.find('\n', pos)
      if end < 0:
        # m4 fails with "end of file in comment".
        raise M4Error('Unterminated comment: ' + repr(text[pos:pos + 60]))
      self._pos = end + 1
      return ('comment', text[pos:end + 1])
    if c in _NAME_START:
      end = pos + 1
      while end < len(text) and text[end] in _NAME_CHARS:
        end += 1
      self._pos = end
      return ('name', text[pos:end])
    if text.startswith(self._lquote, pos):
      start = pos + len(self._lquote)
      i = start
      depth = 1
      while i < len(text):
        if text.startswith(self._rquote, i):
          depth -= 1
          if depth == 0:
            self._pos = i + len(self._rquote)
            return ('string', text[start:i])
          i += len(self._rquote)
        elif text.startswith(self._lquote, i):
          depth += 1
          i += len(self._lquote)
        else:
          i += 1
      raise M4Error('Unterminated quoted string: ' + repr(text[pos:pos + 60]))
    self._pos = pos + 1
    return ('char', c)

  def _expand_name(self, name):
    """Expands the macro call that starts with `name`.

    Returns the text to output. A macro's expansion is pushed back to be
    rescanned instead, and '' is returned.
    """
    is_call = self._text.startswith('(', self._pos)
    if name in self._macros:
      args = self._collect_args() if is_call else []
      self._push_back(self._substitute(name, self._macros[name], args))
      return ''
    if name in _BUILTINS_WITHOUT_ARGS or (is_call and
                                          name in _BUILTINS_WITH_ARGS):
      return self._builtin(name, self._collect_args() if is_call else None)
    return name

  def _skip_whitespace(self):
    while self._pos < len(self._text) and self._text[self._pos] in _WHITESPACE:
      self._pos += 1

  def _collect_args(self):
    assert self._text.startswith('(', self._pos)
    self._pos += 1
    args = []
    current = []
    depth = 0
    self._skip_whitespace()
    while True:
      token = self._next_token()
      if token is None:
        raise M4Error('Unterminated argument list')
      kind, value = token
      if kind == 'name':
        current.append(self._expand_name(value))
      elif kind != 'char':
        current.append(value)
      elif value == '(':
        depth += 1
        current.append(value)
      elif value == ')':
        if depth == 0:
          args.append(''.join(current))
          return args
        depth -= 1
        current.append(value)
      elif value == ',' and depth == 0:
        args.append(''.join(current))
        current = []
        self._skip_whitespace()
      else:
        current.append(value)

  def _substitute(self, name, body, args):

    def replace(match):
      parameter = match.group(1)
      if not parameter.isdigit():
        raise M4Error(f'Unsupported parameter ${parameter} in macro {name}')
      index = int(parameter)
      if index == 0:
        return name
      return args[index - 1] if index <= len(args) else ''

    return _PARAMETER_RE.sub(replace, body)

  def _builtin(self, name, args):
    if name == 'dnl' and args is None:
      end = self._text.find('\n', self._pos)
      self._pos = len(self._text) if end < 0 else end + 1
      return ''
    if name == 'define' and 1 <= len(args) <= 2 and args[0]:
      if (args[0] in _BUILTINS_WITHOUT_ARGS
          or args[0] in _BUILTINS_WITH_ARGS):
        raise M4Error(f'Redefining the m4 builtin {args[0]} is not supported')
      self._macros[args[0]] = args[1] if len(args) == 2 else ''
      return ''
    if name == 'changequote' and args is not None and len(args) == 2 and all(
        args):
      self._lquote, self._rquote = args
      return ''
    raise M4Error(f'Unsupported use of the m4 builtin {name} before ' +
                  self._context())


def expand(text):
  """Returns `text` expanded like `m4 -G` does, or raises M4Error."""
  return _Expander(text).expand()


def expand_bytes(data):
  """Like expand(), byte for byte: m4 itself does not decode its input."""
  return expand(data.decode('latin-1')).encode('latin-1')


def main(argv):
  if len(argv) != 2:
    sys.exit(f'Usage: {argv[0]} <template>')
  with open(argv[1], 'rb') as f:
    data = f.read()
  sys.stdout.buffer.write(expand_bytes(data))


if __name__ == '__main__':
  main(sys.argv)
