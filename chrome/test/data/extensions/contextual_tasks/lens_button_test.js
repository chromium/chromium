// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Runs in the Contextual Tasks extension's shipped lens_button.html, which the
// test embeds in a Search results page the way Search does.

import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('LensButtonInSearchPage', function() {
  let app;

  setup(async function() {
    app = document.querySelector('lens-button-app');
    assertTrue(!!app);
    await microtasksFinished();
  });

  // The WebUI-hosted tests replace the extension's strings with their own.
  test('LabelsButtonWithExtensionStrings', function() {
    const label = loadTimeData.getString('lensSearchButtonLabel');
    assertTrue(!!label);
    assertEquals(label, app.$.lensButton.getAttribute('aria-label'));
  });

  // The test loads the page with cs=1, as Search does in dark mode.
  test('UsesDarkModeFromSearchPage', function() {
    assertTrue(app.hasAttribute('dark-mode'));
  });
});

// Runs when lens_button.html is hosted in a side-panel WebContents. The C++
// test verifies that clicking the button reaches
// ContextualTasksExtensionHandler::HandleLensButtonClick() over Mojo.
suite('LensButtonClick', function() {
  let app;

  setup(async function() {
    app = document.querySelector('lens-button-app');
    assertTrue(isVisible(app));
    await microtasksFinished();
  });

  test('ClicksEnabledButton', async function() {
    assertTrue(isVisible(app.$.lensButton));
    assertFalse(app.$.lensButton.disabled);
    app.$.lensButton.click();
    await microtasksFinished();
  });
});
