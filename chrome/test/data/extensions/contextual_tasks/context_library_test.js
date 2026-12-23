// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Runs in the Contextual Tasks extension's shipped context_library.html, which
// the test embeds in a Search results page the way Search does.

import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isVisible, microtasksFinished, whenCheck} from 'chrome://webui-test/test_util.js';

suite('ContextLibraryInSearchPage', function() {
  let app;

  setup(async function() {
    app = document.querySelector('context-library');
    assertTrue(!!app);
    await microtasksFinished();
  });

  // The test loads the page with cs=1, as Search does in dark mode.
  test('UsesDarkModeFromSearchPage', function() {
    assertTrue(app.hasAttribute('dark-mode'));
  });
});

// Verifies OnTabContextUpdated pushes tabs already attached in the browser
// session to the extension frame when context_library.html binds.
suite('ContextLibraryPreselectedTab', function() {
  let app;

  setup(async function() {
    app = document.querySelector('context-library');
    assertTrue(!!app);
    await microtasksFinished();
  });

  test('ShowsPreselectedTabFromBrowser', async function() {
    // `.tabs` is a property binding, so observe the child favicon group's
    // shadow root for the rendered item rather than `app.shadowRoot`.
    await whenCheck(app.$.faviconGroup.shadowRoot, () => {
      return app.$.faviconGroup.shadowRoot.querySelectorAll('.favicon-item')
                 .length >= 1;
    });
    await microtasksFinished();

    assertEquals(1, app.tabs.length);
    assertEquals('First Article', app.tabs[0].title);
    assertEquals(0, app.submittedTabIds.size);
    assertFalse(app.smartTabSharingActive);
    assertTrue(isVisible(app.$.faviconGroup));
    const items =
        app.$.faviconGroup.shadowRoot.querySelectorAll('.favicon-item');
    assertEquals(1, items.length);
    assertTrue(isVisible(items[0]));
  });
});
