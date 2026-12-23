// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Runs in the Contextual Tasks extension's shipped lens_chip.html, which the
// test embeds in a Search results page the way Search does. The page asks the
// browser for the Lens crop over Mojo when it loads.

import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isVisible, microtasksFinished, whenCheck} from 'chrome://webui-test/test_util.js';

suite('LensChipWithoutCrop', function() {
  let app;

  setup(async function() {
    app = document.querySelector('lens-chip-app');
    assertTrue(!!app);
    await microtasksFinished();
  });

  test('HiddenWithoutCrop', async function() {
    // Ask the browser again on the page's own pipe. Replies arrive in order,
    // so the page has handled its reply by the time this one arrives.
    const {dataUri} = await window.__extensionBrowserProxyInstance.handler
                          .getLensCropPreview();
    assertEquals(null, dataUri);
    await microtasksFinished();

    assertFalse(!!app.shadowRoot.querySelector('#chipRoot'));
  });

  // The test loads the page with cs=1, as Search does in dark mode.
  test('UsesDarkModeFromSearchPage', function() {
    assertTrue(app.hasAttribute('dark-mode'));
  });
});

// Before the page loads, the test gives the browser a 1x1 crop, as Lens does
// when the user selects a region.
suite('LensChipWithCrop', function() {
  let app;

  setup(async function() {
    app = document.querySelector('lens-chip-app');
    assertTrue(!!app);
    await microtasksFinished();
  });

  test('ShowsCropFromBrowser', async function() {
    await whenCheck(
        app.shadowRoot, () => !!app.shadowRoot.querySelector('#cropImage'));
    const image = app.shadowRoot.querySelector('#cropImage');
    await image.decode();
    assertEquals(1, image.naturalWidth);

    // The WebUI-hosted tests replace the extension's strings with their own.
    assertEquals(loadTimeData.getString('lensRegionChipLabel'), image.alt);
    assertEquals(
        loadTimeData.getString('lensRegionChipDismissA11yLabel'),
        app.shadowRoot.querySelector('#closeButton')
            .getAttribute('aria-label'));
  });
});

// Before the page loads, the test gives the browser a 1x1 crop, then verifies
// clicking the close button dismisses the chip and clears the browser crop.
suite('LensChipDismissesCrop', function() {
  let app;

  setup(async function() {
    app = document.querySelector('lens-chip-app');
    assertTrue(isVisible(app));
    await microtasksFinished();
  });

  test('DismissesCropOnCloseClick', async function() {
    await whenCheck(
        app.shadowRoot,
        () => isVisible(app.shadowRoot.querySelector('#cropImage')));
    const closeButton = app.shadowRoot.querySelector('#closeButton');
    assertTrue(isVisible(closeButton));
    assertFalse(closeButton.disabled);

    // Focus reveals the close button via `.chip:focus-within` and enables
    // pointer events on it.
    closeButton.focus();
    assertEquals('auto', getComputedStyle(closeButton).pointerEvents);

    const closeChip = eventToPromise('close-chip', app);
    closeButton.click();
    await closeChip;
    await microtasksFinished();

    assertFalse(isVisible(app.shadowRoot.querySelector('#chipRoot')));

    // removeLensCrop() and getLensCropPreview() share the same Mojo pipe, so
    // this reply arrives after the browser handles the removal.
    const {dataUri} = await window.__extensionBrowserProxyInstance.handler
                          .getLensCropPreview();
    assertEquals(null, dataUri);
  });
});
