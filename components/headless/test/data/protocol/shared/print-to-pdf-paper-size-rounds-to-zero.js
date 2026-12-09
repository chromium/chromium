// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const html = `<!doctype html>
    <html><body>Hello, headless world!</body></html>
  `;
  const {dp} = await testRunner.startHTML(
      html,
      'Tests that printing PDF with paper size rounding to zero ' +
          'returns error.');

  const heightResult = await dp.Page.printToPDF({paperHeight: 1e-308});
  testRunner.log(heightResult.error);

  const widthResult = await dp.Page.printToPDF({paperWidth: 1e-308});
  testRunner.log(widthResult.error);

  // The page is still printable with valid parameters afterwards.
  const validResult = await dp.Page.printToPDF();
  testRunner.log(`valid printToPDF succeeded: ${
      Boolean(
          validResult.result?.data &&
          atob(validResult.result.data).startsWith('%PDF-'))}`);

  testRunner.completeTest();
});
