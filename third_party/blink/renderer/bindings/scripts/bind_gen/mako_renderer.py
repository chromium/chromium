# Copyright 2019 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import re
import sys

import mako.runtime
import mako.template

_MAKO_TEMPLATE_PASS_KEY = object()

# Matches simple Mako variable interpolations of the form "${var}" or
# "${obj.attr.subattr}". When used with re.split(), even-indexed elements are
# literal text segments and odd-indexed elements are the captured variable
# expressions.
_SIMPLE_VAR_SPLIT_RE = re.compile(
    r"\$\{([A-Za-z_][A-Za-z0-9_]*(?:\.[A-Za-z_][A-Za-z0-9_]*)*)\}"
)


class Renderable(object):
    """Base class for objects rendered directly into MakoRenderer.

    Only the simple-template fast path calls |render()| directly. Templates
    rendered through Mako still convert interpolated values with |str()|, so
    subclasses must also implement |__str__()|.
    """

    __slots__ = ()

    def render(self, renderer):
        raise NotImplementedError()


def _compile_fast_emit(parts):
    """
    Compiles a split template (alternating literal and variable expression
    parts from |_SIMPLE_VAR_SPLIT_RE.split|) into a lightweight closure that
    writes directly to the output buffer, bypassing Mako's template compilation
    and |mako.runtime.Context| creation overhead.
    """
    steps = []
    for i in range(0, len(parts) - 1, 2):
        lit = parts[i]
        var_expr = parts[i + 1]
        var_name, *attr_names = var_expr.split(".")
        steps.append((lit, var_name, tuple(attr_names)))
    tail_lit = parts[-1]

    def _emit(renderer, write, template_vars):
        for lit, var_name, attr_names in steps:
            if lit:
                write(lit)
            try:
                value = template_vars[var_name]
            except KeyError:
                # Match Mako's strict_undefined=True behavior by raising
                # NameError when a referenced template variable is unbound.
                raise NameError(f"'{var_name}' is not defined") from None
            for attr_name in attr_names:
                value = getattr(value, attr_name)
            if isinstance(value, Renderable):
                value.render(renderer)
            else:
                s = str(value)
                if s:
                    write(s)
        if tail_lit:
            write(tail_lit)

    return _emit


class MakoTemplate(object):
    """Represents a compiled template object."""

    _mako_template_cache = {}
    # Cache mapping |template_text| to a compiled |_compile_fast_emit| closure
    # for templates that only use simple variable interpolations.
    _fast_emit_cache = {}

    def __init__(self, template_text):
        assert isinstance(template_text, str)

        self._template_text = template_text
        self._fast_emit = None
        self._template = None

        # Fast path for templates without Mako control lines/blocks ("%").
        # If every "${...}" interpolation in |template_text| is a simple
        # identifier or attribute lookup (leaving no remaining "${" in the
        # literal segments), use a lightweight emitter closure instead of
        # compiling a full Mako template module.
        if "%" not in template_text:
            fast_emit = self._fast_emit_cache.get(template_text)
            if fast_emit is not None:
                self._fast_emit = fast_emit
                return
            parts = _SIMPLE_VAR_SPLIT_RE.split(template_text)
            if all("${" not in lit for lit in parts[0::2]):
                fast_emit = _compile_fast_emit(parts)
                self._fast_emit_cache[template_text] = fast_emit
                self._fast_emit = fast_emit
                return

        template_params = {
            "strict_undefined": True,
        }

        template = self._mako_template_cache.get(template_text)
        if template is None:
            template = mako.template.Template(
                text=template_text, **template_params
            )
            self._mako_template_cache[template_text] = template
        self._template = template

    def mako_template(self, pass_key=None):
        assert pass_key is _MAKO_TEMPLATE_PASS_KEY
        return self._template


class _TextBuffer(object):
    """Lightweight list-backed buffer compatible with Mako's Context."""

    __slots__ = ("data", "write")

    def __init__(self):
        data = []
        self.data = data
        self.write = data.append

    def getvalue(self):
        return "".join(self.data)


class MakoRenderer(object):
    """Represents a renderer object implemented with Mako templates."""

    def __init__(self):
        self._text_buffer = None
        self._caller_stack_on_error = []
        # List of (buffer_index, obj) pairs in strictly ascending index order
        # (so truncate_buffer() can pop from the end); |obj| is converted with
        # str() into |_text_buffer.data[buffer_index]| in to_text().
        self._deferred_literals = []
        # Public read-only attributes (mutate only via push_*/pop_* and
        # render()); exposed directly to avoid property overhead on hot paths.
        # |scope_chain| is an immutable tuple (outermost to innermost) so
        # callers can store it directly in sets.
        self.caller_stack = []
        self.scope_chain = ()

    def reset(self):
        """
        Resets the rendering states of this object.  Must be called before
        the first call to |render| or |render_text|.
        """
        self._text_buffer = _TextBuffer()
        self._deferred_literals.clear()

    def buffer_pos(self):
        return len(self._text_buffer.data)

    def truncate_buffer(self, pos):
        # Mutate in place so cached data.append bindings remain valid.
        del self._text_buffer.data[pos:]
        while self._deferred_literals and self._deferred_literals[-1][0] >= pos:
            self._deferred_literals.pop()

    def to_text(self):
        """Returns the rendering result."""
        assert self._text_buffer is not None
        if self._deferred_literals:
            data = self._text_buffer.data
            for index, obj in self._deferred_literals:
                data[index] = str(obj)
            self._deferred_literals.clear()
        return self._text_buffer.getvalue()

    def render(self, caller, template, template_vars):
        """
        Renders the template with variable bindings.

        It's okay to invoke |render| method recursively and |caller| is pushed
        onto |caller_stack|.

        Args:
            caller: An object to be pushed onto the call stack.
            template: A MakoTemplate.
            template_vars: A dict of template variable bindings.
        """
        assert caller is not None
        assert isinstance(template, MakoTemplate)
        assert isinstance(template_vars, dict)

        self.caller_stack.append(caller)
        mako_template = None

        try:
            if template._fast_emit is not None:
                # Bypass Mako runtime Context allocation for simple templates.
                template._fast_emit(
                    self, self._text_buffer.write, template_vars
                )
            else:
                mako_template = template.mako_template(
                    pass_key=_MAKO_TEMPLATE_PASS_KEY
                )
                mako_context = mako.runtime.Context(
                    self._text_buffer, **template_vars
                )
                mako_template.render_context(mako_context)
        except:
            # Print stacktrace of template rendering.
            module_id = (
                mako_template.module_id if mako_template else "<fast_emit>"
            )
            source = (
                mako_template.source
                if mako_template
                else template._template_text
            )
            sys.stderr.write("\n")
            sys.stderr.write("==== template rendering error ====\n")
            sys.stderr.write(
                "  * name: {}, type: {}\n".format(
                    _guess_caller_name(self.last_caller), type(self.last_caller)
                )
            )
            sys.stderr.write(
                "  * depth: {}, module_id: {}\n".format(
                    len(self.caller_stack), module_id
                )
            )
            sys.stderr.write("---- template source ----\n")
            sys.stderr.write(source)

            # Save the error state at the deepest call.
            current = self.caller_stack
            on_error = self._caller_stack_on_error
            if len(current) <= len(on_error) and all(
                current[i] == on_error[i] for i in range(len(current))
            ):
                pass  # Error happened in a deeper caller.
            else:
                self._caller_stack_on_error = list(self.caller_stack)

            raise
        finally:
            self.caller_stack.pop()

    def render_text(self, text):
        """Renders a plain text as is."""
        assert isinstance(text, str)
        self._text_buffer.write(text)

    def render_deferred(self, obj):
        """Reserves a buffer slot to stringify |obj| in to_text()."""
        self._deferred_literals.append((len(self._text_buffer.data), obj))
        self._text_buffer.write("")

    def push_caller(self, caller):
        self.caller_stack.append(caller)

    def pop_caller(self):
        self.caller_stack.pop()

    def push_scope(self, scope):
        self.scope_chain += (scope,)

    def pop_scope(self):
        assert self.scope_chain
        self.scope_chain = self.scope_chain[:-1]

    @property
    def last_caller(self):
        """Returns the last caller in the call stack of this renderer."""
        return self.caller_stack[-1]

    @property
    def callers_on_error(self):
        """
        Returns the callers of this renderer in the order from the last caller
        to the first caller at the moment when an exception was thrown.
        """
        return reversed(self._caller_stack_on_error)

    @property
    def last_caller_on_error(self):
        """
        Returns the deepest caller at the moment when an exception was thrown.
        """
        return self._caller_stack_on_error[-1]


def _guess_caller_name(caller):
    """Returns the best-guessed name of |caller|."""
    try:
        # Outer CodeNode may have a binding to the caller.
        for name, value in caller.outer.template_vars.items():
            if value is caller:
                return name
        try:
            # Outer ListNode may contain the caller.
            for index, value in enumerate(caller.outer, 1):
                if value is caller:
                    return "{}-of-{}-in-list".format(index, len(caller.outer))
        except:  # noqa: E722
            pass
        return "<no name>"
    except:  # noqa: E722
        return "<unknown>"
