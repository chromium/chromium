# Copyright 2019 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import functools
import re

_MAKO_VAR_RE = re.compile(r"\$\{([A-Za-z_][A-Za-z0-9_]*)\}")


@functools.cache
def _escape_mako_vars(format_string):
    return _MAKO_VAR_RE.sub(r"${{\1}}", format_string)


def format_template(format_string, *args, **kwargs):
    """
    Formats a string like the built-in |format| while preserving plain Mako
    "${var}" identifier placeholders (even if |var| is passed as a keyword
    argument).

        format_template("${template_var} {format_var}", format_var=42)
    will produce
        "${template_var} 42"
    without raising an exception that |template_var| is unbound.  Other
    literal braces (including non-identifier Mako expressions and placeholders
    meant for a later format pass) must be escaped as "{{" and "}}".
    """
    return _escape_mako_vars(format_string).format(*args, **kwargs)


class NonRenderable(object):
    """
    Represents a non-renderable object.

    Unlike a template variable bound to None, which is a valid Python value,
    this object raises an exception when rendered, just like an unbound template
    variable.
    """

    def __init__(self, error_message="Undefined"):
        self._error_message = error_message

    def __bool__(self):
        raise NameError(self._error_message)

    def __str__(self):
        raise NameError(self._error_message)
