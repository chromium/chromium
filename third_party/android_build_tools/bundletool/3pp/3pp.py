#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Packages bundletool.jar along with a GraalVM native-image of it."""

import json
import os
import pathlib
import random
import shutil
import sys
import zipfile

_THIS_DIR = pathlib.Path(__file__).resolve().parent
_SRC_ROOT = next(p for p in _THIS_DIR.parents
                 if (p / 'build' / '3pp_common').is_dir())
sys.path.insert(1, str(_SRC_ROOT / 'build' / '3pp_common'))
import common
import fetch_github_release
import graalvm

_PROJECT = 'google/bundletool'
_ARTIFACT_REGEX = r'bundletool-all.*\.jar$'

# Used only to create inputs for tracing and PGO workloads.
_AAPT2_URL = (
    'https://dl.google.com/dl/android/maven2/com/android/tools/build/aapt2/'
    '{0}/aapt2-{0}-linux.jar').format('9.5.0-16666295')
_PLATFORM_URL = 'https://dl.google.com/android/repository/platform-36_r02.zip'

_MANIFEST_TEMPLATE = """\
<manifest xmlns:android="http://schemas.android.com/apk/res/android"
    xmlns:dist="http://schemas.android.com/apk/distribution"
    package="org.chromium.bundletool.pgo"
    {split_attr}>
  {dist_module}
  <application android:hasCode="true" {app_attrs}>
    {components}
  </application>
</manifest>
"""

_FEATURE_DIST_MODULE = """\
<dist:module>
    <dist:delivery><dist:install-time/></dist:delivery>
    <dist:fusing dist:include="true"/>
  </dist:module>"""

_LOCALES = ['de', 'fr', 'hi', 'ja']
_NUM_STRINGS = 2000
_NUM_DEX = 3
_LIB_SIZE = 8 << 20

_ROTATION_METADATA_KEY = (
    'com.google.play.apps.signing/RotationConfig.textproto')


def _gen_keystore(keytool, path):
    common.run_cmd([
        keytool,
        '-genkeypair',
        '-keystore',
        path,
        '-storetype',
        'PKCS12',
        '-storepass',
        'password',
        '-keypass',
        'password',
        '-alias',
        'key',
        '-keyalg',
        'RSA',
        '-keysize',
        '2048',
        '-sigalg',
        'SHA256withRSA',
        '-dname',
        'CN=Chromium',
        '-validity',
        '1',
    ])


def _fetch_aapt2(work_dir):
    jar_path = work_dir / 'aapt2.jar'
    common.download_file(_AAPT2_URL, str(jar_path))
    with zipfile.ZipFile(jar_path) as z:
        z.extract('aapt2', str(work_dir))
    aapt2 = work_dir / 'aapt2'
    aapt2.chmod(0o755)
    return str(aapt2)


def _fetch_android_jar(work_dir):
    zip_path = work_dir / 'platform.zip'
    common.download_file(_PLATFORM_URL, str(zip_path))
    with zipfile.ZipFile(zip_path) as z:
        name = next(n for n in z.namelist() if n.endswith('/android.jar'))
        dest = work_dir / 'android.jar'
        dest.write_bytes(z.read(name))
    return str(dest)


_LOW_NIBBLE_TABLE = bytes(i & 0xf for i in range(256))


def _semi_compressible_bytes(rng, size):
    # Like native libraries and dex files, compresses to roughly half its size.
    data = rng.getrandbits(size * 8).to_bytes(size, 'little')
    return data.translate(_LOW_NIBBLE_TABLE)


def _write_resources(res_dir, prefix, rng):
    """Writes resources that bundletool splits by language and density."""
    for suffix in [''] + ['-' + l for l in _LOCALES]:
        d = res_dir / ('values' + suffix)
        d.mkdir(parents=True)
        lines = ['<resources>']
        for i in range(_NUM_STRINGS):
            text = ' '.join('w%d' % rng.randrange(10000) for _ in range(6))
            lines.append('<string name="%sstr%d">%s%s</string>' %
                         (prefix, i, text, suffix))
        lines.append('</resources>')
        (d / 'strings.xml').write_text('\n'.join(lines), encoding='utf-8')
    for density in ('', '-hdpi', '-xhdpi', '-xxhdpi'):
        d = res_dir / ('drawable' + density)
        d.mkdir(parents=True)
        for i in range(_NUM_STRINGS // 10):
            (d / ('%sshape%d.xml' % (prefix, i))).write_text(
                '<shape xmlns:android="http://schemas.android.com/apk/res/'
                'android"><size android:width="%ddp" android:height="1dp"/>'
                '</shape>' % (i + 1),
                encoding='utf-8',
            )
    layout_dir = res_dir / 'layout'
    layout_dir.mkdir()
    for i in range(_NUM_STRINGS // 10):
        (layout_dir / ('%slayout%d.xml' % (prefix, i))).write_text(
            '<TextView xmlns:android="http://schemas.android.com/apk/res/'
            'android" android:layout_width="match_parent" '
            'android:layout_height="wrap_content" '
            'android:text="@string/{0}str{1}" '
            'android:background="@drawable/{0}shape{1}"/>'.format(prefix, i),
            encoding='utf-8',
        )


def _create_module(aapt2, android_jar, work_dir, name, rng):
    """Creates a bundle module .zip like create_app_bundle.py's inputs."""
    module_dir = work_dir / name
    res_dir = module_dir / 'res'
    res_dir.mkdir(parents=True)
    is_base = name == 'base'
    _write_resources(res_dir, '' if is_base else name + '_', rng)

    components = '\n'.join('<activity android:name="org.chromium.Activity%d%s" '
                           'android:exported="false"/>' % (i, name)
                           for i in range(20))
    if is_base:
        components += ('<service android:name="org.chromium.Service" '
                       'android:isolatedProcess="true" '
                       'android:exported="false"/>')
    manifest = module_dir / 'AndroidManifest.xml'
    manifest.write_text(
        _MANIFEST_TEMPLATE.format(
            split_attr='' if is_base else 'split="%s"' % name,
            dist_module='' if is_base else _FEATURE_DIST_MODULE,
            app_attrs=('android:label="@string/str0"' if is_base else ''),
            components=components,
        ),
        encoding='utf-8',
    )

    compiled = module_dir / 'compiled.zip'
    common.run_cmd(
        [aapt2, 'compile', '--dir',
         str(res_dir), '-o',
         str(compiled)])
    proto_apk = module_dir / 'proto.ap_'
    link_cmd = [
        aapt2,
        'link',
        '--proto-format',
        '-I',
        android_jar,
        '--manifest',
        str(manifest),
        '--min-sdk-version',
        '29',
        '--target-sdk-version',
        '36',
        '--version-code',
        '1',
        '--version-name',
        '1.0',
        '-o',
        str(proto_apk),
        str(compiled),
    ]
    if not is_base:
        link_cmd += ['--package-id', '0x7e', '--allow-reserved-package-id']
    common.run_cmd(link_cmd)

    module_zip = work_dir / (name + '.zip')
    with zipfile.ZipFile(proto_apk) as src, \
            zipfile.ZipFile(module_zip, 'w', zipfile.ZIP_DEFLATED) as dst:
        for info in src.infolist():
            data = src.read(info)
            if info.filename == 'AndroidManifest.xml':
                dst.writestr('manifest/AndroidManifest.xml', data)
            else:
                dst.writestr(info.filename, data)
        for i in range(_NUM_DEX):
            dex_name = 'classes%s.dex' % (i + 1 if i else '')
            dst.writestr('dex/' + dex_name,
                         b'dex\n035\0' + _semi_compressible_bytes(rng, 1 << 20))
        for abi in ('arm64-v8a', 'x86_64'):
            dst.writestr('lib/%s/lib%s.so' % (abi, name),
                         _semi_compressible_bytes(rng, _LIB_SIZE))
        for i in range(20):
            dst.writestr('assets/%s_asset%d.dat' % (name, i),
                         _semi_compressible_bytes(rng, 20000))
        if is_base:
            # Language-targeted assets, as in build/config/android/rules.gni.
            for locale in _LOCALES:
                dst.writestr('assets/locales#lang_%s/%s.pak' % (locale, locale),
                             _semi_compressible_bytes(rng, 50000))
            dst.writestr('root/META-INF/version.txt', b'1.0')
    return str(module_zip)


def _bundle_config_json(path):
    # Matches _GenerateBundleConfigJson() in create_app_bundle.py.
    data = {
        'optimizations': {
            'resourceOptimizations': {
                'collapsedResourceNames': {
                    'deduplicateResourceEntries': True,
                },
                'sparseEncoding': 'VARIANT_FOR_SDK_32',
            },
            'splitsConfig': {
                'splitDimension': [{
                    'value': v,
                    'negate': False
                } for v in ('ABI', 'SCREEN_DENSITY', 'LANGUAGE')],
            },
            'uncompressNativeLibraries': {
                'enabled': True,
                'alignment': 'PAGE_ALIGNMENT_16K',
            },
            'uncompressDexFiles': {
                'enabled': True,
            },
            'inject_min_sdk': True,
        },
        'compression': {
            'uncompressedGlob': [
                '**.pak',
                'assets/locales#lang_*/*.pak',
                'classesX.dex',
            ],
        },
    }
    pathlib.Path(path).write_text(json.dumps(data), encoding='utf-8')


def _create_workloads(work_dir):
    """Returns (tracing_args_list, pgo_args_list)."""
    shutil.rmtree(work_dir, ignore_errors=True)
    work_dir.mkdir()
    rng = random.Random(0)
    aapt2 = _fetch_aapt2(work_dir)
    android_jar = _fetch_android_jar(work_dir)
    keytool = os.path.join(graalvm.ensure_graalvm(), 'bin', 'keytool')
    keystore = str(work_dir / 'test.p12')
    _gen_keystore(keytool, keystore)

    modules = [
        _create_module(aapt2, android_jar, work_dir, name, rng)
        for name in ('base', 'feature')
    ]
    config = str(work_dir / 'bundle.BundleConfig.pb.json')
    _bundle_config_json(config)
    rotation_config = work_dir / 'rotation.textproto'
    rotation_config.write_text('rotation_min_sdk_version: 34\n',
                               encoding='utf-8')
    device_spec = work_dir / 'device.json'
    device_spec.write_text(
        json.dumps({
            'sdkVersion': 29,
            'screenDensity': 1000,
            'supportedLocales': ['en', 'hi'],
            'supportedAbis': ['arm64-v8a'],
        }),
        encoding='utf-8',
    )
    aab = str(work_dir / 'out.aab')

    def build_apks_args(name, *extra_args):
        return [
            'build-apks',
            '--aapt2=' + aapt2,
            '--output=' + str(work_dir / (name + '.apks')),
            '--ks=' + keystore,
            '--ks-pass=pass:password',
            '--ks-key-alias=key',
            '--overwrite',
            '--bundle=' + aab,
        ] + list(extra_args)

    build_bundle_args = [
        'build-bundle',
        '--modules=' + ','.join(modules),
        '--output=' + aab,
        '--config=' + config,
        '--metadata-file=%s:%s' % (_ROTATION_METADATA_KEY, rotation_config),
        '--overwrite',
    ]
    # build-apks is not included since //build/android uses the JVM for it.
    pgo_args_list = [
        build_bundle_args,
        ['dump', 'manifest', '--bundle', aab],
    ]
    # Commands used by //build/android (create_app_bundle.py,
    # app_bundle_utils.py, apk_operations.py).
    tracing_args_list = pgo_args_list + [
        ['validate', '--bundle=' + aab],
        ['version'],
        ['dump', 'manifest', '--bundle', aab, '--module', 'feature'],
        build_apks_args('default'),
        build_apks_args('local', '--local-testing'),
        build_apks_args('universal', '--mode=universal'),
        build_apks_args('system', '--mode=system',
                        '--system-apk-options=UNCOMPRESSED_NATIVE_LIBRARIES',
                        '--device-spec=' + str(device_spec)),
        build_apks_args('system_apks', '--optimize-for=device_tier'),
        build_apks_args('minimal', '--device-spec=' + str(device_spec),
                        '--enable-sparse-encoding'),
        # Last, since it overwrites out.aab.
        build_bundle_args + ['--uncompressed=true'],
    ]
    return tracing_args_list, pgo_args_list


def do_latest():
    return fetch_github_release.latest_release(_PROJECT,
                                               artifact_regex=_ARTIFACT_REGEX)


def do_install(args):
    jar_path = os.path.join(args.output_prefix, 'bundletool.jar')
    fetch_github_release.download_artifact(_PROJECT,
                                           args.version,
                                           jar_path,
                                           artifact_regex=_ARTIFACT_REGEX)

    work_dir = pathlib.Path('workloads').resolve()
    tracing_args_list, pgo_args_list = _create_workloads(work_dir)
    binary_path = os.path.join(args.output_prefix, 'bundletool')
    graalvm.build_native_image(
        jar_path,
        binary_path,
        tracing_args_list=tracing_args_list,
        pgo_args_list=pgo_args_list,
        check_workloads=True,
    )
    # Smoke test the final binary. //build/android runs build-apks on the JVM.
    for workload_args in tracing_args_list:
        if workload_args[0] != 'build-apks':
            common.run_cmd([binary_path] + workload_args)
    shutil.rmtree(work_dir)


def main():
    common.main(
        do_latest=do_latest,
        do_install=do_install,
        version_strings_func=graalvm.version_strings,
    )


if __name__ == '__main__':
    main()
