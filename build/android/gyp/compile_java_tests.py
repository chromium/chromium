#!/usr/bin/env python3
# Copyright 2024 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Tests for compile_java.py"""

import collections
import os
import sys
import tempfile
import types
import unittest
from unittest import mock
import zipfile

import compile_java
import turbine
from util import build_utils

sys.path.insert(
    1,
    os.path.join(
        build_utils.DIR_SOURCE_ROOT, 'third_party', 'protobuf', 'python'
    ),
)
from google.protobuf import message as protobuf_message  # noqa: E402
from proto import deps_pb2  # noqa: E402


def _CreateData(
    class_annotation='', class_prefix='public ', nested_annotation='', suffix=''
):
    return (
        f"""\
package pkg;

import foo;
import foo.Bar;
import foo.Bar.Baz;

{class_annotation}
@SomeThing
{class_prefix}class Foo {{
  {nested_annotation}
  public static class Nested {{ }}
}}
"""
        + suffix
    )


class CompileJavaTests(unittest.TestCase):
    def do_service_loader_test(self, **kwargs):
        data = _CreateData(**kwargs)
        services_map = collections.defaultdict(list)
        compile_java.ParseJavaSource(data, services_map)
        return dict(services_map)

    def do_classes_test(self, **kwargs):
        data = _CreateData(**kwargs)
        services_map = collections.defaultdict(list)
        _, class_names = compile_java.ParseJavaSource(data, services_map)
        return class_names

    def testServiceImpl_NoUses(self):
        services_map = self.do_service_loader_test()
        self.assertEqual({}, services_map)

    def testServiceImpl_LocalType(self):
        services_map = self.do_service_loader_test(
            class_annotation='@ServiceImpl(Local.class)'
        )
        self.assertEqual({'pkg.Local': ['pkg.Foo']}, services_map)

    def testServiceImpl_ImportedTopType(self):
        services_map = self.do_service_loader_test(
            class_annotation='@ServiceImpl(Bar.class)'
        )
        self.assertEqual({'foo.Bar': ['pkg.Foo']}, services_map)

    def testServiceImpl_ImportedNestedType1(self):
        services_map = self.do_service_loader_test(
            class_annotation='@ServiceImpl(Baz.class)'
        )
        self.assertEqual({'foo.Bar$Baz': ['pkg.Foo']}, services_map)

    def testServiceImpl_ImportedNestedType2(self):
        services_map = self.do_service_loader_test(
            class_annotation='@ServiceImpl(Bar.Baz.class)'
        )
        self.assertEqual({'foo.Bar$Baz': ['pkg.Foo']}, services_map)

    def testServiceImpl_NestedImpl(self):
        services_map = self.do_service_loader_test(
            class_annotation='@ServiceImpl(Baz.class)',
            nested_annotation='@ServiceImpl(Baz.class)',
        )
        self.assertEqual(
            {'foo.Bar$Baz': ['pkg.Foo', 'pkg.Foo$Nested']}, services_map
        )

    def testParseClasses(self):
        classes = self.do_classes_test(
            class_prefix='public final ', suffix='\nprivate class Extra {}'
        )
        self.assertEqual(['Foo', 'Extra'], classes)

    def testErrorOnNonPublic(self):

        def inner():
            self.do_classes_test(
                class_annotation='@ServiceImpl(Local.class)', class_prefix=''
            )

        self.assertRaises(Exception, inner)

    def testFilteredJarExcludesRClasses(self):
        base_filter = compile_java._CreateGlobFilter(
            exclude_globs=['*/R.class', '*/R$*.class', '*/Excluded.class'],
            include_globs=[],
        )
        filtered_jar_filter = compile_java._CreateFilteredJarFilter(base_filter)
        self.assertFalse(filtered_jar_filter('org/chromium/Included.class'))
        self.assertTrue(filtered_jar_filter('org/chromium/Excluded.class'))
        self.assertFalse(filtered_jar_filter('org/chromium/R.class'))
        self.assertFalse(filtered_jar_filter('org/chromium/R$string.class'))


class ShardingTests(unittest.TestCase):
    def setUp(self):
        self._temp_dir = tempfile.TemporaryDirectory()
        self._num_files = 0

    def tearDown(self):
        self._temp_dir.cleanup()

    def _CreateFiles(self, sizes):
        paths = []
        for size in sizes:
            path = os.path.join(
                self._temp_dir.name, f'F{self._num_files:02}.java'
            )
            self._num_files += 1
            with open(path, 'w') as f:
                f.write('x' * size)
            paths.append(path)
        return paths

    def testComputeNumShards(self):
        target = compile_java._JAVAC_SHARD_TARGET_SIZE
        self.assertEqual(1, compile_java._ComputeNumShards([], False))
        with mock.patch.object(compile_java, '_MIN_FILES_TO_SHARD', 0):
            files = self._CreateFiles([target // 2])
            self.assertEqual(1, compile_java._ComputeNumShards(files, False))
            files = self._CreateFiles([target] * 3)
            self.assertEqual(3, compile_java._ComputeNumShards(files, False))

    def testComputeNumShards_TooFewFiles(self):
        num_files = compile_java._MIN_FILES_TO_SHARD
        size = compile_java._JAVAC_SHARD_TARGET_SIZE * 4 // num_files
        files = self._CreateFiles([size] * num_files)
        self.assertEqual(1, compile_java._ComputeNumShards(files[1:], False))
        self.assertEqual(4, compile_java._ComputeNumShards(files, False))

    def testComputeNumShards_Max(self):
        files = self._CreateFiles([10] * 100)
        with mock.patch.object(compile_java, '_JAVAC_SHARD_TARGET_SIZE', 10):
            self.assertEqual(
                compile_java._MAX_JAVAC_SHARDS,
                compile_java._ComputeNumShards(files, False),
            )

    def testComputeNumShards_ErrorProne(self):
        files = self._CreateFiles([10] * 20)

        def num_shards(usable_cpus, files):
            with (
                mock.patch.object(
                    build_utils, 'GetUsableCpuCount', return_value=usable_cpus
                ),
                mock.patch.object(
                    compile_java, '_ERRORPRONE_MIN_SHARD_SIZE', 10
                ),
            ):
                return compile_java._ComputeNumShards(files, True)

        # Capped by half the number of usable CPUs.
        self.assertEqual(4, num_shards(8, files))
        self.assertEqual(4, num_shards(9, files))
        self.assertEqual(1, num_shards(1, files))
        # Capped by _MAX_ERRORPRONE_SHARDS.
        self.assertEqual(
            compile_java._MAX_ERRORPRONE_SHARDS, num_shards(96, files)
        )
        # Capped by the amount of source.
        with mock.patch.object(compile_java, '_MIN_FILES_TO_SHARD', 0):
            self.assertEqual(3, num_shards(96, files[:3]))
        # Too few files.
        self.assertEqual(1, num_shards(96, files[:3]))

    def testGetUsableCpuCount(self):
        self.addCleanup(build_utils.GetUsableCpuCount.cache_clear)
        with mock.patch(
            'os.sched_getaffinity', return_value={0, 1, 2}, create=True
        ):
            build_utils.GetUsableCpuCount.cache_clear()
            self.assertEqual(3, build_utils.GetUsableCpuCount())
        for error in (AttributeError, OSError):
            with (
                mock.patch(
                    'os.sched_getaffinity', side_effect=error, create=True
                ),
                mock.patch('os.cpu_count', return_value=5),
            ):
                build_utils.GetUsableCpuCount.cache_clear()
                self.assertEqual(5, build_utils.GetUsableCpuCount())

    def testShardJavaFiles(self):
        files = self._CreateFiles([10, 10, 10, 10, 40, 10, 10])
        shards = build_utils.ShardFilesBySize(list(reversed(files)), 3)
        # Files stay in sorted order, and are balanced by size.
        self.assertEqual(
            [files[0:3], files[3:5], files[5:7]],
            shards,
        )
        self.assertEqual(sorted(files), sorted(sum(shards, [])))

    def testShardJavaFiles_OmitsEmptyShards(self):
        files = self._CreateFiles([100, 1])
        shards = build_utils.ShardFilesBySize(files, 4)
        self.assertEqual([[files[0]], [files[1]]], shards)

    def testAllowSharding(self):
        def allow(classpath, processorpath, javac, use_errorprone):
            options = types.SimpleNamespace(
                header_jar='header.jar',
                classpath=classpath,
                processorpath=processorpath,
            )
            return compile_java._AllowSharding(options, [javac], use_errorprone)

        graalvm = compile_java.build_utils.JDK_TOOLS_GRAALVM_PATH
        self.assertTrue(allow(['header.jar'], [], graalvm, False))
        # Needs the header jar to find classes from other shards.
        self.assertFalse(allow([], [], graalvm, False))
        self.assertFalse(allow([], ['ep.jar'], 'errorprone', True))
        # Not worthwhile for the JVM javac, nor with annotation processors.
        self.assertFalse(allow(['header.jar'], [], 'javac', False))
        self.assertFalse(allow(['header.jar'], ['ap.jar'], graalvm, False))
        # Error Prone's processorpath has only Error Prone plugins.
        self.assertTrue(allow(['header.jar'], ['ep.jar'], 'errorprone', True))
        self.assertTrue(allow(['header.jar'], ['ep.jar'], 'javac', True))

    def _RunShardedJavac(
        self, sizes, chromium_code=True, warnings_as_errors=False
    ):
        files = self._CreateFiles(sizes)
        temp_prefix = os.path.join(self._temp_dir.name, 'javac')
        # Prints the files it is given, and fails if F02.java is one of them.
        script = (
            'import sys; '
            'usage = sys.argv[1].split("=", 1)[1]; '
            'files = open(sys.argv[2][1:]).read().split(); '
            'open(usage, "w").write("\\n".join(files) + "\\n"); '
            'names = [f.rsplit("/", 1)[1] for f in files]; '
            'print("out", *names); print("err", *names, file=sys.stderr); '
            'sys.exit("F02.java" in names)'
        )
        options = types.SimpleNamespace(
            chromium_code=chromium_code, warnings_as_errors=warnings_as_errors
        )
        callback = mock.Mock()
        output_filter = mock.Mock(side_effect=lambda x: x)
        try:
            usage_paths, class_output_jars = compile_java._RunShardedJavac(
                [sys.executable, '-c', script],
                files,
                len(sizes),
                temp_prefix,
                options,
                output_filter,
                callback,
                False,
                [],
            )
            self.assertEqual([], class_output_jars)
            self.assertEqual(
                files,
                compile_java._ExtractUsedClasspathJarsFromUsageFiles(
                    usage_paths, files
                ),
            )
        finally:
            callback.assert_called_once_with()
            # Called once for stdout and once for stderr (not per-shard).
            self.assertEqual(2, output_filter.call_count)

    def testRunShardedJavac(self):
        with mock.patch('sys.stdout.write') as stdout:
            with mock.patch('sys.stderr.write') as stderr:
                self._RunShardedJavac([10, 10], chromium_code=True)
        # Output is combined in shard order.
        self.assertEqual(
            mock.call('out F00.java\nout F01.java\n'), stdout.call_args_list[0]
        )
        self.assertEqual(
            mock.call('err F00.java\nerr F01.java\n'), stderr.call_args_list[0]
        )

    def testRunShardedJavac_Failure(self):
        with self.assertRaises(
            compile_java.build_utils.CalledProcessError
        ) as cm:
            self._RunShardedJavac([10, 10, 10])
        # Contains output from all shards.
        self.assertIn(
            'err F00.java\nerr F01.java\nerr F02.java', str(cm.exception)
        )

    def testRunShardedJavac_WarningsAsErrors(self):
        with mock.patch('sys.stdout.write'), mock.patch('sys.stderr.write'):
            with self.assertRaises(compile_java.build_utils.CalledProcessError):
                self._RunShardedJavac([10, 10], warnings_as_errors=True)

    def testRunShardedJavac_NotChromiumCode(self):
        with mock.patch('sys.stdout.write') as stdout:
            with mock.patch('sys.stderr.write'):
                self._RunShardedJavac([10, 10], chromium_code=False)
        stdout.assert_not_called()

    def testRunShardedJavac_OutputJars(self):
        files = self._CreateFiles([100, 10])
        temp_prefix = os.path.join(self._temp_dir.name, 'out.jar')
        script = 'import sys; print("|".join(sys.argv[1:]))'
        options = types.SimpleNamespace(
            chromium_code=True, warnings_as_errors=False
        )
        temp_files = []
        with (
            mock.patch('sys.stdout.write') as stdout,
            mock.patch('sys.stderr.write'),
        ):
            usage_paths, class_output_jars = compile_java._RunShardedJavac(
                [sys.executable, '-c', script],
                files,
                2,
                temp_prefix,
                options,
                lambda x: x,
                None,
                True,
                temp_files,
            )
        self.assertEqual(2, len(usage_paths))
        self.assertEqual(
            [f'{temp_prefix}.shard0.jar', f'{temp_prefix}.shard1.jar'],
            class_output_jars,
        )
        # Each shard tracks rsp, usage, and output jar.
        self.assertEqual(6, len(temp_files))
        lines = stdout.call_args_list[0].args[0].splitlines()
        self.assertEqual(2, len(lines))
        self.assertIn(f'-XDcrClassOutputJar={temp_prefix}.shard0.jar', lines[0])
        self.assertIn(f'-XDcrClassOutputJar={temp_prefix}.shard1.jar', lines[1])


class JarIoTests(unittest.TestCase):
    def setUp(self):
        self._temp_dir = tempfile.TemporaryDirectory()

    def tearDown(self):
        self._temp_dir.cleanup()

    def _WriteZip(self, name, entries):
        path = os.path.join(self._temp_dir.name, name)
        with zipfile.ZipFile(path, 'w') as z:
            for entry_name, content in entries.items():
                info = zipfile.ZipInfo(
                    entry_name, date_time=(2001, 1, 1, 0, 0, 0)
                )
                z.writestr(info, content)
        return path

    def _MakeOptions(self, jar_path, **overrides):
        defaults = dict(
            target_name='//test:java',
            java_srcjars=[],
            generated_dir=None,
            classpath=[],
            processorpath=[],
            additional_jar_files=[],
            jar_exclude_globs=[],
            jar_include_globs=[],
            filtered_jar=None,
            chromium_code=True,
            warnings_as_errors=False,
            jar_path=jar_path,
            print_javac_command_line=False,
            enable_kythe_annotations=False,
            header_jar=None,
            kotlin_jar_path=None,
        )
        defaults.update(overrides)
        return types.SimpleNamespace(**defaults)

    def testParseAndWriteInfoFile_UnextractedSrcJars(self):
        src1 = self._WriteZip(
            'first.srcjar',
            {
                'pkg/Alpha.java': (
                    'package pkg;\n'
                    '@ServiceImpl(Svc.class)\n'
                    'public class Alpha {}\n'
                ),
                'pkg/ignored.txt': 'not java',
            },
        )
        src2 = self._WriteZip(
            'second.srcjar',
            {
                'pkg/Beta.java': 'package pkg;\npublic class Beta {}\n',
            },
        )
        info_path = os.path.join(self._temp_dir.name, 'out.jar.info')
        parser = compile_java._MetadataParser(
            chromium_code=True, filter_func=None
        )
        parser.ParseAndWriteInfoFile(info_path, [src1, src2])
        with open(info_path, encoding='utf-8') as f:
            lines = f.read().splitlines()
        self.assertEqual(
            [
                f'pkg.Alpha,{src1}/pkg/Alpha.java',
                f'pkg.Beta,{src2}/pkg/Beta.java',
            ],
            lines,
        )
        self.assertEqual({'pkg.Svc': ['pkg.Alpha']}, dict(parser.services_map))

        # Duplicate .java entry across srcjars raises (matching no_clobber).
        dup = self._WriteZip(
            'dup.srcjar',
            {'pkg/Alpha.java': 'package pkg;\npublic class Alpha {}\n'},
        )
        with self.assertRaisesRegex(Exception, 'Path already exists from zip'):
            parser.ParseAndWriteInfoFile(info_path, [src1, dup])

    def testCreateJarFile_InputJarsFastPathAndMerge(self):
        in1 = self._WriteZip('shard0.jar', {'a/Foo.class': b'foo'})
        out = os.path.join(self._temp_dir.name, 'out.jar')
        compile_java.CreateJarFile(out, input_jars=[in1])
        self.assertFalse(os.path.exists(in1))
        with zipfile.ZipFile(out) as z:
            self.assertEqual(['a/Foo.class'], z.namelist())
            self.assertEqual(b'foo', z.read('a/Foo.class'))

        # Identical second write preserves mtime.
        os.utime(out, (1000, 1000))
        in1_again = self._WriteZip('shard0_again.jar', {'a/Foo.class': b'foo'})
        compile_java.CreateJarFile(out, input_jars=[in1_again])
        self.assertEqual(1000, int(os.path.getmtime(out)))

        # Multi-jar merge with filter.
        in2 = self._WriteZip(
            'shard1.jar',
            {'a/Bar.class': b'bar', 'a/Skip.class': b'skip'},
        )
        merged = os.path.join(self._temp_dir.name, 'merged.jar')
        compile_java.CreateJarFile(
            merged,
            input_jars=[out, in2],
            filter_func=compile_java._CreateGlobFilter(['*/Skip.class'], []),
        )
        with zipfile.ZipFile(merged) as z:
            self.assertEqual(['a/Foo.class', 'a/Bar.class'], z.namelist())

    def testRunCompiler_CrLauncherNoTempDirAndNoGeneratedDirWithoutKythe(self):
        srcjar = self._WriteZip(
            'gen.srcjar',
            {'pkg/Gen.java': 'package pkg;\npublic class Gen {}\n'},
        )
        jar_path = os.path.join(self._temp_dir.name, 'out.javac.jar')
        gen_dir = os.path.join(self._temp_dir.name, 'generated')
        # Fake launcher that asserts srcjar in @files_list.txt / no -d, and
        # writes the output jar and usage file.
        script = (
            'import sys, zipfile; '
            'args = sys.argv[1:]; '
            'assert "-d" not in args, args; '
            'rsp = [a[1:] for a in args if a.startswith("@")][0]; '
            f'assert {srcjar!r} in open(rsp).read().split(), rsp; '
            'out = [a.split("=", 1)[1] for a in args '
            'if a.startswith("-XDcrClassOutputJar=")][0]; '
            'usage = [a.split("=", 1)[1] for a in args '
            'if a.startswith("-XDcrClassPathUsageOut=")][0]; '
            'open(usage, "w").write(""); '
            'z = zipfile.ZipFile(out, "w"); '
            'z.writestr("pkg/Gen.class", b"bytecode"); '
            'z.close()'
        )
        options = self._MakeOptions(
            jar_path, java_srcjars=[srcjar], generated_dir=gen_dir
        )
        compile_java._Compile(
            options,
            [sys.executable, '-c', script],
            [],
            [],
            [],
        )
        self.assertTrue(os.path.exists(jar_path))
        self.assertFalse(os.path.exists(jar_path + '.staging'))
        self.assertFalse(os.path.exists(gen_dir))
        self.assertFalse(os.path.exists(jar_path + '.classes.jar'))
        self.assertFalse(os.path.exists(jar_path + '.usage.txt'))
        with zipfile.ZipFile(jar_path) as z:
            self.assertEqual(['pkg/Gen.class'], z.namelist())
        with open(jar_path + '.info', encoding='utf-8') as f:
            self.assertEqual(f'pkg.Gen,{srcjar}/pkg/Gen.java\n', f.read())

    def testRunCompiler_EmptySrcJarSkipsJavac(self):
        srcjar = self._WriteZip('empty.srcjar', {'README.txt': 'no java'})
        jar_path = os.path.join(self._temp_dir.name, 'empty.javac.jar')
        options = self._MakeOptions(
            jar_path, target_name='//test:empty', java_srcjars=[srcjar]
        )
        # Launcher would exit 1 if invoked.
        compile_java._Compile(
            options,
            [sys.executable, '-c', 'import sys; sys.exit(1)'],
            [],
            [],
            [],
        )
        self.assertTrue(os.path.exists(jar_path))
        with zipfile.ZipFile(jar_path) as z:
            self.assertEqual([], z.namelist())

    def testRunCompiler_ErrorProneOutputJarOnlyWithoutFlowStop(self):
        srcjar = self._WriteZip(
            'ep.srcjar',
            {'pkg/Ep.java': 'package pkg;\npublic class Ep {}\n'},
        )
        for flow_stop in (True, False):
            stamp = os.path.join(self._temp_dir.name, f'ep_{flow_stop}.stamp')
            expect_out = not flow_stop
            script = (
                'import sys; args = sys.argv[1:]; '
                'has_out = any('
                'a.startswith("-XDcrClassOutputJar=") for a in args); '
                f'assert has_out == {expect_out!r}, args'
            )
            options = self._MakeOptions(
                stamp, target_name='//test:ep', java_srcjars=[srcjar]
            )
            extra = ['-XDshould-stop.ifNoError=FLOW'] if flow_stop else []
            compile_java._Compile(
                options,
                [sys.executable, '-c', script],
                extra,
                [],
                [],
                use_errorprone=True,
            )
            self.assertTrue(os.path.exists(stamp))

    def testRunCompiler_CrLauncherGlobFilterSkipsMergeZips(self):
        srcjar = self._WriteZip(
            'gen.srcjar',
            {'pkg/Gen.java': 'package pkg;\npublic class Gen {}\n'},
        )
        jar_path = os.path.join(self._temp_dir.name, 'out.javac.jar')
        filtered_path = os.path.join(self._temp_dir.name, 'out.compliment.jar')
        script = (
            'import sys, zipfile; '
            'args = sys.argv[1:]; '
            'assert "-XDcrClassOutputExcludeGlobs=*/*GEN_JNI.class" in args; '
            'assert "-XDcrClassOutputFilteredExcludeGlobs='
            '*/R.class:*/R$*.class" in args; '
            'out = [a.split("=", 1)[1] for a in args '
            'if a.startswith("-XDcrClassOutputJar=")][0]; '
            'filt = [a.split("=", 1)[1] for a in args '
            'if a.startswith("-XDcrClassOutputFilteredJar=")][0]; '
            'z = zipfile.ZipFile(out, "w"); '
            'z.writestr("pkg/Gen.class", b"gen"); z.close(); '
            'z = zipfile.ZipFile(filt, "w"); '
            'z.writestr("pkg/GEN_JNI.class", b"jni"); z.close()'
        )
        options = self._MakeOptions(
            jar_path,
            target_name='//test:filtered',
            java_srcjars=[srcjar],
            jar_exclude_globs=['*/*GEN_JNI.class'],
            filtered_jar=filtered_path,
        )
        with mock.patch.object(
            compile_java.zip_helpers, 'merge_zips'
        ) as merge_mock:
            compile_java._Compile(
                options,
                [sys.executable, '-c', script],
                [],
                [],
                [],
            )
        merge_mock.assert_not_called()
        with zipfile.ZipFile(jar_path) as z:
            self.assertEqual(['pkg/Gen.class'], z.namelist())
        with zipfile.ZipFile(filtered_path) as z:
            self.assertEqual(['pkg/GEN_JNI.class'], z.namelist())
        self.assertFalse(os.path.exists(jar_path + '.filtered.jar'))


def _BuildJdepsProto(entries, rule_label='//chrome/android:java', success=True):
    """Builds a serialized blaze_deps.Dependencies protobuf message."""
    deps = deps_pb2.Dependencies()
    for path, kind in entries:
        deps.dependency.add(path=path, kind=kind)
    if rule_label:
        deps.rule_label = rule_label
    if success is not None:
        deps.success = success
    return deps.SerializeToString()


class ClasspathDepfileFilteringTests(unittest.TestCase):
    def testExtractUsedClasspathJarsFromJdeps(self):
        jdeps_bytes = _BuildJdepsProto(
            [
                ('obj/explicit.jar', deps_pb2.Dependency.EXPLICIT),
                ('obj/unused.jar', deps_pb2.Dependency.UNUSED),
                ('obj/implicit.jar', deps_pb2.Dependency.IMPLICIT),
                ('obj/incomplete.jar', deps_pb2.Dependency.INCOMPLETE),
            ]
        )
        classpath = [
            'obj/unused.jar',
            'obj/implicit.jar',
            'obj/explicit.jar',
            'obj/incomplete.jar',
        ]
        self.assertEqual(
            ['obj/implicit.jar', 'obj/explicit.jar', 'obj/incomplete.jar'],
            turbine.ExtractUsedClasspathJarsFromJdeps(jdeps_bytes, classpath),
        )

    def testExtractUsedClasspathJarsFromJdeps_EmptyDeps(self):
        classpath = ['obj/a.jar', 'obj/b.jar']
        self.assertEqual(
            [],
            turbine.ExtractUsedClasspathJarsFromJdeps(
                _BuildJdepsProto([], rule_label='', success=True), classpath
            ),
        )

    def testExtractUsedClasspathJarsFromJdeps_InvalidRaises(self):
        classpath = ['obj/a.jar', 'obj/b.jar']
        with self.assertRaises(protobuf_message.DecodeError):
            turbine.ExtractUsedClasspathJarsFromJdeps(
                b'\x0a\xff\x01', classpath
            )
        with self.assertRaises(protobuf_message.DecodeError):
            turbine.ExtractUsedClasspathJarsFromJdeps(
                b'\x0a\x07\x0a\x10short\x18\x01', classpath
            )
        with self.assertRaises(ValueError):
            turbine.ExtractUsedClasspathJarsFromJdeps(b'', classpath)
        with self.assertRaises(ValueError):
            turbine.ExtractUsedClasspathJarsFromJdeps(
                _BuildJdepsProto(
                    [('obj/a.jar', deps_pb2.Dependency.EXPLICIT)],
                    success=False,
                ),
                classpath,
            )
        uninitialized = deps_pb2.Dependencies()
        uninitialized.success = True
        uninitialized.dependency.add(path='obj/a.jar')
        with self.assertRaises(ValueError):
            turbine.ExtractUsedClasspathJarsFromJdeps(
                uninitialized.SerializePartialToString(), classpath
            )

    def testExtractUsedClasspathJarsFromUsageFiles(self):
        with tempfile.TemporaryDirectory() as tmp:
            u0 = os.path.join(tmp, 'shard0.usage.txt')
            u1 = os.path.join(tmp, 'shard1.usage.txt')
            with open(u0, 'w', encoding='utf-8') as f:
                f.write('obj/./b.jar\nobj/not_in_cp.jar\n\n')
            with open(u1, 'w', encoding='utf-8') as f:
                f.write('obj/a.jar\nobj/b.jar\n')
            classpath = ['obj/c.jar', 'obj/a.jar', 'obj/b.jar']
            self.assertEqual(
                ['obj/a.jar', 'obj/b.jar'],
                compile_java._ExtractUsedClasspathJarsFromUsageFiles(
                    [u0, u1], classpath
                ),
            )

    def testExtractUsedClasspathJarsFromUsageFiles_Empty(self):
        with tempfile.TemporaryDirectory() as tmp:
            u0 = os.path.join(tmp, 'usage.txt')
            with open(u0, 'w', encoding='utf-8') as f:
                f.write('')
            self.assertEqual(
                [],
                compile_java._ExtractUsedClasspathJarsFromUsageFiles(
                    [u0], ['obj/a.jar', 'obj/b.jar']
                ),
            )


if __name__ == '__main__':
    unittest.main()
