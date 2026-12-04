// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, dp} = await testRunner.startBlank(
      'Verifies that sourceMapURL is reported when specified inside a style tag.');

  await dp.DOM.enable();
  await dp.CSS.enable();

  const styleSheetAddedPromise = dp.CSS.onceStyleSheetAdded();
  await page.loadHTML(`
    <style>/*# sourceMappingURL=data:application/json;charset=utf-8;base64,ew0KICAidmVyc2lvbiI6IDMsDQogICJmaWxlIjogIiIsDQogICJzb3VyY2VzIjogWyIvZGV2dG9vbHMvc291cmNlcy9yZXNvdXJjZXMvZW1wdHkuc2NzcyJdLA0KICAibmFtZXMiOiBbXSwNCiAgIm1hcHBpbmdzIjogIiINCn0= */</style>
  `);

  const {params: {header}} = await styleSheetAddedPromise;
  testRunner.log(`origin: ${header.origin}`);
  testRunner.log(`hasOwnerNode: ${Boolean(header.ownerNode)}`);
  testRunner.log(`isConstructed: ${header.isConstructed}`);
  testRunner.log(`sourceMapURL: ${header.sourceMapURL}`);
  testRunner.completeTest();
});
