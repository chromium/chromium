// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://contextual-tasks/contextual_tasks_extension/lens_button_app.js';
import 'chrome://contextual-tasks/strings.m.js';

import {ExtensionBrowserProxyImpl} from 'chrome://contextual-tasks/contextual_tasks_browser_proxy.js';
import type {LensButtonAppElement} from 'chrome://contextual-tasks/contextual_tasks_extension/lens_button_app.js';
import {PageHandlerRemote as ComposeboxPageHandlerRemote} from 'chrome://resources/cr_components/composebox/composebox.mojom-webui.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestExtensionBrowserProxy} from './test_contextual_tasks_browser_proxy.js';

suite('LensButtonTest', () => {
  let app: LensButtonAppElement;
  let browserProxy: TestExtensionBrowserProxy;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    browserProxy = new TestExtensionBrowserProxy();
    ExtensionBrowserProxyImpl.setInstance(browserProxy);

    loadTimeData.overrideValues({
      lensSearchButtonLabel: 'Search with Google Lens',
    });

    app = document.createElement('lens-button-app');
    document.body.appendChild(app);
    await microtasksFinished();
  });

  test('Button renders and is visible', () => {
    assertTrue(isVisible(app));
    const button = app.$.lensButton;
    assertTrue(isVisible(button));
    assertEquals('Search with Google Lens', button.getAttribute('aria-label'));
    assertEquals('Search with Google Lens', button.getAttribute('title'));
  });

  test('Host omits hover background layer', () => {
    assertEquals('rgba(0, 0, 0, 0)', getComputedStyle(app).backgroundColor);
    assertEquals('0px', getComputedStyle(app).borderRadius);
    assertEquals('50%', getComputedStyle(app.$.lensButton).borderRadius);

    const checkRules = (rules: CSSRuleList) => {
      for (const rule of Array.from(rules)) {
        if (rule instanceof CSSStyleRule) {
          for (const selector of rule.selectorText.split(',')) {
            const trimmed = selector.trim();
            if (trimmed.startsWith(':host') && !/[\s>~+]/.test(trimmed)) {
              assertFalse(
                  trimmed.includes(':hover'),
                  `Unexpected host hover rule: ${trimmed}`);
              assertEquals(
                  '', rule.style.backgroundColor,
                  `Unexpected host background-color in rule: ${trimmed}`);
              assertEquals(
                  '', rule.style.background,
                  `Unexpected host background in rule: ${trimmed}`);
            }
          }
        } else if (rule instanceof CSSGroupingRule) {
          checkRules(rule.cssRules);
        }
      }
    };

    assertTrue(app.shadowRoot.adoptedStyleSheets.length > 0);
    for (const sheet of app.shadowRoot.adoptedStyleSheets) {
      checkRules(sheet.cssRules);
    }
  });

  test('Supports active and disabled states', async () => {
    const button = app.$.lensButton;
    assertFalse(app.active);
    assertFalse(button.hasAttribute('active'));

    app.active = true;
    await microtasksFinished();
    assertTrue(app.hasAttribute('active'));
    assertTrue(button.hasAttribute('active'));

    assertFalse(app.disabled);
    assertFalse(button.disabled);

    app.disabled = true;
    await microtasksFinished();
    assertTrue(app.hasAttribute('disabled'));
    assertTrue(button.disabled);
    assertEquals('1', getComputedStyle(app).opacity);
  });

  test('Handles missing label gracefully', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    loadTimeData.overrideValues({
      lensSearchButtonLabel: '',
    });

    const testApp = document.createElement('lens-button-app');
    document.body.appendChild(testApp);
    await microtasksFinished();

    const button = testApp.$.lensButton;
    assertEquals('', button.getAttribute('aria-label'));
    assertEquals('', button.getAttribute('title'));
  });

  test('Click triggers handleLensButtonClick', async () => {
    const mockHandler = TestMock.fromClass(ComposeboxPageHandlerRemote);
    app.setPageHandlerForTesting(mockHandler);

    app.$.lensButton.click();
    await mockHandler.whenCalled('handleLensButtonClick');
    assertEquals(1, mockHandler.getCallCount('handleLensButtonClick'));
  });

  test('Mousedown prevents default', () => {
    const event = new MouseEvent('mousedown', {cancelable: true});
    app.$.lensButton.dispatchEvent(event);
    assertTrue(event.defaultPrevented);
  });

  test(
      'Click on disabled button does not trigger handleLensButtonClick', () => {
        const mockHandler = TestMock.fromClass(ComposeboxPageHandlerRemote);
        app.setPageHandlerForTesting(mockHandler);

        app.disabled = true;
        app.$.lensButton.click();
        assertEquals(0, mockHandler.getCallCount('handleLensButtonClick'));
      });

  test(
      'Click triggers handleLensButtonClick without local toggle', async () => {
        const mockHandler = TestMock.fromClass(ComposeboxPageHandlerRemote);
        app.setPageHandlerForTesting(mockHandler);

        assertFalse(app.active);
        assertFalse(app.$.lensButton.hasAttribute('active'));
        assertEquals('false', app.$.lensButton.getAttribute('aria-pressed'));

        app.$.lensButton.click();
        await mockHandler.whenCalled('handleLensButtonClick');
        assertEquals(1, mockHandler.getCallCount('handleLensButtonClick'));

        // State is controlled by Mojo IPC from browser, not local click toggle.
        assertFalse(app.active);
        assertFalse(app.$.lensButton.hasAttribute('active'));
        assertEquals('false', app.$.lensButton.getAttribute('aria-pressed'));
      });

  test('Mojo onLensOverlayStateChanged synchronizes active state', async () => {
    assertFalse(app.active);
    assertFalse(app.$.lensButton.hasAttribute('active'));
    assertEquals('false', app.$.lensButton.getAttribute('aria-pressed'));

    browserProxy.callbackRouterRemote.onLensOverlayStateChanged(true);
    await microtasksFinished();
    assertTrue(app.active);
    assertTrue(app.$.lensButton.hasAttribute('active'));
    assertEquals('true', app.$.lensButton.getAttribute('aria-pressed'));

    browserProxy.callbackRouterRemote.onLensOverlayStateChanged(false);
    await microtasksFinished();
    assertFalse(app.active);
    assertFalse(app.$.lensButton.hasAttribute('active'));
    assertEquals('false', app.$.lensButton.getAttribute('aria-pressed'));
  });

  test('Disconnected element cleans up listeners', async () => {
    app.remove();
    await microtasksFinished();

    browserProxy.callbackRouterRemote.onLensOverlayStateChanged(true);
    await microtasksFinished();
    assertFalse(app.active);
  });

  test('Dark mode reflects attribute correctly', async () => {
    const probe = document.createElement('div');
    probe.style.backgroundColor =
        'var(--cr-icon-button-active-background-color)';
    app.$.lensButton.shadowRoot.appendChild(probe);

    assertFalse(app.darkMode);
    assertFalse(app.hasAttribute('dark-mode'));
    assertEquals('light', getComputedStyle(app).colorScheme);
    assertEquals(
        'rgba(31, 31, 31, 0.12)', getComputedStyle(probe).backgroundColor);

    app.darkMode = true;
    await microtasksFinished();
    assertTrue(app.hasAttribute('dark-mode'));
    assertEquals('dark', getComputedStyle(app).colorScheme);
    assertEquals(
        'rgba(227, 227, 227, 0.12)', getComputedStyle(probe).backgroundColor);

    app.darkMode = false;
    await microtasksFinished();
    assertFalse(app.hasAttribute('dark-mode'));
    assertEquals('light', getComputedStyle(app).colorScheme);
  });

  test('Focus outline color uses #336ef3 in light and dark modes', async () => {
    const probe = document.createElement('div');
    probe.style.outlineColor = 'var(--cr-icon-button-focus-outline-color)';
    app.$.lensButton.shadowRoot.appendChild(probe);

    assertFalse(app.darkMode);
    assertEquals('rgb(51, 110, 243)', getComputedStyle(probe).outlineColor);

    app.darkMode = true;
    await microtasksFinished();
    assertTrue(app.hasAttribute('dark-mode'));
    assertEquals('rgb(51, 110, 243)', getComputedStyle(probe).outlineColor);
  });

  test('Initializes darkMode from cs=1 URL query param', async () => {
    const originalUrl = window.location.href;
    let lightApp;
    let darkApp;
    try {
      window.history.replaceState({}, '', '?cs=0');
      lightApp = document.createElement('lens-button-app');
      document.body.appendChild(lightApp);
      await microtasksFinished();

      assertFalse(lightApp.darkMode);
      assertFalse(lightApp.hasAttribute('dark-mode'));
      assertEquals('light', getComputedStyle(lightApp).colorScheme);

      window.history.replaceState({}, '', '?cs=1');
      darkApp = document.createElement('lens-button-app');
      document.body.appendChild(darkApp);
      await microtasksFinished();

      assertTrue(darkApp.darkMode);
      assertTrue(darkApp.hasAttribute('dark-mode'));
      assertEquals('dark', getComputedStyle(darkApp).colorScheme);
    } finally {
      if (lightApp && lightApp.parentNode) {
        lightApp.remove();
      }
      if (darkApp && darkApp.parentNode) {
        darkApp.remove();
      }
      window.history.replaceState({}, '', originalUrl);
    }
  });

  test('Renders debug UI border overlay when root attribute is set', () => {
    assertEquals('none', getComputedStyle(app, '::after').content);

    try {
      document.documentElement.setAttribute('debug-ui-borders', '');
      document.documentElement.style.setProperty(
          '--debug-ui-border-radius', '50%');
      document.documentElement.style.setProperty(
          '--debug-ui-border-top', '4px');
      const afterStyle = getComputedStyle(app, '::after');
      assertEquals('2px', afterStyle.borderTopWidth);
      assertEquals('dashed', afterStyle.borderTopStyle);
      assertEquals('rgb(255, 0, 0)', afterStyle.borderTopColor);
      assertEquals('50%', afterStyle.borderRadius);
      assertEquals('4px', afterStyle.top);
      assertEquals('none', afterStyle.pointerEvents);
      assertEquals('fixed', afterStyle.position);
    } finally {
      document.documentElement.removeAttribute('debug-ui-borders');
      document.documentElement.style.removeProperty('--debug-ui-border-radius');
      document.documentElement.style.removeProperty('--debug-ui-border-top');
    }
  });

  test(
      'Applies debug UI borders on connect when enabled and cleans up on ' +
          'disconnect',
      async () => {
        await microtasksFinished();
        assertFalse(document.documentElement.hasAttribute('debug-ui-borders'));

        app.remove();
        loadTimeData.overrideValues({debugUiBordersEnabled: true});
        const enabledApp = document.createElement('lens-button-app');
        try {
          document.body.appendChild(enabledApp);
          await microtasksFinished();
          assertTrue(document.documentElement.hasAttribute('debug-ui-borders'));

          const afterStyle = getComputedStyle(enabledApp, '::after');
          assertEquals('2px', afterStyle.borderTopWidth);
          assertEquals('dashed', afterStyle.borderTopStyle);
          assertEquals('rgb(255, 0, 0)', afterStyle.borderTopColor);
          assertEquals('50%', afterStyle.borderRadius);
          assertEquals('none', afterStyle.pointerEvents);
          assertEquals('fixed', afterStyle.position);

          enabledApp.remove();
          assertFalse(
              document.documentElement.hasAttribute('debug-ui-borders'));
          assertEquals(
              '',
              document.documentElement.style.getPropertyValue(
                  '--debug-ui-border-radius'));
        } finally {
          enabledApp.remove();
          loadTimeData.overrideValues({debugUiBordersEnabled: false});
        }
      });
});
