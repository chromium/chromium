#!/usr/bin/env python3
#
# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import logging
import os
import platform
import shutil
import sys
import time

import compile_java

from util import build_utils
import action_helpers  # build_utils adds //build to sys.path.

_KOTLINC_GRAALVM_PATH = os.path.join(
    build_utils.KOTLIN_HOME, 'bin', 'kotlinc-graalvm'
)


def _RunCompiler(
    args, kotlinc_cmd, source_files, jar_path, intermediates_out_dir=None
):
    """Runs the Kotlin compiler."""
    logging.info('Starting _RunCompiler')

    source_files = source_files.copy()

    # Use jar_path's directory to ensure paths are relative (needed for rbe).
    temp_dir = jar_path + '.staging'
    build_utils.DeleteDirectory(temp_dir)
    os.makedirs(temp_dir)
    try:
        classes_dir = os.path.join(temp_dir, 'classes')
        os.makedirs(classes_dir)

        input_srcjars_dir = os.path.join(
            intermediates_out_dir or temp_dir, 'input_srcjars'
        )

        if args.java_srcjars or args.kotlin_srcjars:
            logging.info('Extracting srcjars to %s', input_srcjars_dir)
            build_utils.MakeDirectory(input_srcjars_dir)
            for srcjar in args.java_srcjars:
                source_files += build_utils.ExtractAll(
                    srcjar,
                    no_clobber=True,
                    path=input_srcjars_dir,
                    pattern='*.java',
                )
            for srcjar in args.kotlin_srcjars:
                source_files += build_utils.ExtractAll(
                    srcjar,
                    no_clobber=True,
                    path=input_srcjars_dir,
                    pattern='*.kt',
                )
            logging.info('Done extracting srcjars')

        kt_files = [f for f in source_files if f.endswith('.kt')]
        if kt_files:
            cmd = list(kotlinc_cmd)
            cmd += ['-d', classes_dir]

            if args.classpath:
                cmd += ['-classpath', ':'.join(args.classpath)]

            # This a kotlinc plugin to generate header files for .kt files,
            # similar to turbine for .java files.
            jvm_abi_path = os.path.join(
                build_utils.KOTLIN_HOME, 'lib', 'jvm-abi-gen.jar'
            )
            cmd += [
                f'-Xplugin={jvm_abi_path}',
                '-P',
                'plugin:org.jetbrains.kotlin.jvm.abi:outputDir='
                + args.interface_jar_path,
            ]

            # Pass source paths as response files to avoid extremely long
            # command lines that are tedius to debug.
            source_files_rsp_path = os.path.join(temp_dir, 'files_list.txt')
            with open(source_files_rsp_path, 'w', encoding='utf-8') as f:
                f.write(' '.join(source_files))
            cmd += ['@' + source_files_rsp_path]

            # Explicitly set JAVA_HOME since some bots do not have this already
            # set.
            env = os.environ.copy()
            env['JAVA_HOME'] = build_utils.JAVA_HOME

            logging.debug('Build command %s', cmd)
            start = time.time()
            build_utils.CheckOutput(
                cmd,
                env=env,
                print_stdout=args.chromium_code,
                fail_on_output=args.warnings_as_errors,
            )
            logging.info('Kotlin compilation took %ss', time.time() - start)
        else:
            # Still need to create the unconditionally declared output when
            # kotlinc (and jvm-abi-gen) does not run.
            compile_java.CreateJarFile(args.interface_jar_path, classes_dir)

        compile_java.CreateJarFile(jar_path, classes_dir)

        logging.info('Completed all steps in _RunCompiler')
    finally:
        shutil.rmtree(temp_dir)


def _ParseOptions(argv):
    parser = argparse.ArgumentParser()
    action_helpers.add_depfile_arg(parser)

    parser.add_argument(
        '--java-srcjars',
        action='append',
        default=[],
        help='List of srcjars to include in compilation.',
    )
    parser.add_argument(
        '--kotlin-srcjars',
        action='append',
        default=[],
        help='List of kotlin srcjars to include in compilation.',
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
        '--compiler-plugin-jar', help='Path to compiler plugin JAR.'
    )
    parser.add_argument(
        '--friend-paths',
        action='append',
        default=[],
        help='List of friend jar paths for -Xfriend-paths.',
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
    parser.add_argument('--jar-path', help='Jar output path.', required=True)
    parser.add_argument(
        '--interface-jar-path', help='Interface jar output path.', required=True
    )

    args, extra_args = parser.parse_known_args(argv)

    args.classpath = action_helpers.parse_gn_list(args.classpath)
    args.kotlin_srcjars = action_helpers.parse_gn_list(args.kotlin_srcjars)
    args.java_srcjars = action_helpers.parse_gn_list(args.java_srcjars)
    args.friend_paths = action_helpers.parse_gn_list(args.friend_paths)

    source_files = []
    for arg in extra_args:
        # Interpret a path prefixed with @ as a file containing a list of sources.
        if arg.startswith('@'):
            source_files.extend(build_utils.ReadSourcesList(arg[1:]))
        else:
            assert not arg.startswith('--'), f'Undefined option {arg}'
            source_files.append(arg)

    return args, source_files


def main(argv):
    build_utils.InitLogging('KOTLINC_DEBUG')
    argv = build_utils.ExpandFileArgs(argv)
    args, source_files = _ParseOptions(argv)

    if sys.platform == 'linux' and platform.machine() == 'x86_64':
        kotlinc_cmd = [
            _KOTLINC_GRAALVM_PATH,
            '-Xmx1G',
            # Native images have no java.home, which -jdk-home needs in order
            # to open the JDK's jrt:/ filesystem.
            f'-Djava.home={build_utils.JAVA_HOME}',
            # The binary cannot infer this from its own location.
            '-kotlin-home',
            build_utils.KOTLIN_HOME,
            # This plugin lives in jars that are not part of the binary.
            '-Xdisable-default-scripting-plugin',
        ]
    else:
        kotlinc_cmd = [
            build_utils.KOTLINC_PATH,
            # We typically set a default of 1G for java commands, see
            # build_utils.JavaCmd. This may help prevent OOMs.
            '-J-Xmx1G',
        ]

    kotlinc_cmd += [
        # Keep consistent with javac_args release flag in
        # //build/android/gyp/compile_java.py.
        # LINT.IfChange
        "-jvm-target",
        "25",
        "-Xjdk-release=25",
        # LINT.ThenChange(//build/android/gyp/compile_java.py)
        # Resolve JDK classes (java.*, javax.*, etc.) from our checked-in JDK
        # so that Kotlin compiles in targets without android.jar on the
        # classpath (javac does the same via --release). When android.jar is
        # on the classpath, kotlinc still prefers its copy of a class and only
        # falls back to the JDK for classes that android.jar lacks.
        '-jdk-home',
        build_utils.JAVA_HOME,
        # Avoid depending on the bundled Kotlin stdlib. This may have a version
        # skew with the one in //third_party/android_deps (which is the one we
        # prefer to use).
        '-no-stdlib',
        # Avoid depending on the bundled Kotlin reflect libs.
        '-no-reflect',
        '-Xemit-jvm-type-annotations',
    ]
    if args.compiler_plugin_jar:
        kotlinc_cmd += [
            f'-Xplugin={args.compiler_plugin_jar}',
        ]
    if args.friend_paths:
        kotlinc_cmd += [
            f'-Xfriend-paths={",".join(args.friend_paths)}',
        ]
    if not args.chromium_code:
        # Suppress warnings for third-party Kotlin code (chromium_code = false).
        kotlinc_cmd += ['-nowarn']

    if args.generated_dir:
        # Delete any stale files in the generated directory. The purpose of
        # args.generated_dir is for codesearch.
        shutil.rmtree(args.generated_dir, True)

    _RunCompiler(
        args,
        kotlinc_cmd,
        source_files,
        args.jar_path,
        intermediates_out_dir=args.generated_dir,
    )

    if args.depfile:
        # GN already knows of the source files, so avoid listing individual files
        # in the depfile.
        action_helpers.write_depfile(
            args.depfile, args.jar_path, args.classpath
        )


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
