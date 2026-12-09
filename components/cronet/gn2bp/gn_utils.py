# Copyright 2025 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

# A collection of utilities for extracting build rule information from GN
# projects.

import copy
import json
import logging as log
import os
import re
import sys
import shlex

REPOSITORY_ROOT = os.path.abspath(
    os.path.join(os.path.dirname(__file__), os.pardir, os.pardir, os.pardir)
)
sys.path.insert(0, REPOSITORY_ROOT)
import components.cronet.gn2bp.common as gn2bp_common  # noqa: E402
from components.cronet.gn2bp.arguments import CommandLineUtility  # noqa: E402

TOOLCHAIN_SUFFIX = "__toolchain_"
HOST_TOOLCHAIN_TO_SUFFIX = {
    '//build/toolchain/linux:clang_x64': 'clang',
    '//build/toolchain/linux:clang_x64_for_rust_host_build_tools': 'clang_for_rust',
}
LINKER_UNIT_TYPES = (
    'executable',
    'shared_library',
    'static_library',
    'source_set',
)
RESPONSE_FILE = '{{response_file_name}}'
TESTING_SUFFIX = "__testing"
AIDL_INCLUDE_DIRS_REGEX = r'--includes=\[(.*)\]'
PROTO_IMPORT_DIRS_REGEX = r'--import-dir=(.*)'
POSSIBLE_SUFFIXES = [
    "{}{}".format(suffix_1, suffix_2)
    for suffix_1 in [""]
    + [
        TOOLCHAIN_SUFFIX + toolchain_suffix
        for toolchain_suffix in HOST_TOOLCHAIN_TO_SUFFIX.values()
    ]
    for suffix_2 in ["", TESTING_SUFFIX]
]

# Crubit's C++ support library (the headers and the handful of `.cc` files
# that Crubit-generated C++ bindings rely on) lives in
# `//third_party/rust-toolchain/lib/third_party/crubit/support/`, which is
# not imported into AOSP. Soong instead ships the same sources as the
# `crubit_support_cc_srcs` filegroup, and the headers as the
# `crubit_support_headers` header library (both in prebuilts/rust-toolchain).
#
# Cronet cannot use Android's prebuilt `libcrubit_support_cc` either, because
# it is built against Android's libc++ while Cronet vendors its own. gn2bp
# therefore collapses every GN entry point to the support library (the
# `group`s in //build/rust/crubit/BUILD.gn below) into a single synthetic
# `static_library` target, `CRUBIT_CPP_SUPPORT_TARGET`, which translators.py
# turns into one `cc_library_static` compiling the filegroup with Cronet's own
# flags and libc++. The synthetic target borrows its compile configuration
# (cflags, defines, include_dirs) from the support `source_set`s it replaces,
# so that it is built exactly like GN would build them.
CRUBIT_CPP_SUPPORT_TARGET = '//build/rust/crubit:cpp_support'
CRUBIT_CPP_SUPPORT_ENTRY_POINTS = frozenset(
    {
        '//build/rust/crubit:crubit',
        '//build/rust/crubit:cpp_api_from_rust_bindings_cpp_deps',
    }
)
# Representative Crubit C++ support `source_set` in GN from which
# `CRUBIT_CPP_SUPPORT_TARGET` borrows its compile flags, defines, and
# include_dirs (all Crubit support `source_set`s share the same GN configs).
CRUBIT_REPRESENTATIVE_SOURCE_SET = '//third_party/rust-toolchain/lib/third_party/crubit/support/internal:bindings_support'
# Soong modules provided by prebuilts/rust-toolchain.
CRUBIT_SUPPORT_CC_SRCS_FILEGROUP = 'crubit_support_cc_srcs'
CRUBIT_SUPPORT_HEADERS_MODULE = 'crubit_support_headers'


def is_crubit_cpp_support_target(target_name):
    """Returns whether `target_name` is (a suffixed variant of) the synthetic
    Crubit C++ support target, see `CRUBIT_CPP_SUPPORT_TARGET`."""
    return target_name.startswith(CRUBIT_CPP_SUPPORT_TARGET)


# Android's dnsproxyd IP address sorter client lives in AOSP's
# `packages/modules/DnsResolver/client/`, which is not part of Chromium. Soong
# exposes its source as the `libresolv_address_sorter_srcs` filegroup and its
# headers as `libresolv_address_sorter_headers`.
#
# Cronet cannot link Android's prebuilt `libresolv_address_sorter` static
# library directly because it is built against Android's libc++, whereas Cronet
# vendors its own libc++ (`stl: "none"`). Instead, `//net:aosp_address_sorter`
# is declared as an empty `source_set` in GN (under `is_android &&
# is_cronet_for_aosp_build`) so GN emits the exact C++ compile flags, defines,
# and vendored libc++ include dirs, and translators.py attaches the Soong
# filegroup and header_libs onto the resulting `cc_library_static`.
AOSP_ADDRESS_SORTER_TARGET = '//net:aosp_address_sorter'
AOSP_ADDRESS_SORTER_SRCS_FILEGROUP = 'libresolv_address_sorter_srcs'
AOSP_ADDRESS_SORTER_HEADERS_MODULE = 'libresolv_address_sorter_headers'


def is_aosp_address_sorter_target(target_name):
    """Returns whether `target_name` is (a suffixed variant of)
    `AOSP_ADDRESS_SORTER_TARGET`."""
    return target_name == AOSP_ADDRESS_SORTER_TARGET or target_name.startswith(
        f"{AOSP_ADDRESS_SORTER_TARGET}__"
    )


def _get_build_path_from_label(target_name: str) -> str:
    """Returns the path to the BUILD file for which this target was declared."""
    return target_name[2:].split(":")[0]


def _clean_string(string):
    return (
        string.replace('\\', '').replace('../../', '').replace('"', '').strip()
    )


def _extract_rust_package_version(env_args):
    for arg in env_args:
        is_match = re.match(r'CARGO_PKG_VERSION=(.+)', arg)
        if is_match:
            return is_match.group(1)
    return None


def _extract_includes_from_aidl_args(args):
    for arg in args:
        is_match = re.match(AIDL_INCLUDE_DIRS_REGEX, arg)
        if is_match:
            local_includes = is_match.group(1).split(",")
            return [
                _clean_string(local_include) for local_include in local_includes
            ]
    return []


def _get_jni_registration_deps(gn_target_name, gn_desc):
    # the dependencies are stored within another target with the same name
    # and a __java_sources suffix, see
    # https://source.chromium.org/chromium/chromium/src/+/main:third_party/jni_zero/jni_zero.gni;l=117;drc=78e8e27142ed3fddf04fbcd122507517a87cb9ad
    # for the auto-generated target name.
    jni_registration_java_target = f'{gn_target_name}__java_sources'
    if jni_registration_java_target in gn_desc.keys():
        return gn_desc[jni_registration_java_target].get("walk_deps", ())
    return set()


def label_to_path(label):
    """Turn a GN output label (e.g., //some_dir/file.cc) into a path."""
    assert label.startswith('//')
    return label[2:] or ""


def _remove_out_prefix(label):
    return re.sub('^//out/.+?/(gen|obj)/', '', label)


def _filter_cflags(cflags):

    def gen():
        iterator = iter(cflags)
        for flag in iterator:
            # We don't care about -Xclang values as they're solely for the front-end to
            # enable some static analysis on the code. It's important to disable this as
            # there exists code that is implemented in Chromium, but built only in AOSP.
            # We don't want those to stop building due to some statical analysis error.
            if flag.startswith("-Xclang"):
                try:
                    next(iterator)
                except StopIteration:
                    pass
            else:
                yield flag

    return list(gen())


def _filter_defines(defines):
    # These C++ defines are not actually used in code; Chromium only uses them to
    # force rebuilds on rolls of certain dependencies. They don't hurt, per se,
    # but they do create annoying diff noise on Android.bp files, so we drop them
    # for aesthetic/convenience reasons.
    EXCLUDED_DEFINES = {
        "CR_CLANG_REVISION",
        "CR_LIBCXX_REVISION",
        "ANDROID_NDK_VERSION_ROLL",
    }
    return (
        define
        for define in defines
        if not any(
            define.startswith(f"{excluded_define}=")
            for excluded_define in EXCLUDED_DEFINES
        )
    )


def _unwrap_python_action(desc, gn_desc):
    """Unwraps a `python_action()` target back to its underlying `.py` action.

    In Chromium GN, `python_action()` (`//build/config/python.gni`) sets an
    action's `script` to a `.pyz` archive built by a `python_binary()`
    dependency, which records its entry-point script and bundled `.py` inputs in
    `python_binary_script` / `python_binary_inputs` GN metadata (when
    `is_cronet_build=true`). Soong `genrule`s execute the checked-in `.py`
    script directly without building `.pyz` archives, so restore `script`, merge
    the script and `python_binary_inputs` into `inputs`, and replace the
    `python_binary()` dependency with its own `deps` before translating the
    target.
    """
    script = desc.get('script', '')
    if not script.endswith('.pyz'):
        return desc

    deps = desc.get('deps', ())
    dep = next(
        (
            d
            for d in deps
            if script in (gn_desc.get(d) or {}).get('outputs', ())
        ),
        None,
    )
    if dep is None:
        raise ValueError(
            f'Failed to find python_binary() dep producing {script!r} in {deps}'
        )

    dep_desc = gn_desc[dep]
    dep_metadata = dep_desc.get('metadata', {})
    py_script = dep_metadata.get('python_binary_script') or ()
    py_inputs = dep_metadata.get('python_binary_inputs')
    if len(py_script) != 1 or py_inputs is None:
        raise ValueError(
            f'Unexpected python_binary() metadata on {dep}: {dep_metadata}'
        )

    return {
        **desc,
        'script': py_script[0],
        'inputs': [*desc.get('inputs', ()), *py_script, *py_inputs],
        'deps': [
            *(d for d in deps if d != dep),
            *dep_desc.get('deps', ()),
        ],
    }


def _determine_target_type(target_name, desc):
    type_ = desc['type']
    metadata = desc.get("metadata", {})
    script = desc.get("script", "")

    # In GN, java libraries are actually a hierarchy of targets with a `group`
    # target at the root. We surface the target as a `java_library` for clarity.
    #
    # The reason why we do this now and not alongside the java_library logic is
    # so that, if this target is a builtin (see below), it is still returned as
    # a java_library, not as a group (which would just get ignored).
    if any(
        metadata_key in metadata
        for metadata_key in ("java_library_deps", "java_library_sources")
    ):
        inputs = metadata.get("java_library_inputs", [])
        if inputs and all(
            inp.startswith("//out/") and inp.endswith(".jar") for inp in inputs
        ):
            # `android_java_prebuilt` targets wrapping generated `//out/*.jar`
            # files (e.g. `repackage_test_jars_without_jni_java`) have no Java
            # sources of their own and only forward dependencies.
            return 'group'
        if not inputs and not metadata.get("java_library_deps", []):
            # Empty `android_resources` group targets have `java_library_deps`
            # metadata with neither inputs nor dependencies.
            return 'group'
        return 'java_library'

    if script in (
        "//build/util/generate_wrapper.py",
        "//build/android/gyp/generate_android_wrapper.py",
        "//build/android/gyp/prepare_resources.py",
        "//build/android/gyp/rename_java_classes.py",
        "//build/android/gyp/zip.py",
        "//components/cronet/tools/check_combined_proguard_file.py",
        "//components/cronet/tools/generate_proguard_file.py",
    ):
        # High-level GN test/packaging wrapper actions (`test`/`cronet_test`,
        # `cronet_instrumentation_test_apk`, `prepare_resources`, `repackage_jars`,
        # `dist_jar`, `collect_proguard_configs`) are unwrapped as groups into
        # their underlying C++, Java, and resource targets.
        return 'group'

    if type_ == "executable" and desc.get("crate_root", None):
        return "rust_executable"

    if script == "//tools/protoc_wrapper/protoc_wrapper.py":
        return 'proto_library'

    if script == "//build/android/gyp/aidl.py":
        return "aidl_interface"

    # In GN, `cpp_api_from_rust` expands into a `source_set` header target (plus
    # internal `_crubit_action` and `_crubit_impl` targets) that attaches
    # `crate_header`, `crate_namespace`, and `rust_target` metadata. Surface it
    # as a dedicated `crubit_cpp_from_rust` target type so gn2bp can translate
    # it into Soong's native `crubit_cpp_from_rust` module.
    if "crate_header" in metadata:
        return "crubit_cpp_from_rust"

    if script == "//build/rust/gni_impl/run_bindgen.py":
        return "rust_bindgen"

    # GN's copy is translated to Soong by making it look like a GN's action
    # with a special //cp script. This works well for its only usage:
    # //base:build_date_header. As the list of supported copy target grows, we might
    # need to revisit this decision.
    if type_ == 'copy' and target_name in [
        '//base:build_date_header',
        '//base:build_date_header__testing',
    ]:
        return 'action'

    return type_


class GnParser:
    """A parser with some cleverness for GN json desc files

    The main goals of this parser are:
    1) Deal with the fact that other build systems don't have an equivalent
       notion to GN's source_set. Conversely to Bazel's and Soong's filegroups,
       GN source_sets expect that dependencies, cflags and other source_set
       properties propagate up to the linker unit (static_library, executable or
       shared_library). This parser simulates the same behavior: when a
       source_set is encountered, some of its variables (cflags and such) are
       copied up to the dependent targets. This is to allow gen_xxx to create
       one filegroup for each source_set and then squash all the other flags
       onto the linker unit.
    2) Detect and special-case protobuf targets, figuring out the protoc-plugin
       being used.
    """

    class Target:
        """Reperesents A GN target.

        Maked properties are propagated up the dependency chain when a
        source_set dependency is encountered.
        """

        class Arch:
            """Architecture-dependent properties"""

            def __init__(self):
                self.sources = set()
                self.data = set()
                self.cflags = []
                self.defines = set()
                self.include_dirs = set()
                self.deps = set()
                self.direct_deps = set()
                self.transitive_static_libs_deps = set()
                self.ldflags = []
                # These are valid only for type == 'action'
                self.inputs = set()
                self.outputs = set()
                self.args = []
                self.response_file_contents = ''
                self.rust_flags = list()
                self.libs = set()

        def __init__(self, name, gn_type):
            self.name = name  # e.g. //src/ipc:ipc

            VALID_TYPES = (
                'static_library',
                'shared_library',
                'executable',
                'group',
                'action',
                'source_set',
                'proto_library',
                'copy',
                'action_foreach',
                'generated_file',
                "rust_library",
                "rust_proc_macro",
                "java_library",
                "rust_executable",
                "aidl_interface",
                "rust_bindgen",
                "crubit_cpp_from_rust",
            )
            assert gn_type in VALID_TYPES, (
                f"Unable to parse target {name} with type {gn_type}."
            )
            self.type = gn_type
            self.testonly = False

            # These are valid only for type == proto_library.
            self.proto_paths = set()
            self.proto_in_dir = ""

            # TODO(primiano): consider whether the public section should be part of
            # bubbled-up sources.
            self.public_headers = set()  # 'public'

            # These are valid only for gn_type == 'action'
            self.script = ''

            self.proto_deps = set()
            self.rtti = False

            # TODO: come up with a better way to only run this once.
            # is_finalized tracks whether finalize() was called on this target.
            self.is_finalized = False
            # 'common' stores common architecture independent properties.
            self.common = self.Arch()
            self.arch = {}

            # This is used to get the name/version of libcronet
            self.output_name = None
            # Local Includes used for AIDL
            self.aidl_includes = set()
            # Each java_target will contain the transitive java sources found
            # in generate_jni gn_type target.
            self.transitive_jni_java_sources = set()
            # Deps for JNI Registration. Those are not added to deps so that
            # the generated module would not depend on those deps.
            self.jni_registration_java_deps = set()
            self.direct_jni_deps = set()
            self.sdk_version = ""
            self.unfiltered_java_target = None
            self.build_file_path = ""
            self.crate_name = None
            self.crate_root = None
            # Maps crate alias names to their resolved GN target names for
            # Rust targets with `aliased_deps`.
            self.aliased_deps = {}
            # Populated for `crubit_cpp_from_rust` targets from their GN
            # metadata (`crate_header`, `crate_namespace`, `rust_target`).
            self.crubit_rust_target = None
            self.source_stem = None
            self.source_subdir = None
            self.cpp_namespace = None

            self.java_jar_excluded_patterns = []
            self.java_jar_included_patterns = []
            self.java_prevent_excluded_classes_from_classpath = False
            # This is only populated for build script actions. It refers to the directory for which
            # the original source files are.
            self.rust_source_dir = None
            self.rust_package_version = None
            # For `copy` targets, maps build-dir-relative output paths (e.g.
            # `clang_x64/icudtl.dat`) to repo-relative source paths (e.g.
            # `third_party/icu/common/icudtl.dat`).
            self.copy_outputs = {}

        def host_supported(self):
            return 'host' in self.arch

        def device_supported(self):
            return any(name.startswith('android') for name in self.arch)

        def is_linker_unit_type(self):
            return self.type in LINKER_UNIT_TYPES

        def __lt__(self, other):
            if isinstance(other, self.__class__):
                return self.name < other.name
            raise TypeError(
                '\'<\' not supported between instances of \'%s\' and \'%s\''
                % (type(self).__name__, type(other).__name__)
            )

        def __repr__(self):
            return json.dumps(
                {
                    k: (list(sorted(v)) if isinstance(v, set) else v)
                    for (k, v) in self.__dict__.items()
                },
                indent=4,
                sort_keys=True,
            )

        def update(self, other, arch):
            for key in ('defines', 'deps', 'include_dirs', 'data'):
                getattr(self.common, key).update(getattr(other.common, key))
            for key in ('cflags', 'ldflags'):
                getattr(self.common, key).extend(getattr(other.common, key))

            for key in ('proto_deps', 'proto_paths'):
                getattr(self, key).update(getattr(other, key))

            if arch in self.arch and arch in other.arch:
                for key_in_arch in (
                    'defines',
                    'include_dirs',
                    'deps',
                    'libs',
                    'data',
                ):
                    getattr(self.arch[arch], key_in_arch).update(
                        getattr(other.arch[arch], key_in_arch)
                    )
                for key_in_arch in ('cflags', 'ldflags'):
                    getattr(self.arch[arch], key_in_arch).extend(
                        getattr(other.arch[arch], key_in_arch)
                    )

        def get_archs(self):
            """Returns a dict of archs"""
            return self.arch

        def _finalize_set_attribute(self, key):
            # Target contains the intersection of arch-dependent properties
            archs = list(self.arch.values())
            if not archs:
                return
            intersection = set.intersection(
                *[getattr(arch, key) for arch in archs]
            )
            getattr(self.common, key).update(intersection)
            for arch in archs:
                getattr(arch, key).difference_update(intersection)

        def _finalize_non_set_attribute(self, key):
            # Only when all the arch has the same non empty value, move the value to the target common
            archs = list(self.arch.values())
            if not archs:
                return
            val = getattr(archs[0], key)
            if val and all(val == getattr(arch, key) for arch in archs):
                setattr(self.common, key, copy.deepcopy(val))

        def _finalize_attribute(self, key):
            val = getattr(self.common, key)
            if isinstance(val, set):
                self._finalize_set_attribute(key)
            elif isinstance(val, (list, str)):
                self._finalize_non_set_attribute(key)
            else:
                raise TypeError(f'Unsupported type: {type(val)}')

        def finalize(self):
            """Move common properties out of arch-dependent subobjects to Target object.

            TODO: find a better name for this function.
            """
            if self.is_finalized:
                return
            self.is_finalized = True

            if not self.arch:
                return

            for key in (
                'sources',
                'data',
                'cflags',
                'defines',
                'include_dirs',
                'deps',
                'inputs',
                'outputs',
                'args',
                'response_file_contents',
                'ldflags',
                'rust_flags',
                'libs',
            ):
                self._finalize_attribute(key)

        def get_target_name(self):
            return self.name[self.name.find(":") + 1 :]

    def __init__(self, builtin_deps, build_script_outputs):
        self.builtin_deps = builtin_deps
        self.build_script_outputs = build_script_outputs
        self.all_targets = {}
        self.jni_java_sources = set()

    def _get_response_file_contents(self, action_desc):
        # GN response_file_contents docs state "The response file contents will
        # always be quoted and escaped according to Unix shell rules". Reproduce
        # GN's behavior.
        return ' '.join(
            shlex.quote(arg)
            for arg in action_desc.get('response_file_contents', [])
        )

    def _get_arch(self, toolchain):
        if toolchain == '//build/toolchain/android:android_clang_x86':
            return 'android_x86', 'x86'
        if toolchain == '//build/toolchain/android:android_clang_x64':
            return 'android_x86_64', 'x64'
        if toolchain == '//build/toolchain/android:android_clang_arm':
            return 'android_arm', 'arm'
        if toolchain == '//build/toolchain/android:android_clang_arm64':
            return 'android_arm64', 'arm64'
        if toolchain == '//build/toolchain/android:android_clang_riscv64':
            return 'android_riscv64', 'riscv64'
        if toolchain in HOST_TOOLCHAIN_TO_SUFFIX.keys():
            return 'host', 'host'
        raise TypeError(f"Unknown toolchain found: {toolchain}")

    def _label_with_toolchain(self, label, toolchain):
        return f"{label}({toolchain})"

    def get_target(self, gn_target_name):
        """Returns a Target object from the fully qualified GN target name.

        get_target() requires that parse_gn_desc() has already been called.
        """
        # Run this every time as parse_gn_desc can be called at any time.
        for target in self.all_targets.values():
            target.finalize()

        return self.all_targets[
            gn2bp_common.label_without_toolchain(gn_target_name)
        ]

    def parse_gn_desc(
        self,
        gn_desc,
        gn_target_name,
        is_test_target=False,
    ):
        """Parses a gn desc tree and resolves all target dependencies.

        It bubbles up variables from source_set dependencies as described in the
        class-level comments.
        """
        # Use name without toolchain for targets to support targets built for
        # multiple archs.
        target_name = gn2bp_common.label_without_toolchain(gn_target_name)
        desc = _unwrap_python_action(gn_desc[gn_target_name], gn_desc)
        arch, chromium_arch = self._get_arch(desc['toolchain'])

        if target_name in CRUBIT_CPP_SUPPORT_ENTRY_POINTS:
            target_name = CRUBIT_CPP_SUPPORT_TARGET
            rep_label = CRUBIT_REPRESENTATIVE_SOURCE_SET
            if arch == 'host':
                rep_label = self._label_with_toolchain(
                    rep_label, desc['toolchain']
                )
            rep_desc = gn_desc[rep_label]
            desc = {
                'type': 'static_library',
                'toolchain': desc['toolchain'],
                'cflags': rep_desc.get('cflags', []),
                'cflags_cc': rep_desc.get('cflags_cc', []),
                'defines': rep_desc.get('defines', []),
                'include_dirs': rep_desc.get('include_dirs', []),
            }

        metadata = desc.get("metadata", {})

        if arch == 'host':
            # Add a custom suffix to the name. The goal here is to have host architecture
            # as its own independent targets because there could be more than a single
            # toolchain for the host.
            target_name += f"{TOOLCHAIN_SUFFIX}{HOST_TOOLCHAIN_TO_SUFFIX[desc['toolchain']]}"

        if is_test_target:
            target_name += TESTING_SUFFIX

        target = self.all_targets.get(target_name)
        if target is None:
            resolved_type = _determine_target_type(target_name, desc)
            target = GnParser.Target(target_name, resolved_type)
            if resolved_type == 'java_library':
                target.sdk_version = 'current'
                # Assume the target is unfiltered by default. This may be reassigned
                # later.
                target.unfiltered_java_target = target
            self.all_targets[target_name] = target

        if arch not in target.arch:
            target.arch[arch] = GnParser.Target.Arch()
        else:
            return target  # Target already processed.

        if target.name in self.builtin_deps:
            # return early, no need to parse any further as the module is a builtin.
            return target

        if target_name.startswith("//build/rust/std"):
            # We intentionally don't parse build/rust/std as we use AOSP's stdlib.
            return target

        target.testonly = desc.get('testonly', False)
        deps = desc.get("deps", [])
        if target.type == 'proto_library':
            target.proto_paths.update(self.get_proto_paths(desc))
            target.proto_in_dir = self.get_proto_in_dir(desc)
            target.arch[arch].sources.update(desc.get('sources', []))
            target.arch[arch].inputs.update(desc.get('inputs', []))
            target.arch[arch].outputs.update(
                _remove_out_prefix(output) for output in desc['outputs']
            )
            target.arch[arch].args = desc['args']
        elif target.is_linker_unit_type():
            target.arch[arch].sources.update(
                source
                for source in desc.get('sources', [])
                if not source.startswith("//out")
            )
            target.arch[arch].inputs.update(
                inp
                for inp in desc.get('inputs', [])
                if not inp.startswith(("//out", "//build/config/"))
            )
        elif target.type == 'aidl_interface':
            # It's assumed that all of AIDLs' attributes are not arch-specific.
            target.common.sources.update(desc.get('sources', {}))
            target.common.outputs.update(
                [_remove_out_prefix(x) for x in desc['outputs']]
            )
            target.aidl_includes = _extract_includes_from_aidl_args(
                desc.get('args', '')
            )
        elif target.type == "java_library":
            log.info('Found Java Target %s', target.name)

            # Java GN targets are... complicated. The relevant GN rules are in
            # //build/config/android/internal_rules.gni, specifically
            # java_library_impl. What makes this challenging is this GN rule is
            # extremely flexible and has tons of extra features - it's not just
            # running javac like Soong's java_library does. We don't support all of
            # GN's java_library features, but hopefully we support the subset that
            # matters to get things to work.
            #
            # The `java_library` GN rule generates not just one GN target, but a whole
            # hierarchy of subtargets (`_java__compile_java`, `_java__dex`, etc.)
            # behind a top-level `group` target.
            #
            # One approach could be to look at the various subtargets and piece
            # together the information we need (i.e. the Java source file paths, the
            # Java deps, the jar filtering rules, etc.). But that would require
            # non-trivial business logic and runs the risk of breakage when changes
            # are made to the internals of GN `java_library` rules (e.g.
            # https://crbug.com/412984664).
            #
            # Another approach could be to closely replicate the subtarget structure
            # in Soong (i.e. generate one module per subtarget), but that means we
            # would basically end up generating genrules that indirectly call javac
            # instead of generating `java_library` modules, which feels extremely
            # awkward, impractical and unlikely to work.
            #
            # Instead, we rely entirely on GN target metadata that the `java_library`
            # GN rule helpfully attaches to the top-level group target. This makes the
            # analysis trivial and completely decouples this code from the internal
            # structure of the `java_library` GN subtargets.

            inputs = metadata.get("java_library_inputs", [])
            target.common.sources.update(
                input for input in inputs if not input.startswith('//out/')
            )
            target.common.inputs.update(
                _remove_out_prefix(input) for input in inputs
            )

            deps.clear()
            deps.extend(metadata.get("java_library_deps", []))

            target.java_jar_excluded_patterns = metadata.get(
                "java_library_jar_excluded_patterns", []
            )
            target.java_jar_included_patterns = metadata.get(
                "java_library_jar_included_patterns", []
            )
            target.java_prevent_excluded_classes_from_classpath = bool(
                metadata.get(
                    "java_library_prevent_excluded_classes_from_classpath",
                    [False],
                )[0]
            )

            android_sdk_dep = metadata.get("java_library_android_sdk_dep", None)
            if android_sdk_dep is not None:
                assert len(android_sdk_dep) == 1, target.name
                android_sdk_dep = android_sdk_dep[0]
                if (
                    android_sdk_dep
                    == "//third_party/android_sdk:android_sdk_java"
                ):
                    target.sdk_version = "current"
                elif (
                    android_sdk_dep
                    == "//third_party/android_sdk:public_framework_system_java"
                ):
                    target.sdk_version = "system_current"
                else:
                    raise ValueError(
                        f"Unexpected android_sdk_dep: {android_sdk_dep} for target {target.name}"
                    )
        elif target.type == "rust_bindgen":
            # rust_bindgen is a supported module in Soong but GN depend on actions
            # so we need to copy the action fields (sources, inputs, outputs and args) in
            # order to correctly generate the `rust_bindgen` module.
            target.arch[arch].sources.update(desc.get('sources', []))
            target.arch[arch].inputs.update(desc.get('inputs', []))
            outs = [_remove_out_prefix(x) for x in desc['outputs']]
            target.arch[arch].outputs.update(outs)
            target.arch[arch].args = desc['args']
        elif target.type in ['action', 'action_foreach']:
            target.arch[arch].inputs.update(desc.get('inputs', []))
            target.arch[arch].sources.update(desc.get('sources', []))
            outs = [_remove_out_prefix(x) for x in desc['outputs']]
            target.arch[arch].outputs.update(outs)
            if desc['type'] == 'copy':
                target.script = '//cp'
            else:
                target.script = desc['script']
                # Soong treats '$' as a special character for substitutions.
                # Escape it to ensure it is handled as a literal.
                target.arch[arch].args = [
                    arg.replace('$', '$$') for arg in desc['args']
                ]
            target.arch[
                arch
            ].response_file_contents = self._get_response_file_contents(desc)
            # _get_jni_registration_deps will return the dependencies of a target if
            # the target is of type `generate_final_jni` otherwise it will
            # return an empty set.
            target.jni_registration_java_deps.update(
                _get_jni_registration_deps(gn_target_name, gn_desc)
            )
            # JNI java sources are embedded as metadata inside `jni_headers` targets.
            # See https://source.chromium.org/chromium/chromium/src/+/main:third_party/jni_zero/jni_zero.gni;l=421;drc=78e8e27142ed3fddf04fbcd122507517a87cb9ad
            # for more details
            jni_metadata = metadata.get("jni_targets", [])
            for item in jni_metadata:
                sources = item.get("java_files", [])
                sources = [s.replace('../../', '//', 1) for s in sources]
                target.transitive_jni_java_sources.update(sources)
                self.jni_java_sources.update(sources)
            if gn2bp_common.is_rust_build_script(target.script):
                target.rust_source_dir = (
                    CommandLineUtility(desc['args'])
                    .get_flag_value('--src-dir')
                    .replace("../../", "")
                )
                # Don't continue the dependencies exploration.
                return target
        elif target.type == 'group':
            # Group targets (including unwrapped high-level test/packaging
            # wrappers) are bubbled upward without creating an equivalent Soong
            # module.
            script = desc.get("script", "")
            if script in (
                "//build/android/gyp/prepare_resources.py",
                "//components/cronet/tools/check_combined_proguard_file.py",
            ):
                target.arch[arch].sources.update(
                    source
                    for source in desc.get('sources', [])
                    if not source.startswith("//out")
                )
                deps = []
            elif (
                script == "//components/cronet/tools/generate_proguard_file.py"
            ):
                deps = []
            elif script == "//build/util/generate_wrapper.py":
                # GTest wrapper (`test` / `cronet_test`): unwrap `<target>__apk`
                # into its C++ test shared_library (`<target>__library`) and the
                # Java libraries / resource groups attached to `<target>__apk__java`.
                unwrapped_deps = []
                for d in deps:
                    if gn2bp_common.label_without_toolchain(d).endswith(
                        "__apk"
                    ):
                        apk_deps = gn_desc.get(d, {}).get("deps", [])
                        for ad in apk_deps:
                            ad_desc = gn_desc.get(ad, {})
                            ad_no_tc = gn2bp_common.label_without_toolchain(ad)
                            if ad_desc.get("type") == "shared_library":
                                unwrapped_deps.append(ad)
                            elif ad_no_tc.endswith("__apk__java"):
                                for jd in ad_desc.get("deps", []):
                                    jd_no_tc = (
                                        gn2bp_common.label_without_toolchain(jd)
                                    )
                                    jd_desc = gn_desc.get(jd, {})
                                    is_res_group = any(
                                        gn2bp_common.label_without_toolchain(
                                            dep
                                        ).endswith("__prepare")
                                        for dep in jd_desc.get("deps", [])
                                    )
                                    if jd in gn_desc and (
                                        is_res_group
                                        or (
                                            _determine_target_type(
                                                jd_no_tc, jd_desc
                                            )
                                            == "java_library"
                                            and not jd_no_tc.endswith(
                                                "_single_jar_java"
                                            )
                                        )
                                    ):
                                        unwrapped_deps.append(jd)
                deps = unwrapped_deps
            elif script == "//build/android/gyp/generate_android_wrapper.py":
                # Instrumentation APK wrapper (`cronet_instrumentation_test_apk`):
                # unwrap into the native test shared libraries, manifest, and
                # resource groups it packages.
                unwrapped_deps = []
                candidate_deps = list(deps)
                for d in deps:
                    if gn2bp_common.label_without_toolchain(d).endswith(
                        "__write_deps"
                    ):
                        candidate_deps.extend(
                            gn_desc.get(d, {}).get("deps", [])
                        )
                for d in candidate_deps:
                    d_desc = gn_desc.get(d, {})
                    if d_desc.get("type") == "shared_library":
                        unwrapped_deps.append(d)
                    elif gn2bp_common.label_without_toolchain(d).endswith(
                        "__test_apk"
                    ):
                        for td in d_desc.get("deps", []):
                            td_desc = gn_desc.get(td, {})
                            td_no_tc = gn2bp_common.label_without_toolchain(td)
                            if td_desc.get("type") == "shared_library":
                                unwrapped_deps.append(td)
                            elif td_no_tc.endswith(
                                "__build_config_crbug_908819"
                            ):
                                target.arch[arch].sources.update(
                                    inp
                                    for inp in td_desc.get("inputs", [])
                                    if inp.endswith("AndroidManifest.xml")
                                    and not inp.startswith("//out")
                                )
                            elif td_no_tc.endswith("__test_apk__java"):
                                for jd in td_desc.get("deps", []):
                                    jd_desc = gn_desc.get(jd, {})
                                    if any(
                                        gn2bp_common.label_without_toolchain(
                                            dep
                                        ).endswith("__prepare")
                                        for dep in jd_desc.get("deps", [])
                                    ):
                                        unwrapped_deps.append(jd)
                deps = unwrapped_deps
            elif script == "//build/android/gyp/zip.py":
                deps = [
                    d
                    for d in deps
                    if not gn2bp_common.label_without_toolchain(d).endswith(
                        "__build_config_crbug_908819"
                    )
                ]
            elif any(
                gn2bp_common.label_without_toolchain(d).endswith("__prepare")
                for d in deps
            ):
                deps = [
                    d
                    for d in deps
                    if gn2bp_common.label_without_toolchain(d).endswith(
                        "__prepare"
                    )
                ]
            elif any(
                k in metadata
                for k in ("java_library_deps", "java_library_sources")
            ):
                deps = list(metadata.get("java_library_deps", []))
        elif target.type == 'generated_file':
            # generated_file() targets are evaluated by GN at `gn gen` time:
            # they write a file (e.g. jni_zero's `*__dep.jni_pickles.json`) by
            # walking the metadata of their deps. They have no Ninja build step
            # and no Soong equivalent, so we never emit a module for them (see
            # create_modules_from_target). Their deps merely define the scope of
            # that metadata walk rather than describing real build inputs, so
            # stop the traversal here instead of pulling targets that Soong does
            # not need into the graph.
            return target
        elif target.type == 'copy':
            # Copy targets, except for a few exception (see handling of action
            # targets above), are bubbled upward without creating an equivalent
            # GN target. Record their source files so Copybara imports them,
            # and map build-dir-relative outputs back to their repo sources so
            # compiled_action sanitizers can reference copied host data files.
            raw_sources = desc.get('sources', [])
            raw_outputs = desc.get('outputs', [])
            target.arch[arch].sources.update(
                source
                for source in raw_sources
                if not source.startswith("//out")
            )
            if len(raw_sources) == len(raw_outputs):
                for src, out in zip(raw_sources, raw_outputs):
                    if not src.startswith("//out") and out.startswith("//out/"):
                        rel_out = re.sub(r'^//out/[^/]+/', '', out)
                        target.copy_outputs[rel_out] = label_to_path(src)
        elif target.type == 'crubit_cpp_from_rust':
            crate_header_rel_path = metadata["crate_header"][0]
            target.source_subdir = (
                os.path.dirname(crate_header_rel_path) or None
            )
            target.source_stem = os.path.basename(
                crate_header_rel_path
            ).removesuffix(".h")
            if "crate_namespace" in metadata and metadata["crate_namespace"]:
                target.cpp_namespace = metadata["crate_namespace"][0]
            # Parse the underlying Rust library target to obtain its crate_name
            # and wire it as the `rust_library` dependency in Soong.
            rust_target_label = metadata["rust_target"][0]
            if arch == 'host':
                rust_target_label = self._label_with_toolchain(
                    rust_target_label, desc["toolchain"]
                )
            rust_target = self.parse_gn_desc(
                gn_desc, rust_target_label, is_test_target
            )
            target.crubit_rust_target = rust_target.name
            target.crate_name = rust_target.crate_name
            # Drop GN's internal Crubit helper subtargets (`_crubit_action`,
            # `_crubit_impl`, `_crubit_rspgen`), as Soong's `crubit_cpp_from_rust`
            # module invokes `cc_bindings_from_rs` and compiles the generated
            # Rust/C++ thunks natively from the underlying `rust_library`.
            deps = [
                d
                for d in deps
                if not gn2bp_common.label_without_toolchain(d).endswith(
                    ("_crubit_action", "_crubit_impl", "_crubit_rspgen")
                )
            ]
            deps.append(rust_target_label)
        elif target.type in [
            "rust_library",
            "rust_proc_macro",
            "rust_executable",
        ]:
            target.arch[arch].sources.update(
                source
                for source in desc.get('sources', [])
                if not source.startswith("//out")
            )
            target.arch[arch].inputs.update(
                inp
                for inp in desc.get('inputs', [])
                if not inp.startswith("//out")
            )
            target.rust_package_version = _extract_rust_package_version(
                desc['rustenv']
            )
            for aliased_deps_scope in metadata.get("rust_aliased_deps", []):
                for alias_name, dep_label in aliased_deps_scope.items():
                    if dep_label.startswith(":"):
                        dep_label = (
                            f"//{_get_build_path_from_label(target_name)}"
                            f"{dep_label}"
                        )
                    else:
                        dep_label = gn2bp_common.label_without_toolchain(
                            dep_label
                        )
                        if ":" not in dep_label:
                            dep_label = (
                                f"{dep_label}:{dep_label.rsplit('/', 1)[-1]}"
                            )
                    if arch == 'host':
                        dep_label = self._label_with_toolchain(
                            dep_label, desc["toolchain"]
                        )
                    dep_target = self.parse_gn_desc(
                        gn_desc, dep_label, is_test_target
                    )
                    if (
                        dep_target.type == 'group'
                        and arch in dep_target.arch
                        and len(dep_target.arch[arch].direct_deps) == 1
                    ):
                        (resolved_dep_name,) = dep_target.arch[arch].direct_deps
                    else:
                        resolved_dep_name = dep_target.name
                    target.aliased_deps[alias_name] = resolved_dep_name
        else:
            raise Exception(
                f"Encountered GN target with unknown type\nCulprit target: {gn_target_name}\ntype: {target.type}"
            )

        # Default for 'public' is //* - all headers in 'sources' are public.
        # TODO(primiano): if a 'public' section is specified (even if empty), then
        # the rest of 'sources' is considered inaccessible by gn. Consider
        # emulating that, so that generated build files don't end up with overly
        # accessible headers.
        public_headers = [x for x in desc.get('public', []) if x != '*']
        target.public_headers.update(public_headers)
        target.build_file_path = _get_build_path_from_label(target_name)
        target.arch[arch].data.update(
            d for d in desc.get('data', []) if not d.startswith("//out")
        )
        target.arch[arch].cflags.extend(
            _filter_cflags(desc.get('cflags', []) + desc.get('cflags_cc', []))
        )
        target.arch[arch].libs.update(desc.get('libs', []))
        target.arch[arch].ldflags.extend(desc.get('ldflags', []))
        target.arch[arch].defines.update(
            _filter_defines(desc.get('defines', []))
        )
        target.arch[arch].include_dirs.update(desc.get('include_dirs', []))
        target.output_name = desc.get('output_name', None)
        # Only overwrite `crate_name` and `crate_root` when present in `desc`;
        # for `crubit_cpp_from_rust` targets (which are `source_set`s in GN and
        # do not have `crate_name` in their own `desc`), `target.crate_name` was
        # already populated above from the underlying Rust target.
        if "crate_name" in desc:
            target.crate_name = desc["crate_name"]
        if "crate_root" in desc:
            target.crate_root = desc["crate_root"]
        target.arch[arch].rust_flags = desc.get("rustflags", list())
        target.arch[arch].rust_flags.extend(
            self.build_script_outputs.get(
                gn2bp_common.label_without_toolchain(gn_target_name), {}
            ).get(chromium_arch, list())
        )

        if "-frtti" in target.arch[arch].cflags:
            target.rtti = True

        for gn_dep_name in sorted(set(target.jni_registration_java_deps)):
            dep = self.parse_gn_desc(gn_desc, gn_dep_name, is_test_target)
            target.direct_jni_deps.add(dep.name)

        # Recurse in dependencies to ensure they are parsed, and collect direct deps.
        for gn_dep_name in sorted(set(deps)):
            dep = self.parse_gn_desc(gn_desc, gn_dep_name, is_test_target)
            target.arch[arch].direct_deps.add(dep.name)

        return target

    def get_proto_paths(self, proto_desc):
        args = proto_desc.get('args')
        proto_paths = set()
        for arg in args:
            is_match = re.match(PROTO_IMPORT_DIRS_REGEX, arg)
            if is_match:
                proto_paths.add(re.sub(r'^\.\./\.\./', '', is_match.group(1)))
        return proto_paths

    def get_proto_in_dir(self, proto_desc):
        args = proto_desc.get('args')
        return re.sub(
            r'^\.\./\.\./',
            '',
            CommandLineUtility(args).get_flag_value('--proto-in-dir'),
        )

    def propagate_properties(self):
        visited = set()
        for target_name in sorted(self.all_targets.keys()):
            self._propagate_target(target_name, visited)

    def _propagate_target(self, target_name, visited):
        if target_name in visited:
            return
        visited.add(target_name)

        target = self.all_targets[target_name]

        # First, propagate all dependencies
        all_direct_deps = set()
        for arch in target.arch.keys():
            all_direct_deps.update(target.arch[arch].direct_deps)
        all_direct_deps.update(target.direct_jni_deps)

        for dep_name in sorted(all_direct_deps):
            if dep_name in self.all_targets:
                self._propagate_target(dep_name, visited)

        # 1. JNI propagation (target-global)
        for dep_name in sorted(target.direct_jni_deps):
            if dep_name in self.all_targets:
                dep = self.all_targets[dep_name]
                target.transitive_jni_java_sources.update(
                    dep.transitive_jni_java_sources
                )

        # 2. Arch-specific propagation
        for arch in sorted(target.arch.keys()):
            arch_obj = target.arch[arch]

            for dep_name in sorted(arch_obj.direct_deps):
                if dep_name not in self.all_targets:
                    continue

                dep = self.all_targets[dep_name]

                if dep.type == 'proto_library':
                    target.proto_deps.add(dep.name)
                elif dep.type == 'copy':
                    target.update(dep, arch)
                elif dep.type == 'group':
                    target.update(dep, arch)
                    target.transitive_jni_java_sources.update(
                        dep.transitive_jni_java_sources
                    )
                elif dep.type == 'generated_file':
                    # generated_file() targets must not contribute anything to
                    # their dependents - see parse_gn_desc(), which stops
                    # traversing at them, so they have no deps to propagate in
                    # the first place. `continue` (as opposed to `pass`) also
                    # skips the transitive static_library/source_set bubbling
                    # below, which must not run for a dep we never traversed.
                    continue
                elif dep.type in ['action', 'action_foreach']:
                    arch_obj.deps.add(dep.name)
                    target.transitive_jni_java_sources.update(
                        dep.transitive_jni_java_sources
                    )
                elif dep.is_linker_unit_type():
                    arch_obj.deps.add(dep.name)
                elif dep.type == 'aidl_interface':
                    arch_obj.deps.add(dep.name)
                elif dep.type == "rust_executable":
                    arch_obj.deps.add(dep.name)
                elif dep.type == 'java_library':
                    target.common.deps.add(dep.name)
                    target.transitive_jni_java_sources.update(
                        dep.transitive_jni_java_sources
                    )
                elif dep.type in [
                    "rust_library",
                    "rust_proc_macro",
                    "rust_bindgen",
                    "crubit_cpp_from_rust",
                ]:
                    arch_obj.deps.add(dep.name)

                if dep.type in [
                    'static_library',
                    'source_set',
                    'rust_library',
                    'crubit_cpp_from_rust',
                ]:
                    # Bubble up static_libs and source_set. Necessary, since soong does not propagate
                    # static_libs up the build tree.
                    # Source sets are later translated to static_libraries, so it makes sense
                    # to reuse transitive_static_libs_deps.
                    arch_obj.transitive_static_libs_deps.add(dep.name)

                if arch in dep.arch and dep.type not in [
                    'rust_proc_macro',
                    'rust_executable',
                    'executable',
                ]:
                    # rust_proc_macro must never propagate their dependency upward the tree. proc_macros are only used
                    # during compilations on host as they allow extending the compiler with custom macros, their dependency should
                    # be used to build the proc macro, then abandoned. Propagating it upward means that we'll be linking
                    # against code that is effectively dead, and can cause issues.
                    # Don't bubble up transitive dependencies of executables as they've already been linked.
                    # A dependency on the executable means that the output of the target (the executable) should
                    # be used, rather than its dependency.
                    arch_obj.transitive_static_libs_deps.update(
                        dep.arch[arch].transitive_static_libs_deps
                    )
                    arch_obj.deps.update(arch_obj.transitive_static_libs_deps)
                    arch_obj.data.update(dep.arch[arch].data)
