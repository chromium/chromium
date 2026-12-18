// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startURL(
      'resources/manifest-lang.html',
      'Tests that Page.getAppManifest returns the lang field.');

  async function logManifestLang(label) {
    const {result} = await dp.Page.getAppManifest();
    testRunner.log('\n' + label);
    testRunner.log(result.errors, 'Manifest errors: ');
    testRunner.log('Lang: ' + result.manifest.lang);
  }

  await logManifestLang('Valid lang:');

  await session.navigate(
      testRunner.url('resources/manifest-lang-missing.html'));
  await logManifestLang('Missing lang:');

  await session.navigate(
      testRunner.url('resources/manifest-lang-invalid.html'));
  await logManifestLang('Invalid lang:');

  testRunner.completeTest();
})
