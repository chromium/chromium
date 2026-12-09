#!/usr/bin/env python3
#
# Copyright 2013 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import collections
import concurrent.futures
import filecmp
import functools
import itertools
import logging
import os
import pathlib
import posixpath
import re
import shlex
import shutil
import subprocess
import sys
import time
import zipfile

import javac_output_processor
from util import build_utils
from util import jar_info_utils
from util import server_utils
import action_helpers  # build_utils adds //build to sys.path.
import zip_helpers

_JAVAC_EXTRACTOR = os.path.join(
    build_utils.DIR_SOURCE_ROOT,
    'third_party',
    'android_prebuilts',
    'build_tools',
    'common',
    'framework',
    'javac_extractor.jar',
)

_JAVAC_LAUNCHER_EXPORTS = (
    '--add-exports=jdk.compiler/com.sun.tools.javac.file=ALL-UNNAMED',
    '--add-exports=jdk.compiler/com.sun.tools.javac.main=ALL-UNNAMED',
    '--add-exports=jdk.compiler/com.sun.tools.javac.util=ALL-UNNAMED',
)

# Large compiles are split across multiple javac processes. Each process has
# a fixed cost (mostly loading the classpath), so this is a balance between
# wall time and CPU time. More than 8 shards is only slightly faster on an idle
# machine, and no faster during full builds.
_JAVAC_SHARD_TARGET_SIZE = 2 * 1024 * 1024
_MAX_JAVAC_SHARDS = 8
# Targets with fewer files than this are not sharded (by javac or Error Prone),
# which avoids stat()ing files of small targets. It is the number of files
# needed to reach the smallest total size that round()s to 2 javac shards,
# assuming an average file size of at most 256KB (the largest averages are from
# generated protos, which Error Prone does not check).
_MIN_FILES_TO_SHARD = (_JAVAC_SHARD_TARGET_SIZE * 3 // 2) // (256 * 1024)

# Error Prone uses about 4x as much CPU per byte as javac, so its shards can be
# smaller. The set of diagnostics it reports does not depend on how files are
# sharded (other than through javac's limit of 100 errors and 100 warnings per
# process), so the number of shards can depend on the machine:
# * At most one shard per 1MB of source, which keeps most actions at 1-2
#   processes.
# * At most half of the usable CPUs, which bounds oversubscription on machines
#   (and remote workers) with few CPUs.
# * At most 16. On an idle machine, 16 shards of chrome_java finish about 1.7x
#   faster than 8 processes, for 13% more CPU time.
_ERRORPRONE_MIN_SHARD_SIZE = 1024 * 1024
_MAX_ERRORPRONE_SHARDS = 16

# These warnings cannot be suppressed even for third party code. Deprecation
# warnings especially do not help since we must support older android version.
_OUTPUT_FILTER_RE = re.compile(
    r'^Note: .* uses? or overrides? a deprecated API.*\n|'
    r'^Note: .* uses? unchecked or unsafe operations.*\n|'
    r'^Note: Recompile with -Xlint:.* for details.*\n',
    re.MULTILINE,
)


def JavacLauncherJvmCmd(extra_jvm_args=()):
    """Returns a JVM command that runs JavacLauncher via javac_launcher.jar."""
    return [
        build_utils.JAVA_PATH,
        # https://crbug.com/1441023
        '-XX:+PerfDisableSharedMem',
        *_JAVAC_LAUNCHER_EXPORTS,
        *extra_jvm_args,
        '-cp',
        build_utils.JAVAC_LAUNCHER_JAR_PATH,
        'JavacLauncher',
    ]


def ProcessJavacOutput(output, target_name):
    output = _OUTPUT_FILTER_RE.sub('', output)
    output = build_utils.FilterReflectiveAccessJavaWarnings(output)

    # Warning currently cannot be silenced via javac flag.
    if 'Unsafe is internal proprietary API' in output:
        # Example:
        # HiddenApiBypass.java:69: warning: Unsafe is internal proprietary API and
        # may be removed in a future release
        # import sun.misc.Unsafe;
        #                 ^
        output = re.sub(
            r'.*?Unsafe is internal proprietary API[\s\S]*?\^\n', '', output
        )
        output = re.sub(r'\d+ warnings?\n', '', output)

    return javac_output_processor.Process(target_name, output)


def _ComputeNumShards(java_files, use_errorprone):
    """Returns how many processes to split |java_files| across.

    For javac, this must depend only on the inputs (and not on e.g. the number
    of CPUs), since the shard boundaries affect the output (javac adds bridge
    methods when a superclass comes from a header jar rather than from source).

    For Error Prone, the number also depends on the number of CPUs (see
    _MAX_ERRORPRONE_SHARDS).
    """
    if use_errorprone:
        return build_utils.ComputeNumShardsForCpus(
            java_files,
            _MIN_FILES_TO_SHARD,
            _ERRORPRONE_MIN_SHARD_SIZE,
            _MAX_ERRORPRONE_SHARDS,
        )
    if len(java_files) < _MIN_FILES_TO_SHARD:
        return 1
    total_size = sum(build_utils.GetFileSizeCached(p) for p in java_files)
    num_shards = min(
        _MAX_JAVAC_SHARDS, round(total_size / _JAVAC_SHARD_TARGET_SIZE)
    )
    return max(1, num_shards)


def _AllowSharding(options, javac_cmd, use_errorprone):
    """Returns whether the compile can be split across multiple processes.

    Each process finds classes from the other shards via the target's header
    jar, so it must be on the classpath.
    """
    if options.header_jar not in options.classpath:
        return False
    # Error Prone uses about 4x as much CPU as javac, so sharding pays off even
    # with the JVM. Its processorpath holds only Error Prone plugins.
    if use_errorprone:
        return True
    # Sharding with the JVM javac is not worthwhile since each process needs to
    # warm up its JIT. Annotation processors might need to see all sources.
    return (
        javac_cmd[0] == build_utils.JDK_TOOLS_GRAALVM_PATH
        and not options.processorpath
    )


def _ExtractUsedClasspathJarsFromUsageFiles(usage_paths, classpath):
    """Returns the subset of |classpath| jars listed in |usage_paths|.

    Pruning the depfile to used jars is safe because we continue to pass the
    full classpath to javac. If a used symbol moves to another jar on the
    classpath, the jar it moved from changes and triggers a rebuild with the
    full classpath. Note that LazyJavacFileManager records IndexedJars when
    class bytes are opened, not on package listing, so an unused wildcard import
    referencing a package unique to an otherwise-unused jar is not recorded.
    """
    used_jars = set()
    for usage_path in usage_paths:
        with open(usage_path, encoding='utf-8') as f:
            for line in f:
                line = line.strip()
                if line:
                    used_jars.add(os.path.normpath(line))
    return [jar for jar in classpath if os.path.normpath(jar) in used_jars]


def _HasJavaFiles(srcjar):
    with zipfile.ZipFile(srcjar) as z:
        return any(name.endswith('.java') for name in z.namelist())


def _ShouldExtractSrcJarsForSharding(srcjars, use_errorprone):
    min_size = (
        _ERRORPRONE_MIN_SHARD_SIZE * 2
        if use_errorprone
        else _JAVAC_SHARD_TARGET_SIZE * 3 // 2
    )
    total_files = 0
    total_size = 0
    for srcjar in srcjars:
        with zipfile.ZipFile(srcjar) as z:
            for info in z.infolist():
                if info.filename.endswith('.java'):
                    total_files += 1
                    total_size += info.file_size
    return total_files >= _MIN_FILES_TO_SHARD and total_size >= min_size


def _RunShardedJavac(
    cmd,
    java_files,
    num_shards,
    temp_prefix,
    options,
    output_filter,
    before_join_callback,
    write_output_jars,
    temp_files,
):
    """Runs |cmd| as multiple concurrent javac processes.

    Each process compiles a subset of |java_files| (which may include .srcjar
    paths when using Chromium's launcher), and finds classes from the other
    subsets via the target's header jar (which is on the classpath).

    Returns (usage_paths, class_output_jars).
    """
    shard_cmds = []
    usage_paths = []
    class_output_jars = []
    for i, shard in enumerate(
        build_utils.ShardFilesBySize(java_files, num_shards)
    ):
        shard_rsp_path = f'{temp_prefix}.shard{i}.files_list.txt'
        with open(shard_rsp_path, 'w', encoding='utf-8') as f:
            f.write(' '.join(shard))
        usage_path = f'{temp_prefix}.shard{i}.usage.txt'
        usage_paths.append(usage_path)
        temp_files.extend([shard_rsp_path, usage_path])
        shard_cmd = list(cmd) + [f'-XDcrClassPathUsageOut={usage_path}']
        if write_output_jars:
            shard_jar_path = f'{temp_prefix}.shard{i}.jar'
            class_output_jars.append(shard_jar_path)
            temp_files.append(shard_jar_path)
            shard_cmd.append(f'-XDcrClassOutputJar={shard_jar_path}')
        shard_cmd.append('@' + shard_rsp_path)
        shard_cmds.append(shard_cmd)

    # Concurrency does not affect the output, so can depend on the machine.
    max_workers = min(len(shard_cmds), os.cpu_count() or 1)
    logging.info(
        'Running javac as %d shards (%d at a time)',
        len(shard_cmds),
        max_workers,
    )

    def run_shard(shard_cmd):
        return subprocess.run(
            shard_cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            encoding='utf-8',
            check=False,
        )

    with concurrent.futures.ThreadPoolExecutor(max_workers) as executor:
        futures = [executor.submit(run_shard, c) for c in shard_cmds]
        if before_join_callback:
            before_join_callback()
        results = [f.result() for f in futures]

    # Combine output in shard order so that it is deterministic. Filter it all
    # at once so that hints (e.g. for missing deps) are not repeated per shard.
    stdout = output_filter(''.join(r.stdout for r in results))
    stderr = output_filter(''.join(r.stderr for r in results))
    for shard_cmd, result in zip(shard_cmds, results):
        if result.returncode:
            raise build_utils.CalledProcessError(
                os.getcwd(), shard_cmd, stdout + stderr
            )

    build_utils.HandleCommandOutput(
        cmd,
        stdout,
        stderr,
        print_stdout=options.chromium_code,
        fail_on_output=options.warnings_as_errors,
    )
    return usage_paths, class_output_jars


def CreateJarFile(
    jar_path,
    classes_dir=None,
    services_map=None,
    additional_jar_files=None,
    extra_classes_jar=None,
    filter_func=None,
    input_jars=None,
):
    """Zips files from compilation into a single jar.

    When |input_jars| has a single jar and no post-processing is needed, moves
    |input_jars[0]| directly into |jar_path| via os.replace().
    """
    assert not (input_jars and classes_dir)
    logging.info('Start creating jar file: %s', jar_path)
    # Fast-path: hit on single-shard compiles using Chromium's JavacLauncher
    # when no post-processing remains (glob filtering and --filtered-jar are
    # handled by JavacLauncher itself when --kotlin-jar-path is unset).
    # Slow path: multi-shard compiles, targets with --kotlin-jar-path,
    # --additional-jar-file, @ServiceImpl annotations, or stock JVM javac.
    if (
        input_jars
        and len(input_jars) == 1
        and not services_map
        and not additional_jar_files
        and not extra_classes_jar
        and not filter_func
    ):
        if not (
            os.path.exists(jar_path)
            and filecmp.cmp(input_jars[0], jar_path, shallow=False)
        ):
            os.replace(input_jars[0], jar_path)
        logging.info('Completed jar file (fast-path): %s', jar_path)
        return

    with action_helpers.atomic_output(jar_path) as f:
        with zipfile.ZipFile(f.name, 'w') as z:
            path_transform = None
            if filter_func:
                path_transform = lambda p: p if filter_func(p) else None  # noqa: E731
            if input_jars:
                zip_helpers.merge_zips(
                    z, input_jars, path_transform=path_transform
                )
            elif classes_dir:
                zip_helpers.zip_directory(
                    z, classes_dir, path_transform=path_transform
                )
            if services_map:
                for service_class, impl_classes in sorted(services_map.items()):
                    zip_path = 'META-INF/services/' + service_class
                    data = ''.join(f'{x}\n' for x in sorted(impl_classes))
                    zip_helpers.add_to_zip_hermetic(z, zip_path, data=data)

            # Used to merge in kotlinc results.
            if extra_classes_jar:

                def path_transform2(zip_path):
                    if path_transform and not path_transform(zip_path):
                        return None
                    if zip_path.endswith('.class'):
                        return zip_path
                    return None

                zip_helpers.merge_zips(
                    z, [extra_classes_jar], path_transform=path_transform2
                )

            if additional_jar_files:
                for src_path, zip_path in additional_jar_files:
                    zip_helpers.add_to_zip_hermetic(
                        z, zip_path, src_path=src_path
                    )

    logging.info('Completed jar file: %s', jar_path)


# Java lines end in semicolon, whereas Kotlin lines do not.
_PACKAGE_RE = re.compile(r'^package\s+(.*?)(;|\s*$)', flags=re.MULTILINE)

_SERVICE_IMPL_RE = re.compile(
    r'^([\t ]*)@ServiceImpl\(\s*(.+?)\.class\)(.*?)\sclass\s+(\w+)',
    flags=re.MULTILINE | re.DOTALL,
)

# Finds all top-level classes (by looking for those that are not indented).
_TOP_LEVEL_CLASSES_RE = re.compile(
    # Start of line, or after /* package */
    r'^(?:/\*.*\*/\s*)?'
    # Annotations
    r'(?:@\w+(?:\(.*\))\s+)*'
    r'(?:(?:public|protected|private)\s+)?'
    r'(?:(?:static|abstract|final|sealed)\s+)*'
    r'(?:class|@?interface|enum|record)\s+'
    r'(\w+?)\b[^"]*?$',
    flags=re.MULTILINE,
)


def ParseJavaSource(data, services_map, path=None):
    """This should support both Java and Kotlin files."""
    package_name = ''
    if m := _PACKAGE_RE.search(data):
        package_name = m.group(1)

    class_names = _TOP_LEVEL_CLASSES_RE.findall(data)

    # Very rare, so worth an upfront check.
    if '@ServiceImpl' in data:
        for (
            indent,
            service_class,
            modifiers,
            impl_class,
        ) in _SERVICE_IMPL_RE.findall(data):
            if 'public' not in modifiers:
                raise Exception(
                    f'@ServiceImpl can be used only on public classes '
                    f'(when parsing {path})'
                )
            # Assume indent means nested class that is one level deep.
            if indent:
                impl_class = f'{class_names[0]}${impl_class}'
            else:
                assert class_names[0] == impl_class

            # Parse imports to resolve the class.
            dot_idx = service_class.find('.')
            # Handle @ServiceImpl(OuterClass.InnerClass.class)
            outer_class = (
                service_class if dot_idx == -1 else service_class[:dot_idx]
            )

            if m := re.search(
                r'^import\s+([\w\.]*\.' + outer_class + r')[;\s]',
                data,
                flags=re.MULTILINE,
            ):
                service_class = m.group(1) + service_class[len(outer_class) :]
            else:
                service_class = f'{package_name}.{service_class}'

            # Convert OuterClass.InnerClass -> OuterClass$InnerClass.
            for m in list(re.finditer(r'\.[A-Z]', service_class))[1:]:
                idx = m.start()
                service_class = (
                    service_class[:idx] + '$' + service_class[idx + 1 :]
                )

            services_map[service_class].append(f'{package_name}.{impl_class}')

    return package_name, class_names


def _CreateGlobFilter(exclude_globs, include_globs):
    if not exclude_globs and not include_globs:
        return None

    def func(zip_path):
        if include_globs and not build_utils.MatchesGlob(
            zip_path, include_globs
        ):
            return False
        return not build_utils.MatchesGlob(zip_path, exclude_globs)

    return func


# .compliment.jar is only used as a D8 desugaring classpath input, which does
# not need dummy library R classes. Excluding them keeps .compliment.jar
# identical when javac skips _rjava_srcjar_deps (resolving R.class from
# Turbine's header jar instead).
_R_CLASS_GLOBS = ('*/R.class', '*/R$*.class')


def _CreateFilteredJarFilter(filter_func):
    if not filter_func:
        return lambda p: False
    return lambda p: (
        not filter_func(p) and not build_utils.MatchesGlob(p, _R_CLASS_GLOBS)
    )


class _MetadataParser:
    def __init__(self, chromium_code, filter_func):
        self._chromium_code = chromium_code
        self._filter_func = filter_func
        # Map of .java path -> .srcjar/nested/path.java.
        self._srcjar_files = {}
        # Map of @ServiceImpl class -> impl class
        self.services_map = collections.defaultdict(list)

    def AddSrcJarSources(self, srcjar_path, extracted_paths, parent_dir):
        for path in extracted_paths:
            # We want the path inside the srcjar so the viewer can have a tree
            # structure.
            self._srcjar_files[path] = '{}/{}'.format(
                srcjar_path, os.path.relpath(path, parent_dir)
            )

    def _CheckPathMatchesClassName(self, source_file, package_name, class_name):
        if source_file.endswith('.java'):
            parts = package_name.split('.') + [class_name + '.java']
        else:
            parts = package_name.split('.') + [class_name + '.kt']
        expected_suffix = os.path.sep.join(parts)
        if not source_file.endswith(expected_suffix):
            raise Exception(
                (
                    'Source package+class name do not match its path.\n'
                    'Actual path: %s\nExpected path: %s'
                )
                % (source_file, expected_suffix)
            )

    def _ProcessInfo(self, java_file, package_name, class_names, source):
        for class_name in class_names:
            yield '{}.{}'.format(package_name, class_name)
            # Skip aidl srcjars since they don't indent code correctly.
            if '_aidl.srcjar' in source:
                continue
            assert not self._chromium_code or len(class_names) == 1, (
                'Chromium java files must only have one class: {} found: {}'.format(
                    source, class_names
                )
            )
            if self._chromium_code:
                # This check is not necessary but nice to check this somewhere.
                self._CheckPathMatchesClassName(
                    java_file, package_name, class_names[0]
                )

    def _ShouldIncludeInJarInfo(self, fully_qualified_name):
        if not self._filter_func:
            return True
        name_as_class_glob = fully_qualified_name.replace('.', '/') + '.class'
        return self._filter_func(name_as_class_glob)

    def ParseAndWriteInfoFile(self, output_path, java_files, kt_files=None):
        """Writes a .jar.info file.

        Maps fully qualified names for classes to either the java file that they
        are defined in or the path of the srcjar that they came from.
        """
        logging.info('Collecting info file entries')
        entries = {}

        def parse_source(data, path):
            source = self._srcjar_files.get(path, path)
            package_name, class_names = ParseJavaSource(
                data, self.services_map, path=path
            )
            for fully_qualified_name in self._ProcessInfo(
                path, package_name, class_names, source
            ):
                if self._ShouldIncludeInJarInfo(fully_qualified_name):
                    entries[fully_qualified_name] = path

        seen_srcjar_entries = set()
        for path in itertools.chain(java_files, kt_files or []):
            if path.endswith('.srcjar'):
                with zipfile.ZipFile(path) as z:
                    for name in z.namelist():
                        if not name.endswith('.java'):
                            continue
                        norm_name = posixpath.normpath(name)
                        if norm_name in seen_srcjar_entries:
                            raise Exception(
                                f'Path already exists from zip: {path} '
                                f'{norm_name}'
                            )
                        seen_srcjar_entries.add(norm_name)
                        source = f'{path}/{norm_name}'
                        data = z.read(name).decode('utf-8')
                        parse_source(data, source)
            else:
                data = pathlib.Path(path).read_text(encoding='utf-8')
                parse_source(data, path)

        logging.info('Writing info file: %s', output_path)
        with action_helpers.atomic_output(output_path, encoding='utf-8') as f:
            jar_info_utils.WriteJarInfoFile(f, entries, self._srcjar_files)
        logging.info('Completed info file: %s', output_path)


def _Compile(
    options,
    javac_cmd,
    javac_args,
    java_files,
    kt_files,
    use_errorprone=False,
):
    logging.info('Starting _Compile')

    if options.enable_kythe_annotations:
        # Kythe requires those env variables to be set and compile_java.py does the
        # same
        if not os.environ.get('KYTHE_ROOT_DIRECTORY') or not os.environ.get(
            'KYTHE_OUTPUT_DIRECTORY'
        ):
            raise Exception(
                '--enable-kythe-annotations requires '
                'KYTHE_ROOT_DIRECTORY and KYTHE_OUTPUT_DIRECTORY '
                'environment variables to be set.'
            )
        javac_extractor_cmd = build_utils.JavaCmd() + [
            '--add-exports=jdk.compiler/com.sun.tools.javac.api=ALL-UNNAMED',
            '--add-exports=jdk.compiler/com.sun.tools.javac.code=ALL-UNNAMED',
            '--add-exports=jdk.compiler/com.sun.tools.javac.file=ALL-UNNAMED',
            '--add-exports=jdk.compiler/com.sun.tools.javac.util=ALL-UNNAMED',
            '--add-exports=jdk.compiler/com.sun.tools.javac.main=ALL-UNNAMED',
            '--add-exports=jdk.compiler/com.sun.tools.javac.tree=ALL-UNNAMED',
            '--add-exports=jdk.internal.opt/jdk.internal.opt=ALL-UNNAMED',
            '-jar',
            _JAVAC_EXTRACTOR,
        ]
        try:
            _RunCompiler(
                options,
                javac_extractor_cmd + javac_args,
                java_files,
                options.jar_path + '.javac_extractor',
            )
        except build_utils.CalledProcessError as e:
            # Having no index for particular target is better than failing entire
            # codesearch. Log and error and move on.
            logging.error('Could not generate kzip: %s', e)

    intermediates_out_dir = None
    jar_info_path = None
    if not use_errorprone:
        if options.enable_kythe_annotations and options.generated_dir:
            # Delete any stale files in the generated directory. Extracted
            # srcjars are placed here for Kythe codesearch indexing.
            shutil.rmtree(options.generated_dir, True)
            intermediates_out_dir = options.generated_dir

        # Write .info file only for the main javac invocation (no need to do it
        # when running Error Prone.
        jar_info_path = options.jar_path + '.info'

    allow_sharding = _AllowSharding(options, javac_cmd, use_errorprone)
    use_cr_launcher = (
        javac_cmd[0] != build_utils.JAVAC_PATH
        and not options.print_javac_command_line
    )

    # Compiles with Error Prone take twice as long to run as pure javac. Thus GN
    # rules run both in parallel, with Error Prone only used for checks.
    try:
        used_classpath_jars = _RunCompiler(
            options,
            javac_cmd + javac_args,
            java_files,
            options.jar_path,
            use_errorprone=use_errorprone,
            kt_files=kt_files,
            jar_info_path=jar_info_path,
            intermediates_out_dir=intermediates_out_dir,
            allow_sharding=allow_sharding,
            use_cr_launcher=use_cr_launcher,
        )
    except build_utils.CalledProcessError as e:
        # Do not output stacktrace as it takes up space on gerrit UI, forcing
        # you to click though to find the actual compilation error. It's never
        # interesting to see the Python stacktrace for a Java compilation error.
        sys.stderr.write(e.output)
        sys.exit(1)

    logging.info('Completed all steps in _Compile')
    return used_classpath_jars


def _RunCompiler(
    options,
    javac_cmd,
    java_files,
    jar_path,
    use_errorprone=False,
    kt_files=None,
    jar_info_path=None,
    intermediates_out_dir=None,
    allow_sharding=False,
    use_cr_launcher=False,
):
    """Runs java compiler.

    Args:
      options: Object with command line flags.
      javac_cmd: Command to execute.
      java_files: List of java files passed from command line.
      jar_path: Path of output jar file.
      kt_files: List of Kotlin files passed from command line if any.
      jar_info_path: Path of the .info file to generate.
          If None, .info file will not be generated.
      intermediates_out_dir: Directory for saving intermediate outputs (e.g.
          extracted srcjars for codesearch). If None, srcjars are read directly
          when |use_cr_launcher| is True or extracted to a temp dir otherwise.
      allow_sharding: Allows splitting large compiles across multiple javac
          processes. Requires the target's header jar to be on the classpath.
      use_cr_launcher: Whether |javac_cmd| runs Chromium's JavacLauncher
          (native-image or JVM) supporting positional .srcjar inputs,
          -XDcrClassOutputJar, and glob/filtered-jar flags.
    """
    logging.info('Starting _RunCompiler')

    java_files = java_files.copy()
    parse_java_files = jar_info_path is not None

    temp_dir = None
    classes_dir = None
    temp_files = []
    # Large pure-srcjar targets that allow sharding (e.g. proto_java_library)
    # extract srcjars so _ComputeNumShards can shard their .java files.
    extract_srcjars = bool(options.java_srcjars) and (
        bool(intermediates_out_dir)
        or not use_cr_launcher
        or (
            allow_sharding
            and not java_files
            and _ShouldExtractSrcJarsForSharding(
                options.java_srcjars, use_errorprone
            )
        )
    )
    need_temp_dir = not use_cr_launcher or (
        extract_srcjars and not intermediates_out_dir
    )
    if need_temp_dir:
        # Use jar_path's directory so paths stay relative (needed for rbe).
        temp_dir = jar_path + '.staging'
        build_utils.DeleteDirectory(temp_dir)
        os.makedirs(temp_dir)
        if not use_cr_launcher:
            classes_dir = os.path.join(temp_dir, 'classes')
        temp_prefix = os.path.join(temp_dir, 'javac')
    else:
        temp_prefix = jar_path

    filter_func = _CreateGlobFilter(
        options.jar_exclude_globs, options.jar_include_globs
    )
    metadata_parser = _MetadataParser(options.chromium_code, filter_func)
    used_classpath_jars = None
    class_output_jars = []
    filtered_output_jars = None
    jar_filter_func = filter_func
    filtered_jar_filter_func = _CreateFilteredJarFilter(filter_func)
    try:
        if extract_srcjars:
            input_srcjars_dir = os.path.join(
                intermediates_out_dir or temp_dir, 'input_srcjars'
            )
            logging.info('Extracting srcjars to %s', input_srcjars_dir)
            build_utils.MakeDirectory(input_srcjars_dir)
            for srcjar in options.java_srcjars:
                extracted_files = build_utils.ExtractAll(
                    srcjar,
                    no_clobber=True,
                    path=input_srcjars_dir,
                    pattern='*.java',
                )
                java_files.extend(extracted_files)
                if parse_java_files:
                    metadata_parser.AddSrcJarSources(
                        srcjar, extracted_files, input_srcjars_dir
                    )
            logging.info('Done extracting srcjars')
        elif options.java_srcjars:
            java_files.extend(
                s for s in options.java_srcjars if _HasJavaFiles(s)
            )

        if java_files:
            cmd = list(javac_cmd)
            if not use_cr_launcher:
                os.makedirs(classes_dir)
                cmd += ['-d', classes_dir]

            if options.classpath:
                cmd += ['-classpath', ':'.join(options.classpath)]

            process_javac_output_partial = functools.partial(
                ProcessJavacOutput, target_name=options.target_name
            )

            before_join_callback = None
            if parse_java_files:
                before_join_callback = lambda: (  # noqa: E731
                    metadata_parser.ParseAndWriteInfoFile(
                        jar_info_path, java_files, kt_files
                    )
                )

            if options.print_javac_command_line:
                java_files_rsp_path = os.path.join(temp_dir, 'files_list.txt')
                with open(java_files_rsp_path, 'w', encoding='utf-8') as f:
                    f.write(' '.join(java_files))
                print(shlex.join(cmd + ['@' + java_files_rsp_path]))
                return None

            # Error Prone stops before codegen when -XDshould-stop.ifNoError
            # is FLOW; otherwise pass -XDcrClassOutputJar so javac does not emit
            # .class files next to source files when -d is omitted.
            need_class_output_jar = use_cr_launcher and (
                not use_errorprone
                or '-XDshould-stop.ifNoError=FLOW' not in javac_cmd
            )

            start = time.time()
            num_shards = 1
            if allow_sharding:
                num_shards = _ComputeNumShards(java_files, use_errorprone)
            if num_shards > 1:
                usage_paths, class_output_jars = _RunShardedJavac(
                    cmd,
                    java_files,
                    num_shards,
                    temp_prefix,
                    options,
                    process_javac_output_partial,
                    before_join_callback,
                    need_class_output_jar,
                    temp_files,
                )
            else:
                usage_path = f'{temp_prefix}.usage.txt'
                usage_paths = [usage_path]
                temp_files.append(usage_path)
                cmd.append(f'-XDcrClassPathUsageOut={usage_path}')
                if need_class_output_jar:
                    output_jar = f'{temp_prefix}.classes.jar'
                    class_output_jars = [output_jar]
                    temp_files.append(output_jar)
                    cmd.append(f'-XDcrClassOutputJar={output_jar}')
                    if not use_errorprone and not options.kotlin_jar_path:
                        if options.jar_include_globs:
                            include_arg = ':'.join(options.jar_include_globs)
                            cmd.append(
                                f'-XDcrClassOutputIncludeGlobs={include_arg}'
                            )
                        if options.jar_exclude_globs:
                            exclude_arg = ':'.join(options.jar_exclude_globs)
                            cmd.append(
                                f'-XDcrClassOutputExcludeGlobs={exclude_arg}'
                            )
                        if options.filtered_jar:
                            filtered_jar = f'{temp_prefix}.filtered.jar'
                            filtered_output_jars = [filtered_jar]
                            temp_files.append(filtered_jar)
                            cmd.append(
                                f'-XDcrClassOutputFilteredJar={filtered_jar}'
                            )
                            r_globs = ':'.join(_R_CLASS_GLOBS)
                            cmd.append(
                                '-XDcrClassOutputFilteredExcludeGlobs='
                                f'{r_globs}'
                            )
                            filtered_jar_filter_func = None
                        jar_filter_func = None
                java_files_rsp_path = f'{temp_prefix}.files_list.txt'
                temp_files.append(java_files_rsp_path)
                with open(java_files_rsp_path, 'w', encoding='utf-8') as f:
                    f.write(' '.join(java_files))
                cmd.append('@' + java_files_rsp_path)
                logging.debug('Build command %s', cmd)
                build_utils.CheckOutput(
                    cmd,
                    print_stdout=options.chromium_code,
                    stdout_filter=process_javac_output_partial,
                    stderr_filter=process_javac_output_partial,
                    fail_on_output=options.warnings_as_errors,
                    before_join_callback=before_join_callback,
                )
            if all(os.path.exists(p) for p in usage_paths):
                used_classpath_jars = _ExtractUsedClasspathJarsFromUsageFiles(
                    usage_paths, options.classpath
                )
            end = time.time() - start
            logging.info('Java compilation took %ss', end)
        elif parse_java_files:
            if options.print_javac_command_line:
                raise Exception(
                    'need java files for --print-javac-command-line.'
                )
            metadata_parser.ParseAndWriteInfoFile(
                jar_info_path, java_files, kt_files
            )

        if use_errorprone:
            # There is no jar file when running errorprone and jar_path is actually
            # just the stamp file for that target.
            server_utils.MaybeTouch(jar_path)
        else:
            # Always call CreateJarFile() even when JavacLauncher wrote the
            # output jar(s) directly: on the fast-path it does the
            # unchanged-mtime check and atomic os.replace() (for Ninja restat),
            # and otherwise merges/filters (sharding, @ServiceImpl, kotlin, or
            # additional files).
            if options.filtered_jar:
                CreateJarFile(
                    options.filtered_jar,
                    classes_dir=classes_dir,
                    extra_classes_jar=options.kotlin_jar_path,
                    filter_func=filtered_jar_filter_func,
                    input_jars=(
                        filtered_output_jars
                        if filtered_output_jars is not None
                        else class_output_jars
                    ),
                )
            CreateJarFile(
                jar_path,
                classes_dir=classes_dir,
                services_map=metadata_parser.services_map,
                additional_jar_files=options.additional_jar_files,
                extra_classes_jar=options.kotlin_jar_path,
                filter_func=jar_filter_func,
                input_jars=class_output_jars,
            )

        if intermediates_out_dir:
            # Remove input srcjars that confuse Android Studio:
            # https://crbug.com/353326240
            for root, _, files in os.walk(intermediates_out_dir):
                for subpath in files:
                    p = os.path.join(root, subpath)
                    # JNI Zero placeholders
                    if '_jni_java/' in p and not p.endswith('Jni.java'):
                        os.unlink(p)

        logging.info('Completed all steps in _RunCompiler')
        return used_classpath_jars
    finally:
        if temp_dir:
            # preserve temp_dir for rsp file when --print-javac-command-line
            if not options.print_javac_command_line:
                # Use ignore_errors=True so that any missing file during cleanup
                # does not raise FileNotFoundError and mask the real javac
                # failure.
                shutil.rmtree(temp_dir, ignore_errors=True)
        else:
            for path in temp_files:
                try:
                    os.unlink(path)
                except FileNotFoundError:
                    pass


def _ParseOptions(argv):
    parser = argparse.ArgumentParser()
    action_helpers.add_depfile_arg(parser)

    parser.add_argument('--target-name', help='Fully qualified GN target name.')
    parser.add_argument(
        '--java-srcjars',
        action='append',
        default=[],
        help='List of srcjars to include in compilation.',
    )
    parser.add_argument(
        '--generated-dir',
        help='Subdirectory within target_gen_dir to place extracted srcjars and '
        'annotation processor output for codesearch to find.',
    )
    parser.add_argument(
        '--classpath', action='append', help='Classpath to use.'
    )
    parser.add_argument(
        '--processorpath',
        action='append',
        help='GN list of jars that comprise the classpath used for Annotation '
        'Processors.',
    )
    parser.add_argument(
        '--processor-arg',
        dest='processor_args',
        action='append',
        help='key=value arguments for the annotation processors.',
    )
    parser.add_argument(
        '--additional-jar-file',
        dest='additional_jar_files',
        action='append',
        help='Additional files to package into jar. By default, only Java .class '
        'files are packaged into the jar. Files should be specified in '
        'format <filename>:<path to be placed in jar>.',
    )
    parser.add_argument(
        '--jar-exclude-globs',
        help='GN list of exclude globs to filter from the output .jar.',
    )
    parser.add_argument(
        '--jar-include-globs',
        help='GN list of inlclude globs to filter from the output .jar.',
    )
    parser.add_argument(
        '--filtered-jar', help='Output filtered .class files here'
    )
    parser.add_argument(
        '--chromium-code',
        action='store_true',
        help='Whether code being compiled should be built with stricter '
        'warnings for chromium code.',
    )
    parser.add_argument(
        '--warnings-as-errors',
        action='store_true',
        help='Treat all warnings as errors.',
    )
    parser.add_argument('--jar-path', required=True, help='Jar output path.')
    parser.add_argument(
        '--javac-arg',
        action='append',
        default=[],
        help='Additional arguments to pass to javac.',
    )
    parser.add_argument(
        '--print-javac-command-line',
        action='store_true',
        help='Just show javac command line (for ide_query).',
    )
    parser.add_argument(
        '--enable-kythe-annotations',
        action='store_true',
        help='Enable generation of Kythe kzip, used for codesearch. Ensure '
        'proper environment variables are set before using this flag.',
    )
    parser.add_argument(
        '--header-jar',
        help='This is the header jar for the current target that contains '
        'META-INF/services/* files to be included in the output jar.',
    )
    parser.add_argument(
        '--kotlin-jar-path',
        help='Kotlin jar to be merged into the output jar. This contains the '
        ".class files from this target's .kt files.",
    )
    parser.add_argument('sources', nargs='*')

    options = parser.parse_args(argv)

    options.classpath = action_helpers.parse_gn_list(options.classpath)
    options.processorpath = action_helpers.parse_gn_list(options.processorpath)
    options.java_srcjars = action_helpers.parse_gn_list(options.java_srcjars)
    options.jar_exclude_globs = action_helpers.parse_gn_list(
        options.jar_exclude_globs
    )
    options.jar_include_globs = action_helpers.parse_gn_list(
        options.jar_include_globs
    )

    additional_jar_files = []
    for arg in options.additional_jar_files or []:
        filepath, jar_filepath = arg.split(':')
        additional_jar_files.append((filepath, jar_filepath))
    options.additional_jar_files = additional_jar_files

    files = []
    for arg in options.sources:
        # Interpret a path prefixed with @ as a file containing a list of sources.
        if arg.startswith('@'):
            files.extend(build_utils.ReadSourcesList(arg[1:]))
        else:
            files.append(arg)

    # The target's .sources file contains both Java and Kotlin files. We use
    # compile_kt.py to compile the Kotlin files to .class and header jars. Javac
    # is run only on .java files.
    java_files = [f for f in files if f.endswith('.java')]
    # Kotlin files are needed to populate the info file and attribute size in
    # supersize back to the appropriate Kotlin file.
    kt_files = [f for f in files if f.endswith('.kt')]

    return options, java_files, kt_files


def main(
    argv,
    extra_javac_args=None,
    use_errorprone=False,
    write_depfile_only=False,
    javac_cmd=None,
):
    build_utils.InitLogging('JAVAC_DEBUG')
    argv = build_utils.ExpandFileArgs(argv)
    options, java_files, kt_files = _ParseOptions(argv)

    # errorprone.py may provide javac_cmd.
    if not javac_cmd:
        if options.print_javac_command_line:
            # --print-javac-command-line is for tools that expect stock javac.
            javac_cmd = [
                build_utils.JAVAC_PATH,
                # https://crbug.com/1441023
                '-J-XX:+PerfDisableSharedMem',
            ]
        elif (
            build_utils.IS_LINUX_X64
            and not use_errorprone
            and not os.environ.get('DISABLE_NATIVE_IMAGE')
        ):
            javac_cmd = build_utils.JdkToolCmd('javac')
        else:
            javac_cmd = JavacLauncherJvmCmd()

    javac_args = [
        '-g',
        # Required for Error Prone's /* paramName= */ check.
        '-parameters',
        # Jacoco does not currently support a higher value.
        '--release',
        # Keep consistent with javac_cmd in //build/android/gyp/turbine.py and
        # -jvm-target in //build/android/gyp/compile_kt.py.
        # LINT.IfChange
        '25',
        # LINT.ThenChange(
        #     //build/android/gyp/compile_kt.py,
        #     //build/android/gyp/turbine.py,
        #     //components/cronet/gn2bp/gen_android_bp.py
        # )
        # Chromium only allows UTF8 source files.  Being explicit avoids
        # javac pulling a default encoding from the user's environment.
        '-encoding',
        'UTF-8',
        # Prevent compiler from compiling .java files not listed as inputs.
        # See: http://blog.ltgt.net/most-build-tools-misuse-javac/
        '-sourcepath',
        ':',
        # protobuf-generated files fail this check (javadoc has @deprecated,
        # but method missing @Deprecated annotation).
        '-Xlint:-dep-ann',
        # Do not warn about finalize() methods. Android still intends to support
        # them.
        '-Xlint:-removal',
        # Disable all annotation processors (we run them via Turbine).
        '-proc:none',
        # Enable Chromium's fast classpath handling (skip manifest Class-Path
        # expansion, cache directory canonicalization, and lazily index JARs
        # from raw ZIP central directories). Honored by Chromium's
        # JavacLauncher (native-image or JVM) and ignored by standard javac.
        '-XDcrFastClassPath',
    ]

    # Apply -Xlint:unchecked to Chromium-owned code only. Third-party code
    # (chromium_code = false) is exempt.
    if options.chromium_code:
        javac_args += ['-Xlint:unchecked']

    if extra_javac_args:
        javac_args.extend(extra_javac_args)

    # Even with -proc:none, javac scans for auto-start plugins via
    # ServiceLoader, falling back to -classpath when -processorpath is unset.
    # Pass an empty path when none is given to avoid opening every classpath
    # jar an extra time.
    javac_args.extend(
        ['-processorpath', ':'.join(options.processorpath) or ':']
    )
    if options.processor_args:
        for arg in options.processor_args:
            javac_args.extend(['-A%s' % arg])

    javac_args.extend(options.javac_arg)

    do_it = lambda: _Compile(  # noqa: E731
        options,
        javac_cmd,
        javac_args,
        java_files,
        kt_files,
        use_errorprone=use_errorprone,
    )

    if options.print_javac_command_line:
        if options.java_srcjars:
            raise Exception(
                '--print-javac-command-line does not work with --java-srcjars'
            )
        do_it()
        return 0

    classpath_jars = options.classpath + options.processorpath

    # javac does not complain about missing classpath files. Missing files can
    # result in misleading compile errors though, so do an upfront check.
    missing_jars = [p for p in classpath_jars if not os.path.exists(p)]
    if missing_jars:
        sys.stderr.write('One or more classpath .jar files does not exist:\n')
        sys.stderr.write('\n'.join(missing_jars) + '\n')
        sys.exit(1)

    used_classpath_jars = None
    if not write_depfile_only:
        used_classpath_jars = do_it()
    depfile_jars = classpath_jars
    if used_classpath_jars is not None:
        depfile_jars = used_classpath_jars + options.processorpath
    action_helpers.write_depfile(
        options.depfile, options.jar_path, depfile_jars
    )
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
