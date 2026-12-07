// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startURL(
      'resources/manifest-share-target.html',
      'Tests that Page.getAppManifest returns the share target fields.');

  const {result} = await dp.Page.getAppManifest();
  testRunner.log(result.errors, 'Manifest errors: ');
  testRunner.log(result.manifest.shareTarget, 'Share target: ');
  testRunner.completeTest();
})
