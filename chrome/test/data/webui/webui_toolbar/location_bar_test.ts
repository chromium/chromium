// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {BrowserProxyImpl, FocusRequestTarget, LocationBarFocusWithin, OmniboxTextColor, SecurityChipRole} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {FocusRequestListener, LocationBarElement, LocationBarState} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {TestToolbarBrowserProxy} from './test_toolbar_browser_proxy.js';
import {simulatePointerPress} from './test_util.js';

suite('LocationBar', function() {
  let locationBar: LocationBarElement;
  let initialState: LocationBarState;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    // Make first element something else focusable so we don't end up with
    // focus.
    document.body.appendChild(document.createElement('input'));
    locationBar = document.createElement('location-bar');
    locationBar.setAttribute('id', 'location-bar');
    // Prevent a real OS cursor from firing pointerenter on chips.
    locationBar.style.pointerEvents = 'none';
    initialState = locationBar.locationBarState;

    document.body.appendChild(locationBar);
  });

  test('SecurityIconAccessibility', async () => {
    const accessibilityLabel = 'Connection is secure';
    const accessibilityDescription = 'This site uses an encrypted connection';
    locationBar.locationBarState = {
      ...initialState,
      lhsChipsState: {
        securityChip: {
          icon: {handleId: 0n},
          securityLevel: 0,
          text: '',
          tooltip: '',
          accessibilityState: {
            role: SecurityChipRole.kButton,
            label: accessibilityLabel,
            description: accessibilityDescription,
          },
          isClickable: true,
          isTextDangerous: false,
          isVisible: true,
          isContextMenuVisible: false,
        },
        activityIndicators: [],
        permissionDashboard: initialState.lhsChipsState.permissionDashboard,
      },
    };
    await microtasksFinished();

    const locationIcon = locationBar.shadowRoot.querySelector('location-icon');
    assertTrue(!!locationIcon);
    const chip = locationIcon.$.button;
    assertTrue(!!chip);
    const button = chip.$.button;
    assertTrue(!!button);
    assertEquals('BUTTON', button.tagName);
    assertEquals(accessibilityLabel, button.ariaLabel);
    assertEquals(accessibilityDescription, button.ariaDescription);
    assertEquals(0, button.tabIndex);

    // Test non-clickable state
    locationBar.locationBarState = {
      ...initialState,
      lhsChipsState: {
        ...locationBar.locationBarState.lhsChipsState,
        securityChip: {
          ...locationBar.locationBarState.lhsChipsState.securityChip,
          isClickable: false,
        },
      },
    };
    await microtasksFinished();
    assertEquals(-1, button.tabIndex);
  });

  test('Chip hovered state', async () => {
    // Force the location bar to show the security chip.
    locationBar.locationBarState = {
      ...initialState,
      lhsChipsState: {
        securityChip: {
          icon: {handleId: 0n},
          securityLevel: 0,
          text: 'Not secure',
          tooltip: 'View site information',
          accessibilityState: {
            role: SecurityChipRole.kButton,
            label: 'Not secure',
            description: '',
          },
          isClickable: true,
          isTextDangerous: false,
          isVisible: true,
          isContextMenuVisible: false,
        },
        activityIndicators: [],
        permissionDashboard: initialState.lhsChipsState.permissionDashboard,
      },
    };
    await microtasksFinished();

    const locationIcon = locationBar.shadowRoot.querySelector('location-icon');
    assertTrue(!!locationIcon);

    locationIcon.dispatchEvent(new PointerEvent('pointerenter'));
    assertTrue(locationBar.hasAttribute('chip-hovered'));

    locationIcon.dispatchEvent(new PointerEvent('pointerleave'));
    assertFalse(locationBar.hasAttribute('chip-hovered'));

    // Verify pointercancel also removes the hovered state.
    locationIcon.dispatchEvent(new PointerEvent('pointerenter'));
    assertTrue(locationBar.hasAttribute('chip-hovered'));

    locationIcon.dispatchEvent(new PointerEvent('pointercancel'));
    assertFalse(locationBar.hasAttribute('chip-hovered'));
  });

  test('ContentSettingsIcons hovered state', async () => {
    // Force the location bar to show a content setting icon.
    locationBar.locationBarState = {
      ...initialState,
      contentSettingImageStates: [{
        type: 0,  // kCookies
        isBlocked: true,
        tooltip: 'Cookies blocked',
        accessibilityString: '',
        shouldRunAnimation: false,
        shouldKeepLabelExpanded: false,
        explanatoryString: '',
        identifier: {
          nativeIdentifier: '',
          secondaryIdentifier: '',
        },
      }],
    };
    await microtasksFinished();

    const contentSettingsIcons =
        locationBar.shadowRoot?.querySelector('content-settings-icons');
    assertTrue(!!contentSettingsIcons);

    const contentSettingIcon =
        contentSettingsIcons.shadowRoot?.querySelector('content-setting-icon');
    assertTrue(!!contentSettingIcon);

    const iconButton =
        contentSettingIcon.shadowRoot?.querySelector('toolbar-chip-button');
    assertTrue(!!iconButton);

    // Hovering the container should NOT trigger the hovered state.
    contentSettingsIcons.dispatchEvent(new PointerEvent('pointerenter'));
    assertFalse(locationBar.hasAttribute('chip-hovered'));

    // Hovering the individual icon button SHOULD trigger the hovered state.
    iconButton.dispatchEvent(new PointerEvent('pointerenter'));
    assertTrue(locationBar.hasAttribute('chip-hovered'));

    iconButton.dispatchEvent(new PointerEvent('pointerleave'));
    assertFalse(locationBar.hasAttribute('chip-hovered'));

    // Verify pointercancel also removes the hovered state.
    iconButton.dispatchEvent(new PointerEvent('pointerenter'));
    assertTrue(locationBar.hasAttribute('chip-hovered'));

    iconButton.dispatchEvent(new PointerEvent('pointercancel'));
    assertFalse(locationBar.hasAttribute('chip-hovered'));
  });

  test('Clear button visibility and click', async () => {
    locationBar.locationBarState = {
      ...initialState,
      omniboxViewState: {
        ...initialState.omniboxViewState,
        textPieces: [
          {
            text: 'example.com',
            strikethrough: false,
            color: OmniboxTextColor.kOmniboxText,
          },
        ],
        selection: {start: 0, end: 0},
      },
    };
    await microtasksFinished();

    let clearButton = locationBar.shadowRoot.querySelector('#clear-all');
    assertTrue(!clearButton);

    locationBar.locationBarState = {
      ...locationBar.locationBarState,
      locationBarFlags: {
        userInputInProgress: true,
        popupOpen: false,
        forceAimButtonFocusRing: false,
        isVirtualKeyboardVisible: true,
      },
    };
    await microtasksFinished();

    clearButton = locationBar.shadowRoot.querySelector('#clear-all');
    assertTrue(!!clearButton);
    assertEquals('webui-toolbar:close', clearButton.getAttribute('iron-icon'));

    locationBar.touchUi = true;
    await microtasksFinished();
    assertEquals(
        'webui-toolbar:backspace_filled',
        clearButton.getAttribute('iron-icon'));

    locationBar.touchUi = false;
    await microtasksFinished();
    assertEquals('webui-toolbar:close', clearButton.getAttribute('iron-icon'));

    const omnibox = locationBar.$.omnibox;
    const searchbox = omnibox.$.textInput;
    const input = searchbox.inputElement;

    // Test 1: Pointer events (pointerdown + pointerup) should clear the input.
    simulatePointerPress(clearButton);
    await microtasksFinished();

    assertEquals('', input.value);
    assertEquals('', omnibox.$.textContainer.textContent);
    assertEquals(searchbox, omnibox.shadowRoot.activeElement);

    // Enter text and update state to re-enable clear button.
    locationBar.locationBarState = {
      ...locationBar.locationBarState,
      omniboxViewState: {
        ...locationBar.locationBarState.omniboxViewState,
        textPieces: [
          {
            text: 'test input',
            strikethrough: false,
            color: OmniboxTextColor.kOmniboxText,
          },
        ],
      },
    };
    await microtasksFinished();

    clearButton = locationBar.shadowRoot.querySelector('#clear-all');
    assertTrue(!!clearButton);

    // Test 2: Mouse click with detail > 0 is ignored by @click listener because
    // mouse clicks are already processed via pointerup in PressHandler.
    searchbox.setInputText('test input');
    clearButton.dispatchEvent(new MouseEvent('click', {detail: 1}));
    await microtasksFinished();
    assertEquals('test input', input.value);

    // Test 3: Keyboard synthetic click (Enter/Space) with detail === 0 clears
    // the input.
    clearButton.dispatchEvent(new MouseEvent('click', {detail: 0}));
    await microtasksFinished();

    assertEquals('', input.value);
    assertEquals('', omnibox.$.textContainer.textContent);
    assertEquals(searchbox, omnibox.shadowRoot.activeElement);
  });

  test('PermissionDashboard visibility', async () => {
    const permissionDashboard =
        locationBar.shadowRoot.querySelector('permission-dashboard');
    assertTrue(!!permissionDashboard);
    assertFalse(permissionDashboard.hasAttribute('visible'));

    // Showing indicator chip should make dashboard visible.
    locationBar.locationBarState = {
      ...initialState,
      lhsChipsState: {
        ...initialState.lhsChipsState,
        permissionDashboard: {
          ...initialState.lhsChipsState.permissionDashboard,
          indicatorChip: {
            ...initialState.lhsChipsState.permissionDashboard.indicatorChip,
            isVisible: true,
          },
        },
      },
    };
    await microtasksFinished();
    assertTrue(permissionDashboard.hasAttribute('visible'));

    // Showing request chip should make dashboard visible.
    locationBar.locationBarState = {
      ...initialState,
      lhsChipsState: {
        ...initialState.lhsChipsState,
        permissionDashboard: {
          ...initialState.lhsChipsState.permissionDashboard,
          indicatorChip: {
            ...initialState.lhsChipsState.permissionDashboard.indicatorChip,
            isVisible: false,
          },
          requestChip: {
            ...initialState.lhsChipsState.permissionDashboard.requestChip,
            isVisible: true,
          },
        },
      },
    };
    await microtasksFinished();
    assertTrue(permissionDashboard.hasAttribute('visible'));

    // Hiding both chips should hide dashboard.
    locationBar.locationBarState = {
      ...initialState,
      lhsChipsState: {
        ...initialState.lhsChipsState,
        permissionDashboard: {
          ...initialState.lhsChipsState.permissionDashboard,
          indicatorChip: {
            ...initialState.lhsChipsState.permissionDashboard.indicatorChip,
            isVisible: false,
          },
          requestChip: {
            ...initialState.lhsChipsState.permissionDashboard.requestChip,
            isVisible: false,
          },
        },
      },
    };
    await microtasksFinished();
    assertFalse(permissionDashboard.hasAttribute('visible'));
  });

  test('WaitForStateDefersContents', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    locationBar = document.createElement('location-bar');
    locationBar.waitForState = true;
    locationBar.locationBarState = {
      ...locationBar.locationBarState,
      locationBarFlags: {
        ...locationBar.locationBarState.locationBarFlags,
        popupOpen: true,
      },
    };
    document.body.appendChild(locationBar);
    await microtasksFinished();
    assertFalse(!!locationBar.shadowRoot.querySelector('readonly-omnibox'));
    // The host classes also wait for the contents.
    assertFalse(locationBar.classList.contains('popup-open'));

    locationBar.waitForState = false;
    await microtasksFinished();
    assertTrue(!!locationBar.shadowRoot.querySelector('readonly-omnibox'));
    assertTrue(locationBar.classList.contains('popup-open'));

    // Once rendered, the contents stay.
    locationBar.waitForState = true;
    await microtasksFinished();
    assertTrue(!!locationBar.shadowRoot.querySelector('readonly-omnibox'));
  });

  test('RespectsReducedMotion', async () => {
    // Normally supplied at runtime by layout_constants.css.
    document.documentElement.style.setProperty(
        '--duration-selected-keyword-separator-fade-in', '160ms');
    try {
      const prefersReducedMotion =
          window.matchMedia('(prefers-reduced-motion: reduce)').matches;

      locationBar.locationBarState = {
        ...initialState,
        locationBarFlags: {
          ...initialState.locationBarFlags,
          userInputInProgress: true,
          isVirtualKeyboardVisible: true,
        },
        omniboxViewState: {
          ...initialState.omniboxViewState,
          textPieces: [{
            text: 'search',
            color: OmniboxTextColor.kOmniboxText,
            strikethrough: false,
          }],
        },
        selectedKeyword: {
          shortName: 'Site',
          fullName: 'Search Site',
          icon: {handleId: 0n},
        },
      };
      await microtasksFinished();

      const selectedKeyword = locationBar.shadowRoot.querySelector<HTMLElement>(
          'selected-keyword')!;
      const clearAll =
          locationBar.shadowRoot.querySelector<CrIconButtonElement>(
              '#clear-all')!;
      assertTrue(!!selectedKeyword);
      assertTrue(!!clearAll);
      const chipProper = selectedKeyword.shadowRoot!.querySelector<HTMLElement>(
          '#chip-proper')!;
      const separator =
          selectedKeyword.shadowRoot!.querySelector<HTMLElement>('#separator')!;
      const clearIcon = clearAll.shadowRoot.querySelector('cr-icon')!;

      const locationBarStyle = window.getComputedStyle(locationBar);
      const chipBeforeStyle = window.getComputedStyle(chipProper, '::before');
      const separatorStyle = window.getComputedStyle(separator);
      const clearIconStyle = window.getComputedStyle(clearIcon);

      if (prefersReducedMotion) {
        assertEquals('none', locationBarStyle.transitionProperty);
        assertEquals('0s', locationBarStyle.transitionDuration);
        assertEquals('none', chipBeforeStyle.transitionProperty);
        assertEquals('0s', chipBeforeStyle.transitionDuration);
        assertEquals('none', separatorStyle.transitionProperty);
        assertEquals('0s', separatorStyle.transitionDuration);
        assertEquals('0s, 0s', clearIconStyle.transitionDuration);
      } else {
        assertEquals('background-color', locationBarStyle.transitionProperty);
        assertEquals('0.2s', locationBarStyle.transitionDuration);
        assertEquals('opacity', chipBeforeStyle.transitionProperty);
        assertEquals('0.25s', chipBeforeStyle.transitionDuration);
        assertEquals('background-color', separatorStyle.transitionProperty);
        assertEquals('0.16s', separatorStyle.transitionDuration);
        assertEquals('0.15s, 0.15s', clearIconStyle.transitionDuration);
      }
    } finally {
      document.documentElement.style.removeProperty(
          '--duration-selected-keyword-separator-fade-in');
    }
  });
});

suite('LocationBarPermissionChipFocusRequest', function() {
  let browserProxy: TestToolbarBrowserProxy;
  let locationBar: LocationBarElement;
  const focusRequestListeners: FocusRequestListener[] = [];

  setup(async () => {
    focusRequestListeners.length = 0;
    browserProxy = new TestToolbarBrowserProxy();
    browserProxy.addFocusRequestListener = (listener) => {
      focusRequestListeners.push(listener);
      return 1;
    };
    BrowserProxyImpl.setInstance(browserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    locationBar = document.createElement('location-bar');
    document.body.appendChild(locationBar);
    await microtasksFinished();
    assertTrue(focusRequestListeners.length > 0);
  });

  function requestPermissionChipsFocus() {
    for (const listener of focusRequestListeners) {
      listener(FocusRequestTarget.kPermissionChips);
    }
  }

  // The browser assumes that a chip takes focus, so the WebUI reports the
  // result.
  test('Reports focusing the chips', async () => {
    const state = locationBar.locationBarState;
    locationBar.locationBarState = {
      ...state,
      lhsChipsState: {
        ...state.lhsChipsState,
        permissionDashboard: {
          ...state.lhsChipsState.permissionDashboard,
          requestChip: {
            ...state.lhsChipsState.permissionDashboard.requestChip,
            isVisible: true,
          },
        },
      },
    };
    await microtasksFinished();

    requestPermissionChipsFocus();
    assertEquals(
        LocationBarFocusWithin.kPermissionChips,
        browserProxy.toolbarUIHandler.getArgs('onLocationBarFocusWithinChanged')
            .at(-1));
  });

  test('Reports failing to focus the chips', () => {
    // There is no chip to focus.
    requestPermissionChipsFocus();
    assertDeepEquals(
        [LocationBarFocusWithin.kNone],
        browserProxy.toolbarUIHandler.getArgs(
            'onLocationBarFocusWithinChanged'));
  });
});
