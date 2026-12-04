// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startBlank(
      'Tests that console.memory returns fresh instance/samples.');

  const memoryResult = await dp.Runtime.evaluate({
    expression: 'console.memory',
    includeCommandLineAPI: true,
  });
  testRunner.log(memoryResult.result);

  const equalityResult = await dp.Runtime.evaluate({
    expression: 'console.memory === console.memory',
    includeCommandLineAPI: true,
  });
  testRunner.log(equalityResult.result);

  testRunner.completeTest();
})
