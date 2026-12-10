// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, dp} = await testRunner.startURL(
      'resources/manifest-share-target.html',
      'Tests that Page.getAppManifest returns the share target fields.');

  const {result} = await dp.Page.getAppManifest();
  testRunner.log(result.errors, 'Manifest errors: ');
  testRunner.log(result.manifest.shareTarget, 'Share target: ');

  testRunner.log('\nWith files:');
  await page.navigate('resources/manifest-share-target-with-files.html');
  const {result: filesResult} = await dp.Page.getAppManifest();
  testRunner.log(filesResult.errors, 'Manifest errors: ');
  testRunner.log(filesResult.manifest.shareTarget, 'Share target: ');
  testRunner.completeTest();
})
