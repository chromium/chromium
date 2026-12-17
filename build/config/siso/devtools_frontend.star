# -*- bazel-starlark -*-
# Copyright 2025 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Siso configuration for devtools-frontend."""

load("@builtin//lib/gn.star", "gn")
load("@builtin//path.star", "path")
load("@builtin//struct.star", "module")
load("./config.star", "config")
load("./platform.star", "platform")
load("./tsc.star", "tsc")

def __enabled(ctx):
    if "args.gn" in ctx.metadata:
        if gn.args(ctx).get("use_blink") == "false":
            return False
    return True

# TODO: crbug.com/1478909 - Specify typescript inputs in GN config.
def __filegroups(ctx):
    return {
        "third_party/devtools-frontend/src/node_modules/typescript:typescript": {
            "type": "glob",
            "includes": ["*"],
        },
        "third_party/devtools-frontend/src/node_modules:node_modules": {
            "type": "glob",
            "includes": ["*.cjs", "*.js", "*.json", "*.mjs", "*.ts"],
        },
    }

def __step_config(ctx, step_config):
    step_config["input_deps"].update({
        "third_party/devtools-frontend/src/scripts/build/esbuild.js": [
            "third_party/devtools-frontend/src/node_modules:node_modules",
        ],
        "third_party/devtools-frontend/src/scripts/build/generate_css_js_files.js": [
            "third_party/devtools-frontend/src/node_modules:node_modules",
        ],
        "third_party/devtools-frontend/src/scripts/build/optimize_images.js": [
            "third_party/devtools-frontend/src/node_modules:node_modules",
        ],
    })

    step_config["rules"].extend([
        {
            "name": "devtools-frontend/esbuild",
            "command_prefix": platform.python_bin + " ../../third_party/node/node.py ../../third_party/devtools-frontend/src/scripts/build/esbuild.js",
            "remote": config.get(ctx, "default-remote"),
            "timeout": "2m",
            "platform_ref": "large",
            "remote_command": platform.remote_python_bin,
        },
        {
            "name": "devtools-frontend/build/generate_css_js_files",
            "command_prefix": platform.python_bin + " ../../third_party/node/node.py ../../third_party/devtools-frontend/src/scripts/build/generate_css_js_files.js",
            "remote": config.get(ctx, "default-remote"),
            "output_local": True,
            "timeout": "2m",
            "remote_command": platform.remote_python_bin,
        },
        {
            "name": "devtools-frontend/build/optimize_images",
            "command_prefix": platform.python_bin + " ../../third_party/node/node.py ../../third_party/devtools-frontend/src/scripts/build/optimize_images.js",
            "remote": config.get(ctx, "default-remote"),
            "output_local": True,
            "timeout": "2m",
            "remote_command": platform.remote_python_bin,
        },
    ])
    return step_config

devtools_frontend = module(
    "devtools_frontend",
    enabled = __enabled,
    step_config = __step_config,
    handlers = {},
    filegroups = __filegroups,
)
