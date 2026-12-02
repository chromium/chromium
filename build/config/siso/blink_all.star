# -*- bazel-starlark -*-
# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Siso configuration for blink scripts."""

load("@builtin//runtime.star", "runtime")
load("@builtin//struct.star", "module")
load("./config.star", "config")
load("./gn_logs.star", "gn_logs")
load("./platform.star", "platform")

def __filegroups(ctx):
    return {}

__handlers = {
}

def __step_config(ctx, step_config):
    remote_run = config.get(ctx, "googlechrome")

    # crbug.com/461609630: Remote exec fails when blink enabled.
    if gn_logs.read(ctx).get("blink_enable_generated_code_formatting") == "true":
        remote_run = False

    step_config["rules"].extend([
        {
            "name": "blink/generate_bindings",
            "command_prefix": platform.python_bin + " obj/third_party/blink/renderer/bindings/scripts/generate_bindings.pyz",
            "remote": remote_run,
            "timeout": "2m",
            "platform_ref": "large",
            "remote_command": platform.remote_python_bin,  # only run on Linux worker even for CI Windows.
        },
    ])

    # TODO: Enable remote actions for Mac and Windows.
    if runtime.os == "linux":
        step_config["rules"].extend([
            {
                "name": "blink/run_with_pythonpath",
                "command_prefix": platform.python_bin + " ../../third_party/blink/renderer/build/scripts/run_with_pythonpath.py -I ../../third_party/blink/renderer/build/scripts -I ../../third_party -I ../../third_party/pyjson5/src -I ../../tools ../../third_party/blink/renderer/build/scripts/",
                "remote": remote_run,
                "timeout": "2m",
                # crbug.com/372628498:
                # chrome/test/fuzzing/renderer_fuzzing/ipc_fuzzing/generate_testcase.py
                # needs to read the generated .mojom files. But, the inputs are
                # not specified in the build graph correctly.
                "output_local": True,
                "remote_command": platform.remote_python_bin,
            },
            {
                "name": "blink/build_scripts",
                "command_prefix": platform.python_bin + " obj/third_party/blink/renderer/build/scripts/",
                "remote": remote_run,
                "timeout": "2m",
                "remote_command": platform.remote_python_bin,
            },
            {
                "name": "blink/build_web_idl_database",
                "command_prefix": platform.python_bin + " obj/third_party/blink/renderer/bindings/scripts/build_web_idl_database.pyz",
                "remote": remote_run,
                "timeout": "2m",
                "remote_command": platform.remote_python_bin,
            },
        ])
    return step_config

blink_all = module(
    "blink_all",
    filegroups = __filegroups,
    handlers = __handlers,
    step_config = __step_config,
)
