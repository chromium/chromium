# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import re
import copy
import shlex

import gn_utils
import soong_ast
import common

from arguments import CommandLineUtility


class BaseActionSanitizer:
    def __init__(self, target, arch, context):
        self.context = context
        # Just to be on the safe side, create a deep-copy.
        self.target = copy.deepcopy(target)
        if arch:
            # Merge arch specific attributes
            self.target.common.sources |= arch.sources
            self.target.common.inputs |= arch.inputs
            self.target.common.outputs |= arch.outputs
            self.target.script = self.target.script or arch.script
            self.target.common.args = self.target.common.args or arch.args
            self.target.common.response_file_contents = (
                self.target.common.response_file_contents
                or arch.response_file_contents
            )
        self.args = CommandLineUtility(self.target.common.args or [])

    def get_name(self):
        return soong_ast.label_to_module_name(self.target.name, self.context)

    def _sanitize_filepath_with_location_tag(self, arg):
        if arg.startswith('../../'):
            arg = self._sanitize_filepath(arg)
            arg = self._add_location_tag(arg)
        return arg

    # wrap filename in location tag.
    def _add_location_tag(self, filename):
        return '$(location %s)' % filename

    # applies common directory transformation that *should* be universally applicable.
    # TODO: verify if it actually *is* universally applicable.
    def _sanitize_filepath(self, filepath):
        # Careful, order matters!
        # delete all leading ../
        filepath = re.sub(r'^(\.\./)+', '', filepath)
        filepath = re.sub('^gen/jni_headers', '$(genDir)', filepath)
        filepath = re.sub('^gen', '$(genDir)', filepath)
        return filepath

    def get_pre_cmd(self):
        pre_cmd = []
        out_dirs = [
            out[: out.rfind("/")]
            for out in self.target.common.outputs
            if "/" in out
        ]
        # Sort the list to make the output deterministic.
        for out_dir in sorted(set(out_dirs)):
            pre_cmd.append("mkdir -p $(genDir)/{} && ".format(out_dir))
        return pre_cmd

    def get_base_cmd(self):
        # TODO: most sanitizer logic does not really handle "$" characters very
        # well, and will likely do the wrong thing if the GN target contains args
        # with literal "$" characters in them. Also, if a sanitizer deliberately
        # shoves a $() macro in an arg, we still run that through shell quoting,
        # which does preserve the "$" but that's mostly luck. We should design
        # a better mechanism for handling "$" and $() macros.
        return (
            (
                [
                    f"echo {shlex.quote(self.target.common.response_file_contents)} |"
                ]
                if self.target.common.response_file_contents
                else []
            )
            + [f"$(location {gn_utils.label_to_path(self.target.script)})"]
            + [shlex.quote(arg) for arg in self.args.get_args()]
        )

    def get_cmd(self):
        # Note: don't be confused by the return type. This function returns a list,
        # but the list is *NOT* an argv array, it's a list of lines for Blueprint
        # file formatting for cosmetic purposes. The actual command is the list
        # elements concatenated together into a single string, which is ultimately
        # fed as a shell command at build time. This means what we are returning
        # here is expected to have been properly shell-escaped beforehand.
        return self.get_pre_cmd() + self.get_base_cmd()

    def get_outputs(self):
        return self.target.common.outputs

    def get_srcs(self):
        # gn treats inputs and sources for actions equally.
        # soong only supports source files inside srcs, non-source files are added as
        # tool_files dependency.
        files = self.target.common.sources.union(self.target.common.inputs)
        return {
            gn_utils.label_to_path(file)
            for file in files
            if common.is_supported_source_file(file)
        }

    def get_tools(self):
        return set()

    def get_tool_files(self):
        # gn treats inputs and sources for actions equally.
        # soong only supports source files inside srcs, non-source files are added as
        # tool_files dependency.
        files = self.target.common.sources.union(self.target.common.inputs)
        tool_files = {
            gn_utils.label_to_path(file)
            # Files that starts with "out/" are usually an output of another action.
            # This is under the assumption that we generate the desc files in an
            # out/ directory usually.
            for file in files
            if not common.is_supported_source_file(file)
            and not file.startswith("//out/")
        }
        tool_files.add(gn_utils.label_to_path(self.target.script))
        # Make sure there is no duplication between `srcs` and `tool_files` - Soong
        # fails with a "multiple locations for label" error otherwise.
        tool_files -= self.get_srcs()
        return tool_files

    def _sanitize_args(self):
        # Handle passing parameters via response file by piping them into the script
        # and reading them from /dev/stdin.

        use_response_file = self.args.has_arg(gn_utils.RESPONSE_FILE)
        if use_response_file:
            # Replace {{response_file_contents}} with /dev/stdin
            self.args.update_all_args(
                lambda it: '/dev/stdin' if it == gn_utils.RESPONSE_FILE else it
            )

    def _sanitize_inputs(self):
        pass

    def get_deps(self):
        return self.target.common.deps

    def sanitize(self):
        self._sanitize_args()
        self._sanitize_inputs()

    # Whether this target generates header files
    def is_header_generated(self):
        return any(os.path.splitext(it)[1] == '.h' for it in self.get_outputs())


class GenerateI18nHeaderSanitizer(BaseActionSanitizer):
    def _sanitize_args(self):
        self.args.set_arg_at(0, '$(out)')
        super()._sanitize_args()

    def is_header_generated(self):
        return True


class WriteBuildDateHeaderSanitizer(BaseActionSanitizer):
    def _sanitize_args(self):
        self.args.set_arg_at(0, '$(out)')
        super()._sanitize_args()


class WriteGenerateAllowlistFromHistogramsFileSanitizer(BaseActionSanitizer):
    def _sanitize_args(self):
        self.args.set_flag_value('--output_dir', '.')
        self.args.set_flag_value('--file', '$(out)')
        self.args.update_flag_value(
            '--input', self._sanitize_filepath_with_location_tag
        )
        super()._sanitize_args()


class GenerateExpiredHistogramsArraySanitizer(BaseActionSanitizer):
    def _sanitize_arg(self, arg: str) -> str:
        if len(arg) > 2 and arg.startswith('-o'):
            return '-o$(genDir)'
        if len(arg) > 2 and arg[:2] in ('-d', '-m'):
            return arg[:2] + self._sanitize_filepath_with_location_tag(arg[2:])
        return self._sanitize_filepath_with_location_tag(arg)

    def _sanitize_args(self):
        # generate_expired_histograms_array.gni emits attached short flags
        # (-o<dir>, -d<path>, -m<path>) without '=', so also rewrite via
        # update_all_args in addition to separated -o / --output_dir forms.
        self.args.set_flag_value('-o', '$(genDir)', throw_if_absent=False)
        self.args.set_flag_value(
            '--output_dir', '$(genDir)', throw_if_absent=False
        )
        self.args.update_all_args(self._sanitize_arg)
        super()._sanitize_args()


class WriteBuildFlagHeaderSanitizer(BaseActionSanitizer):
    def _sanitize_args(self):
        self.args.set_flag_value('--gen-dir', '.')
        self.args.set_flag_value('--output', '$(out)')
        super()._sanitize_args()


class PerfettoWriteBuildFlagHeaderSanitizer(BaseActionSanitizer):
    def _sanitize_args(self):
        self.args.set_flag_value('--out', '$(out)')
        super()._sanitize_args()


class GnRunBinarySanitizer(BaseActionSanitizer):
    def __init__(self, target, arch, gn, context):
        super().__init__(target, arch, context)
        self._gn = gn
        self._arch = arch
        self._extra_tool_files = set()
        # Operate on the raw GN args rather than CommandLineUtility's
        # normalized args so `--flag=value` switches (required by Chromium's
        # C++ base::CommandLine) are preserved verbatim.
        raw_args = [
            arg
            for arg in (self.target.common.args or [])
            if "python3" not in arg
        ]
        self._binary_arg = raw_args[0]
        binary_target = self._find_binary_target(self._binary_arg)
        self.binary = soong_ast.label_to_module_name(
            binary_target.name, context
        )
        self._copy_outputs = self._collect_copy_outputs(binary_target)
        self._sanitized_args = raw_args

    def _find_binary_target(self, binary_arg):
        binary_basename = os.path.basename(binary_arg)
        deps = set(self.target.common.deps)
        if self._arch:
            deps |= self._arch.deps
        for dep in sorted(deps):
            dep_target = self._gn.get_target(dep)
            if dep_target.type != 'executable':
                continue
            expected_name = dep_target.output_name
            if expected_name is None:
                expected_name = dep_target.get_target_name().removesuffix(
                    gn_utils.TESTING_SUFFIX
                )
                if gn_utils.TOOLCHAIN_SUFFIX in expected_name:
                    expected_name = expected_name.split(
                        gn_utils.TOOLCHAIN_SUFFIX, 1
                    )[0]
            if expected_name == binary_basename:
                return dep_target
        raise ValueError(
            f'Failed to resolve host executable {binary_arg!r} from deps '
            f'{sorted(deps)} of {self.target.name}'
        )

    def _collect_copy_outputs(self, binary_target):
        copy_outputs = {}
        visited = set()
        queue = [self.target, binary_target]
        while queue:
            curr = queue.pop()
            if curr.name in visited:
                continue
            visited.add(curr.name)
            if curr.type == 'copy':
                copy_outputs.update(curr.copy_outputs)
            dep_names = set(curr.common.deps)
            for arch_obj in curr.arch.values():
                dep_names.update(arch_obj.direct_deps)
                dep_names.update(arch_obj.deps)
            for dep_name in dep_names:
                dep_target = self._gn.all_targets.get(dep_name)
                if dep_target is not None and dep_target.name not in visited:
                    queue.append(dep_target)
        return copy_outputs

    def _sanitize_value(self, val):
        if val.startswith('../../'):
            return self._sanitize_filepath_with_location_tag(val)
        if val.startswith('gen/'):
            return self._add_location_tag(val.removeprefix('gen/'))
        if val in self._copy_outputs:
            src_path = self._copy_outputs[val]
            self._extra_tool_files.add(src_path)
            return self._add_location_tag(src_path)
        return val

    def _sanitize_args(self):
        sanitized = []
        for arg in self._sanitized_args:
            if arg == self._binary_arg:
                sanitized.append(self._add_location_tag(self.binary))
            elif arg.startswith('-') and '=' in arg:
                flag, val = arg.split('=', 1)
                sanitized.append(f'{flag}={self._sanitize_value(val)}')
            else:
                sanitized.append(self._sanitize_value(arg))
        self._sanitized_args = sanitized
        super()._sanitize_args()

    def get_tool_files(self):
        return super().get_tool_files() | self._extra_tool_files

    def get_tools(self):
        tools = super().get_tools()
        tools.add(self.binary)
        return tools

    def get_cmd(self):
        # Remove the script and use the binary right away
        return self.get_pre_cmd() + [
            shlex.quote(arg) for arg in self._sanitized_args
        ]


class JniGeneratorSanitizer(BaseActionSanitizer):
    def __init__(self, target, arch, is_test_target, context):
        self.is_test_target = is_test_target
        super().__init__(target, arch, context)

    def get_srcs(self):
        all_srcs = super().get_srcs()
        all_srcs.update(
            {
                gn_utils.label_to_path(file)
                for file in self.target.transitive_jni_java_sources
                if common.is_supported_source_file(file)
            }
        )
        return set(src for src in all_srcs if src.endswith(".java"))

    def _add_location_tag_to_filepath(self, arg):
        if not arg.endswith('.class'):
            # --input_file supports both .class specifiers or source files as arguments.
            # Only source files need to be wrapped inside a $(location <label>) tag.
            arg = self._add_location_tag(arg)
        return arg

    def _sanitize_args(self):
        self.args.set_flag_value(
            '--jar-file', '$(location :current_android_jar)', False
        )
        if self.args.has_arg('--jar-file'):
            self.args.set_flag_value('--javap', '$(location :javap)')
        self.args.update_flag_value(
            '--srcjar-path', self._sanitize_filepath, False
        )
        self.args.update_flag_value('--output-dir', self._sanitize_filepath)
        self.args.update_flag_value(
            '--extra-include', self._sanitize_filepath, False
        )
        self.args.update_flag_value(
            '--placeholder-srcjar-path', self._sanitize_filepath, False
        )
        self.args.update_list_arg('--input-file', self._sanitize_filepath)
        self.args.update_list_arg(
            '--input-file', self._add_location_tag_to_filepath
        )

        # Strip jni_zero's GN metadata .jni.pickle plumbing. Pickles let a
        # safe JNI pointer resolve a @JniType token declared in another target
        # and let generate-final avoid re-parsing sources, but Soong genrules
        # cannot consume each other's .jni.pickle outputs:
        # * --dep-jni-pickles-file points at a `*__dep.jni_pickles.json` file
        #   that GN's generated_file() writes at `gn gen` time (with no Ninja
        #   rule). That file does not exist in the Android checkout, and
        #   jni_zero reads it unconditionally, so it would raise
        #   FileNotFoundError.
        # * --jni-pickle writes the .jni.pickle output for downstream
        #   generate_jni() and generate_final_jni() targets. We drop it from the
        #   declared outputs (see get_outputs), and
        #   JniRegistrationGeneratorSanitizer creates its own .jni.pickle.
        # Note --enable-safe-pointers is deliberately kept: safe pointers whose
        # token is annotated in the same .java file resolve without dep pickles.
        # Cross-target tokens will fail loudly at Soong build time with
        # "does not resolve to a C++ type", at which point we need to teach
        # gn2bp to propagate pickles between generate_jni targets.
        self.args.remove_flag('--dep-jni-pickles-file', throw_if_absent=False)
        self.args.remove_flag('--jni-pickle', throw_if_absent=False)

        self.args.remove_flag('--package-prefix', throw_if_absent=False)
        self.args.remove_flag('--package-prefix-filter', throw_if_absent=False)
        if not self.is_test_target and not self.args.has_arg('--jar-file'):
            # Don't jarjar classes that already exists within the java SDK. The headers generated
            # from those genrule can simply call into the original class as it exists outside
            # of cronet's jar.
            # Only jarjar platform code
            self.args.append_flag_value(
                '--package-prefix', 'android.net.http.internal'
            )
        super()._sanitize_args()

    def get_outputs(self):
        outputs = set()
        for out in super().get_outputs():
            if out.endswith('.jni.pickle'):
                # jni_zero's generate_jni() declares a `.jni.pickle` output for
                # cross-target @JniType resolution and generate-final
                # registration. We don't generate it in Soong (see
                # _sanitize_args), so declaring it would make the genrule fail
                # its output verification.
                continue
            # fix target.output directory to match #include statements.
            outputs.add(re.sub('^jni_headers/', '', out))
        return outputs

    def get_tool_files(self):
        tool_files = super().get_tool_files()

        # Filter android.jar and add :current_android_jar
        tool_files = {
            file if not file.endswith('android.jar') else ':current_android_jar'
            for file in tool_files
        }
        # Filter JDK files (javap wrapper, jdk-tools-graalvm, and runtime data).
        tool_files = {
            file
            for file in tool_files
            if not file.startswith('third_party/jdk/')
        }

        return tool_files

    def get_tools(self):
        tools = super().get_tools()
        if self.args.has_arg('--jar-file'):
            tools.add(":javap")
        return tools


class JavaJniGeneratorSanitizer(JniGeneratorSanitizer):
    def __init__(self, target, arch, is_test_target, context):
        self.is_test_target = is_test_target
        super().__init__(target, arch, is_test_target, context)

    def get_outputs(self):
        # fix target.output directory to match #include statements.
        outputs = {
            re.sub('^jni_headers/', '', out) for out in super().get_outputs()
        }
        self.target.common.outputs = [
            out for out in outputs if out.endswith(".srcjar")
        ]
        return outputs

    def get_deps(self):
        return {}

    def get_name(self):
        name = super().get_name() + "__java"
        return name


class JniRegistrationGeneratorSanitizer(BaseActionSanitizer):
    def __init__(self, target, arch, is_test_target, context, mode=None):
        self.is_test_target = is_test_target
        self.mode = mode
        super().__init__(target, arch, context)

    def get_name(self):
        name = super().get_name()
        if self.mode == 'headers':
            name += "_headers"
        return name

    def get_srcs(self):
        all_srcs = super().get_srcs()
        all_srcs.update(
            {
                gn_utils.label_to_path(file)
                for file in self.target.transitive_jni_java_sources
                if common.is_supported_source_file(file)
            }
        )
        return set(src for src in all_srcs if src.endswith(".java"))

    def _sanitize_inputs(self):
        self.target.common.inputs = [
            file
            for file in self.target.common.inputs
            if not file.startswith('//out/')
        ]

    def get_outputs(self):
        outputs = set()
        for out in super().get_outputs():
            # placeholder.srcjar contains empty placeholder classes used to compile generated java files
            # without any other deps. This is not used in aosp.
            if out.endswith("_placeholder.srcjar"):
                continue
            if self._should_exclude_output(out):
                continue
            # fix target.output directory to match #include statements.
            outputs.add(re.sub('^jni_headers/', '', out))
        return outputs

    def _should_exclude_output(self, out):
        if self.mode == 'headers':
            return not out.endswith(".h")
        if self.mode == 'source':
            return not out.endswith(".cc")
        return out.endswith(".srcjar")

    def _sanitize_args(self):
        self.args.update_flag_value('--srcjar-path', self._sanitize_filepath)
        self.args.update_flag_value(
            '--header-path', self._sanitize_filepath, throw_if_absent=False
        )
        self.args.update_flag_value(
            '--impl-path', self._sanitize_filepath, throw_if_absent=False
        )
        self.args.update_flag_value(
            '--placeholder-srcjar-path', self._sanitize_filepath, False
        )
        self.args.set_flag_value(
            '--java-sources-file', '$(genDir)/java_sources.json'
        )

        self.args.remove_flag('--package-prefix', throw_if_absent=False)
        self.args.remove_flag('--package-prefix-filter', throw_if_absent=False)
        if not self.is_test_target:
            # Only jarjar platform code
            self.args.append_flag_value(
                '--package-prefix', 'android.net.http.internal'
            )
        super()._sanitize_args()

    def get_cmd(self):
        base_cmd = super().get_base_cmd()

        # generate-final reads the parsed form of sources from a .jni.pickle,
        # which in GN is written by each generate_jni() action. Soong genrules
        # cannot consume each other's .jni.pickle outputs, so this creates one
        # by running from-source on all sources (with the same parsing flags as
        # generate_jni()).
        from_source_cmd = [
            f'python3 {base_cmd[0]}',
            'from-source',
            '--jni-pickle',
            '$(genDir)/sources.jni.pickle',
            '--allow-private-called-by-natives',
            '--enable-safe-pointers',
        ]
        for flag in ('--module-name', '--package-prefix'):
            if self.args.has_arg(flag):
                val = self.args.get_flag_value(flag)
                if val:
                    from_source_cmd += [flag, shlex.quote(val)]
        from_source_cmd.append(
            '`for f in $(in); do echo --input-file=$$f; done` &&'
        )

        base_cmd = (
            from_source_cmd
            + [
                'echo \'["$(genDir)/sources.jni.pickle"]\' > '
                '$(genDir)/java_sources.json &&',
                f'python3 {base_cmd[0]}',
            ]
            + base_cmd[1:]
        )

        return self.get_pre_cmd() + base_cmd


class JavaJniRegistrationGeneratorSanitizer(JniRegistrationGeneratorSanitizer):
    def get_name(self):
        name = super().get_name() + "__java"
        return name

    def _should_exclude_output(self, out):
        return not out.endswith(".srcjar")

    def get_deps(self):
        return {}


class VersionSanitizer(BaseActionSanitizer):
    def _sanitize_args(self):
        self.args.set_flag_value('-o', '$(out)')
        # args for the version.py contain file path without leading --arg key. So apply sanitize
        # function for all the args.
        self.args.update_all_args(self._sanitize_filepath_with_location_tag)
        super()._sanitize_args()

    def get_tool_files(self):
        tool_files = super().get_tool_files()
        # android_chrome_version.py is not specified in anywhere but version.py imports this file
        tool_files.add('build/util/android_chrome_version.py')
        return tool_files


class JavaCppCodegenSanitizer(BaseActionSanitizer):
    def _sanitize_args(self):
        self.args.update_all_args(self._sanitize_filepath_with_location_tag)
        self.args.set_flag_value('--srcjar', '$(out)')
        super()._sanitize_args()


class MakeDafsaSanitizer(BaseActionSanitizer):
    def __init__(self, target, arch, gn, context):
        super().__init__(target, arch, context)
        self._dep_srcs = set()
        self._gen_input_to_module = {}
        deps = set(self.target.common.deps)
        if arch:
            deps |= arch.deps
        for dep in sorted(deps):
            dep_target = gn.get_target(dep)
            if dep_target.type != 'action':
                continue
            dep_mod = soong_ast.label_to_module_name(dep_target.name, context)
            dep_outputs = set(dep_target.common.outputs)
            for dep_arch in dep_target.arch.values():
                dep_outputs.update(dep_arch.outputs)
            for out in dep_outputs:
                self._gen_input_to_module[f'gen/{out}'] = dep_mod

    def is_header_generated(self):
        # This script generates .cc files but they are #included by other sources
        # (e.g. registry_controlled_domain.cc)
        return True

    def _replace_gen_dep_input(self, arg):
        dep_mod = self._gen_input_to_module.get(arg)
        if dep_mod is not None:
            dep_ref = f':{dep_mod}'
            self._dep_srcs.add(dep_ref)
            return self._add_location_tag(dep_ref)
        return arg

    def _sanitize_args(self):
        self.args.update_all_args(self._replace_gen_dep_input)
        self.args.update_all_args(self._sanitize_filepath_with_location_tag)
        self.args.update_all_args(self._sanitize_filepath)
        super()._sanitize_args()

    def get_srcs(self):
        return super().get_srcs() | self._dep_srcs


class WriteNativeLibrariesJavaSanitizer(BaseActionSanitizer):
    def _sanitize_args(self):
        self.args.set_flag_value('--output', '$(out)')
        super()._sanitize_args()


class CopyActionSanitizer(BaseActionSanitizer):
    def get_tool_files(self):
        # CopyAction makes use of no tools, it simply relies on cp.
        return set()

    def get_cmd(self):
        return (
            super().get_pre_cmd()
            + ['cp']
            + [shlex.quote(arg) for arg in self.args.get_args()]
        )

    def get_srcs(self):
        srcs = super().get_srcs()
        if srcs:
            raise Exception(
                f'CopyAction {self.target.name} specifies {srcs=}. Only deps are supported'
            )
        deps = self.get_deps()
        if len(deps) > 1:
            raise Exception(
                f'CopyAction {self.target.name} specifies multiple {deps=}. Only a single dep is supported'
            )
        return set(
            f':{soong_ast.label_to_module_name(dep, self.context)}'
            for dep in deps
        )

    def sanitize(self):
        # By convention, copy targets use their deps as args for the copy (see get_srcs).
        if len(self.args.get_args()) > 1:
            raise Exception(
                f'CopyAction {self.target.name} specifies {self.args.get_args()=}. Only deps are supported'
            )
        self.args.set_args([f'$(location {src})' for src in self.get_srcs()])
        self.args.append_arg('$(out)')
        super().sanitize()


class ProtocJavaSanitizer(BaseActionSanitizer):
    def __init__(self, target, arch, gn, context):
        super().__init__(target, arch, context)
        self._protoc = soong_ast.get_protoc_module_name(gn, context)

    def _sanitize_proto_path(self, arg):
        arg = self._sanitize_filepath(arg)
        return self.context.tree_path + '/' + arg

    def _sanitize_args(self):
        super()._sanitize_args()
        self.args.remove_flag('--depfile')
        self.args.set_flag_value('--protoc', '$(location %s)' % self._protoc)
        self.args.update_flag_value('--proto-path', self._sanitize_proto_path)
        self.args.set_flag_value('--srcjar', '$(out)')
        args_list = self.args.get_args()
        for i, arg in enumerate(args_list):
            if arg == '--import-dir':
                self.args.set_arg_at(
                    i + 1,
                    f"{self.context.tree_path}/{args_list[i + 1].removeprefix('../../')}",
                )
            elif (
                arg.startswith('../../')
                and arg.removeprefix('../../') in self.get_srcs()
            ):
                self.args.set_arg_at(
                    i, self._sanitize_filepath_with_location_tag(arg)
                )

    def _sanitize_inputs(self):
        super()._sanitize_inputs()
        # https://crrev.com/c/5840231 adds
        #   //third_party/android_build_tools/protoc/cipd/protoc
        # to the input list. We don't import that protoc prebuilt binary; instead we
        # build protoc from source from //third_party/protobuf:protoc. We don't
        # need to add that as an input because it's already a tool dependency in
        # the generated module.
        self.target.common.inputs.discard(
            "//third_party/android_build_tools/protoc/cipd/protoc"
        )

    def get_tools(self):
        tools = super().get_tools()
        tools.add(self._protoc)
        return tools


def get_action_sanitizer(
    gn, target, gn_type, arch, is_test_target, context, mode=None
):
    if (
        target.script == "//build/write_buildflag_header.py"
        or target.script
        == "//base/allocator/partition_allocator/src/partition_alloc/write_buildflag_header.py"
    ):
        # PartitionAlloc has forked the same write_buildflag_header.py script from
        # Chromium to break its dependency on //build.
        return WriteBuildFlagHeaderSanitizer(target, arch, context)
    if target.script == "//third_party/perfetto/gn/write_buildflag_header.py":
        return PerfettoWriteBuildFlagHeaderSanitizer(target, arch, context)
    if target.script == "//base/write_build_date_header.py":
        return WriteBuildDateHeaderSanitizer(target, arch, context)
    if target.script in (
        "//tools/i18n/generate_canonical_locales_list.py",
        "//tools/i18n/generate_known_bcp47_subtags.py",
    ):
        return GenerateI18nHeaderSanitizer(target, arch, context)
    if (
        target.script
        == "//tools/metrics/histograms/generate_allowlist_from_histograms_file.py"
    ):
        return WriteGenerateAllowlistFromHistogramsFileSanitizer(
            target, arch, context
        )
    if (
        target.script
        == "//tools/metrics/histograms/generate_expired_histograms_array.py"
    ):
        return GenerateExpiredHistogramsArraySanitizer(target, arch, context)
    if target.script == "//build/util/version.py":
        return VersionSanitizer(target, arch, context)
    if target.script in (
        "//build/android/gyp/java_cpp_enum.py",
        "//build/android/gyp/java_cpp_features.py",
        "//build/android/gyp/java_cpp_strings.py",
    ):
        return JavaCppCodegenSanitizer(target, arch, context)
    if target.script == "//net/tools/dafsa/make_dafsa.py":
        return MakeDafsaSanitizer(target, arch, gn, context)
    if target.script == '//build/android/gyp/write_native_libraries_java.py':
        return WriteNativeLibrariesJavaSanitizer(target, arch, context)
    if target.script == '//cp':
        return CopyActionSanitizer(target, arch, context)
    if target.script == '//build/gn_run_binary.py':
        return GnRunBinarySanitizer(target, arch, gn, context)
    if target.script == '//build/protoc_java.py':
        return ProtocJavaSanitizer(target, arch, gn, context)
    if jni_zero_target_type := soong_ast.get_jni_zero_target_type(target):
        if (
            jni_zero_target_type
            == soong_ast.JniZeroTargetType.REGISTRATION_GENERATOR
        ):
            if gn_type == 'java_genrule':
                # Fill up the sources of the target for JniRegistrationGenerator
                # actions with all the java sources found under targets of type
                # `generate_jni`. Note 1: Only do this for the java part in order to
                # generate a complete GEN_JNI. The C++ part MUST only include java
                # source files that are listed explicitly in `generate_jni` targets
                # in the transitive dependency, this is handled inside the action
                # sanitizer itself (See `get_srcs`). Adding java sources that are not
                # listed to the C++ version of JniRegistrationGenerator will result
                # in undefined symbols as the C++ part generates declarations that
                # would have no definitions. Note 2: This is only done for the
                # testing targets because their JniRegistration is not complete,
                # Chromium generates Jni files for testing targets implicitly (See
                # https://source.chromium.org/chromium/chromium/src/+/main:testing
                # /test.gni;l=422;bpv=1;bpt=0;drc
                # =02820c1b362c3a00f426d7c4eab18703d89cda03) to avoid having to
                # replicate the same setup, just fill up the java JniRegistration
                # with all  java sources found under `generate_jni` targets and fill
                # the C++ version with the exact files.
                if is_test_target:
                    target.common.sources.update(gn.jni_java_sources)
                return JavaJniRegistrationGeneratorSanitizer(
                    target, arch, is_test_target, context
                )
            return JniRegistrationGeneratorSanitizer(
                target, arch, is_test_target, context, mode=mode
            )
        if gn_type == 'cc_genrule':
            return JniGeneratorSanitizer(target, arch, is_test_target, context)
        return JavaJniGeneratorSanitizer(target, arch, is_test_target, context)
    raise Exception(
        'Unsupported action %s from %s' % (target.script, target.name)
    )
