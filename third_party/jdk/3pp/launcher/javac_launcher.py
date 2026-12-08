# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Custom javac launcher implementing -XDcrFastClassPath and direct JAR I/O.

Compiles //third_party/jdk/3pp/launcher/*.java for Chromium's
jdk-tools-graalvm, error_prone, and lib/javac_launcher.jar, and provides smoke
tests covering -XDcrFastClassPath, -XDcrClassPathUsageOut, positional .srcjar
inputs, -XDcrClassOutputJar, and glob/filtered-jar output.
"""

import os
import pathlib
import subprocess
import zipfile

import common

_THIS_DIR = pathlib.Path(__file__).resolve().parent

JAVAC_EXPORTS = [
    'jdk.compiler/com.sun.tools.javac.file',
    'jdk.compiler/com.sun.tools.javac.main',
    'jdk.compiler/com.sun.tools.javac.util',
]


def compile_launcher(javac_bin, output_dir):
    """Compiles //third_party/jdk/3pp/launcher/*.java into |output_dir|."""
    java_files = sorted(str(p) for p in _THIS_DIR.glob('*.java'))
    if not java_files:
        raise RuntimeError(f'No .java files found in {_THIS_DIR}')
    os.makedirs(output_dir, exist_ok=True)
    cmd = [javac_bin]
    cmd += ['--add-exports=' + exp + '=ALL-UNNAMED' for exp in JAVAC_EXPORTS]
    cmd += ['-d', output_dir] + java_files
    common.run_cmd(cmd)


def smoke_test(javac_cmd, work_dir, env=None):
    """Verifies JavacLauncher flags, positional .srcjar inputs, and JAR output."""
    test_dir = os.path.join(work_dir, 'javac_launcher_test')
    os.makedirs(test_dir, exist_ok=True)
    out_dir = os.path.join(test_dir, 'out')

    def write_src(rel_path, content):
        path = os.path.join(test_dir, rel_path)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        pathlib.Path(path).write_text(content, encoding='utf-8')
        return path

    def make_jar(rel_path, files=(), texts=(), compression=zipfile.ZIP_STORED):
        jar_path = os.path.join(test_dir, rel_path)
        os.makedirs(os.path.dirname(jar_path), exist_ok=True)
        with zipfile.ZipFile(jar_path, 'w', compression=compression) as z:
            for src_path, arcname in files:
                z.write(src_path, arcname)
            for arcname, text in texts:
                z.writestr(arcname, text)
        return jar_path

    def run(args, expect_fail=None):
        res = common.run_cmd(
            list(javac_cmd) + args,
            check=False,
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            universal_newlines=True,
            errors='replace',
        )
        if expect_fail is not None:
            if res.returncode == 0:
                raise RuntimeError(expect_fail)
        elif res.returncode != 0:
            raise RuntimeError(
                f'Smoke test javac failed (exit {res.returncode}):\n'
                f'{res.stdout}'
            )
        return res

    def run_lazy(cp, src, expect_fail=None, extra_args=()):
        cp_str = os.pathsep.join(cp) if isinstance(cp, (list, tuple)) else cp
        srcs = list(src) if isinstance(src, (list, tuple)) else [src]
        return run(
            ['-XDcrFastClassPath']
            + list(extra_args)
            + ['-cp', cp_str, '-d', out_dir]
            + srcs,
            expect_fail=expect_fail,
        )

    # 1. Manifest Class-Path expansion (default vs -XDcrFastClassPath vs
    #    -XDcrFastClassPath=false override) with a DEFLATED dep.jar and a
    #    STORED wrapper.jar.
    dep_src = write_src('Dep.java', 'public class Dep {}\n')
    dep_classes = os.path.join(test_dir, 'dep_classes')
    run(['-d', dep_classes, dep_src])
    dep_class = os.path.join(dep_classes, 'Dep.class')

    dep_jar = make_jar(
        'dep.jar',
        files=[(dep_class, 'Dep.class')],
        compression=zipfile.ZIP_DEFLATED,
    )
    wrapper_jar = make_jar(
        'wrapper.jar',
        texts=[
            (
                'META-INF/MANIFEST.MF',
                'Manifest-Version: 1.0\nClass-Path: dep.jar\n\n',
            )
        ],
    )
    use_dep = write_src('UseDep.java', 'public class UseDep { Dep d; }\n')

    run(['-cp', wrapper_jar, '-d', out_dir, use_dep])
    run(
        [
            '-XDcrFastClassPath',
            '-XDcrFastClassPath=false',
            '-cp',
            wrapper_jar,
            '-d',
            out_dir,
            use_dep,
        ]
    )
    run_lazy(
        wrapper_jar,
        use_dep,
        expect_fail=('Expected -XDcrFastClassPath to skip manifest Class-Path'),
    )
    run_lazy([wrapper_jar, dep_jar], use_dep)

    # 2. Multi-Release JAR fallback: META-INF/versions/25/mr/Api.class adds
    #    v25(), which must be visible under --release 25.
    mr_base_src = write_src(
        'mr_base/mr/Api.java', 'package mr; public class Api {}\n'
    )
    mr_v25_src = write_src(
        'mr_v25/mr/Api.java',
        'package mr;\n'
        'public class Api { public static int v25() { return 25; } }\n',
    )
    mr_base_out = os.path.join(test_dir, 'mr_base_out')
    mr_v25_out = os.path.join(test_dir, 'mr_v25_out')
    run(['-d', mr_base_out, mr_base_src])
    run(['-d', mr_v25_out, mr_v25_src])
    mr_base_cls = os.path.join(mr_base_out, 'mr', 'Api.class')
    mr_v25_cls = os.path.join(mr_v25_out, 'mr', 'Api.class')

    mr_jar = make_jar(
        'mr.jar',
        files=[
            (mr_base_cls, 'mr/Api.class'),
            (mr_v25_cls, 'META-INF/versions/25/mr/Api.class'),
        ],
        texts=[
            (
                'META-INF/MANIFEST.MF',
                'Manifest-Version: 1.0\nMulti-Release: true\n\n',
            )
        ],
        compression=zipfile.ZIP_DEFLATED,
    )
    use_mr = write_src(
        'UseMr.java', 'public class UseMr { int x = mr.Api.v25(); }\n'
    )
    run_lazy([dep_jar, mr_jar], use_mr)

    # 3. Classpath precedence between a directory and a lazy JAR.
    dir_src = write_src(
        'prec_dir_src/p/Val.java',
        'package p; public class Val { public static int X = 1; }\n',
    )
    jar_src = write_src(
        'prec_jar_src/p/Val.java',
        'package p; public class Val { public static String X = "s"; }\n',
    )
    prec_dir = os.path.join(test_dir, 'prec_dir')
    prec_jar_out = os.path.join(test_dir, 'prec_jar_out')
    run(['-d', prec_dir, dir_src])
    run(['-d', prec_jar_out, jar_src])
    prec_jar = make_jar(
        'prec.jar',
        files=[(os.path.join(prec_jar_out, 'p', 'Val.class'), 'p/Val.class')],
    )

    use_int = write_src(
        'UseInt.java', 'public class UseInt { int v = p.Val.X; }\n'
    )
    use_str = write_src(
        'UseStr.java', 'public class UseStr { String v = p.Val.X; }\n'
    )
    run_lazy([prec_dir, prec_jar], use_int)
    run_lazy([prec_jar, prec_dir], use_str)

    # 4. Symlinked directory, symlinked JAR, '..' traversal through a symlinked
    #    directory, and a symlinked .class inside a classpath directory.
    sym_parent = os.path.join(test_dir, 'sym_real', 'nested')
    os.makedirs(sym_parent, exist_ok=True)
    sym_link_dir = os.path.join(test_dir, 'sym_link_dir')
    os.symlink(sym_parent, sym_link_dir)
    sym_jar_target = make_jar(
        'sym_real/dep_target.jar', files=[(dep_class, 'Dep.class')]
    )
    sym_jar_link = os.path.join(test_dir, 'dep_link.jar')
    os.symlink(sym_jar_target, sym_jar_link)
    sym_dir_link = os.path.join(test_dir, 'prec_dir_link')
    os.symlink(prec_dir, sym_dir_link)
    # Test each symlinked JAR independently so neither can mask the other.
    run_lazy(os.path.join(sym_link_dir, '..', 'dep_target.jar'), use_dep)
    run_lazy(sym_jar_link, use_dep)
    run_lazy([sym_dir_link, prec_jar], use_int)

    sym_inner_dir = os.path.join(test_dir, 'sym_inner_dir')
    os.makedirs(os.path.join(sym_inner_dir, 'p'), exist_ok=True)
    os.symlink(
        os.path.join(prec_dir, 'p', 'Val.class'),
        os.path.join(sym_inner_dir, 'p', 'Val.class'),
    )
    run_lazy([sym_inner_dir, prec_jar], use_int)

    # 5. JAR with META-INF/versions/ entry but no MANIFEST.MF (like ijar jars)
    #    must stay on the fast path and ignore META-INF/versions/.
    no_mf_jar = make_jar(
        'no_mf.jar',
        files=[
            (mr_base_cls, 'mr/Api.class'),
            (mr_v25_cls, 'META-INF/versions/25/mr/Api.class'),
        ],
    )
    run_lazy(
        no_mf_jar,
        use_mr,
        expect_fail=(
            'Expected JAR without Multi-Release manifest to ignore '
            'META-INF/versions/'
        ),
    )

    # 6. Non-ASCII multi-segment package (guards UTF-8 byte vs char length in
    #    inferBinaryName). Compile with an equal-UTF-8-length ASCII package
    #    ('xxxxx' = 5 bytes == 'p\u00e4\u00e4'.encode('utf-8')) and patch the
    #    class bytes in the JAR so no non-ASCII paths touch the filesystem
    #    (safe under Python 3.6 + LC_ALL=C).
    u_src = write_src(
        'u_src/Api.java',
        'package xxxxx.a;\npublic class Api { public static int V = 7; }\n',
    )
    u_out = os.path.join(test_dir, 'u_out')
    run(['-encoding', 'UTF-8', '-d', u_out, u_src])
    u_bytes = pathlib.Path(u_out, 'xxxxx', 'a', 'Api.class').read_bytes()
    u_pkg_utf8 = 'p\u00e4\u00e4/a/Api'.encode('utf-8')
    assert len(u_pkg_utf8) == len(b'xxxxx/a/Api')
    patched_bytes = u_bytes.replace(b'xxxxx/a/Api', u_pkg_utf8)
    assert patched_bytes != u_bytes
    u_jar = make_jar(
        'unicode.jar',
        texts=[('p\u00e4\u00e4/a/Api.class', patched_bytes)],
    )
    use_u = write_src(
        'UseUnicode.java',
        'public class UseUnicode { int v = p\u00e4\u00e4.a.Api.V; }\n',
    )
    run(
        [
            '-encoding',
            'UTF-8',
            '-XDcrFastClassPath',
            '-cp',
            u_jar,
            '-d',
            out_dir,
            use_u,
        ]
    )

    # 7. Corrupt JAR on -classpath must fail compilation rather than be skipped.
    corrupt_jar = os.path.join(test_dir, 'corrupt.jar')
    pathlib.Path(corrupt_jar).write_bytes(b'not a zip file')
    run_lazy(
        [corrupt_jar, dep_jar],
        use_dep,
        expect_fail='Expected corrupt classpath JAR to fail compilation',
    )

    # 8. -XDcrClassPathUsageOut writes one line per used classpath JAR (both
    #    lazy IndexedJars and Multi-Release fallback JARs), omits used
    #    directories and unused/shadowed JARs, writes empty output when 0 JARs
    #    are used, and omits the file on failure or without -XDcrFastClassPath.
    usage_both = os.path.join(test_dir, 'both.usage.txt')
    run_lazy(
        [prec_dir, dep_jar, prec_jar, mr_jar],
        [use_dep, use_mr, use_int],
        extra_args=[f'-XDcrClassPathUsageOut={usage_both}'],
    )
    used_lines = (
        pathlib.Path(usage_both).read_text(encoding='utf-8').splitlines()
    )
    if used_lines != [dep_jar, mr_jar]:
        raise RuntimeError(
            f'Unexpected usage.txt lines: got {used_lines!r}, '
            f'expected {[dep_jar, mr_jar]!r}'
        )

    usage_empty = os.path.join(test_dir, 'empty.usage.txt')
    run_lazy(
        prec_jar,
        dep_src,
        extra_args=[f'-XDcrClassPathUsageOut={usage_empty}'],
    )
    if pathlib.Path(usage_empty).read_text(encoding='utf-8') != '':
        raise RuntimeError(
            'Expected empty usage.txt when no classpath JARs were read'
        )

    usage_disabled = os.path.join(test_dir, 'disabled.usage.txt')
    run(
        [
            f'-XDcrClassPathUsageOut={usage_disabled}',
            '-cp',
            dep_jar,
            '-d',
            out_dir,
            use_dep,
        ]
    )
    if os.path.exists(usage_disabled):
        raise RuntimeError(
            'Expected no usage.txt when -XDcrFastClassPath is not enabled'
        )

    usage_fail = os.path.join(test_dir, 'fail.usage.txt')
    run_lazy(
        prec_jar,
        use_dep,
        extra_args=[f'-XDcrClassPathUsageOut={usage_fail}'],
        expect_fail='Expected compilation with missing Dep to fail',
    )
    if os.path.exists(usage_fail):
        raise RuntimeError('Expected no usage.txt when compilation fails')

    # 9. FileChannelPool LRU eviction & re-open + parallel CEN scan (>=64 JARs).
    pool_count = 68
    pool_srcs = [
        write_src('pool_src/P0A.java', 'public class P0A { public static int V = 1; }\n'),
        write_src('pool_src/P0B.java', 'public class P0B { public static int V = 2; }\n'),
    ]
    for i in range(1, pool_count):
        pool_srcs.append(
            write_src(
                f'pool_src/P{i}.java',
                f'public class P{i} {{ public static int V = {i}; }}\n',
            )
        )
    pool_classes = os.path.join(test_dir, 'pool_classes')
    run(['-d', pool_classes] + pool_srcs)
    pool_jars = [
        make_jar(
            'pool_jars/p0.jar',
            files=[
                (os.path.join(pool_classes, 'P0A.class'), 'P0A.class'),
                (os.path.join(pool_classes, 'P0B.class'), 'P0B.class'),
            ],
        )
    ]
    for i in range(1, pool_count):
        pool_jars.append(
            make_jar(
                f'pool_jars/p{i}.jar',
                files=[(os.path.join(pool_classes, f'P{i}.class'), f'P{i}.class')],
            )
        )
    # Read p0.jar (P0A), then p1..p67 (evicting p0.jar), then p0.jar again (P0B).
    sum_expr = ' + '.join(
        ['P0A.V'] + [f'P{i}.V' for i in range(1, pool_count)] + ['P0B.V']
    )
    use_pool = write_src(
        'UsePool.java',
        f'public class UsePool {{ int v = {sum_expr}; }}\n',
    )
    pool_usage = os.path.join(test_dir, 'pool.usage.txt')
    run_lazy(
        pool_jars,
        use_pool,
        extra_args=[f'-XDcrClassPathUsageOut={pool_usage}'],
    )
    pool_used = (
        pathlib.Path(pool_usage).read_text(encoding='utf-8').splitlines()
    )
    if pool_used != pool_jars:
        if len(pool_used) != len(pool_jars):
            raise RuntimeError(
                f'Unexpected pool usage count: got {len(pool_used)}, '
                f'expected {len(pool_jars)}'
            )
        for idx, (got, exp) in enumerate(zip(pool_used, pool_jars)):
            if got != exp:
                raise RuntimeError(
                    f'Unexpected pool usage entry at index {idx}: '
                    f'got {got!r}, expected {exp!r}'
                )

    # 10. Positional .srcjar inputs read .java sources directly in memory
    #     (first srcjar wins on duplicates), -XDcrClassOutputJar writes .class
    #     files directly into a hermetic ZIP_STORED JAR without -d, and glob
    #     filter flags partition entries into main and filtered JARs.
    def assert_jar_entries(jar_path, expected):
        with zipfile.ZipFile(jar_path) as z:
            if z.namelist() != expected:
                raise RuntimeError(
                    f'Unexpected {os.path.basename(jar_path)} entries: '
                    f'{z.namelist()!r} (expected {expected!r})'
                )
    srcjar1 = make_jar(
        'src1.srcjar',
        texts=[
            (
                'sj/A.java',
                'package sj;\npublic class A { public static int V = 11; }\n',
            ),
            ('sj/README.txt', 'ignored non-java entry\n'),
        ],
    )
    # Duplicate sj/A.java in src2.srcjar must be ignored (first srcjar wins).
    srcjar2 = make_jar(
        'src2.srcjar',
        texts=[
            (
                'sj/A.java',
                'package sj;\npublic class A { public static String V = "x"; }\n',
            ),
            (
                'sj/B.java',
                'package sj;\npublic class B { public static int V = A.V + 1; }\n',
            ),
        ],
    )
    out_jar = os.path.join(test_dir, 'direct_out.jar')
    run(
        [
            '-XDcrFastClassPath',
            f'-XDcrClassOutputJar={out_jar}',
            srcjar1,
            srcjar2,
        ]
    )
    with zipfile.ZipFile(out_jar) as z:
        infos = z.infolist()
        names = [i.filename for i in infos]
        if names != ['sj/A.class', 'sj/B.class']:
            raise RuntimeError(f'Unexpected direct_out.jar entries: {names!r}')
        for info in infos:
            if info.compress_type != zipfile.ZIP_STORED:
                raise RuntimeError(f'Expected STORED entry in {out_jar}: {info}')
            if info.date_time != (2001, 1, 1, 0, 0, 0):
                raise RuntimeError(
                    f'Expected hermetic timestamp in {out_jar}: {info.date_time}'
                )

    # Verify direct_out.jar works on -classpath and with mixed loose + srcjar
    # passed via an @argfile response file.
    srcjar3 = make_jar(
        'src3.srcjar',
        texts=[
            (
                'sj/C.java',
                'package sj;\npublic class C { public static int V = 3; }\n',
            )
        ],
    )
    use_sj = write_src(
        'UseSj.java',
        'public class UseSj { int v = sj.B.V + sj.C.V; }\n',
    )
    mixed_rsp = write_src('mixed.rsp', f'{srcjar3} {use_sj}\n')
    out_jar2 = os.path.join(test_dir, 'direct_out2.jar')
    run(
        [
            '-XDcrFastClassPath',
            f'-XDcrClassOutputJar={out_jar2}',
            '-cp',
            out_jar,
            f'@{mixed_rsp}',
        ]
    )
    assert_jar_entries(out_jar2, ['UseSj.class', 'sj/C.class'])

    # Verify overwriting a pre-existing 0-byte JAR (as created by
    # action_helpers.atomic_output) and a pre-existing valid JAR (without
    # reading or retaining stale entries), standalone -XDcrClassOutputJar
    # without -XDcrFastClassPath (ensuring -XDcrClassPathUsageOut is a no-op
    # when !mFastClassPath), colon-separated ArgKind.REQUIRED options
    # (e.g. -proc:none) before a .srcjar, and space-separated ArgKind.REQUIRED
    # options (e.g. -cp) whose value ends in .srcjar (skipNext = true).
    uncompilable_srcjar = make_jar(
        'not_a_source.srcjar',
        texts=[('sj/Broken.java', 'this is not valid java syntax {{{')],
    )
    zero_jar = os.path.join(test_dir, 'zero_out.jar')
    with open(zero_jar, 'wb'):
        pass
    no_fast_cp_usage = os.path.join(test_dir, 'no_fast_cp.usage.txt')
    run(
        [
            f'-XDcrClassOutputJar={zero_jar}',
            f'-XDcrClassPathUsageOut={no_fast_cp_usage}',
            '-cp',
            uncompilable_srcjar,
            '-proc:none',
            srcjar3,
        ]
    )
    assert_jar_entries(zero_jar, ['sj/C.class'])
    if os.path.exists(no_fast_cp_usage):
        raise RuntimeError(
            'Expected no usage file when -XDcrFastClassPath is not enabled'
        )

    stale_jar = make_jar(
        'stale_out.jar',
        texts=[('stale/Old.class', 'stale'), ('module-info.class', 'bad')],
    )
    run(
        [
            f'-XDcrClassOutputJar={stale_jar}',
            srcjar3,
        ]
    )
    assert_jar_entries(stale_jar, ['sj/C.class'])

    # Invalid UTF-8 in a srcjar must fail under -encoding UTF-8.
    bad_utf8_srcjar = make_jar(
        'bad_utf8.srcjar',
        texts=[
            (
                'sj/BadUtf8.java',
                b'package sj;\npublic class BadUtf8 { String s = "\xff"; }\n',
            )
        ],
    )
    bad_utf8_out = os.path.join(test_dir, 'bad_utf8_out.jar')
    run(
        [
            '-encoding',
            'UTF-8',
            f'-XDcrClassOutputJar={bad_utf8_out}',
            bad_utf8_srcjar,
        ],
        expect_fail='Expected invalid UTF-8 in srcjar to fail under -encoding UTF-8',
    )
    if os.path.exists(bad_utf8_out):
        raise RuntimeError('Expected no output JAR on invalid UTF-8 failure')

    # Verify glob filtering (include/exclude globs + filteredJar +
    # filteredExcludeGlobs) matches fnmatch semantics (including * crossing /
    # and escaped $ in R$*.class).
    filter_srcjar = make_jar(
        'filter.srcjar',
        texts=[
            ('org/foo/Keep.java', 'package org.foo;\npublic class Keep {}\n'),
            (
                'org/foo/FooGEN_JNI.java',
                'package org.foo;\npublic class FooGEN_JNI {}\n',
            ),
            (
                'org/foo/R.java',
                'package org.foo;\npublic class R { public static class id {} }\n',
            ),
        ],
    )
    main_filtered = os.path.join(test_dir, 'main_filtered.jar')
    comp_filtered = os.path.join(test_dir, 'comp_filtered.jar')
    run(
        [
            '-XDcrFastClassPath',
            f'-XDcrClassOutputJar={main_filtered}',
            f'-XDcrClassOutputExcludeGlobs={os.pathsep.join(["*/*GEN_JNI.class", "*/R.class", "*/R$*.class"])}',
            f'-XDcrClassOutputFilteredJar={comp_filtered}',
            f'-XDcrClassOutputFilteredExcludeGlobs={os.pathsep.join(["*/R.class", "*/R$*.class"])}',
            filter_srcjar,
        ]
    )
    assert_jar_entries(main_filtered, ['org/foo/Keep.class'])
    assert_jar_entries(comp_filtered, ['org/foo/FooGEN_JNI.class'])

    # Verify include globs + filteredJar.
    inc_main = os.path.join(test_dir, 'inc_main.jar')
    inc_comp = os.path.join(test_dir, 'inc_comp.jar')
    run(
        [
            f'-XDcrClassOutputJar={inc_main}',
            '-XDcrClassOutputIncludeGlobs=*Keep.class',
            f'-XDcrClassOutputFilteredJar={inc_comp}',
            f'-XDcrClassOutputFilteredExcludeGlobs={os.pathsep.join(["*/R.class", "*/R$*.class"])}',
            filter_srcjar,
        ]
    )
    assert_jar_entries(inc_main, ['org/foo/Keep.class'])
    assert_jar_entries(inc_comp, ['org/foo/FooGEN_JNI.class'])

    # Missing srcjar and Java compile errors must fail and not write output JAR.
    fail_jar = os.path.join(test_dir, 'fail_out.jar')
    run(
        [
            f'-XDcrClassOutputJar={fail_jar}',
            os.path.join(test_dir, 'missing.srcjar'),
        ],
        expect_fail='Expected missing srcjar to fail compilation',
    )
    if os.path.exists(fail_jar):
        raise RuntimeError('Expected no output JAR when srcjar is missing')
    run(
        [
            f'-XDcrClassOutputJar={fail_jar}',
            use_dep,
        ],
        expect_fail='Expected compile error with missing Dep to fail',
    )
    if os.path.exists(fail_jar):
        raise RuntimeError('Expected no output JAR when compilation fails')
