// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Regression test for crbug.com/597118850.
(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startHTML(
      `
      <style id="s">[style] { color: green; }</style>
      `,
      'Tests that logging a srcset parse warning while DevTools flushes ' +
          'active stylesheets and synchronizes the style attribute does not ' +
          'use-after-free the attribute vector.');

  await dp.DOM.enable();
  await dp.CSS.enable();
  await dp.Log.enable();

  let sawSrcsetWarning = false;
  dp.Log.onEntryAdded(event => {
    if (event.params.entry.text.includes('Failed parsing \'srcset\'')) {
      sawSrcsetWarning = true;
    }
  });

  const result = await session.evaluate(() => {
    const styleEl = document.getElementById('s');
    const sheet = styleEl.sheet;
    // Iterate over several attribute counts to hit vector reallocation
    // boundaries regardless of Vector<Attribute> inline capacity.
    for (let extra = 0; extra <= 12; ++extra) {
      const img = document.createElement('img');
      for (let i = 0; i < extra; ++i) {
        img.setAttribute('data-a' + i, 'v');
      }
      img.setAttribute('src', 'fallback.png');
      document.body.appendChild(img);

      sheet.disabled = true;
      getComputedStyle(img).color;

      // Dirty the inline style without appending the style attribute yet.
      img.style.color = 'red';

      // Re-enabling the sheet with a [style] rule invalidates active
      // stylesheets; the console warning from parsing the invalid srcset
      // descriptor synchronously flushes DevTools notifications, triggering
      // UpdateActiveStyleSheets and SynchronizeStyleAttributeInternal on `img`.
      sheet.disabled = false;
      img.setAttribute('srcset', 'bad.png invalid, fallback.png 1x');

      img.remove();
    }
    return 'PASS';
  });

  testRunner.log(result);
  testRunner.log('sawSrcsetWarning: ' + sawSrcsetWarning);
  testRunner.completeTest();
});
