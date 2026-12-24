# Web Bluetooth Fuzzer

The canonical source lives in
[chromium/src](https://source.chromium.org/chromium/chromium/src/+/main:third_party/blink/renderer/modules/bluetooth/testing/clusterfuzz/).

The Web Bluetooth Fuzzer generates test pages that can be run as web tests.
These pages consist of a sequence of calls to the
[Web Bluetooth API](https://source.chromium.org/chromium/chromium/src/+/main:third_party/blink/renderer/modules/bluetooth/)
whose purpose is to stress test the API's implementation and catch any bugs
or regressions.

This document describes the overall design of the fuzzer.

[TOC]

## Overview
To generate test pages the fuzzer performs the following steps:

1. Generate a test page that consists of a series of random calls to the API
   with template parameters, calls to reload the page and calls to run garbage
   collection.
2. Replace the template parameters with random values.

These generated test pages can then be run as web tests in content_shell.

## ClusterFuzz
This fuzzer is designed to be run by ClusterFuzz and therefore takes three
arguments, `--no_of_files`, `--input_dir`, and `--output_dir`.

## Setup
This fuzzer depends on files in Chromium under:
* `//third_party/blink/web_tests/resources`
* `//third_party/blink/web_tests/external/wpt/resources`
* `//third_party/blink/web_tests/external/wpt/common`
* `//third_party/blink/web_tests/external/wpt/bluetooth/resources`
* `//third_party/blink/web_tests/wpt_internal/bluetooth/resources`
* `//third_party/wpt_tools/src/resources`
* `//testing/clusterfuzz/common`

From the Chromium source directory, `setup.py` copies those files into
`resources/` for local runs or packages a flat archive for ClusterFuzz (with
`fuzz_main_run.py` at the archive root, `resources/` bundled alongside it, and
`.gitignore`, `PRESUBMIT.py`, `setup.py`, `fuzz_integration_test.py`,
`__pycache__/`, `*.pyc`, and any previous archive excluded):

```sh
# Copy required files into resources/ for running locally.
python3 setup.py -l

# Copy required files and create web_bluetooth_fuzzer.zip.
python3 setup.py -c
```

Packaged copies already include `resources/` and omit `setup.py` and
`fuzz_integration_test.py`. Because `web_bluetooth_fuzzer.zip` is flat, it can
be uploaded directly to ClusterFuzz with `executable_path` set to
`fuzz_main_run.py`.

To update the fuzzer's copy in clusterfuzz-data:

```sh
python3 setup.py -c
tmp=$(mktemp -d)
unzip -q web_bluetooth_fuzzer.zip -d "$tmp"
rsync -a --delete --exclude=/clusterfuzz_config/ "$tmp/" "<path/to/clusterfuzz-data>/fuzzers/ortuno_web_bluetooth_fuzzer/"
rm -rf "$tmp"
```
