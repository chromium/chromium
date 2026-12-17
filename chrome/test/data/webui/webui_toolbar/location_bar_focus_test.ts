// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {assertDeepEquals, assertEquals} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {BrowserProxyImpl, LocationBarFocusWithin} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {LocationBarElement, LocationBarState} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {TestToolbarBrowserProxy} from './test_toolbar_browser_proxy.js';
import type {TestToolbarUiHandler} from './test_toolbar_browser_proxy.js';

suite('LocationBarFocus', function() {
  let locationBar: LocationBarElement;
  let other: HTMLInputElement;  // A focusable sibling element.
  let initialState: LocationBarState;
  let uiHandler: TestToolbarUiHandler;

  const colorLocationBarBackground = 'rgb(0, 0, 255)';
  const colorOmniboxResultsBackground = 'rgb(0, 0, 200)';
  const colorLocationBarBorderOnMismatch = 'rgb(255, 0, 0)';
  const crFocusOutlineColor = 'rgb(0, 255, 0)';

  function focusLocationBar(): void {
    locationBar.$.omnibox.$.textInput.focus();
  }

  function blurLocationBar(): void {
    other.focus();
  }

  setup(() => {
    const browserProxy = new TestToolbarBrowserProxy();
    uiHandler = browserProxy.toolbarUIHandler;
    BrowserProxyImpl.setInstance(browserProxy);

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    // Make first element something else focusable so we don't end up with
    // focus. It'll also be handy for transferring focus to.
    other = document.createElement('input');
    document.body.appendChild(other);
    locationBar = document.createElement('location-bar');
    locationBar.setAttribute('id', 'location-bar');
    initialState = locationBar.locationBarState;

    locationBar.style.setProperty(
        '--color-location-bar-background', colorLocationBarBackground);
    locationBar.style.setProperty(
        '--color-omnibox-results-background', colorOmniboxResultsBackground);
    locationBar.style.setProperty(
        '--color-location-bar-border-on-mismatch',
        colorLocationBarBorderOnMismatch);
    locationBar.style.setProperty(
        '--cr-focus-outline-color', crFocusOutlineColor);
    document.body.appendChild(locationBar);
  });

  test('Background color computation', async () => {
    const style = locationBar.computedStyleMap();
    blurLocationBar();
    assertEquals(
        colorLocationBarBackground, style.get('background-color')?.toString());

    // If focused it uses omnibox color and not location bar one.
    focusLocationBar();
    await microtasksFinished();
    assertEquals(
        colorOmniboxResultsBackground,
        style.get('background-color')?.toString());

    // Still does even if popup is open.
    locationBar.locationBarState = {
      ...initialState,
      locationBarFlags: {
        ...initialState.locationBarFlags,
        popupOpen: true,
      },
    };
    await microtasksFinished();
    assertEquals(
        colorOmniboxResultsBackground,
        style.get('background-color')?.toString());

    // Similarly input in progress will get omnibox-like colors.
    blurLocationBar();
    locationBar.locationBarState = {
      ...initialState,
      locationBarFlags: {
        ...initialState.locationBarFlags,
        userInputInProgress: true,
      },
    };
    await microtasksFinished();
    assertEquals(
        colorOmniboxResultsBackground,
        style.get('background-color')?.toString());
  });

  test('Outline layout computation', async () => {
    locationBar.locationBarState = initialState;
    blurLocationBar();
    await microtasksFinished();
    const style = locationBar.computedStyleMap();

    // Default invisible outline
    assertEquals('solid', style.get('outline-style')?.toString());
    assertEquals('1px', style.get('outline-width')?.toString());
    assertEquals('-1px', style.get('outline-offset')?.toString());
    assertEquals('rgba(0, 0, 0, 0)', style.get('outline-color')?.toString());

    // Focus upgrades the outline to a 2px boundary, 1px outside and 1px inside
    // the location bar's bounds like Native.
    focusLocationBar();
    await microtasksFinished();
    assertEquals('solid', style.get('outline-style')?.toString());
    assertEquals('2px', style.get('outline-width')?.toString());
    assertEquals('-1px', style.get('outline-offset')?.toString());
    assertEquals(crFocusOutlineColor, style.get('outline-color')?.toString());

    // If popup is open, the outline reverts.
    locationBar.locationBarState = {
      ...initialState,
      locationBarFlags: {
        ...initialState.locationBarFlags,
        popupOpen: true,
      },
    };
    await microtasksFinished();
    assertEquals('1px', style.get('outline-width')?.toString());
    assertEquals('rgba(0, 0, 0, 0)', style.get('outline-color')?.toString());

    // In-progress gets a special outline color....
    blurLocationBar();
    locationBar.locationBarState = {
      ...initialState,
      locationBarFlags: {
        ...initialState.locationBarFlags,
        userInputInProgress: true,
      },
    };
    await microtasksFinished();
    assertEquals('solid', style.get('outline-style')?.toString());
    assertEquals('1px', style.get('outline-width')?.toString());
    assertEquals(
        colorLocationBarBorderOnMismatch,
        style.get('outline-color')?.toString());

    // ...unless it has focus, too. (The 2px focus ring overrides it).
    focusLocationBar();
    await microtasksFinished();
    assertEquals('solid', style.get('outline-style')?.toString());
    assertEquals('2px', style.get('outline-width')?.toString());
    assertEquals('-1px', style.get('outline-offset')?.toString());
    assertEquals(crFocusOutlineColor, style.get('outline-color')?.toString());
  });

  test('Focus state events', async () => {
    locationBar.locationBarState = initialState;
    blurLocationBar();
    await microtasksFinished();
    uiHandler.reset();

    focusLocationBar();
    await microtasksFinished();
    assertEquals(1, uiHandler.getCallCount('onLocationBarFocusWithinChanged'));
    let lastFocused =
        uiHandler.getArgs('onLocationBarFocusWithinChanged').at(-1);
    assertEquals(LocationBarFocusWithin.kOther, lastFocused);

    blurLocationBar();
    await microtasksFinished();
    assertEquals(2, uiHandler.getCallCount('onLocationBarFocusWithinChanged'));
    lastFocused = uiHandler.getArgs('onLocationBarFocusWithinChanged').at(-1);
    assertEquals(LocationBarFocusWithin.kNone, lastFocused);
  });

  // The browser uses whether a permission chip has focus for pane traversal.
  test('Permission chip focus state events', async () => {
    locationBar.locationBarState = {
      ...initialState,
      lhsChipsState: {
        ...initialState.lhsChipsState,
        permissionDashboard: {
          ...initialState.lhsChipsState.permissionDashboard,
          requestChip: {
            ...initialState.lhsChipsState.permissionDashboard.requestChip,
            isVisible: true,
          },
        },
      },
    };
    blurLocationBar();
    await microtasksFinished();
    uiHandler.reset();

    const dashboard =
        locationBar.shadowRoot.querySelector('permission-dashboard')!;
    dashboard.focusChips();
    await microtasksFinished();
    assertDeepEquals(
        [LocationBarFocusWithin.kPermissionChips],
        uiHandler.getArgs('onLocationBarFocusWithinChanged'));

    // Moves within the location bar report the new element without reporting
    // kNone in between.
    focusLocationBar();
    await microtasksFinished();
    assertDeepEquals(
        [
          LocationBarFocusWithin.kPermissionChips,
          LocationBarFocusWithin.kOther,
        ],
        uiHandler.getArgs('onLocationBarFocusWithinChanged'));

    dashboard.focusChips();
    await microtasksFinished();
    assertDeepEquals(
        [
          LocationBarFocusWithin.kPermissionChips,
          LocationBarFocusWithin.kOther,
          LocationBarFocusWithin.kPermissionChips,
        ],
        uiHandler.getArgs('onLocationBarFocusWithinChanged'));

    blurLocationBar();
    await microtasksFinished();
    assertDeepEquals(
        [
          LocationBarFocusWithin.kPermissionChips,
          LocationBarFocusWithin.kOther,
          LocationBarFocusWithin.kPermissionChips,
          LocationBarFocusWithin.kNone,
        ],
        uiHandler.getArgs('onLocationBarFocusWithinChanged'));
  });

  async function focusAndResetHandler(): Promise<void> {
    locationBar.locationBarState = initialState;
    blurLocationBar();
    await microtasksFinished();
    focusLocationBar();
    await microtasksFinished();
    uiHandler.reset();
  }

  test('Document blur keeps DOM focus until DOM blur', async () => {
    await focusAndResetHandler();

    // Real page blur (`SetPageFocus(/*focused=*/false)`) dispatches `focusout`
    // while keeping `shadowRoot.activeElement` set and making
    // `document.hasFocus()` false (unlike focusing an `<iframe>`, which clears
    // `activeElement`). Override `document.hasFocus` to catch regressions back
    // to gating on it.
    const originalHasFocus = document.hasFocus;
    document.hasFocus = () => false;
    try {
      locationBar.$.omnibox.dispatchEvent(
          new FocusEvent('focusout', {bubbles: true, composed: true}));
      await microtasksFinished();
    } finally {
      document.hasFocus = originalHasFocus;
    }

    assertEquals(0, uiHandler.getCallCount('onLocationBarFocusWithinChanged'));

    // Losing DOM focus afterward still reports false because DOM focus state
    // stayed true across document blur.
    blurLocationBar();
    await microtasksFinished();
    assertEquals(1, uiHandler.getCallCount('onLocationBarFocusWithinChanged'));
    assertEquals(
        LocationBarFocusWithin.kNone,
        uiHandler.getArgs('onLocationBarFocusWithinChanged').at(-1));
  });

  test('Window focus reports DOM focus lost while unfocused', async () => {
    await focusAndResetHandler();

    // Simulate Blink suppressing focusout when DOM focus moves out while the
    // document is unfocused.
    locationBar.addEventListener('focusout', e => {
      e.stopImmediatePropagation();
    }, {capture: true, once: true});
    blurLocationBar();
    await microtasksFinished();
    assertEquals(0, uiHandler.getCallCount('onLocationBarFocusWithinChanged'));

    window.dispatchEvent(new FocusEvent('focus'));
    await microtasksFinished();
    assertEquals(1, uiHandler.getCallCount('onLocationBarFocusWithinChanged'));
    assertEquals(
        LocationBarFocusWithin.kNone,
        uiHandler.getArgs('onLocationBarFocusWithinChanged').at(-1));
  });

  test('Window focus re-reports retained DOM focus', async () => {
    await focusAndResetHandler();

    window.dispatchEvent(new FocusEvent('focus'));
    await microtasksFinished();
    assertEquals(1, uiHandler.getCallCount('onLocationBarFocusWithinChanged'));
    assertEquals(
        LocationBarFocusWithin.kOther,
        uiHandler.getArgs('onLocationBarFocusWithinChanged').at(-1));
  });
});
