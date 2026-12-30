# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import dataclasses
from enum import Enum

import mojom.generate.generator as generator
import mojom.generate.module as mojom
from mojom.generate.template_expander import UseJinja
from generators.mojom_js_generator import JavaScriptStylizer

# Supported features, design decisions, trade-offs, and known quirks of the
# generated Fuzzilli profiles are documented in
# //testing/libfuzzer/research/fuzzilli_mojom_fuzzing/README.md.

GENERATOR_PREFIX = "fuzzilli"
# Map primitive predicates to (fuzzilli type representation, type name). Type
# name refers to the name used for arrays and maps (e.g. jsInt64MojoArray).
PRIMITIVES_MAPPING = {
  mojom.BOOL: ("boolean", "Bool"),
  mojom.INT8: ("jsInt8", "Int8"),
  mojom.INT16: ("jsInt16", "Int16"),
  mojom.INT32: ("jsInt32", "Int32"),
  mojom.INT64: ("bigint", "Int64"),
  mojom.UINT8: ("jsUint8", "Uint8"),
  mojom.UINT16: ("jsUint16", "Uint16"),
  mojom.UINT32: ("jsUint32", "Uint32"),
  # TODO(crbug.com/553587894): Determine a way to support uint64, as
  # `ILType.bigint` is currently internally represented as an int64.
  mojom.UINT64: ("bigint", "Uint64"),
  mojom.FLOAT: ("float", "Float"),
  mojom.DOUBLE: ("float", "Float"),  # no dedicated `.double` type
  mojom.STRING: ("string", "String"),
  mojom.NULLABLE_BOOL: ("boolean", "Bool"),
  mojom.NULLABLE_INT8: ("jsInt8", "Int8"),
  mojom.NULLABLE_INT16: ("jsInt16", "Int16"),
  mojom.NULLABLE_INT32: ("jsInt32", "Int32"),
  mojom.NULLABLE_INT64: ("bigint", "Int64"),
  mojom.NULLABLE_UINT8: ("jsUint8", "Uint8"),
  mojom.NULLABLE_UINT16: ("jsUint16", "Uint16"),
  mojom.NULLABLE_UINT32: ("jsUint32", "Uint32"),
  mojom.NULLABLE_UINT64: ("bigint", "Uint64"),
  mojom.NULLABLE_FLOAT: ("float", "Float"),
  mojom.NULLABLE_DOUBLE: ("float", "Float"),
  mojom.NULLABLE_STRING: ("string", "String"),
}
# Map raw Mojo handle kinds to their Fuzzilli UniqueName
# TODO(crbug.com/553473421): Add support for MSGPIPE
HANDLES_MAPPING = {
  mojom.HANDLE: "MojoHandle",
  mojom.DPPIPE: "MojoDataPipeProducerHandle",
  mojom.DCPIPE: "MojoDataPipeConsumerHandle",
  mojom.SHAREDBUFFER: "MojoSharedBufferHandle",
  mojom.PLATFORMHANDLE: "MojoPlatformHandle",
  mojom.NULLABLE_HANDLE: "MojoHandle",
  mojom.NULLABLE_DPPIPE: "MojoDataPipeProducerHandle",
  mojom.NULLABLE_DCPIPE: "MojoDataPipeConsumerHandle",
  mojom.NULLABLE_SHAREDBUFFER: "MojoSharedBufferHandle",
  mojom.NULLABLE_PLATFORMHANDLE: "MojoPlatformHandle",
}
# List of types skipped during profile generation. These types should be
# hand-defined in testing/libfuzzer/research/fuzzilli_mojom_fuzzing/common/. The
# files should then be copied over to the same directory as the rest of the
# Fuzzilli profiles.
IGNORED_TYPES = {
  "mojoBase.mojom.BigBuffer",
  "mojoBase.mojom.BigBufferSharedMemoryRegion",
  "mojoBase.mojom.String16",
  "mojoBase.mojom.BigString16",
  "mojoBase.mojom.BigString",
  "mojoBase.mojom.Uint128",
  "network.mojom.ConnectionInfo",
  "network.mojom.EffectiveConnectionType",
  "skia.mojom.BitmapN32ImageInfo",
  "skia.mojom.AlphaType",
  "url.mojom.Url",
  "url.mojom.SchemeHostPort",
  "webnn.mojom.DataType",
  "webnn.mojom.Device",
  "webnn.mojom.OperandDescriptor",
}


class Endpoint(Enum):
  REMOTE = 0
  RECEIVER = 1


class PendingEndpoint(Enum):
  REMOTE = 0
  ASSOCIATED_REMOTE = 1
  RECEIVER = 2
  ASSOCIATED_RECEIVER = 3


# How the JS side uses an interface.
@dataclasses.dataclass
class InterfaceUse:
  interface: mojom.Interface
  # JS holds a `Remote` of the interface and calls into it.
  js_calls: bool = False
  # JS holds a receiver of the interface, i.e. implements it.
  js_implements: bool = False
  # Pending endpoints of the interface that JS passes to the browser.
  js_sent_endpoints: set[PendingEndpoint] = dataclasses.field(
    default_factory=set
  )
  # Pending endpoints of the interface that the browser passes to JS.
  browser_sent_endpoints: set[PendingEndpoint] = dataclasses.field(
    default_factory=set
  )

  # Whether either side passes a `pending_receiver` of the interface.
  @property
  def has_pending_receiver(self):
    return (
      PendingEndpoint.RECEIVER
      in self.js_sent_endpoints | self.browser_sent_endpoints
    )

  # Whether either side passes a `pending_associated_receiver` of the
  # interface.
  @property
  def has_pending_associated_receiver(self):
    return (
      PendingEndpoint.ASSOCIATED_RECEIVER
      in self.js_sent_endpoints | self.browser_sent_endpoints
    )

  # Whether JS passes a `pending_receiver` of the interface.
  @property
  def js_passes_pending_receiver(self):
    return PendingEndpoint.RECEIVER in self.js_sent_endpoints

  # Whether JS passes a `pending_associated_receiver` of the interface.
  @property
  def js_passes_pending_associated_receiver(self):
    return PendingEndpoint.ASSOCIATED_RECEIVER in self.js_sent_endpoints

  # Whether either side passes a `pending_remote` of the interface.
  @property
  def has_pending_remote(self):
    return (
      PendingEndpoint.REMOTE
      in self.js_sent_endpoints | self.browser_sent_endpoints
    )

  # Whether either side passes a `pending_associated_remote` of the interface.
  @property
  def has_pending_associated_remote(self):
    return (
      PendingEndpoint.ASSOCIATED_REMOTE
      in self.js_sent_endpoints | self.browser_sent_endpoints
    )

  # Whether JS passes a `pending_remote` of the interface.
  @property
  def js_passes_pending_remote(self):
    return PendingEndpoint.REMOTE in self.js_sent_endpoints

  # Whether JS passes a `pending_associated_remote` of the interface.
  @property
  def js_passes_pending_associated_remote(self):
    return PendingEndpoint.ASSOCIATED_REMOTE in self.js_sent_endpoints

  # Whether the browser passes a `pending_receiver` of the interface.
  @property
  def browser_passes_pending_receiver(self):
    return PendingEndpoint.RECEIVER in self.browser_sent_endpoints

  # Whether the browser passes a `pending_associated_receiver` of the
  # interface.
  @property
  def browser_passes_pending_associated_receiver(self):
    return PendingEndpoint.ASSOCIATED_RECEIVER in self.browser_sent_endpoints

  # Whether the browser passes a `pending_receiver` or a
  # `pending_associated_receiver` of the interface.
  @property
  def browser_passes_any_pending_receiver(self):
    return (
      self.browser_passes_pending_receiver
      or self.browser_passes_pending_associated_receiver
    )


@dataclasses.dataclass(frozen=True)
class ReplyStep:
  method: mojom.Method
  path: tuple[str, ...]
  bind_function: str


@dataclasses.dataclass(frozen=True)
class ReceiverStep:
  method: mojom.Method
  param_index: int
  remote: mojom.Interface
  bind_function: str


# Data classes for steps in remote chains.
ChainStep = ReplyStep | ReceiverStep


class Generator(generator.Generator):
  def __init__(self, *args, **kwargs):
    super(Generator, self).__init__(*args, **kwargs)

    # The primary interface is the first interface that the renderer requests
    # from the browser. All other interfaces, which will be bound using the
    # primary interface, are considered secondary interfaces
    self.primary_interface = None
    # How JS uses each interface of the profile, by unique name.
    self.interface_uses = {}

    # Track each type by the side whence they are used. This ensures that the
    # generated profiles do not include constructors or CodeGenerators that
    # cannot successfully run. For instance, if a type can not be synthesized
    # from the JS side, Fuzzilli should never try to use a constructor for it,
    # instead relying on the API that retrieves it from the browser.
    self.js_arrays = {}
    self.browser_arrays = {}
    self.js_maps = {}
    self.browser_maps = {}
    self.enums = {}
    self.js_unions = {}
    self.browser_unions = {}
    self.js_structs = {}
    self.browser_structs = {}
    # Methods with a response return a Promise that resolves to a JavaScript
    # object holding the response parameters. Represent these objects as
    # `mojom.Struct` objects, since we can then handle them the same way we
    # handle Mojo structs in a few parts of the templates. The lite bindings
    # have no synchronous calls, so `[Sync]` methods also return a Promise.
    self.response_structs = {}

  def GetFilters(self):
    return {
      "bind_remote_function_name": self._FormatBindRemoteFunctionName,
      "bind_remote_generator_name": self._FormatBindRemoteGeneratorName,
      "callback_receiver_name": self._FormatCallbackReceiverName,
      "format_il_type": self._ILTypeName,
      "format_unique_name": self._FormatUniqueName,
      "fully_qualified_name": self._FullyQualifiedName,
      "is_array_kind": mojom.IsArrayKind,
      "is_reply_step": lambda step: isinstance(step, ReplyStep),
      "namespace_as_array": self._NamespaceAsArray,
      "to_camel": generator.ToCamel,
    }

  @staticmethod
  def GetTemplatePrefix():
    return "fuzzilli_templates"

  def _GetParameters(self):
    # Stylize first to get JS names (camelCase for fields/methods)
    self.module.Stylize(JavaScriptStylizer())

    self._CollectInterfaceAndTypes(self.primary_interface, is_in_js=True)

    return {
      "module": self.module,
      "mojo_scripts_page_path": self._GetMojoScriptsPagePath(),
      "primary": self.primary_interface,
      # `InterfaceUse`s of all interfaces.
      "interface_uses": list(self.interface_uses.values()),
      # `(interface, associated)` of the pending remotes that the browser
      # passes, which Fuzzilli binds to call their methods.
      "browser_pending_remotes": [
        (use.interface, endpoint == PendingEndpoint.ASSOCIATED_REMOTE)
        for use in self.interface_uses.values()
        for endpoint in (
          PendingEndpoint.REMOTE,
          PendingEndpoint.ASSOCIATED_REMOTE,
        )
        if endpoint in use.browser_sent_endpoints
      ],
      "js_arrays": list(self.js_arrays.values()),
      # Union of `js_arrays` and `browser_arrays`
      "arrays": list((self.js_arrays | self.browser_arrays).values()),
      "js_maps": list(self.js_maps.values()),
      # Union of `js_maps` and `browser_maps`
      "maps": list((self.js_maps | self.browser_maps).values()),
      "enums": list(self.enums.values()),
      "js_unions": list(self.js_unions.values()),
      # Union of `js_unions` and `browser_unions`
      "unions": list((self.js_unions | self.browser_unions).values()),
      "js_structs": list(self.js_structs.values()),
      # Union of `js_structs` and `browser_structs`
      "structs": list((self.js_structs | self.browser_structs).values()),
      "response_structs": list(self.response_structs.values()),
      "mojo_response_chains": self._CollectMojoResponseChains(),
    }

  # Returns every maximal chain of calls that, starting at any remote, gives JS
  # a remote, either as a response to a call, or as a result of passing a
  # receiver. A chain that is a prefix or a suffix of another is not included
  # in the output. Each chain is a list of steps yielded by `_FindChainSteps`.
  def _CollectMojoResponseChains(self):
    chains = []

    def visit(interface, chain, seen_interfaces):
      is_maximal = True
      for step, remote in self._FindChainSteps(interface):
        name = self._FormatUniqueName(remote)
        if name in seen_interfaces:
          continue
        is_maximal = False
        visit(remote, chain + [step], seen_interfaces | {name})
      if is_maximal and chain:
        chains.append(chain)

    # Chains should never pass through the primary interface. For instance,
    # if `Foo` --> `Primary` --> `Bar`, then emit only `Primary` --> `Bar`
    primary_name = self._FormatUniqueName(self.primary_interface)
    for name, use in self.interface_uses.items():
      if use.js_calls:
        visit(use.interface, [], {name, primary_name})

    return [
      chain
      for chain in chains
      # Only return chains that are not suffixes of other chains
      if not any(
        len(other) > len(chain) and other[-len(chain) :] == chain
        for other in chains
      )
    ]

  # Yields `(ChainStep, interface)` for every call on `interface` that gives JS
  # a remote to another interface, either in the reply or by passing a receiver
  # for a new remote.
  def _FindChainSteps(self, interface):
    for method in interface.methods:
      for param in method.response_parameters or []:
        for path, kind in self._FindReplyRemotes(param.kind, [param.name]):
          bind_function = self._FormatBindRemoteFunctionName(
            kind.kind, associated=mojom.IsPendingAssociatedRemoteKind(kind)
          )
          step = ReplyStep(method, tuple(path), bind_function)
          yield step, self._GetJsCalledInterface(kind.kind)

      for param_index, param in enumerate(method.parameters):
        if not self._IsAnyPendingReceiverKind(param.kind):
          continue
        remote = self._GetJsCalledInterface(param.kind.kind)
        # The primary interface has no constructor in `mojoBuiltins`.
        if not remote or remote == self.primary_interface:
          continue
        bind_function = (
          "associateAndPassReceiver"
          if mojom.IsPendingAssociatedReceiverKind(param.kind)
          else "bindNewPipeAndPassReceiver"
        )
        yield ReceiverStep(method, param_index, remote, bind_function), remote

  # Yields `(property path, pending remote kind)` for every pending remote
  # reachable from `kind`.
  def _FindReplyRemotes(self, kind, path, seen_types=set()):
    if self._IsIgnoredType(kind):
      return
    if self._IsAnyPendingRemoteKind(kind):
      yield path, kind
    # TODO(crbug.com/479225937): Add support for arrays and maps of remotes
    if not (mojom.IsStructKind(kind) or mojom.IsUnionKind(kind)):
      return

    name = self._FormatUniqueName(kind)
    if name in seen_types:
      return

    for field in kind.fields:
      yield from self._FindReplyRemotes(
        field.kind, path + [field.name], seen_types | {name}
      )

  def _IsIgnoredType(self, kind):
    if not self._IsUserType(kind):
      return False
    return self._FullyQualifiedName(kind) in IGNORED_TYPES

  def _CollectInterfaceAndTypes(self, kind, is_in_js):
    if self._IsIgnoredType(kind):
      return

    if mojom.IsStructKind(kind):
      self._CollectStruct(kind, is_in_js)
    elif mojom.IsEnumKind(kind):
      self._CollectEnum(kind)
    elif mojom.IsArrayKind(kind):
      self._CollectArray(kind, is_in_js)
    elif mojom.IsMapKind(kind):
      self._CollectMap(kind, is_in_js)
    elif mojom.IsInterfaceKind(kind) or mojom.IsAnyInterfaceKind(kind):
      self._CollectInterface(kind, is_in_js)
    elif mojom.IsUnionKind(kind):
      self._CollectUnion(kind, is_in_js)

  def _CollectStruct(self, struct, is_in_js):
    structs = self.js_structs if is_in_js else self.browser_structs
    name = self._FormatUniqueName(struct)
    if name in structs:
      return
    structs[name] = struct
    for field in struct.fields:
      self._CollectInterfaceAndTypes(field.kind, is_in_js)

  def _CollectArray(self, array, is_in_js):
    arrays = self.js_arrays if is_in_js else self.browser_arrays
    name = self._FormatUniqueName(array.kind)
    if name in arrays:
      return
    arrays[name] = array
    self._CollectInterfaceAndTypes(array.kind, is_in_js)

  def _CollectMap(self, m, is_in_js):
    maps = self.js_maps if is_in_js else self.browser_maps
    name = self._FormatUniqueName(m)
    if name in maps:
      return
    maps[name] = m
    self._CollectInterfaceAndTypes(m.key_kind, is_in_js)
    self._CollectInterfaceAndTypes(m.value_kind, is_in_js)

  def _CollectEnum(self, enum):
    name = self._FormatUniqueName(enum)
    self.enums[name] = enum

  def _CollectUnion(self, union, is_in_js):
    unions = self.js_unions if is_in_js else self.browser_unions
    name = self._FormatUniqueName(union)
    if name in unions:
      return
    unions[name] = union
    for field in union.fields:
      self._CollectInterfaceAndTypes(field.kind, is_in_js)

  # Marks the interface as a remote or receiver depending on which "side"
  # (JS or browser) the interface is used from. The `is_in_js` parameter
  # tracks whether the current context is in the JS side and alternates
  # accordingly
  def _CollectInterface(self, kind, is_in_js):
    is_pending_remote = self._IsAnyPendingRemoteKind(kind)
    is_pending_receiver = self._IsAnyPendingReceiverKind(kind)
    is_pending = is_pending_remote or is_pending_receiver

    interface = kind.kind if is_pending else kind
    name = self._FormatUniqueName(interface)
    if name not in self.interface_uses:
      self.interface_uses[name] = InterfaceUse(interface)
    use = self.interface_uses[name]

    if is_pending:
      passes = use.js_sent_endpoints if is_in_js else use.browser_sent_endpoints
      passes.add(self._GetPendingEndpoint(kind))

    # True if JS side keeps a remote. False if JS side keeps a receiver.
    endpoint_kept = self._GetEndpointKept(
      is_in_js, is_pending_remote, is_pending_receiver
    )
    if is_pending_remote:
      # Flip, as interface is used from the other side. Do NOT flip is_in_js
      # otherwise, since then the interface is used from the same side that
      # passed the receiver to the other side.
      is_in_js = not is_in_js

    if endpoint_kept == Endpoint.REMOTE:
      if use.js_calls:
        return
      use.js_calls = True
    else:
      if use.js_implements:
        return
      use.js_implements = True

    for method in interface.methods:
      for param in method.parameters:
        self._CollectInterfaceAndTypes(param.kind, is_in_js)

      if not method.response_param_struct:
        continue
      name = self._FormatUniqueName(method.response_param_struct)
      self.response_structs[name] = method.response_param_struct
      for param in method.response_parameters:
        self._CollectInterfaceAndTypes(param.kind, not is_in_js)

  # Returns the "flattened" name of a Mojom kind, recursing into parent_kind
  # for nested definitions (e.g., "ParentStruct_NestedEnum").
  def _FlattenKind(self, named_kind):
    if named_kind.parent_kind:
      return f"{self._FlattenKind(named_kind.parent_kind)}_{named_kind.name}"
    return named_kind.name

  # Formats a unique type identifier string across namespaces for a Mojom type
  # by combining the CamelCase namespace prefix with the type's local name.
  def _FormatUniqueName(self, kind):
    if kind in PRIMITIVES_MAPPING:
      _, element_prefix = PRIMITIVES_MAPPING[kind]
      return element_prefix

    if kind in HANDLES_MAPPING:
      return HANDLES_MAPPING[kind]

    # Certain kinds, such as `Array`, do not have a `module` attribute
    prefix = (
      ""
      if not kind.module
      else "".join(
        generator.ToCamel(part) for part in kind.module.namespace.split(".")
      )
    )

    if mojom.IsArrayKind(kind):
      # Despite the lack of a prefix, the element's unique name ensures that
      # the name of the array is unique within each profile. If two modules
      # have the same array (e.g., `FooMojoArray`), the name's will not collide
      # as the `ILType` definitions are `fileprivate`. The "Mojo" suffix ensures
      # that the types do not collide with Fuzzilli internal types
      # (e.g. jsUint8Array)
      return f"{self._FormatUniqueName(kind.kind)}MojoArray"

    if mojom.IsMapKind(kind):
      return (
        f"{self._FormatUniqueName(kind.key_kind)}_"
        f"{self._FormatUniqueName(kind.value_kind)}MojoMap"
      )

    if self._IsAnyPendingRemoteKind(kind) or self._IsAnyPendingReceiverKind(
      kind
    ):
      return f"{prefix}{self._FlattenKind(kind.kind)}"

    if mojom.IsUnionKind(kind):
      # Fuzzilli union constructors combine the union name with the field name,
      # creating the potential for collisions with other constructors generated
      # by Fuzzilli.
      return f"{prefix}{self._FlattenKind(kind)}Union"

    if mojom.IsStructKind(kind) or mojom.IsEnumKind(kind):
      return f"{prefix}{self._FlattenKind(kind)}"

    if mojom.IsInterfaceKind(kind):
      return f"{prefix}{kind.name}"

    assert False, f"Unsupported type: {kind}."

  # Maps a Mojom kind to its corresponding Fuzzilli Intermediate Language (IL)
  # type name representation (e.g., "boolean", "jsFooStruct"). `is_in_js` says
  # whether the value is made on the JS side.
  def _ILTypeName(self, kind, is_in_js=True):
    if kind in PRIMITIVES_MAPPING:
      il_type, _ = PRIMITIVES_MAPPING[kind]
      return il_type

    if (
      mojom.IsStructKind(kind)
      or mojom.IsEnumKind(kind)
      or mojom.IsUnionKind(kind)
      or kind in HANDLES_MAPPING
    ):
      return f"js{self._FormatUniqueName(kind)}"

    if mojom.IsArrayKind(kind):
      return f"js{self._FormatUniqueName(kind.kind)}MojoArray"

    if mojom.IsMapKind(kind):
      return (
        f"js{self._FormatUniqueName(kind.key_kind)}_"
        f"{self._FormatUniqueName(kind.value_kind)}MojoMap"
      )

    if mojom.IsInterfaceKind(kind):
      return f"js{self._FormatUniqueName(kind)}Remote"

    # When JS implements the interface (i.e., it is a receiver), JS only passes
    # remotes to the browser, so they are typed after their Mojom kind
    # (`PendingRemote` / `PendingAssociatedRemote`). Remotes that JS calls into
    # keep the `Remote` type, which carries the interface's methods. If JS also
    # calls into the interface, the remotes it gets from the browser (e.g. a
    # token from `Transfer()`) can be passed as well, as they are the same JS
    # objects as the remotes JS creates, so these keep the `Remote` type.
    #
    # Associated remotes are the exception: a `pending_associated_remote` that
    # JS sends must be an associated endpoint it creates with
    # `associateAndPassRemote()`.
    if mojom.IsPendingRemoteKind(kind):
      name = self._FormatUniqueName(kind.kind)
      if self._GetJsCalledInterface(kind.kind):
        return f"js{name}Remote"
      return f"js{name}PendingRemote"

    if mojom.IsPendingAssociatedRemoteKind(kind):
      name = self._FormatUniqueName(kind.kind)
      if is_in_js:
        return f"js{name}PendingAssociatedRemote"
      return f"js{name}Remote"

    if mojom.IsPendingReceiverKind(kind):
      return f"js{self._FormatUniqueName(kind.kind)}PendingReceiver"

    if mojom.IsPendingAssociatedReceiverKind(kind):
      return f"js{self._FormatUniqueName(kind.kind)}PendingAssociatedReceiver"

    assert False, f"Unsupported type: {kind}."

  # Returns the complete dot-separated path of a Mojom type, combining its
  # module namespace with its local name (e.g., "mojoBase.mojom.String16").
  # Used for group names.
  def _FullyQualifiedName(self, kind):
    suffix = self._FlattenKind(kind)
    if not kind.module:
      return suffix
    return f"{kind.module.namespace}.{suffix}"

  @UseJinja("fuzzilli_profile.tmpl")
  def _GenerateFuzzilliModule(self):
    return self._GetParameters()

  def _GetMojoScriptsPagePath(self):
    """Returns the path of the Mojo scripts page of the module, i.e. the page
    loading the MojoJS bindings of the module, relative to the root gen
    directory."""
    return "%s-scripts-page.html" % self.module.path

  def _CollectModuleDependencies(
    self,
    m: mojom.Module,
    js_modules: dict[str, None],
  ):
    """Appends the lite bindings of |m| and of its transitive imports to
    |js_modules|, in dependency order."""
    js_path = f'gen/{m.path}-lite.js'
    if js_path in js_modules:
      return

    for imported_module in m.imports:
      self._CollectModuleDependencies(imported_module, js_modules)

    js_modules[js_path] = None

  @UseJinja("mojo_scripts_page.tmpl")
  def _GenerateMojoScriptsPage(self):
    js_modules: dict[str, None] = {}
    self._CollectModuleDependencies(
      self.module,
      js_modules,
    )
    return {
      "module": self.module,
      "js_modules": js_modules,
    }

  def GenerateFiles(self, unparsed_args):
    parser = argparse.ArgumentParser()
    parser.add_argument('--fuzzilli_primary_interface_name')
    args = parser.parse_args(unparsed_args)

    self.Write(self._GenerateMojoScriptsPage(), self._GetMojoScriptsPagePath())

    primary_interface_name = args.fuzzilli_primary_interface_name
    # GN doesn't provide primary interface when generating Mojo scripts page.
    if not primary_interface_name:
      return
    self.primary_interface = next(
      (
        i
        for i in self.module.interfaces
        if i.mojom_name == primary_interface_name
      ),
      None,
    )
    if not self.primary_interface:
      raise Exception(
        f'Unable to find primary interface "{primary_interface_name}".'
      )

    file_name = "%s.MojoProfile.swift" % self.module.path
    self.WriteWithComment(self._GenerateFuzzilliModule(), file_name)

  # Given which side the interface is used from, and the kind of the interface,
  # returns which endpoint the JS side keeps.
  def _GetEndpointKept(self, is_in_js, is_pending_remote, is_pending_receiver):
    if is_pending_remote:
      if is_in_js:
        # Pending remote passed from JS side, JS keeps receiver
        return Endpoint.RECEIVER
      else:
        # Pending remote passed from browser side, JS keeps remote
        return Endpoint.REMOTE
    elif is_pending_receiver:
      if is_in_js:
        # Pending receiver passed from JS side, JS keeps remote
        return Endpoint.REMOTE
      else:
        # Pending receiver passed from browser side, JS keeps receiver
        return Endpoint.RECEIVER
    else:
      return Endpoint.REMOTE

  def _GetPendingEndpoint(self, pending_kind):
    if mojom.IsPendingRemoteKind(pending_kind):
      return PendingEndpoint.REMOTE
    if mojom.IsPendingAssociatedRemoteKind(pending_kind):
      return PendingEndpoint.ASSOCIATED_REMOTE
    if mojom.IsPendingReceiverKind(pending_kind):
      return PendingEndpoint.RECEIVER
    if mojom.IsPendingAssociatedReceiverKind(pending_kind):
      return PendingEndpoint.ASSOCIATED_RECEIVER
    assert False, f"Expected pending interface kind, received: {pending_kind}."

  # Returns `interface` if JS calls it, i.e. holds a `Remote` of it, and None
  # otherwise.
  def _GetJsCalledInterface(self, interface):
    use = self.interface_uses.get(self._FormatUniqueName(interface))
    return use.interface if use and use.js_calls else None

  def _IsAnyPendingRemoteKind(self, kind):
    return mojom.IsPendingRemoteKind(
      kind
    ) or mojom.IsPendingAssociatedRemoteKind(kind)

  def _IsAnyPendingReceiverKind(self, kind):
    return mojom.IsPendingReceiverKind(
      kind
    ) or mojom.IsPendingAssociatedReceiverKind(kind)

  def _IsUserType(self, kind):
    return (
      mojom.IsStructKind(kind)
      or mojom.IsEnumKind(kind)
      or mojom.IsUnionKind(kind)
    )

  # Returns the name of the builtin that binds a pending remote, or a pending
  # associated remote, of `interface` that the browser passes to JS.
  def _FormatBindRemoteFunctionName(self, interface, associated):
    kind = "PendingAssociatedRemote" if associated else "PendingRemote"
    return f"bind{self._FormatUniqueName(interface)}{kind}"

  # Returns the name of the CodeGenerator that binds a pending remote, or a
  # pending associated remote, of `interface` that the browser passes to JS.
  def _FormatBindRemoteGeneratorName(self, interface, associated):
    kind = "PendingAssociatedRemote" if associated else "PendingRemote"
    return f"MojoBind{self._FormatUniqueName(interface)}{kind}Generator"

  def _FormatCallbackReceiverName(self, method):
    return (
      f"{self._FormatUniqueName(method.interface)}"
      f"{generator.ToCamel(method.name)}CallbackReceiver"
    )

  def _NamespaceAsArray(self, namespace):
    return namespace.split(".")
