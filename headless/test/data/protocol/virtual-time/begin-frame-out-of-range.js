// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startWithFrameControl(
      'Tests that beginFrame rejects frameTimeTicks and interval values ' +
      'that do not fit into a base::TimeTicks or base::TimeDelta.');

  async function beginFrame(params) {
    const response = await dp.HeadlessExperimental.beginFrame(params);
    testRunner.log(
        `beginFrame(${JSON.stringify(params)}): ` +
        (response.error ? `error: ${response.error.message}` : 'success'));
  }

  await beginFrame({frameTimeTicks: -1e308, interval: 1e308});
  await beginFrame({frameTimeTicks: 1e308, interval: 1});
  await beginFrame({frameTimeTicks: -1e308});
  await beginFrame({frameTimeTicks: 1, interval: 1e308});
  await beginFrame({frameTimeTicks: 9e15, interval: 9e15});
  await beginFrame({interval: 1e-308});
  testRunner.completeTest();
})
