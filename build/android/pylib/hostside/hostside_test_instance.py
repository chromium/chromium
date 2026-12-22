# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os

from pylib.base import test_instance
from pylib.symbols import deobfuscator
from pylib.utils import test_filter


class HostsideTestInstance(test_instance.TestInstance):
    def __init__(self, args, _):
        super().__init__()
        self.suite = args.test_suite
        self.tradefed_executable = args.tradefed_executable or 'cts-tradefed'
        self.aapt_path = args.tradefed_aapt_path or ''
        self.adb_path = args.tradefed_adb_path or ''
        self.additional_apks = args.additional_apks
        self.use_webview_provider = args.use_webview_provider
        self._proguard_mapping_path = None
        if self.use_webview_provider:
            mapping_path = f'{self.use_webview_provider}.mapping'
            if os.path.exists(mapping_path):
                self._proguard_mapping_path = mapping_path
        self._deobfuscator = None
        self.max_tries = 1 if args.repeat else args.num_retries + 1
        self.test_filters = test_filter.InitializeFiltersFromArgs(args)
        self.external_shard_index = args.test_launcher_shard_index
        self.total_external_shards = args.test_launcher_total_shards

    # override
    def TestType(self):
        return 'hostside'

    # override
    def SetUp(self):
        if self._proguard_mapping_path:
            self._deobfuscator = deobfuscator.DeobfuscatorPool(
                self._proguard_mapping_path
            )

    def MaybeDeobfuscateLines(self, lines):
        if not self._deobfuscator:
            return lines
        return self._deobfuscator.TransformLines(lines)

    # override
    def TearDown(self):
        if self._deobfuscator:
            self._deobfuscator.Close()
            self._deobfuscator = None
