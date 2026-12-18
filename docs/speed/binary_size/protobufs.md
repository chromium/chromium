# Optimizing Protobuf Binary Size

Read first: [binary_size_explainer.md](binary_size_explainer.md),
[optimization_advice.md](optimization_advice.md)

[TOC]

## Why Protobufs Cost So Much Binary Size

Unreferenced *top-level* messages are usually stripped by the linker
(`--gc-sections`). However, **any field or submessage reachable from a linked
parent message cannot be dead-stripped by the linker**, even if Chromium never
calls its getters or setters, because the parent message's parsing and
serialization tables reference it unconditionally.

## Reducing Protobuf Binary Size

* **Always use `LITE_RUNTIME`:** Every `.proto` shipped in Chrome must set
  `option optimize_for = LITE_RUNTIME;` (or `cc_generator_options = "lite"` in
  [`proto_library.gni`][proto-library-gni] for uneditable third-party protos).
* **Enable `cc_lite_implicit_weak_field_shards` on hub protos (Android):** Lets
  the linker dead-strip unreferenced `LITE_RUNTIME` submessage classes without
  editing `.proto` files or altering wire behavior; see
  [Implicit Weak Fields](#Implicit-Weak-Fields).
* **Break up cross-platform and test-only protos:** A single top-level
  aggregator message with dozens of feature-specific or platform-specific
  submessages forces the linker to retain every submessage. Fixes include:
    * Guarding platform-specific C++ proto usages and `BUILD.gn` deps behind
      `#if BUILDFLAG(...)` / `if (is_...)` when no shared hub message anchors
      them.
    * Generating platform-specific `.proto` subsets at build time (see
      [`//components/policy/proto/README.md`][policy-proto-readme] for how
      `cloud_policy.proto` filters policies per target platform while preserving
      wire equivalence).
    * Splitting test-only messages out of production registry protos.
* **Avoid `Enum_Name()` in production code:** Prefer logging
  `static_cast<int>(val)` in production builds.
* **Disable UTF-8 field-name tables where safe:** `proto3` validates UTF-8 on
  every `string` field and embeds field names. Migrating `proto3` files to
  `edition = "2023"` with `option features.utf8_validation = NONE;` drops the
  per-field name tables.
* **Audit `proto_extras` targets:** [`proto_extras`][proto-extras] generates
  `ToValue()` serialization code for every field in a `.proto` file to support
  WebUI debug pages (like `chrome://safe-browsing`). Avoid adding `proto_extras`
  to large protos unless needed, and set `omit_stream_operators` /
  `omit_equality` or restrict dependencies so unused targets aren't linked.
* **Use `protozero_library` for write-only streaming:** For strictly write-only,
  append-only serialization (such as Perfetto tracing in
  [`//base/tracing/protos/BUILD.gn`][tracing-protos]), `protozero_library`
  generates lightweight zero-copy writers with no parsing, lifecycle, or
  default-instance codegen overhead.
* **Prune unused fields and submessages:** Only when safety is easy to verify
  (such as strictly write-only messages); see [Proto Pruning](#Proto-Pruning).

## Implicit Weak Fields

Setting `cc_lite_implicit_weak_field_shards` on a
[`proto_library`][proto-library-gni] (or `fuzzable_proto_library`) passes
`lite_implicit_weak_fields` to `protoc` on non-component, non-Cronet Android
builds. Official builds emit one `.cc` translation unit per message (for full
dead-stripping), while non-official builds cap shard TUs at 10 (merging multiple
messages per shard) to keep compile times fast while preserving CQ runtime and
`DCHECK` test coverage. Instead of referencing submessage globals strongly
from parent parse and serialization tables, `protoc` emits weak pointers
targeting a shared stub (`implicit_weak_message_globals`) and splits each
message into its own `.cc` translation unit. Unreferenced submessage `.o`
members in the `static_library` archive stay unextracted at link time, while
incoming wire bytes for dropped submessage fields are preserved losslessly as
raw bytes (avoiding the round-trip corruption hazards of
[Proto Pruning](#Why-Pruning-is-a-Bad-Idea-Otherwise)).

### Usage

* **Transitive `deps`:** Every non-well-known `proto_library` in `deps` must
  also set `cc_lite_implicit_weak_field_shards` (enforced at `gn gen` time) so
  strong `*_globals_ptr_` definitions exist for referenced imported messages.
* **Choosing the shard count:** Set `cc_lite_implicit_weak_field_shards` to at
  least the total number of message/extension shards `protoc` generates across
  all `sources` in the target (plus ~10% headroom so small `.proto` edits do
  not immediately require updating `BUILD.gn`). To find the initial value, set
  `cc_lite_implicit_weak_field_shards = 0` and build—`protoc_wrapper.py` will
  fail with the exact count and a recommended value:

```gn
proto_library("my_proto") {
  sources = [
    "hub.proto",
    "leaf_a.proto",
    "mixed.proto",
  ]
  cc_lite_implicit_weak_field_shards = 40
}
```

* **Avoid accidental C++ anchors:** Calling a typed submessage getter (such as
  `request.compose()`) in shared registration or dispatch code strongly
  references that submessage's C++ class and pulls it in. Guard platform-only
  registrations or callbacks behind `#if BUILDFLAG(...)` so unused submessages
  remain unreferenced.

## Proto Pruning

**Proto pruning** is removing fields, nested submessages, or unreferenced
messages from a `.proto` file when Chromium never reads or writes them, while
preserving wire compatibility by declaring removed tag numbers and field names
as `reserved`:

```protobuf
message ExampleRequest {
  optional string active_field = 1;

  // Removed unused/deprecated fields; keep tags and names reserved so they
  // cannot be reused incompatibly in future edits.
  reserved 2, 3;
  reserved "obsolete_field", "server_only_metadata";
}
```

`reserved` declarations are checked at compile time by `protoc` and add **zero
bytes** to `LITE_RUNTIME` C++ codegen.

Removing an entire unused **submessage** (and the field referencing it) saves
disproportionately more binary size than removing a few scalar fields, because
it eliminates the submessage's entire generated C++ class, parse tables,
globals, lifecycle methods, and name string literals.

### When to Use Proto Pruning

**Only prune a `.proto` file when it is easy to validate—and keep valid over
time—that removing the fields is safe.** Good candidates are:

* **Strictly write-only messages:** Protos constructed in a small,
  self-contained set of Chromium files, serialized once (e.g. client telemetry
  pings, Safe Browsing reports, feedback uploads, attestation payloads), and
  **never parsed** by Chromium. Omitting an unpopulated field or submessage from
  a write-only `.proto` file produces **byte-for-byte identical** wire output to
  leaving it unset (as long as removed tags/names are `reserved` and no `proto2`
  `required` field still expected by a receiver is removed).
* **Dead fields from removed or unshipped features in Chromium-owned protos:**
  Fields or submessages belonging to a feature that has been deleted or never
  launched, where no live producer or consumer populates them.

### Why Pruning is a Bad Idea Otherwise

Outside of easily verified cases like write-only messages, hand-pruning `.proto`
files is **discouraged**. Message usage is difficult to police as code evolves—a
message that is only parsed today may later be cached on disk or forwarded—and
pruning mistakes cause silent data loss, corruption, or subtle runtime bugs
rather than compile errors:

#### 1. Read-Modify-Write (Round-Tripped) Data Loss and Corruption

Even though C++ `MessageLite` preserves unknown fields as raw wire bytes across
`ParseFromString` -> `SerializeToString`, round-tripping a pruned message (such
as reading from disk/network, mutating or caching, and re-serializing) has four
severe failure modes:

1. **Silent `oneof` overwrite (Critical):**
   `_InternalSerialize` writes all known fields first and appends
   `unknown_fields` **at the end**. If `b` is pruned from
   `oneof choice { A a = 1; B b = 2; }`, parsing a payload with `b` stores tag
   `2` in `unknown_fields`. Calling `set_a(...)` cannot know tag `2` belonged to
   `choice`, so `b` is **not** cleared; re-serializing emits tag `1` (`a`)
   followed by tag `2` (`b`). Because decoders apply "last one wins" for
   `oneof`, any downstream reader with the full schema **silently overwrites the
   new `a` with the stale `b`**.
2. **Explicit stripping, field-by-field copies, or format conversion:**
   Unknown fields are silently lost if code calls
   `mutable_unknown_fields()->clear()`, copies known fields one by one into a
   new C++ message instance instead of mutating or copying the parsed object, or
   round-trips the message through JSON, `base::Value`, or Mojo structs.
3. **Chrome Sync "zombie data" retention:**
   Sync data types that implement `TrimAllSupportedFieldsFromRemoteSpecifics()`
   rely on clearing every field known to the client so only genuinely
   future-version fields remain cached for forward compatibility. As documented
   in [`//components/sync/protocol/README.md`][sync-readme], **even deprecated
   fields that are no longer read or written must not be removed** from such
   Sync specifics protos; otherwise, incoming values from older data become
   unknown fields, survive trimming, and get persisted and re-uploaded forever.
4. **Changed wire byte order (signatures, MACs, hashes, byte equality):**
   Because known fields are serialized in tag-number order while
   `unknown_fields` are serialized at the end, parsing and re-serializing a
   message containing a pruned tag changes the output byte sequence even if
   nothing was mutated, breaking cryptographic signatures, hashes, or
   byte-equality checks.

#### 2. Read-Only Parsing Pitfalls

Even when Chromium only parses incoming bytes (e.g. a server response or bundled
model file) and never re-serializes them—and assuming it never becomes
round-tripped in the future—pruning fields that a sender still populates can
misbehave:

* **Explicit `unknown_fields()` rejection:** Some parsers treat any unknown tag
  as an invalid payload (for example, `VariationsLayers::ConstructLayer` in
  [`variations_layers.cc`][variations-layers] rejects layers when
  `!layer_proto.unknown_fields().empty()`).
* **Runtime heap overhead from large unknown fields:** `MessageLite` stores
  unknown wire bytes in a heap-allocated `std::string` inside
  `_internal_metadata_` ([`metadata_lite.h`][metadata-lite]). If long-lived
  parsed objects frequently carry large blobs in a pruned field, those bytes
  remain allocated in RAM until the message is destroyed.
* **Closed enums (`proto2` or Editions `CLOSED`):** In `proto2`, if a sender
  emits an enum value that was pruned from Chromium's enum definition,
  `TcParser` routes the value to `unknown_fields`: `has_foo()` returns `false`
  and `foo()` returns the default value, which callers may not expect. Removing
  an interior value from a contiguous enum (`0, 1, 2, 3`) also breaks
  `TcParser`'s compact range check (`kEnumRange`), anchoring a
  `$Enum$_internal_data_` validation array and pointer relocation in
  `TcParseTable`, which can slightly *increase* binary size.

### Checklist Before Pruning a `.proto` File

1. **Reserve both tag numbers and field names:**
   Add `reserved <tag>;` and `reserved "<field_name>";` (or unquoted
   `reserved <field_name>;` in Editions) to the exact enclosing message for
   every removed field. Never renumber existing tags.
2. **Search for non-obvious consumers across all platforms and languages:**
    * **Build-time generated C++:** Some protos have zero hand-written C++
      callers because generated code accesses them (e.g. `cloud_policy.proto`
      fields accessed by generated `policy_constants.cc`, or `proto_extras`
      generating `.to_value.cc` / `.equal.cc` / `.ostream.cc`).
    * **Dynamic tag-number reflection:** On-device model execution in
      [`gen_on_device_proto_descriptors.py`][on-device-descriptors] and
      `feature_proto_registry.proto` reads and writes proto fields dynamically
      by numeric tag without calling generated C++ accessors.
    * **Other languages and build configs:** Check `proto_java_library`
      (camelCase Java getters/builders), `generate_py_runtime` (Python tests and
      scripts), JS/TS, Rust (e.g. `//third_party/cloud_authenticator`), and
      platform-specific code (`is_chromeos`, `is_ios`, `is_win`, `is_mac`).
    * **Text-format protos and fuzzers:** Unlike binary wire parsing,
      `TextFormat` parsing and `.textproto` test/fuzzer inputs
      (`fuzzable_proto_library`) fail if a referenced field name is removed.
3. **Check proto ownership and upstream sync:**
    * **Chromium-owned protos:** Can be edited directly in Chromium (if mirrored
      to a server repo, coordinate or verify that reserving tags keeps schemas
      compatible).
    * **Synced / exported protos:** Many `.proto` files (e.g. under
      `//third_party/metrics_proto`, `//third_party/omnibox_proto`,
      `//third_party/lens_server_proto`, or `synced/` directories) carry `DO NOT
      EDIT` headers and are periodically exported from server repositories.
      Manual edits in Chromium will be overwritten on the next roll unless done
      upstream or stripped automatically in the export pipeline.
    * **Third-party OSS protos:** Check `README.chromium`. If local pruning is
      warranted (e.g. stripping training-only messages from an inference-only
      library), maintain a patch file in the library's `patches/` directory so
      rolls re-apply it cleanly.

[proto-extras]: /components/proto_extras
[variations-layers]: /components/variations/variations_layers.cc
[metadata-lite]: /third_party/protobuf/src/google/protobuf/metadata_lite.h
[sync-readme]: /components/sync/protocol/README.md
[on-device-descriptors]: /components/optimization_guide/tools/gen_on_device_proto_descriptors.py
[proto-library-gni]: /third_party/protobuf/proto_library.gni
[policy-proto-readme]: /components/policy/proto/README.md
[tracing-protos]: /base/tracing/protos/BUILD.gn
