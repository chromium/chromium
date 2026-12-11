// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, dp} = await testRunner.startURL(
      'resources/manifest-dir.html',
      'Tests that Page.getAppManifest returns the text direction.');

  testRunner.log('With dir:');
  const {result: dirResult} = await dp.Page.getAppManifest();
  testRunner.log(dirResult.errors, 'Manifest errors: ');
  testRunner.log(`Direction: ${dirResult.manifest.dir}`);

  testRunner.log('\nWithout dir:');
  await page.navigate('resources/manifest-no-dir.html');
  const {result: noDirResult} = await dp.Page.getAppManifest();
  testRunner.log(noDirResult.errors, 'Manifest errors: ');
  testRunner.log(`Direction: ${noDirResult.manifest.dir}`);
  testRunner.completeTest();
})
