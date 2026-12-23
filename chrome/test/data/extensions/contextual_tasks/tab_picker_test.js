// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Mocha test suite running inside the Contextual Tasks component extension's
// shipped tab_picker.html page, embedded in a Search results page the way
// Search embeds it. Unlike chrome/test/data/webui/contextual_tasks/, these
// tests exercise the shipped bundle, strings, origin, and live browser Mojo
// interfaces.

import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

// Waits until `predicate()` returns true while observing mutations inside
// `root`, including text-node updates (which test_util's whenCheck omits).
function whenDomMatches(root, predicate) {
  if (predicate()) {
    return Promise.resolve();
  }
  return new Promise(resolve => {
    const observer = new MutationObserver(() => {
      if (predicate()) {
        observer.disconnect();
        resolve();
      }
    });
    observer.observe(root, {
      attributes: true,
      childList: true,
      characterData: true,
      subtree: true,
    });
  });
}

function nextAnimationFrame() {
  return new Promise(resolve => requestAnimationFrame(() => resolve()));
}

function getExpectedUnselectedLabel() {
  if (loadTimeData.valueExists('shareTabs')) {
    return loadTimeData.getString('shareTabs');
  }
  return loadTimeData.getString('addTabs');
}

function getTriggerLabel(app) {
  return app.$.shareTabsTrigger.querySelector('.tab-title');
}

function getMenuItems(app) {
  return Array.from(app.$.tabMenu.querySelectorAll('button.dropdown-item'));
}

function findMenuItemByTitle(app, title) {
  return getMenuItems(app).find(
      item => item.querySelector('.tab-title')?.textContent.trim() === title);
}

// Disables hit-testing for the real cursor and stubs the Unbounded Element API
// so parallel test runs do not flake from OS-level focus or cursor hover races.
function installMenuTestEnvironment() {
  const originalPointerEvents = document.body.style.pointerEvents;
  const originalShowUnbounded = HTMLElement.prototype.showUnboundedElement;
  const originalHideUnbounded = HTMLElement.prototype.hideUnboundedElement;

  document.body.style.pointerEvents = 'none';
  HTMLElement.prototype.showUnboundedElement = function() {
    this.style.visibility = 'visible';
    return Promise.resolve();
  };
  HTMLElement.prototype.hideUnboundedElement = function() {
    this.style.visibility = '';
    return Promise.resolve();
  };

  return () => {
    document.body.style.pointerEvents = originalPointerEvents;
    HTMLElement.prototype.showUnboundedElement = originalShowUnbounded;
    HTMLElement.prototype.hideUnboundedElement = originalHideUnbounded;
  };
}

async function openMenuByClick(app) {
  assertFalse(app.$.tabMenu.open);
  app.$.shareTabsTrigger.click();
  await whenDomMatches(app.shadowRoot, () => app.$.tabMenu.open);
  await microtasksFinished();
}

async function closeMenuIfOpen(app) {
  if (app.$.tabMenu.open) {
    const closed = eventToPromise('close', app.$.tabMenu);
    app.$.tabMenu.close();
    await closed;
    await microtasksFinished();
  }
}

suite('TabPicker', function() {
  let app;
  let restoreMenuEnv;

  suiteSetup(function() {
    restoreMenuEnv = installMenuTestEnvironment();
  });

  suiteTeardown(function() {
    restoreMenuEnv();
  });

  setup(async function() {
    app = document.querySelector('tab-picker-app');
    assertTrue(isVisible(app));
    await microtasksFinished();
  });

  teardown(async function() {
    await closeMenuIfOpen(app);
  });

  test('RendersTriggerWithExtensionStrings', function() {
    const dir = document.documentElement.getAttribute('dir');
    assertTrue(dir === 'ltr' || dir === 'rtl');
    const lang = document.documentElement.getAttribute('lang');
    assertTrue(Boolean(lang) && !lang.startsWith('$i18n'));

    assertTrue(isVisible(app.$.shareTabsTrigger));
    assertEquals('menu', app.$.shareTabsTrigger.getAttribute('aria-haspopup'));
    assertEquals('false', app.$.shareTabsTrigger.getAttribute('aria-expanded'));

    const label = getTriggerLabel(app);
    assertTrue(isVisible(label));
    assertEquals(getExpectedUnselectedLabel(), label.textContent.trim());
  });

  // The test loads the page with cs=1, as Search does in dark mode.
  test('UsesDarkModeFromSearchPage', function() {
    assertTrue(document.documentElement.hasAttribute('dark-mode'));
    assertTrue(app.hasAttribute('dark-mode'));
    assertEquals('dark', getComputedStyle(app).colorScheme);
  });

  // The page fetches open tabs from the browser over Mojo. The test opens two
  // article tabs and an ineligible chrome://version tab alongside Search.
  test('ListsEligibleBrowserTabsOverMojo', async function() {
    await whenDomMatches(app.shadowRoot, () => app.tabSuggestions.length >= 3);
    await openMenuByClick(app);

    assertEquals('true', app.$.shareTabsTrigger.getAttribute('aria-expanded'));
    const titles =
        getMenuItems(app)
            .map(item => item.querySelector('.tab-title').textContent.trim())
            .sort();
    assertDeepEquals(
        ['First Article', 'Search results', 'Second Article'], titles);

    const closed = eventToPromise('close', app.$.tabMenu);
    app.$.shareTabsTrigger.click();
    await closed;
    await microtasksFinished();
    assertFalse(app.$.tabMenu.open);
    assertEquals('false', app.$.shareTabsTrigger.getAttribute('aria-expanded'));
  });

  test('NavigatesMenuWithKeyboard', async function() {
    await whenDomMatches(app.shadowRoot, () => app.tabSuggestions.length >= 3);

    app.$.shareTabsTrigger.focus();
    app.$.shareTabsTrigger.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
    await whenDomMatches(app.shadowRoot, () => app.$.tabMenu.open);
    await nextAnimationFrame();
    await microtasksFinished();

    const items = getMenuItems(app);
    assertEquals(3, items.length);
    assertEquals(items[0], app.shadowRoot.activeElement);

    items[0].dispatchEvent(
        new KeyboardEvent('keydown', {key: 'ArrowDown', bubbles: true}));
    assertEquals(items[1], app.shadowRoot.activeElement);

    items[1].dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Tab', bubbles: true}));
    assertEquals(items[2], app.shadowRoot.activeElement);

    items[2].dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Tab', bubbles: true}));
    assertEquals(items[0], app.shadowRoot.activeElement);

    items[0].dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Tab', shiftKey: true, bubbles: true}));
    assertEquals(items[2], app.shadowRoot.activeElement);

    const closed = eventToPromise('close', app.$.tabMenu);
    items[2].dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Escape', bubbles: true}));
    await closed;
    await microtasksFinished();
    assertFalse(app.$.tabMenu.open);
    assertEquals(app.$.shareTabsTrigger, app.shadowRoot.activeElement);
  });
});

// Registers a single-test suite that opens the tab picker, verifies any
// initially checked rows, clicks `targetTitle`, and asserts the resulting
// selection event, trigger label, checkmarks, and favicon count.
function defineTabToggleSuite({
  suiteName,
  testName,
  initialLabel = null,
  initiallyChecked = [],
  targetTitle,
  expectedSelected,
  expectedChecked,
  expectedLabel = null,
}) {
  suite(suiteName, function() {
    let app;
    let restoreMenuEnv;

    suiteSetup(function() {
      restoreMenuEnv = installMenuTestEnvironment();
    });

    suiteTeardown(function() {
      restoreMenuEnv();
    });

    setup(async function() {
      app = document.querySelector('tab-picker-app');
      assertTrue(isVisible(app));
      await microtasksFinished();
    });

    teardown(async function() {
      await closeMenuIfOpen(app);
    });

    test(testName, async function() {
      const label = getTriggerLabel(app);
      if (initialLabel !== null) {
        await whenDomMatches(
            app.shadowRoot, () => label.textContent.trim() === initialLabel);
      } else {
        await whenDomMatches(
            app.shadowRoot,
            () => app.tabSuggestions.some(t => t.title === targetTitle));
      }
      await openMenuByClick(app);

      const itemsByTitle = new Map();
      for (const title of new Set([...initiallyChecked, targetTitle])) {
        const item = findMenuItemByTitle(app, title);
        assertTrue(isVisible(item));
        itemsByTitle.set(title, item);
      }
      for (const title of initiallyChecked) {
        assertTrue(isVisible(
            itemsByTitle.get(title).querySelector('.share-tabs-check')));
      }

      const faviconGroup =
          app.$.shareTabsTrigger.querySelector('composebox-favicon-group');
      assertTrue(Boolean(faviconGroup));

      const targetItem = itemsByTitle.get(targetTitle);
      const tabSelected = eventToPromise('tab-selected', app);
      targetItem.click();
      const event = await tabSelected;
      assertEquals(expectedSelected, event.detail.selected);
      assertEquals(targetTitle, event.detail.tab.title);

      const resolvedExpectedLabel =
          expectedLabel ?? getExpectedUnselectedLabel();
      await whenDomMatches(app.shadowRoot, () => {
        return label.textContent.trim() === resolvedExpectedLabel &&
            isVisible(targetItem.querySelector('.share-tabs-check')) ===
            expectedSelected &&
            expectedChecked.every((title) => {
              return isVisible(
                  itemsByTitle.get(title).querySelector('.share-tabs-check'));
            }) &&
            faviconGroup.tabs.length === expectedChecked.length;
      });
    });
  });
}

defineTabToggleSuite({
  suiteName: 'TabPickerSelectFirstArticle',
  testName: 'SelectsFirstArticle',
  targetTitle: 'First Article',
  expectedSelected: true,
  expectedChecked: ['First Article'],
  expectedLabel: 'Sharing 1 tab',
});

defineTabToggleSuite({
  suiteName: 'TabPickerSelectSecondArticle',
  testName: 'SelectsSecondArticle',
  initialLabel: 'Sharing 1 tab',
  initiallyChecked: ['First Article'],
  targetTitle: 'Second Article',
  expectedSelected: true,
  expectedChecked: ['First Article', 'Second Article'],
  expectedLabel: 'Sharing 2 tabs',
});

defineTabToggleSuite({
  suiteName: 'TabPickerDeselectFirstArticle',
  testName: 'DeselectsFirstArticle',
  initialLabel: 'Sharing 2 tabs',
  initiallyChecked: ['First Article', 'Second Article'],
  targetTitle: 'First Article',
  expectedSelected: false,
  expectedChecked: ['Second Article'],
  expectedLabel: 'Sharing 1 tab',
});

defineTabToggleSuite({
  suiteName: 'TabPickerDeselectSecondArticle',
  testName: 'DeselectsSecondArticle',
  initialLabel: 'Sharing 1 tab',
  initiallyChecked: ['Second Article'],
  targetTitle: 'Second Article',
  expectedSelected: false,
  expectedChecked: [],
});

suite('TabPickerPreselectedTab', function() {
  let app;
  let restoreMenuEnv;

  suiteSetup(function() {
    restoreMenuEnv = installMenuTestEnvironment();
  });

  suiteTeardown(function() {
    restoreMenuEnv();
  });

  setup(async function() {
    app = document.querySelector('tab-picker-app');
    assertTrue(isVisible(app));
    await microtasksFinished();
  });

  teardown(async function() {
    await closeMenuIfOpen(app);
  });

  // Verifies OnTabContextUpdated pushes tabs already attached in the browser
  // session to the extension frame when tab_picker.html binds.
  test('ShowsPreselectedTabFromBrowser', async function() {
    const label = getTriggerLabel(app);
    await whenDomMatches(
        app.shadowRoot, () => label.textContent.trim() === 'Sharing 1 tab');
    assertEquals(1, app.selectedTabs.length);
    assertEquals('First Article', app.selectedTabs[0].title);

    await openMenuByClick(app);
    const firstArticle = findMenuItemByTitle(app, 'First Article');
    assertTrue(isVisible(firstArticle));
    assertTrue(isVisible(firstArticle.querySelector('.share-tabs-check')));
  });
});

suite('TabPickerLightModeAndAllowedFont', function() {
  let app;

  setup(async function() {
    app = document.querySelector('tab-picker-app');
    assertTrue(isVisible(app));
    await microtasksFinished();
  });

  test('UsesLightModeAndInjectsAllowedFontStylesheet', function() {
    assertFalse(document.documentElement.hasAttribute('dark-mode'));
    assertFalse(app.hasAttribute('dark-mode'));
    assertEquals('light', getComputedStyle(app).colorScheme);

    assertEquals('google_sans', app.getAttribute('font'));
    const fontLink =
        document.head.querySelector('link[data-tab-picker-font="google_sans"]');
    assertTrue(Boolean(fontLink));
    assertEquals('stylesheet', fontLink.rel);
    assertTrue(fontLink.href.startsWith('https://fonts.googleapis.com/css2?'));
  });
});

suite('TabPickerRejectsUnknownFont', function() {
  let app;

  setup(async function() {
    app = document.querySelector('tab-picker-app');
    assertTrue(isVisible(app));
    await microtasksFinished();
  });

  test('IgnoresDisallowedFontParameter', function() {
    assertEquals('', app.getAttribute('font'));
    assertEquals(
        null, document.head.querySelector('link[data-tab-picker-font]'));
  });
});
