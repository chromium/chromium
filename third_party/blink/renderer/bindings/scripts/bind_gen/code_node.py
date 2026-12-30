# Copyright 2019 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""
The code generator generates code based on a graph of code fragments.  Each node
of the graph is represented with CodeNode and its subclasses.  This module
provides a collection of the classes that represent code nodes independent from
specific bindings, such as ECMAScript bindings.
"""

from .codegen_accumulator import CodeGenAccumulator
from .codegen_format import format_template
from .codegen_tracing import CodeGenTracing
from .mako_renderer import MakoRenderer
from .mako_renderer import MakoTemplate
from .mako_renderer import Renderable


def render_code_node(code_node):
    """
    Renders |code_node| and turns it into text letting |code_node| apply all
    necessary changes (side effects).  Returns the resulting text.
    """
    assert isinstance(code_node, CodeNode)
    assert code_node.outer is None

    renderer = code_node.renderer
    renderer.reset()
    code_node.render(renderer)
    return renderer.to_text()


class Likeliness(object):
    """
    Represents how much likely a code node will be executed.

    Used in SymbolScopeNode in order to determine where SymbolDefinitionNodes
    should be inserted.  Likeliness level can change only at SymbolScopeNode.

    Relational operators are supported, and it's guaranteed to be:
      NEVER < UNLIKELY < LIKELY < ALWAYS
    """

    class Level(int):
        pass

    NEVER = Level(0)
    UNLIKELY = Level(1)
    LIKELY = Level(2)
    ALWAYS = Level(3)


class CodeNode(Renderable):
    """
    This is the base class of all code fragment nodes.  CodeNode represents
    a tree of templated text.

    - Tree structure
    CodeNode can be nested and |outer| points to the nesting CodeNode.  Also
    CodeNode can make a sequence and |prev| points to the previous CodeNode.
    See also |ListNode|.

    - Template rendering
    CodeNode has template text and template variable bindings.  Either of
    |__str__| or |render| produces a text of generated code, which is
    accumulated into the |renderer| object.

    - Code generation at rendering time
    It's allowed by design that |__str__| and |render| have side effects on
    rendering states, hence repeated calls may produce different texts.
    However, the resulting text must converge when the rendering is done enough
    times.
    See also |SymbolScopeNode| and |SymbolNode|.
    """

    _gensym_seq_id = 0

    @classmethod
    def gensym(cls):
        """
        Creates a new template variable that never conflicts with anything.

        The name 'gensym' came from 'gensym' (generated symbol) in Lisp that
        exists for exactly the same purpose.

        Note that |gensym| is used to produce a new Mako template variable while
        SymbolNode is used to represent a code symbol (such as a local variable)
        in generated code.

        Bad example:
            template_text = "abc ${tmp} xyz"
            a = CodeNodeA(template_text='123')
            b = CodeNodeB(template_text=template_text, {'tmp': a})
        |b| expects "abc 123 xyz" but what if 'tmp' were already bound to
        something else?

        Good example:
            sym = CodeNode.gensym()
            template_text = format_template(
                "abc ${{{node_a}}} xyz", node_a=sym)
            a = CodeNodeA(template_text='123')
            b = CodeNodeB(template_text=template_text, {sym: a})
        "{{" and "}}" are literal of "{" and "}" themselves, and the innermost
        "{node_a}" will be replaced with |sym|.  The resulting template text
        will be "abc ${gensym1} xyz" when |sym| is 'gensym1'.
        """
        cls._gensym_seq_id += 1
        return "gensym{}".format(cls._gensym_seq_id)

    def __init__(self, template_text=None, template_vars=None):
        assert template_text is None or isinstance(template_text, str)
        assert template_vars is None or isinstance(template_vars, dict)

        # The outer CodeNode or None iff this is a top-level node
        self._outer = None
        # The previous CodeNode if this is a Sequence or None
        self._prev = None

        # Mako's template text, bindings dict
        if template_text is None:
            self._template = None
        else:
            self._template = MakoTemplate(template_text)

        # Template variable bindings
        self._own_template_vars = None
        self._base_template_vars = None
        self._cached_template_vars = None

        self._accumulator = None  # CodeGenAccumulator
        self._accumulate_requests = None

        self._renderer = None  # MakoRenderer

        # Lazily allocated dict from a SymbolNode to a set of tuples of
        # SymbolScopeNodes where the symbol was used during the current or
        # previous render pass.
        self._symbol_to_scope_chains = None

        if template_vars:
            self.add_template_vars(template_vars)

        # For ease of debugging, render which line of Python code created this
        # CodeNode object when the code generation tracing is enabled.
        self._cg_tracing_caller_callframe = None

    def __str__(self):
        """
        Renders this CodeNode object directly into the renderer's text buffer
        and always returns the empty string.  This is because it's faster to
        accumulate the rendering result directly in a single text buffer than
        making a lot of string pieces and concatenating them.

        This function is supposed to be used in a Mako template as ${code_node}.
        """
        renderer = self.renderer
        assert renderer

        self.render(renderer)
        return ""

    def render(self, renderer):
        """
        Renders this CodeNode object as a text string and also propagates
        updates to related CodeNode objects.  As this method has side-effects
        not only to this object but also other related objects, the resulting
        text may change on each invocation.
        """
        last_symbol_to_scope_chains = self._symbol_to_scope_chains
        self._symbol_to_scope_chains = None

        self._render(renderer, last_symbol_to_scope_chains)
        if self._cg_tracing_caller_callframe and CodeGenTracing.is_enabled():
            renderer.render_text(str(self._cg_tracing_caller_callframe))

        if self._accumulate_requests:
            accumulator = self.accumulator
            assert accumulator
            for request in self._accumulate_requests:
                request(accumulator)
            self._accumulate_requests = None

    def _render(self, renderer, last_symbol_to_scope_chains):
        """
        Renders this CodeNode object as a text string and also propagates
        updates to related CodeNode objects.

        Only limited subclasses may override this method.
        """
        renderer.render(
            caller=self,
            template=self._template,
            template_vars=self.template_vars,
        )

    @property
    def outer(self):
        """Returns the outer CodeNode or None iff this is a top-level node."""
        return self._outer

    def set_outer(self, outer):
        assert isinstance(outer, CodeNode)
        assert self._outer is None
        self._outer = outer

    def reset_outer(self, outer):
        assert isinstance(outer, CodeNode) or outer is None
        self._outer = outer

    @property
    def prev(self):
        """Returns the previous CodeNode if this is a Sequence or None."""
        return self._prev

    def set_prev(self, prev):
        assert isinstance(prev, CodeNode)
        assert self._prev is None
        self._prev = prev

    def reset_prev(self, prev):
        assert isinstance(prev, CodeNode) or prev is None
        self._prev = prev

    def outer_scope(self):
        """Returns the outer scope closest to this scope or None."""
        node = self._outer
        while node is not None:
            if isinstance(node, SymbolScopeNode):
                return node
            node = node._outer
        return None

    def outermost(self):
        """Returns the outermost node, i.e. the node whose |outer| is None."""
        node = self
        while node._outer is not None:
            node = node._outer
        return node

    def inclusive_outers(self):
        """
        Returns a list of outer nodes including this node in order from this
        node to the outermost node.
        """
        outers = []
        node = self
        while node is not None:
            outers.append(node)
            node = node._outer
        return outers

    @property
    def template_vars(self):
        """
        Returns the template variable bindings available at this point, i.e.
        bound at this node or outer nodes.

        CAUTION: This accessor caches and may share the returned dict across
        nodes; callers must treat it as read-only and must not call this
        accessor during construction of a code node tree.
        """
        if self._cached_template_vars is not None:
            return self._cached_template_vars

        if self._base_template_vars is None:
            parent_vars = (
                self._outer.template_vars if self._outer is not None else {}
            )
            if self._own_template_vars is None:
                self._cached_template_vars = parent_vars
                return parent_vars
            bindings = dict(parent_vars)
            own_vars_nodes = (self,)
        else:
            bindings = dict(self._base_template_vars)
            own_vars_nodes = self.inclusive_outers()

        for node in own_vars_nodes:
            if node._own_template_vars is None:
                continue
            for name, value in node._own_template_vars.items():
                assert name not in bindings, (
                    "Duplicated template variable binding: {}".format(name)
                )
                bindings[name] = value

        self._cached_template_vars = bindings
        return bindings

    @property
    def own_template_vars(self):
        """Returns the template variables bound at this code node."""
        return self._own_template_vars

    def add_template_var(self, name, value):
        assert self._cached_template_vars is None
        if self._own_template_vars is None:
            self._own_template_vars = {}
        assert isinstance(name, str)
        assert name not in self._own_template_vars, (
            "Duplicated template variable binding: {}".format(name)
        )
        if isinstance(value, CodeNode):
            value.set_outer(self)
        self._own_template_vars[name] = value

    def add_template_vars(self, template_vars):
        assert isinstance(template_vars, dict)
        for name, value in template_vars.items():
            self.add_template_var(name, value)

    @property
    def base_template_vars(self):
        """
        Returns the base template variables if it's set at this code node.

        The base template variables are a set of template variables that of
        the innermost code node takes effect.  It means that the base template
        variables are layered and shadowable.
        """
        return self._base_template_vars

    def set_base_template_vars(self, template_vars):
        assert self._cached_template_vars is None
        assert isinstance(template_vars, dict)
        for name, value in template_vars.items():
            assert isinstance(name, str)
            assert not isinstance(value, CodeNode)
        assert self._base_template_vars is None
        self._base_template_vars = template_vars

    @property
    def accumulator(self):
        # Always consistently use the accumulator of the root node.
        if self._outer is None:
            return self._accumulator
        return self.outermost()._accumulator

    def set_accumulator(self, accumulator):
        assert isinstance(accumulator, CodeGenAccumulator)
        assert self._accumulator is None
        self._accumulator = accumulator

    def accumulate(self, request):
        """
        While rendering the code node, |request| will be called with the
        argument of self.accumulator.
        """
        assert callable(request)
        if self._accumulate_requests is None:
            self._accumulate_requests = []
        self._accumulate_requests.append(request)

    @property
    def renderer(self):
        # Always consistently use the renderer of the root node.
        if self._outer is None:
            return self._renderer
        return self.outermost()._renderer

    def set_renderer(self, renderer):
        assert isinstance(renderer, MakoRenderer)
        assert self._renderer is None
        self._renderer = renderer

    def capture_caller_for_tracing(self):
        """Captures the caller function information for a debugging purpose."""
        assert not self._cg_tracing_caller_callframe
        self._cg_tracing_caller_callframe = CodeGenTracing.capture_caller()


class EmptyNode(CodeNode):
    """Represents the zero-length text and renders nothing."""

    def __init__(self):
        CodeNode.__init__(self)

    def _render(self, renderer, last_symbol_to_scope_chains):
        pass


class LiteralNode(CodeNode):
    """
    Represents a literal text, which will be rendered as is without any template
    magic applied.  The given literal text object will be stringified on each
    rendering.
    """

    def __init__(self, literal_text):
        CodeNode.__init__(self)

        self._literal_text = literal_text

    def _render(self, renderer, last_symbol_to_scope_chains):
        renderer.push_caller(self)
        try:
            renderer.render_text(str(self._literal_text))
        finally:
            renderer.pop_caller()


class DeferredLiteralNode(CodeNode):
    """
    Represents a literal text whose stringification is deferred until
    MakoRenderer.to_text(), after all rendering passes and accumulate requests
    have completed.  Callers must ensure str(literal_text) does not mutate
    renderer state or depend on the render call stack.
    """

    def __init__(self, literal_text):
        CodeNode.__init__(self)

        self._literal_text = literal_text

    def _render(self, renderer, last_symbol_to_scope_chains):
        renderer.render_deferred(self._literal_text)


def TextNode(template_text):
    """
    Represents a template text node.

    TextNode is designed to be a leaf node of a code node tree.  TextNode
    represents a template text while LiteralNode represents a literal text.
    All template magics will be applied to |template_text|.

    This function is pretending to be a CodeNode subclass and instantiates one
    of text-ish code node subclass depending on the content of |template_text|.
    """
    assert isinstance(template_text, str)

    if "$" in template_text or "%" in template_text:
        node = _TextNode(template_text)
        if CodeGenTracing.is_enabled():
            node.capture_caller_for_tracing()
        return node
    elif template_text:
        node = LiteralNode(template_text)
        if CodeGenTracing.is_enabled():
            node.capture_caller_for_tracing()
        return node
    else:
        return EmptyNode()


class _TextNode(CodeNode):
    """
    Represents a template text node.

    TextNode is designed to be a leaf node of a code node tree.  TextNode
    represents a template text while LiteralNode represents a literal text.
    All template magics will be applied to |template_text|.
    """

    def __init__(self, template_text):
        CodeNode.__init__(self, template_text=template_text)


def FormatNode(format_string, *args, **argv):
    """
    Represents a template text node, which is produced by applying
    codegen_format.format_template to the arguments.
    """
    return TextNode(format_template(format_string, *args, **argv))


class CompositeNode(CodeNode):
    """
    Represents a composition of multiple code nodes.

    Instead of generating globally unique symbol names via |CodeNode.gensym|
    on every instantiation (which would produce a distinct |template_text|
    each time and defeat |MakoTemplate._mako_template_cache|), this class uses
    deterministic placeholder names ("__c_a0", "__c_k_<key>", etc.) and caches
    the formatted |template_text| by
    |(template_format_str, len(args), frozenset(kwargs))|.

    To prevent those deterministic placeholder names from colliding across
    nested CompositeNodes (since |CodeNode.template_vars| merges
    |own_template_vars| from all outer nodes and disallows duplicates), the
    placeholder bindings are stored in |self._composite_vars| and applied only
    when rendering this CompositeNode's own template.
    """

    # Cache mapping (template_format_str, len(args), frozenset(kwargs)) to
    # (formatted_template_text, positional_var_names, keyword_var_names,
    # uses_outer_vars).
    _template_cache = {}

    def __init__(self, template_format_str, *args, **kwargs):
        """
        Args:
            template_format_str: A format string that is used to produce the
                template text.
            args:
            kwargs: Arguments to be passed to |format_template|.  Not
                necessarily be CodeNode, but also anything renderable can be
                passed in.
        """
        assert isinstance(template_format_str, str)

        # Reuse the formatted template text and placeholder variable names when
        # the format string and argument signature match a previous instance.
        cache_key = (template_format_str, len(args), frozenset(kwargs))
        cached = self._template_cache.get(cache_key)
        if cached is None:
            arg_names = tuple("__c_a{}".format(i) for i in range(len(args)))
            kwarg_names = {k: "__c_k_{}".format(k) for k in kwargs}
            gensym_args = ["${{{}}}".format(n) for n in arg_names]
            gensym_kwargs = {
                k: "${{{}}}".format(n) for k, n in kwarg_names.items()
            }
            template_text = format_template(
                template_format_str, *gensym_args, **gensym_kwargs
            )
            uses_outer_vars = (
                "$" in template_format_str or "%" in template_format_str
            )
            cached = (template_text, arg_names, kwarg_names, uses_outer_vars)
            self._template_cache[cache_key] = cached
        else:
            template_text, arg_names, kwarg_names, uses_outer_vars = cached

        composite_vars = {}
        for i, arg in enumerate(args):
            assert isinstance(arg, (CodeNode, int, str))
            composite_vars[arg_names[i]] = arg
        for key, value in kwargs.items():
            assert isinstance(key, (int, str))
            assert isinstance(value, (CodeNode, int, str))
            composite_vars[kwarg_names[key]] = value

        CodeNode.__init__(self, template_text=template_text)
        # Link child CodeNodes to |self| without registering placeholder names
        # in |self._own_template_vars|, so nested CompositeNodes do not see or
        # collide with outer placeholder names.
        for value in composite_vars.values():
            if isinstance(value, CodeNode):
                value.set_outer(self)
        self._composite_vars = composite_vars
        # When the template references no outer variables, reuse
        # |composite_vars| directly instead of leaving this None to merge with
        # |self.template_vars| lazily in _render().
        self._composite_template_vars = (
            None if uses_outer_vars else composite_vars
        )

    def _render(self, renderer, last_symbol_to_scope_chains):
        if self._composite_template_vars is None:
            # Overlay this node's placeholder bindings onto the inherited
            # template variables only for this node's own template evaluation.
            self._composite_template_vars = {
                **self.template_vars,
                **self._composite_vars,
            }
        renderer.render(
            caller=self,
            template=self._template,
            template_vars=self._composite_template_vars,
        )


class ListNode(CodeNode):
    """
    Represents a list of nodes.

    append, extend, insert, and remove work just like built-in list's methods
    except that addition and removal of None have no effect.
    """

    def __init__(self, code_nodes=None, separator="\n", head="", tail=""):
        """
        Args:
            code_nodes: A list of CodeNode to be rendered.
            separator: A str inserted between code nodes.
            head:
            tail: The head and tail sections that will be rendered iff the
                content list is not empty.
        """
        assert isinstance(separator, str)
        assert isinstance(head, str)
        assert isinstance(tail, str)

        CodeNode.__init__(self)

        self._element_nodes = []
        self._separator = separator
        self._head = head
        self._tail = tail

        self._will_skip_separator = False

        if code_nodes is not None:
            self.extend(code_nodes)

    def __getitem__(self, index):
        return self._element_nodes[index]

    def __iter__(self):
        return iter(self._element_nodes)

    def __len__(self):
        return len(self._element_nodes)

    def _render(self, renderer, last_symbol_to_scope_chains):
        renderer.push_caller(self)
        try:
            if self._element_nodes:
                renderer.render_text(self._head)
            self._will_skip_separator = True
            for node in self._element_nodes:
                if self._will_skip_separator:
                    self._will_skip_separator = False
                else:
                    renderer.render_text(self._separator)
                node.render(renderer)
            if self._element_nodes:
                renderer.render_text(self._tail)
        finally:
            renderer.pop_caller()

    def skip_separator(self):
        self._will_skip_separator = True

    def append(self, node):
        if node is None:
            return
        assert isinstance(node, CodeNode)
        assert node.outer is None and node.prev is None

        if len(self._element_nodes) == 0:
            self._element_nodes.append(node)
        else:
            node.set_prev(self._element_nodes[-1])
            self._element_nodes.append(node)
        node.set_outer(self)

    def extend(self, nodes):
        for node in nodes:
            self.append(node)

    def insert(self, index, node):
        if node is None:
            return
        assert isinstance(index, int)
        assert isinstance(node, CodeNode)
        assert node.outer is None and node.prev is None

        if index < 0:
            index += len(self._element_nodes)
        index = max(0, min(index, len(self._element_nodes)))

        if len(self._element_nodes) == 0 or index == len(self._element_nodes):
            return self.append(node)

        next_node = self._element_nodes[index]
        if next_node.prev:
            node.set_prev(next_node.prev)
        next_node.reset_prev(node)
        node.set_outer(self)
        self._element_nodes.insert(index, node)

    def remove(self, node):
        if node is None:
            return
        assert node in self

        index = self._element_nodes.index(node)
        if index + 1 < len(self._element_nodes):
            next_node = self._element_nodes[index + 1]
            prev_node = self._element_nodes[index - 1] if index != 0 else None
            next_node.reset_prev(prev_node)
        del self._element_nodes[index]
        node.reset_outer(None)
        node.reset_prev(None)


class SequenceNode(ListNode):
    """
    Represents a sequence of generated code without introducing any new scope,
    and provides the points where SymbolDefinitionNodes can be inserted.
    """

    def __init__(self, code_nodes=None, separator="\n", head="", tail=""):
        ListNode.__init__(
            self,
            code_nodes=code_nodes,
            separator=separator,
            head=head,
            tail=tail,
        )

        self._to_be_removed = []

    def _render(self, renderer, last_symbol_to_scope_chains):
        if self._to_be_removed:
            for node in self._to_be_removed:
                self.remove(node)
            self._to_be_removed = []

        super(SequenceNode, self)._render(renderer, last_symbol_to_scope_chains)

    def schedule_to_remove(self, node):
        """Schedules a task to remove the |node| in the next rendering cycle."""
        assert node in self
        self._to_be_removed.append(node)


def _chain_likeliness(scope_chain, start_index):
    # Returns the likeliness of reaching the end of |scope_chain| starting from
    # |start_index|. Each scope's likeliness is relative to its parent, so a
    # nested chain is only as likely as its least likely scope.
    return min(scope.likeliness for scope in scope_chain[start_index:])


class SymbolScopeNode(SequenceNode):
    """
    Represents a scope of generated code.

    If SymbolNodes are rendered inside this node, this node will attempt to
    insert corresponding SymbolDefinitionNodes appropriately.
    """

    def __init__(self, code_nodes=None, separator="\n", head="", tail=""):
        SequenceNode.__init__(
            self,
            code_nodes=code_nodes,
            separator=separator,
            head=head,
            tail=tail,
        )

        self._likeliness = Likeliness.ALWAYS
        self._registered_code_symbols = set()
        self._referenced_code_symbols = set()
        # Set of SymbolNodes defined so far during the current render pass.
        self._defined_code_symbols = set()
        # List of SymbolNodes seen undefined during the current render pass,
        # accumulated in order of first appearance (which determines
        # SymbolDefinitionNode insertion order).
        self._undefined_code_symbols = []
        # Set on the root SymbolScopeNode when it or a nested scope sees an
        # undefined symbol during the current render pass.
        self._needs_rerender = False

    def _render_once(self, renderer, last_symbol_to_scope_chains):
        last_undefined = self._undefined_code_symbols
        self._defined_code_symbols = set()
        self._undefined_code_symbols = []

        for symbol_node in last_undefined:
            assert self.is_code_symbol_registered(symbol_node)
            self._referenced_code_symbols.add(symbol_node)
            if not self.is_code_symbol_defined(symbol_node):
                self._insert_symbol_definition(
                    symbol_node, last_symbol_to_scope_chains
                )

        renderer.push_scope(self)
        try:
            super(SymbolScopeNode, self)._render(
                renderer, last_symbol_to_scope_chains
            )
            if self._undefined_code_symbols:
                # Notify the root scope, since symbols registered on a nested
                # scope are not added to the root's |_undefined_code_symbols|.
                renderer.scope_chain[0]._needs_rerender = True
        finally:
            renderer.pop_scope()

    def _render(self, renderer, last_symbol_to_scope_chains):
        if renderer.scope_chain:
            self._render_once(renderer, last_symbol_to_scope_chains)
            return

        # Root SymbolScopeNode (e.g. a C++ function body) has no enclosing
        # SymbolScopeNode, so its symbol resolution is self-contained. Converge
        # it locally instead of re-rendering the entire file on every pass.
        start_pos = renderer.buffer_pos()
        while True:
            self._needs_rerender = False
            self._render_once(renderer, last_symbol_to_scope_chains)
            if not self._needs_rerender:
                break
            renderer.truncate_buffer(start_pos)
            last_symbol_to_scope_chains = self._symbol_to_scope_chains
            self._symbol_to_scope_chains = None

    def _likeliness_at(self, symbol_node, symbol_to_scope_chains):
        # Returns the highest likeliness with which |symbol_node| was used
        # inside the node owning |symbol_to_scope_chains|, relative to |self|.
        if symbol_to_scope_chains is None:
            return Likeliness.NEVER
        scope_chains = symbol_to_scope_chains.get(symbol_node)
        if not scope_chains:
            return Likeliness.NEVER

        # Every chain recorded under |self| shares the same prefix up to |self|.
        self_index = next(iter(scope_chains)).index(self)
        max_likeliness = Likeliness.NEVER
        for scope_chain in scope_chains:
            # A chain ending at |self| is a direct use in this scope.
            if len(scope_chain) == self_index + 1:
                return Likeliness.ALWAYS
            chain_likeliness = _chain_likeliness(scope_chain, self_index + 1)
            if chain_likeliness > max_likeliness:
                max_likeliness = chain_likeliness
                if max_likeliness == Likeliness.ALWAYS:
                    return Likeliness.ALWAYS
        return max_likeliness

    def _insert_before_threshold(self, sequence_node, symbol_node, threshold):
        # Inserts |symbol_node|'s definition immediately before the first node
        # in |sequence_node| whose usage likeliness reaches |threshold|.
        for index, node in enumerate(sequence_node):
            # Recurse into non-scope SequenceNodes because they share |self|'s
            # scope, but stop at nested SymbolScopeNodes so the definition stays
            # in |self|.
            if isinstance(node, SequenceNode) and not isinstance(
                node, SymbolScopeNode
            ):
                if self._insert_before_threshold(node, symbol_node, threshold):
                    return True
            elif (
                self._likeliness_at(symbol_node, node._symbol_to_scope_chains)
                >= threshold
            ):
                sequence_node.insert(
                    index, symbol_node.create_definition_node()
                )
                return True
        return False

    def _insert_symbol_definition(
        self, symbol_node, last_symbol_to_scope_chains
    ):
        if last_symbol_to_scope_chains is None:
            return
        scope_chains = last_symbol_to_scope_chains.get(symbol_node)
        if not scope_chains:
            return

        # Decide whether to define |symbol_node| in |self| or defer to
        # descendant scopes:
        #   - Direct use in |self|: insert before the first use with likeliness
        #     >= UNLIKELY so earlier branches can reuse it too.
        #   - Used with likeliness >= LIKELY in at least two distinct direct
        #     child scopes: hoist before the first such use (>= LIKELY); earlier
        #     UNLIKELY branches define it locally if needed.
        #   - Otherwise (at most one likely direct child scope): leave it to
        #     descendant SymbolScopeNodes.
        # Every chain recorded under |self| shares the same prefix up to |self|.
        self_index = next(iter(scope_chains)).index(self)
        # Count distinct direct child scopes with likeliness >= LIKELY up to 2
        # without allocating a set.
        first_likely_scope = None
        has_multiple_likely_scopes = False
        for scope_chain in scope_chains:
            if len(scope_chain) == self_index + 1:
                # Direct use takes precedence over hoisting, so insert and
                # return immediately.
                did_insert = self._insert_before_threshold(
                    self, symbol_node, Likeliness.UNLIKELY
                )
                assert did_insert
                return
            # Keep scanning even after |has_multiple_likely_scopes| is True in
            # case a later chain is a direct use, which lowers the threshold to
            # UNLIKELY.
            if not has_multiple_likely_scopes:
                child_scope = scope_chain[self_index + 1]
                if (
                    child_scope is not first_likely_scope
                    and _chain_likeliness(scope_chain, self_index + 1)
                    >= Likeliness.LIKELY
                ):
                    if first_likely_scope is None:
                        first_likely_scope = child_scope
                    else:
                        has_multiple_likely_scopes = True

        if has_multiple_likely_scopes:
            did_insert = self._insert_before_threshold(
                self, symbol_node, Likeliness.LIKELY
            )
            assert did_insert

    def is_code_symbol_registered(self, symbol_node):
        """
        Returns True if |symbol_node| is registered and available for use within
        this scope.
        """
        assert isinstance(symbol_node, SymbolNode)

        if symbol_node in self._registered_code_symbols:
            return True

        outer = self.outer_scope()
        if outer is None:
            return False
        return outer.is_code_symbol_registered(symbol_node)

    def find_code_symbol(self, name):
        """
        Returns a SymbolNode whose name is the given |name| and which is
        available for use within this scope, or None if not found.
        """
        assert isinstance(name, str)

        for symbol_node in self._registered_code_symbols:
            if symbol_node.name == name:
                return symbol_node

        outer = self.outer_scope()
        if outer is None:
            return None
        return outer.find_code_symbol(name)

    def register_code_symbol(self, symbol_node):
        """Registers a SymbolNode and makes it available in this scope."""
        assert isinstance(symbol_node, SymbolNode)
        self.add_template_var(symbol_node.name, symbol_node)
        self._registered_code_symbols.add(symbol_node)

    def register_code_symbols(self, symbol_nodes):
        for symbol_node in symbol_nodes:
            self.register_code_symbol(symbol_node)

    @property
    def likeliness(self):
        """
        Returns how much likely that this SymbolScopeNode will be executed in
        runtime.  The likeliness is relative to the closest outer
        SymbolScopeNode.
        """
        return self._likeliness

    def set_likeliness(self, likeliness):
        assert isinstance(likeliness, Likeliness.Level)
        self._likeliness = likeliness

    def is_code_symbol_defined(self, symbol_node):
        """
        Returns True if |symbol_node| is defined in this scope by the moment
        when the method is called.
        """
        assert isinstance(symbol_node, SymbolNode)

        if symbol_node in self._defined_code_symbols:
            return True

        outer = self.outer_scope()
        if outer is None:
            return False
        return outer.is_code_symbol_defined(symbol_node)

    def on_code_symbol_defined(self, symbol_node):
        """Receives a report that a symbol gets defined."""
        assert isinstance(symbol_node, SymbolNode)
        self._defined_code_symbols.add(symbol_node)

    def on_undefined_code_symbol_found(self, symbol_node):
        """Receives a report of use of an undefined symbol node."""
        assert isinstance(symbol_node, SymbolNode)
        if symbol_node not in self._undefined_code_symbols:
            self._undefined_code_symbols.append(symbol_node)


class SymbolNode(CodeNode):
    """
    Represents a code symbol such as a local variable of generated code.

    Using a SymbolNode combined with SymbolScopeNode, SymbolDefinitionNode(s)
    will be automatically inserted iff this symbol is referenced.
    """

    def __init__(self, name, template_text=None, definition_constructor=None):
        """
        Args:
            name: The name of this code symbol.
            template_text: Template text to be used to define the code symbol.
            definition_constructor: A callable that creates and returns a new
                definition node.  This SymbolNode will be passed as the
                argument.
                Either of |template_text| or |definition_constructor| must be
                given.
        """
        assert isinstance(name, str) and name

        CodeNode.__init__(self)

        self._name = name
        self._cg_tracing_caller_callframe_of_symbol_node = None

        if template_text is not None:
            assert isinstance(template_text, str)
            assert definition_constructor is None

            # A SymbolDefinitionNode will be automatically inserted on demand,
            # and the caller of this `__init__` is the code that actually
            # defines a SymbolDefinitionNode. So, save the caller and pass it
            # to a SymbolDefinitionNode.
            if CodeGenTracing.is_enabled():
                self._cg_tracing_caller_callframe_of_symbol_node = (
                    CodeGenTracing.capture_caller()
                )

            def constructor(symbol_node):
                text_node = TextNode(template_text)
                # Overwrite the caller's callframe with the one saved in the
                # SymbolNode, which is the actual caller's callframe.
                if CodeGenTracing.is_enabled():
                    text_node._cg_tracing_caller_callframe = (
                        symbol_node._cg_tracing_caller_callframe_of_symbol_node
                    )
                return SymbolDefinitionNode(
                    symbol_node=symbol_node, code_nodes=[text_node]
                )

            self._definition_constructor = constructor
        else:
            assert template_text is None
            assert callable(definition_constructor)

            self._definition_constructor = definition_constructor

    def _render(self, renderer, last_symbol_to_scope_chains):
        self._request_symbol_definition(renderer)

        renderer.render_text(self.name)

    def _request_symbol_definition(self, renderer):
        # The SymbolScopeNode where this symbol is registered (the outermost
        # scope that may insert its definition).
        outer = self._outer
        # If this symbol is already defined in its owning scope and was not
        # referenced before its definition in this pass, no scope can request
        # inserting a new definition for it, so recording scope chains is
        # unnecessary.
        if (
            self in outer._defined_code_symbols
            and self not in outer._undefined_code_symbols
        ):
            return

        # Active SymbolScopeNodes from outermost to innermost. Kept as an
        # immutable tuple so it can be stored directly in the sets below.
        symbol_scope_chain = renderer.scope_chain
        assert symbol_scope_chain

        # Record this reference's scope chain on each active ancestor node up to
        # |outer| (including non-scope nodes). On the next render pass,
        # _insert_symbol_definition() inspects these sets on each scope and its
        # child nodes to choose where to place the definition.
        for caller in reversed(renderer.caller_stack):
            chains = caller._symbol_to_scope_chains
            if chains is None:
                caller._symbol_to_scope_chains = {self: {symbol_scope_chain}}
            else:
                scope_set = chains.get(self)
                if scope_set is None:
                    chains[self] = {symbol_scope_chain}
                else:
                    scope_set.add(symbol_scope_chain)
            if caller is outer:
                break

        # Do nothing further if this symbol is already defined in an enclosing
        # scope during this pass. Walk the chain directly to avoid recursive
        # is_code_symbol_defined() calls.
        for scope in reversed(symbol_scope_chain):
            if self in scope._defined_code_symbols:
                return

        # Otherwise, mark this symbol as undefined in every enclosing scope up
        # to |outer| so the next render pass inserts its definition (e.g.,
        # hoisting it if multiple likely sibling scopes use it).
        for scope in reversed(symbol_scope_chain):
            scope.on_undefined_code_symbol_found(self)
            if scope is outer:
                break

    @property
    def name(self):
        return self._name

    def create_definition_node(self):
        """Creates a new definition node."""
        node = self._definition_constructor(self)
        assert isinstance(node, SymbolDefinitionNode)
        assert node.target_symbol is self
        return node


class SymbolDefinitionNode(SequenceNode):
    """
    Represents a definition of a code symbol.

    It's allowed to define the same code symbol multiple times, and most
    upstream definition(s) are effective.
    """

    def __init__(self, symbol_node, code_nodes=None):
        assert isinstance(symbol_node, SymbolNode)

        SequenceNode.__init__(self, code_nodes)

        self._symbol_node = symbol_node

    def _render(self, renderer, last_symbol_to_scope_chains):
        symbol_node = self._symbol_node
        for scope in reversed(renderer.scope_chain):
            if symbol_node in scope._defined_code_symbols:
                assert isinstance(self._outer, SequenceNode)
                self._outer.schedule_to_remove(self)
                self._outer.skip_separator()
                return

        renderer.scope_chain[-1].on_code_symbol_defined(symbol_node)

        super(SymbolDefinitionNode, self)._render(
            renderer, last_symbol_to_scope_chains
        )

    @property
    def target_symbol(self):
        return self._symbol_node


class SymbolRequestNode(CodeNode):
    """Requests a SymbolNode to define itself without rendering any text."""

    def __init__(self, symbol_name):
        assert isinstance(symbol_name, str) and symbol_name
        CodeNode.__init__(self)
        self._symbol_name = symbol_name
        if CodeGenTracing.is_enabled():
            self.capture_caller_for_tracing()

    def _render(self, renderer, last_symbol_to_scope_chains):
        renderer.push_caller(self)
        try:
            self.template_vars[self._symbol_name]._request_symbol_definition(
                renderer
            )
        finally:
            renderer.pop_caller()


class WeakDependencyNode(CodeNode):
    """
    Represents weak dependencies to SymbolNodes, where "weak" means that this
    code node itself does not require any SymbolDefinitionNode of the target
    symbols, however, once any other code node within the closest outer scope
    requires a symbol definition, then this code node also requires the symbol
    definition, too.  This makes the symbol definition node be placed prior to
    this node iff such a definition is added.

    In short, you can control the position of SymbolDefinitionNode with using
    WeakDependencyNode without requiring the symbol definition node.
    """

    def __init__(self, dep_syms):
        """
        Args:
            dep_syms: A list of code symbol names on which this code node
                weakly depends.
        """
        assert isinstance(dep_syms, (list, tuple))
        assert all(isinstance(sym, str) for sym in dep_syms)

        CodeNode.__init__(self)

        # Registered weak dependencies to symbols.
        self._weak_dep_sym_names = tuple(dep_syms)
        # Symbol names that have not yet turned into strong references.
        self._weak_dep_sym_queue = list(self._weak_dep_sym_names)
        # SymbolNodes that already turned into strong references.
        self._strong_dep_symbol_nodes = []

    def _render(self, renderer, last_symbol_to_scope_chains):
        renderer.push_caller(self)
        try:
            self._render_internal(renderer)
        finally:
            renderer.pop_caller()

    def _render_internal(self, renderer):
        for symbol_node in self._strong_dep_symbol_nodes:
            symbol_node._request_symbol_definition(renderer)

        if not self._weak_dep_sym_queue:
            return

        referenced_code_symbols = renderer.scope_chain[
            -1
        ]._referenced_code_symbols
        unprocessed_sym_names = []
        for weak_sym_name in self._weak_dep_sym_queue:
            for symbol_node in referenced_code_symbols:
                if symbol_node.name == weak_sym_name:
                    symbol_node._request_symbol_definition(renderer)
                    self._strong_dep_symbol_nodes.append(symbol_node)
                    break
            else:
                unprocessed_sym_names.append(weak_sym_name)
        self._weak_dep_sym_queue = unprocessed_sym_names


class SymbolSensitiveSelectionNode(CodeNode):
    """
    Represents a code node sensitive to the symbol definitions available at
    this point of rendering.

    Given multiple choices of code nodes, this code node renders one of them
    according to what code symbols are already defined at this point of
    rendering.

    Example:
        choice1 = SymbolSensitiveSelectionNode.Choice(
            symbol_names=["a", "b"], code_node=code_node1)
        choice2 = SymbolSensitiveSelectionNode.Choice(
            symbol_names=["x"], code_node=code_node2)
        choice3 = SymbolSensitiveSelectionNode.Choice(
            symbol_names=[], code_node=code_node3)
        node = SymbolSensitiveSelectionNode([choice1, choice2, choice3])

    If code symbols "a" and "b" are both already defined, |code_node1| is
    rendered.  Otherwise if "x" is already defined, |code_node2| is rendered.
    Otherwise, |code_node3| is rendered.
    """

    class Choice(object):
        """Represents a choice in SymbolSensitiveSelectionNode."""

        def __init__(self, symbol_names, code_node):
            """
            Args:
                symbol_names: Names of the code symbols to be defined prior to
                    the SymbolSensitiveSelectionNode in order to get selected.
                    All code symbols need to be defined to get selected.  The
                    empty list satisfies the condition, so behaves as the
                    default choice.
                code_node: The code node to be rendered when this Choice gets
                    selected.
            """
            assert isinstance(symbol_names, (list, tuple))
            assert all(isinstance(name, str) for name in symbol_names)
            assert isinstance(code_node, CodeNode)

            self._symbol_names = tuple(symbol_names)
            self._code_node = code_node

        @property
        def symbol_names(self):
            return self._symbol_names

        @property
        def code_node(self):
            return self._code_node

    def __init__(self, choices):
        """
        Args:
            choices: A list of Choices of code nodes, in the order of priority.
        """
        assert isinstance(choices, (list, tuple))
        assert all(isinstance(choice, self.Choice) for choice in choices)

        CodeNode.__init__(self)

        self._choices = tuple(choices)
        for choice in self._choices:
            choice.code_node.set_outer(self)

    def _render(self, renderer, last_symbol_to_scope_chains):
        renderer.push_caller(self)
        try:
            self._render_internal(renderer)
        finally:
            renderer.pop_caller()

    def _render_internal(self, renderer):
        scope = renderer.scope_chain[-1]

        for choice in self._choices:
            for name in choice.symbol_names:
                symbol_node = scope.find_code_symbol(name)
                if not (
                    symbol_node and scope.is_code_symbol_defined(symbol_node)
                ):
                    break
            else:
                return choice.code_node.render(renderer)

        # Do not raise an error because it's possible that more
        # SymbolDefinitionNodes will be added in the future rendering
        # iterations and this error will be resolved in the end state despite
        # that there is no guarantee to be resolved.
        renderer.render_text("<<unresolved SymbolSensitiveSelectionNode>>")
