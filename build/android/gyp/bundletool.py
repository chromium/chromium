#!/usr/bin/env python3
# Copyright 2018 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Simple wrapper around the bundletool tool.

Bundletool is distributed as a versioned jar file. This script abstracts the
location and version of this jar file, as well as the JVM invokation."""

# Warning: Check if still being run as python2: https://crbug.com/1322618

import logging
import os
import sys

from util import build_utils

# Assume this is stored under build/android/gyp/
BUNDLETOOL_DIR = os.path.abspath(
    os.path.join(
        __file__,
        '..',
        '..',
        '..',
        '..',
        'third_party',
        'android_build_tools',
        'bundletool',
        'cipd',
    )
)

BUNDLETOOL_JAR_PATH = os.path.join(BUNDLETOOL_DIR, 'bundletool.jar')
# GraalVM native-image of bundletool.jar, built for linux-x64 only.
_BUNDLETOOL_BINARY_PATH = os.path.join(BUNDLETOOL_DIR, 'bundletool')


def _UseNativeImage(args):
    if not build_utils.IS_LINUX_X64 or not args:
        return False
    # Other commands may need reflection metadata that the native-image lacks
    # (it is built by tracing these).
    #
    # "build-apks" is faster on the JVM (Chrome.aab: 30s vs. 45s). Enabling SHA
    # intrinsics (-march=x86-64-v2 + -H:CPUFeatures), G1, and PGO gets the
    # native-image to 28s, but would then require a CPU feature check with a
    # JVM fallback.
    if args[0] == 'dump':
        return args[1:2] == ['manifest'] and not any(
            a.startswith('--xpath') for a in args
        )
    return args[0] in ('build-bundle', 'validate')


def BundleToolCmd(args, xmx='1G'):
    """Returns a command line that runs bundletool with the given args."""
    # The native-image avoids JVM startup (~280ms).
    if _UseNativeImage(args):
        cmd = [_BUNDLETOOL_BINARY_PATH, f'-Xmx{xmx}']
    else:
        cmd = build_utils.JavaCmd(xmx=xmx) + ['-jar', BUNDLETOOL_JAR_PATH]
    return cmd + args


def RunBundleTool(args, print_stdout=False):
    # ASAN builds failed with the default of 1GB (crbug.com/1120202).
    # Bug for bundletool: https://issuetracker.google.com/issues/165911616
    cmd = BundleToolCmd(args, xmx='4G')
    logging.debug(' '.join(cmd))
    return build_utils.CheckOutput(
        cmd,
        print_stdout=print_stdout,
        print_stderr=True,
        fail_on_output=False,
        stderr_filter=build_utils.FilterReflectiveAccessJavaWarnings,
    )


if __name__ == '__main__':
    RunBundleTool(sys.argv[1:], print_stdout=True)
