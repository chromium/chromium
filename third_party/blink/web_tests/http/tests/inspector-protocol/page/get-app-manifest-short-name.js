// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, dp} = await testRunner.startURL(
      'resources/manifest-short-name.html',
      'Tests that Page.getAppManifest includes the short name.');

  testRunner.log('\nWith short_name:');
  const {result: shortNameResult} = await dp.Page.getAppManifest();
  testRunner.log(shortNameResult.errors, 'Manifest errors: ');
  testRunner.log(`Name: ${shortNameResult.manifest.name}`);
  testRunner.log(`Short name: ${shortNameResult.manifest.shortName}`);

  testRunner.log('\nWithout short_name:');
  await page.navigate('resources/manifest-no-short-name.html');
  const {result: noShortNameResult} = await dp.Page.getAppManifest();
  testRunner.log(noShortNameResult.errors, 'Manifest errors: ');
  testRunner.log(`Name: ${noShortNameResult.manifest.name}`);
  testRunner.log(
      `"shortName" in manifest: ${'shortName' in noShortNameResult.manifest}`);
  testRunner.completeTest();
})
