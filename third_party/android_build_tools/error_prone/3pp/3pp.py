#!/usr/bin/env python3
# Copyright 2024 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Packages Error Prone, NullAway, and a native-image of javac + Error Prone.

The native-image (error_prone) has NullAway and Chromium's Error Prone checks
(//tools/android/errorprone_plugin) compiled in, since native-images cannot
load plugins dynamically.
"""

import os
import pathlib
import re
import shutil
import subprocess
import sys
import zipfile

# Outside docker: //path/to/project/3pp/fetch.py
# Inside docker: //path/to/project/install.py
_THIS_DIR = pathlib.Path(__file__).resolve().parent
_SRC_ROOT = _THIS_DIR.parents[3 if _THIS_DIR.name == '3pp' else 2]
_LAUNCHER_DIR = 'third_party/jdk/3pp/launcher'

sys.path.insert(1, str(_SRC_ROOT / 'build' / '3pp_common'))
sys.path.insert(1, str(_SRC_ROOT / _LAUNCHER_DIR))
import common
import graalvm
import javac_launcher
import maven

_NULLAWAY_PACKAGE = 'com.uber.nullaway:nullaway'
# NullAway is rolled from its snapshot builds (published on every commit to
# its main branch) in order to pick up fixes sooner.
_NULLAWAY_MAVEN_URL = 'https://central.sonatype.com/repository/maven-snapshots'
_TEST_HELPERS_PACKAGE = 'com.google.errorprone:error_prone_test_helpers'
# Provided by existing Chromium targets (//third_party/junit,
# //third_party/hamcrest:hamcrest_java, and
# //third_party/android_deps:com_google_truth_truth_java), which also avoids
# bundling non-Apache-2.0 jars (junit, hamcrest, and truth's asm dependency).
# Also exclude google-java-format and guava (already in error_prone_core.jar) so
# resolving without error_prone_core cannot leave behind older-version
# transitive classes (e.g. commonmark) when stripping core entries.
_TEST_HELPERS_EXCLUSIONS = (
    'com.google.googlejavaformat:google-java-format',
    'com.google.guava:guava',
    'com.google.truth:truth',
    'junit:junit',
    'org.hamcrest:hamcrest',
    'org.hamcrest:hamcrest-core',
    'org.hamcrest:hamcrest-library',
)
_PLUGIN_DIR = 'tools/android/errorprone_plugin'
_SERVICE_IMPL_JAVA = (
    'build/android/java/src/org/chromium/build/annotations/ServiceImpl.java')

# Packages that Error Prone accesses. From:
# https://errorprone.info/docs/installation
_JAVAC_EXPORTS = [
    'jdk.compiler/com.sun.tools.javac.' + p for p in (
        'api',
        'file',
        'main',
        'model',
        'parser',
        'processing',
        'tree',
        'util',
    )
]
_JAVAC_OPENS = [
    'jdk.compiler/com.sun.tools.javac.code',
    'jdk.compiler/com.sun.tools.javac.comp',
]

_SAMPLE_JAVA = """\
package org.chromium.sample;

import java.util.List;
import org.jspecify.annotations.NullMarked;
import org.jspecify.annotations.Nullable;

@NullMarked
public class Sample {
    public static long countItems(List<String> items) {
        return items.stream().count();
    }

    public static int length(@Nullable String value) {
        return value.length();
    }
}
"""


def _filter_jar(src_jar_path, dst_jar_path, should_skip):
    with zipfile.ZipFile(src_jar_path) as in_z:
        with zipfile.ZipFile(dst_jar_path, 'w') as out_z:
            for info in in_z.infolist():
                if info.is_dir() or should_skip(info.filename):
                    continue
                out_z.writestr(info, in_z.read(info))


def _error_prone_version(error_prone_jar):
    """Reads the error_prone_core version from its bundled pom.properties."""
    # Read from the built jar instead of adding a version parameter to
    # maven.py's post_process_func, which would change scripthash for every
    # maven-based 3pp package.
    with zipfile.ZipFile(error_prone_jar) as z:
        props = z.read(
            'META-INF/maven/com.google.errorprone/error_prone_core/'
            'pom.properties').decode('utf-8')
    m = re.search(r'^version=(.+)$', props, re.MULTILINE)
    if not m:
        raise RuntimeError('Failed to find version in pom.properties:\n' +
                           props)
    return m.group(1).strip()


def _plugin_sources():
    """Returns the plugin's .java files that are listed in its BUILD.gn."""
    plugin_dir = common.path_within_checkout(_PLUGIN_DIR)
    build_gn = pathlib.Path(plugin_dir, 'BUILD.gn').read_text(encoding='utf-8')
    # Ignores commented-out sources.
    paths = re.findall(r'^\s*"(src/[^"]+\.java)",', build_gn, re.MULTILINE)
    if not paths:
        raise RuntimeError('Failed to parse sources from ' + pathlib.Path(plugin_dir, 'BUILD.gn'))
    return [os.path.join(plugin_dir, p) for p in paths]


def _build_plugin_jar(classpath, output_jar):
    """Compiles //tools/android/errorprone_plugin into |output_jar|."""
    sources = _plugin_sources()
    classes_dir = os.path.abspath('errorprone_plugin_classes')
    sys.path.append(common.path_within_checkout('build/android'))
    import java_home

    cmd = [
        os.path.join(java_home.JAVA_HOME, 'bin', 'javac'),
        # Not --release, since that disallows --add-exports.
        '-source',
        '25',
        '-target',
        '25',
        '-proc:none',
        '-d',
        classes_dir,
        '-cp',
        os.pathsep.join(classpath),
    ]
    cmd += [
        '--add-exports=' + x + '=ALL-UNNAMED'
        for x in _JAVAC_EXPORTS + _JAVAC_OPENS
    ]
    cmd += sources + [common.path_within_checkout(_SERVICE_IMPL_JAVA)]
    common.run_cmd(cmd)

    # Create META-INF/services entries for @ServiceImpl (as compile_java.py
    # does).
    services = {}
    for path in sources:
        data = pathlib.Path(path).read_text(encoding='utf-8')
        m = re.search(r'@ServiceImpl\((\w+)\.class\)', data)
        if not m:
            continue
        iface = m.group(1)
        iface_fqn = re.search(r'^import ([\w.]+\.' + iface + r');', data,
                              re.MULTILINE).group(1)
        package = re.search(r'^package ([\w.]+);', data, re.MULTILINE).group(1)
        impl = package + '.' + os.path.basename(path)[:-len('.java')]
        services.setdefault(iface_fqn, []).append(impl)

    with zipfile.ZipFile(output_jar, 'w') as z:
        for p in sorted(pathlib.Path(classes_dir).glob('**/*.class')):
            # ServiceImpl is a build-time-only annotation.
            if p.name == 'ServiceImpl.class':
                continue
            z.write(str(p), p.relative_to(classes_dir).as_posix())
        for iface, impls in sorted(services.items()):
            z.writestr(
                'META-INF/services/' + iface,
                ''.join(x + '\n' for x in sorted(impls)),
            )


def _error_prone_args(xep_flags, extra_args):
    """Returns javac args similar to those used by errorprone.py."""
    return [
        '-XDcompilePolicy=simple',
        '-XDshould-stop.ifError=FLOW',
        '-XDshould-stop.ifNoError=FLOW',
        '-XDcrFastClassPath',
        '-proc:none',
        ' '.join(['-Xplugin:ErrorProne', '-XepAllErrorsAsWarnings'] +
                 xep_flags),
    ] + extra_args


def _build_native_image(error_prone_jar, nullaway_jar, plugin_jar,
                        output_path):
    work_dir = os.path.abspath('native_image_inputs')
    os.makedirs(work_dir)
    graal_home = graalvm.ensure_graalvm()
    launcher_classes_dir = os.path.join(work_dir, 'launcher_classes')
    javac_launcher.compile_launcher(
        os.path.join(graal_home, 'bin', 'javac'),
        launcher_classes_dir,
    )
    sample_java = os.path.join(work_dir, 'Sample.java')
    pathlib.Path(sample_java).write_text(_SAMPLE_JAVA, encoding='utf-8')
    sample_srcjar = os.path.join(work_dir, 'sample.srcjar')
    with zipfile.ZipFile(sample_srcjar, 'w') as z:
        z.write(sample_java, 'org/chromium/sample/Sample.java')
    # Error Prone finds NullAway & Chromium's checks via ServiceLoader on the
    # -processorpath (as is done by errorprone.py). NullAway's jar also contains
    # the jspecify annotations.
    processorpath = os.pathsep.join([nullaway_jar, plugin_jar])
    common_args = ['-processorpath', processorpath, '-cp', nullaway_jar]
    # NullAway fails to initialize unless either OnlyNullMarked or
    # AnnotatedPackages is set.
    nullaway_flags = [
        '-XepOpt:NullAway:OnlyNullMarked=true',
        '-XepOpt:NullAway:JSpecifyMode=true',
    ]

    # Compiling javac's sources (with NullAway enabled for them) is used as a
    # representative workload for profile-guided optimizations.
    pgo_src_dir = os.path.join(work_dir, 'pgo_src')
    # javac's sources are not @NullMarked, so use AnnotatedPackages to have
    # NullAway check them.
    pgo_nullaway_flags = [
        '-XepOpt:NullAway:AnnotatedPackages=com.sun.tools.javac',
        '-XepOpt:NullAway:JSpecifyMode=true',
        # NullAway crashes on this class (NPE in
        # CheckIdenticalNullabilityVisitor), which aborts compilation of the
        # remaining sources.
        '-XepOpt:NullAway:ExcludedClasses=com.sun.tools.javac.comp.Infer',
    ]

    def pgo_args(out_dir):
        return [
            '-d',
            os.path.join(work_dir, out_dir),
            '--module-source-path',
            pgo_src_dir,
            '--module',
            'jdk.compiler',
        ]

    graalvm.extract_jdk_sources(pgo_src_dir,
                                prefix=('jdk.compiler/', 'java.compiler/'),
                                recursive=True)

    graalvm.build_native_image(
        error_prone_jar,
        output_path,
        main_class='JavacLauncher',
        extra_cp=[launcher_classes_dir, nullaway_jar, plugin_jar],
        add_exports=_JAVAC_EXPORTS,
        add_opens=_JAVAC_OPENS,
        # Enable all checks so that they are all traced.
        tracing_args_list=[
            _error_prone_args(
                ['-XepAllDisabledChecksAsWarnings'] + nullaway_flags,
                [
                    '-XDcrClassPathUsageOut=' +
                    os.path.join(work_dir, 'trace.usage.txt'),
                ] + common_args + ['--release', '25', sample_srcjar],
            ),
            _error_prone_args(
                [
                    '-XepAllDisabledChecksAsWarnings',
                    # Crashes when compiling javac's sources.
                    '-Xep:UnnecessaryDefaultInEnumSwitch:OFF',
                ] + pgo_nullaway_flags,
                common_args + pgo_args('trace_pgo_out'),
            ),
        ],
        pgo_args_list=[
            _error_prone_args(pgo_nullaway_flags,
                              common_args + pgo_args('pgo_out')),
        ],
        extra_native_image_args=[
            # Required to read lib/modules (for --release).
            '-H:+UnlockExperimentalVMOptions',
            '-H:+AllowJRTFileSystem',
            # org.safere.Pattern's <clinit> calls MutableCallSite.setTarget(),
            # which is not supported at runtime.
            '--initialize-at-build-time=org.safere',
        ],
        # Ensure the workloads run to completion (e.g. NullAway does not
        # crash part way through).
        check_workloads=True,
    )

    # Ensure that Chromium's checks and NullAway are both active (both loose
    # files and positional .srcjar inputs).
    for extra in (
        ['-d', os.path.join(work_dir, 'smoke_out'), sample_java],
        [sample_srcjar],
    ):
        output = common.run_cmd(
            [output_path, '-Djava.home=' + graal_home] +
            _error_prone_args(
                nullaway_flags,
                common_args + ['--release', '25'] + extra,
            ),
            check=False,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            universal_newlines=True,
        ).stdout
        for check in ('[NoStreams]', '[NullAway]'):
            if check not in output:
                raise RuntimeError(
                    f'error_prone smoke test ({extra}) did not report '
                    f'{check}:\n{output}')

    javac_launcher.smoke_test(
        [output_path, '-Djava.home=' + graal_home, '--release', '25'],
        work_dir,
    )


def _post_process(src_jar_path, dst_jar_path):
    output_dir = os.path.dirname(dst_jar_path)
    shutil.move(src_jar_path, dst_jar_path)

    # The version is also looked up by _version_strings(). If a snapshot is
    # published in between, the package will be rebuilt by the next 3pp run.
    nullaway_version = _nullaway_version()
    nullaway_src_jar = maven.build_jar_with_dependencies(
        _NULLAWAY_MAVEN_URL,
        _NULLAWAY_PACKAGE,
        nullaway_version,
        work_dir='nullaway_build',
    )
    nullaway_jar = os.path.join(output_dir, 'nullaway.jar')
    # Remove classes that already exist within error_prone_core.jar.
    _filter_jar(nullaway_src_jar, nullaway_jar,
                lambda name: name.startswith('com/google'))
    pathlib.Path(output_dir,
                 'NULLAWAY_VERSION').write_text(nullaway_version + '\n',
                                                encoding='utf-8')

    test_helpers_src_jar = maven.build_jar_with_dependencies(
        maven.APACHE_MAVEN_URL,
        _TEST_HELPERS_PACKAGE,
        _error_prone_version(dst_jar_path),
        work_dir='test_helpers_build',
        exclusions=_TEST_HELPERS_EXCLUSIONS,
    )
    with zipfile.ZipFile(dst_jar_path) as core_z:
        skip_entries = set(core_z.namelist()) - {'META-INF/MANIFEST.MF'}
    test_helpers_jar = os.path.join(output_dir, 'error_prone_test_helpers.jar')
    # Strip entries already bundled in error_prone_core.jar (keeping this jar's
    # manifest) so the two jars do not shadow each other on the classpath.
    _filter_jar(
        test_helpers_src_jar,
        test_helpers_jar,
        lambda name: name in skip_entries,
    )

    plugin_jar = os.path.abspath('errorprone_plugin.jar')
    _build_plugin_jar([dst_jar_path, nullaway_jar], plugin_jar)

    _build_native_image(
        dst_jar_path,
        nullaway_jar,
        plugin_jar,
        os.path.join(output_dir, 'error_prone'),
    )


def _nullaway_version():
    return maven.latest_snapshot_version(_NULLAWAY_MAVEN_URL, _NULLAWAY_PACKAGE)


def _version_strings():
    # Rebuild when either NullAway or GraalVM change.
    return [_nullaway_version()] + graalvm.version_strings()


maven.main(
    package='com.google.errorprone:error_prone_core',
    maven_url=maven.APACHE_MAVEN_URL,
    post_process_func=_post_process,
    runtime_deps=[
        '//' + _PLUGIN_DIR,
        '//' + _SERVICE_IMPL_JAVA,
        '//' + _LAUNCHER_DIR,
    ],
    version_deps=[
        '//' + _PLUGIN_DIR,
        '//' + _SERVICE_IMPL_JAVA,
        '//' + _LAUNCHER_DIR,
    ],
    version_strings_func=_version_strings,
)
