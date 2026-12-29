// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-test/strings.m.js';
import 'chrome://resources/cr_components/composebox/contextual_entrypoint_and_menu.js';

import {TabSuggestionsState} from 'chrome://resources/cr_components/composebox/common.js';
import type {ContextualEntrypointAndMenuElement} from 'chrome://resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import type {ContextualEntrypointButtonElement} from 'chrome://resources/cr_components/composebox/contextual_entrypoint_button.js';
import {MojoPluralStringProxy} from 'chrome://resources/cr_components/search/mojo_plural_string_proxy.js';
import {FocusOutlineManager} from 'chrome://resources/js/focus_outline_manager.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {getDeepActiveElement} from 'chrome://resources/js/util.js';
import type {TabInfo} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {ToolMode} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {InputState} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {MockTimer} from 'chrome://webui-test/mock_timer.js';
import {TestPluralStringProxy} from 'chrome://webui-test/test_plural_string_proxy.js';
import {$$, eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createValidInputState} from './composebox_test_utils.js';

suite('ContextualEntrypointAndMenu', () => {
  let entrypointAndMenu: ContextualEntrypointAndMenuElement;

  async function createComponent(
      inputState: InputState|null = createValidInputState()) {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    entrypointAndMenu =
        document.createElement('cr-composebox-contextual-entrypoint-and-menu');
    Object.assign(entrypointAndMenu, {
      inputState,
      tabSuggestionsState: TabSuggestionsState.LOADED,
    });
    document.body.appendChild(entrypointAndMenu);
    await microtasksFinished();
  }

  setup(async () => {
    MojoPluralStringProxy.setInstance(new TestPluralStringProxy());
    loadTimeData.overrideValues({
      composeboxShowContextMenuDescription: true,
    });
    await createComponent();
  });

  test('context menu description hides in tool mode', async () => {
    // Initial state: not in tool mode. Description should be shown.
    let entrypointButton = $$(entrypointAndMenu, '#entrypointButton') as
        ContextualEntrypointButtonElement;
    assertTrue(!!entrypointButton);
    assertTrue(entrypointButton.showContextMenuDescription);

    // Enter tool mode.
    entrypointButton.inputState = {
      ...createValidInputState(),
      activeTool: ToolMode.kDeepSearch,
    };
    await microtasksFinished();

    // In tool mode. Description should be hidden.
    entrypointButton = $$(entrypointAndMenu, '#entrypointButton') as
        ContextualEntrypointButtonElement;
    assertTrue(!!entrypointButton);
    assertFalse(entrypointButton.showContextMenuDescription);

    // Exit tool mode.
    entrypointAndMenu.inputState = {
      ...createValidInputState(),
      activeTool: ToolMode.kUnspecified,
    };
    await microtasksFinished();

    // Back to unspecified mode. Description should be shown again.
    entrypointButton = $$(entrypointAndMenu, '#entrypointButton') as
        ContextualEntrypointButtonElement;
    assertTrue(!!entrypointButton);
    assertTrue(entrypointButton.showContextMenuDescription);
  });

  test('context menu shown on entrypoint click event', async () => {
    const openedPromise =
        eventToPromise('context-menu-opened', entrypointAndMenu);
    // Act.
    const entrypointButton = $$(entrypointAndMenu, '#entrypointButton');
    assertTrue(!!entrypointButton);
    entrypointButton.dispatchEvent(new Event('context-menu-entrypoint-click'));
    await openedPromise;

    // Assert.
    assertTrue(entrypointAndMenu.$.menu.open);
  });

  test('entrypoint button is displayed with valid input state', () => {
    const entrypoint = $$(entrypointAndMenu, '#entrypointButton');

    assertTrue(!!entrypoint);
  });

  test('entrypoint button is hidden with invalid input state', async () => {
    entrypointAndMenu.inputState = null;
    await microtasksFinished();

    const entrypoint = $$(entrypointAndMenu, '#entrypointButton');

    assertFalse(!!entrypoint);
  });

  test('getEntrypoint returns the "+" only while it renders', async () => {
    const entrypoint = await entrypointAndMenu.getEntrypoint();
    assertTrue(!!entrypoint);
    assertEquals('entrypoint', entrypoint.id);

    entrypointAndMenu.inputState = null;
    assertEquals(null, await entrypointAndMenu.getEntrypoint());
  });

  test('reports the STS icon gone when the "+" stops rendering', async () => {
    const whenShown = eventToPromise<CustomEvent<HTMLElement|null>>(
        'smart-tab-sharing-icon-changed', entrypointAndMenu);
    entrypointAndMenu.smartTabSharingActive = true;
    assertTrue(!!(await whenShown).detail);

    const whenGone = eventToPromise<CustomEvent<HTMLElement|null>>(
        'smart-tab-sharing-icon-changed', entrypointAndMenu);
    entrypointAndMenu.inputState = null;
    assertEquals(null, (await whenGone).detail);
  });

  test('menu does not open if entrypoint button is hidden', async () => {
    entrypointAndMenu.inputState = null;
    await microtasksFinished();

    assertFalse(!!$$(entrypointAndMenu, '#entrypointButton'));

    // Attempt to open the menu.
    entrypointAndMenu.openMenuForMultiSelection();
    await microtasksFinished();

    // The menu should remain closed when the button is hidden.
    assertFalse(entrypointAndMenu.$.menu.open);
  });

  test('menu opens asynchronously once input state becomes valid', async () => {
    entrypointAndMenu.inputState = null;
    await microtasksFinished();

    // Attempt to open the menu.
    entrypointAndMenu.openMenuForMultiSelection();
    await microtasksFinished();

    // The menu should remain closed when the button is hidden.
    assertFalse(entrypointAndMenu.$.menu.open);

    // Provide a valid inputState.
    entrypointAndMenu.inputState = createValidInputState();
    await microtasksFinished();

    // The menu should now open.
    assertTrue(entrypointAndMenu.$.menu.open);
  });

  test('invalid input state clears pending menu open request', async () => {
    entrypointAndMenu.inputState = null;
    await microtasksFinished();

    assertFalse(!!$$(entrypointAndMenu, '#entrypointButton'));

    // Attempt to open the menu.
    entrypointAndMenu.openMenuForMultiSelection();
    await microtasksFinished();

    // The menu should remain closed when the button is hidden.
    assertFalse(entrypointAndMenu.$.menu.open);

    // Provide an invalid inputState by clearing the allowed inputs, tools,
    // and models.
    entrypointAndMenu.inputState = {
      ...createValidInputState(),
      allowedInputTypes: [],
      allowedTools: [],
      allowedModels: [],
    };
    await microtasksFinished();

    // Provide a valid inputState.
    entrypointAndMenu.inputState = createValidInputState();
    await microtasksFinished();

    // The menu should remain closed because the pending open request was
    // cleared.
    assertFalse(entrypointAndMenu.$.menu.open);
  });

  test('event fired on context menu open and close', async () => {
    // Act open menu.
    const openEventPromise =
        eventToPromise('context-menu-opened', entrypointAndMenu);
    entrypointAndMenu.openMenuForMultiSelection();
    await microtasksFinished();

    const entrypointButton = $$(entrypointAndMenu, '#entrypointButton');
    assertTrue(!!entrypointButton);

    // Assert open menu.
    assertTrue(entrypointAndMenu.$.menu.open);
    assertTrue(!!(await openEventPromise));
    assertTrue(entrypointButton.hasAttribute('menu-open'));

    // Act close menu.
    const closeEventPromise =
        eventToPromise('context-menu-closed', entrypointAndMenu);
    entrypointAndMenu.closeMenu();

    // Assert close menu.
    assertTrue(!!(await closeEventPromise));
    await microtasksFinished();
    assertFalse(entrypointButton.hasAttribute('menu-open'));
  });

  test('DisableAutoRepositionForwardsToInnerMenu', async () => {
    entrypointAndMenu.disableAutoReposition = true;
    await entrypointAndMenu.updateComplete;

    const innerActionMenu = entrypointAndMenu.$.menu;
    assertTrue(innerActionMenu.disableAutoReposition);

    await innerActionMenu.updateComplete;
    assertFalse(innerActionMenu.$.menu.hasAttribute('auto-reposition'));
    assertFalse(innerActionMenu.$.menu.autoReposition);
  });

  test('DefaultPathPreservesAutoRepositionThroughWrapperChain', async () => {
    const innerActionMenu = entrypointAndMenu.$.menu;
    await entrypointAndMenu.updateComplete;
    assertFalse(innerActionMenu.disableAutoReposition);
    assertTrue(innerActionMenu.$.menu.hasAttribute('auto-reposition'));
    assertTrue(innerActionMenu.$.menu.autoReposition);
  });

  suite('aimThreadRestoredTabs', () => {
    test(
        'forwards aimThreadRestoredTabs to entrypoint button and action menu',
        async () => {
          const restoredTabs: TabInfo[] = [
            {
              tabId: 1,
              title: 'Tab 1',
              url: 'about:blank?1',
              showInCurrentTabChip: false,
              showInPreviousTabChip: false,
              isLoading: false,
              recentTab: false,
              lastActive: {internalValue: 0n},
            },
            {
              tabId: 2,
              title: 'Tab 2',
              url: 'about:blank?2',
              showInCurrentTabChip: false,
              showInPreviousTabChip: false,
              isLoading: false,
              recentTab: false,
              lastActive: {internalValue: 0n},
            },
          ];

          entrypointAndMenu.aimThreadRestoredTabs = restoredTabs;
          await entrypointAndMenu.updateComplete;

          const entrypointButton = $$(entrypointAndMenu, '#entrypointButton') as
              ContextualEntrypointButtonElement;
          assertTrue(!!entrypointButton);
          assertEquals(restoredTabs, entrypointButton.restoredTabs);

          const menu = entrypointAndMenu.$.menu;
          assertTrue(!!menu);
          assertEquals(restoredTabs, menu.aimThreadRestoredTabs);
        });
  });

  suite('SuggestionsLoadingDelay', () => {
    test(
        'click when not loaded and not loading requests load and delays opening',
        async () => {
          entrypointAndMenu.tabSuggestionsState =
              TabSuggestionsState.NOT_STARTED;
          entrypointAndMenu.menuOpenDelayMs = 1000;
          await microtasksFinished();

          let requestedLoad = false;
          entrypointAndMenu.addEventListener(
              'request-tab-suggestions-load', () => {
                requestedLoad = true;
              });

          const button = $$(entrypointAndMenu, '#entrypointButton')!;
          button.dispatchEvent(new Event('context-menu-entrypoint-click'));
          await microtasksFinished();

          assertTrue(requestedLoad);
          assertEquals(
              TabSuggestionsState.LOADING,
              entrypointAndMenu.tabSuggestionsState);
          assertFalse(entrypointAndMenu.$.menu.open);

          const openedPromise =
              eventToPromise('context-menu-opened', entrypointAndMenu);
          entrypointAndMenu.tabSuggestionsState = TabSuggestionsState.LOADED;
          await openedPromise;

          assertTrue(entrypointAndMenu.$.menu.open);
        });

    test('menu opening is delayed when suggestions are loading', async () => {
      entrypointAndMenu.tabSuggestionsState = TabSuggestionsState.LOADING;
      entrypointAndMenu.menuOpenDelayMs = 1000;
      await microtasksFinished();

      const button = $$(entrypointAndMenu, '#entrypointButton')!;
      button.dispatchEvent(new Event('context-menu-entrypoint-click'));
      await microtasksFinished();

      assertFalse(entrypointAndMenu.$.menu.open);

      const openedPromise =
          eventToPromise('context-menu-opened', entrypointAndMenu);
      entrypointAndMenu.tabSuggestionsState = TabSuggestionsState.LOADED;
      await openedPromise;

      assertTrue(entrypointAndMenu.$.menu.open);
    });

    test(
        'menu opening fallback opens after timeout if loading takes too long',
        async () => {
          const openedPromise =
              eventToPromise('context-menu-opened', entrypointAndMenu);
          entrypointAndMenu.tabSuggestionsState = TabSuggestionsState.LOADING;
          entrypointAndMenu.menuOpenDelayMs = 10;
          await microtasksFinished();

          const button = $$(entrypointAndMenu, '#entrypointButton')!;
          button.dispatchEvent(new Event('context-menu-entrypoint-click'));
          await microtasksFinished();

          assertFalse(entrypointAndMenu.$.menu.open);

          await openedPromise;

          assertTrue(entrypointAndMenu.$.menu.open);
        });

    test('menu opens immediately if not loading', async () => {
      const openedPromise =
          eventToPromise('context-menu-opened', entrypointAndMenu);
      const button = $$(entrypointAndMenu, '#entrypointButton')!;
      button.dispatchEvent(new Event('context-menu-entrypoint-click'));
      await openedPromise;

      assertTrue(entrypointAndMenu.$.menu.open);
    });

    test('hover event is fired', async () => {
      const hoverEventPromise =
          eventToPromise('context-menu-entrypoint-hover', entrypointAndMenu);

      const entrypointButton = $$(entrypointAndMenu, '#entrypointButton');
      assertTrue(!!entrypointButton);

      const hoverTarget = entrypointButton.shadowRoot!.querySelector('div')!;
      assertTrue(!!hoverTarget);
      hoverTarget.dispatchEvent(new Event('pointerenter'));

      assertTrue(!!(await hoverEventPromise));
    });

    test(
        'unboundedMenuEnabled property reflects and propagates to menu',
        async () => {
          entrypointAndMenu.unboundedMenuEnabled = true;
          await microtasksFinished();

          assertTrue(entrypointAndMenu.hasAttribute('unbounded-menu-enabled'));
          assertTrue(entrypointAndMenu.$.menu.unboundedMenuEnabled);

          entrypointAndMenu.unboundedMenuEnabled = false;
          await microtasksFinished();

          assertFalse(entrypointAndMenu.hasAttribute('unbounded-menu-enabled'));
          assertFalse(entrypointAndMenu.$.menu.unboundedMenuEnabled);
        });

    test(
        'composeboxContextMenuTooltipsEnabled propagates to menu', async () => {
          entrypointAndMenu.composeboxContextMenuTooltipsEnabled = true;
          await microtasksFinished();
          assertTrue(entrypointAndMenu.$.menu.contextMenuTooltipsEnabled);

          entrypointAndMenu.composeboxContextMenuTooltipsEnabled = false;
          await microtasksFinished();
          assertFalse(entrypointAndMenu.$.menu.contextMenuTooltipsEnabled);
        });

    test(
        'closeMenu cancels pending open timeout while tab suggestions load',
        async () => {
          entrypointAndMenu.tabSuggestionsState = TabSuggestionsState.LOADING;
          await microtasksFinished();

          const mockTimer = new MockTimer();
          mockTimer.install();
          try {
            entrypointAndMenu.openMenu();
            entrypointAndMenu.closeMenu();
            mockTimer.tick(entrypointAndMenu.menuOpenDelayMs);
          } finally {
            mockTimer.uninstall();
          }
          await microtasksFinished();

          assertFalse(entrypointAndMenu.$.menu.$.menu.open);
        });
  });
});

async function setupHostApiElement():
    Promise<ContextualEntrypointAndMenuElement> {
  MojoPluralStringProxy.setInstance(new TestPluralStringProxy());
  loadTimeData.overrideValues({
    composeboxShowContextMenuDescription: false,
  });
  document.body.innerHTML = window.trustedTypes!.emptyHTML;
  const element =
      document.createElement('cr-composebox-contextual-entrypoint-and-menu');
  Object.assign(element, {
    inputState: createValidInputState(),
    tabSuggestionsState: TabSuggestionsState.LOADED,
  });
  document.body.appendChild(element);
  await microtasksFinished();
  return element;
}

suite('ContextualEntrypointAndMenuHostApi', () => {
  let entrypointAndMenu: ContextualEntrypointAndMenuElement;

  function getEntrypointButton(): ContextualEntrypointButtonElement {
    const button = $$<ContextualEntrypointButtonElement>(
        entrypointAndMenu, '#entrypointButton');
    assertTrue(!!button);
    return button;
  }

  setup(async () => {
    entrypointAndMenu = await setupHostApiElement();
  });

  test('GetEntrypointResolvesToMenuAnchor', async () => {
    const entrypoint = await entrypointAndMenu.getEntrypoint();
    assertTrue(!!entrypoint);
    assertEquals(entrypointAndMenu.getMenuAnchor(), entrypoint);
  });

  test('GetMenuAnchorReturnsEntrypoint', () => {
    const anchor = entrypointAndMenu.getMenuAnchor();
    assertTrue(!!anchor);
    assertEquals(
        getEntrypointButton().shadowRoot.querySelector('#entrypoint'), anchor);
  });

  test('GetMenuAnchorAndA11yLabelWhenNotRendered', async () => {
    entrypointAndMenu.inputState = null;
    await microtasksFinished();
    assertEquals(null, entrypointAndMenu.getMenuAnchor());
    assertEquals('', entrypointAndMenu.getA11yLabel());
  });

  test('ReflectsMenuOpenAttributeOnOpenAndClose', async () => {
    assertFalse(entrypointAndMenu.hasAttribute('menu-open'));

    const opened = eventToPromise('context-menu-opened', entrypointAndMenu);
    entrypointAndMenu.openMenu();
    await opened;
    await microtasksFinished();
    assertTrue(entrypointAndMenu.hasAttribute('menu-open'));

    const closed = eventToPromise('context-menu-closed', entrypointAndMenu);
    entrypointAndMenu.closeMenu();
    await closed;
    await microtasksFinished();
    assertFalse(entrypointAndMenu.hasAttribute('menu-open'));
  });

  test('CloseMenuClearsMenuOpenWhenShowAtDidNotOpen', async () => {
    entrypointAndMenu.$.menu.showAt = () => {};
    entrypointAndMenu.openMenu();
    await microtasksFinished();
    assertFalse(entrypointAndMenu.hasAttribute('menu-open'));
    assertFalse(getEntrypointButton().classList.contains('menu-open'));

    entrypointAndMenu.unboundedMenuEnabled = true;
    await microtasksFinished();
    const opened = eventToPromise('context-menu-opened', entrypointAndMenu);
    entrypointAndMenu.openMenu();
    await opened;
    await microtasksFinished();
    assertTrue(entrypointAndMenu.hasAttribute('menu-open'));

    const closed = eventToPromise('context-menu-closed', entrypointAndMenu);
    entrypointAndMenu.closeMenu();
    await closed;
    await microtasksFinished();
    assertFalse(entrypointAndMenu.hasAttribute('menu-open'));
  });

  test('RepositionMenuIsNoOpWhileClosed', () => {
    let repositionCount = 0;
    entrypointAndMenu.$.menu.reposition = () => repositionCount++;
    entrypointAndMenu.repositionMenu();
    assertEquals(0, repositionCount);
  });

  test('OpenMenuOpensAndRepositionMenuRepositionsOpenMenu', async () => {
    const opened = eventToPromise('context-menu-opened', entrypointAndMenu);
    entrypointAndMenu.openMenu();
    await opened;
    assertTrue(entrypointAndMenu.$.menu.open);

    let repositionCount = 0;
    let anchorArg: HTMLElement|undefined;
    entrypointAndMenu.$.menu.reposition = (anchor?: HTMLElement) => {
      repositionCount++;
      anchorArg = anchor;
    };
    entrypointAndMenu.repositionMenu();
    assertEquals(1, repositionCount);
    assertEquals(entrypointAndMenu.getMenuAnchor(), anchorArg);
    entrypointAndMenu.closeMenu();
  });

  test('ButtonReportsMenuStateToAssistiveTechnology', async () => {
    const anchor = entrypointAndMenu.getMenuAnchor()!;
    assertEquals('menu', anchor.getAttribute('aria-haspopup'));
    assertEquals('false', anchor.getAttribute('aria-expanded'));

    const opened = eventToPromise('context-menu-opened', entrypointAndMenu);
    entrypointAndMenu.openMenu();
    await opened;
    await microtasksFinished();
    assertEquals(
        'true',
        entrypointAndMenu.getMenuAnchor()!.getAttribute('aria-expanded'));

    // The dialog reports closing asynchronously.
    const closed = eventToPromise('context-menu-closed', entrypointAndMenu);
    entrypointAndMenu.closeMenu();
    await closed;
    await microtasksFinished();
    assertEquals(
        'false',
        entrypointAndMenu.getMenuAnchor()!.getAttribute('aria-expanded'));
  });

  test('BareButtonOmitsAriaExpanded', async () => {
    const button =
        document.createElement('cr-composebox-contextual-entrypoint-button');
    button.inputState = createValidInputState();
    document.body.appendChild(button);
    await microtasksFinished();
    const entrypoint = button.shadowRoot.querySelector('#entrypoint');
    assertTrue(!!entrypoint);
    assertEquals('menu', entrypoint.getAttribute('aria-haspopup'));
    assertFalse(entrypoint.hasAttribute('aria-expanded'));
  });
  test('GetA11yLabelReturnsEntrypointLabel', () => {
    const label = entrypointAndMenu.getA11yLabel();
    assertTrue(!!label);
    assertEquals(
        entrypointAndMenu.getMenuAnchor()!.getAttribute('aria-label'), label);
  });

  test('ForwardsAndReflectsButtonProperties', async () => {
    const button = getEntrypointButton();
    function assertForwarded(value: boolean) {
      assertEquals(
          value,
          entrypointAndMenu.hasAttribute('apply-context-button-background'));
      assertEquals(value, entrypointAndMenu.hasAttribute('is-oblong-shape'));
      assertEquals(value, entrypointAndMenu.hasAttribute('has-virtual-focus'));
      assertEquals(value, button.applyContextButtonBackground);
      assertEquals(value, button.isOblongShape);
      assertEquals(value, button.hasVirtualFocus);
    }

    // The defaults leave the button and the host unchanged.
    assertForwarded(false);

    entrypointAndMenu.applyContextButtonBackground = true;
    entrypointAndMenu.isOblongShape = true;
    entrypointAndMenu.hasVirtualFocus = true;
    await microtasksFinished();
    assertForwarded(true);

    entrypointAndMenu.applyContextButtonBackground = false;
    entrypointAndMenu.isOblongShape = false;
    entrypointAndMenu.hasVirtualFocus = false;
    await microtasksFinished();
    assertForwarded(false);
  });

  test('KeepOpenOnResizeKeepsMenuOpen', async () => {
    entrypointAndMenu.keepOpenOnResize = true;
    await microtasksFinished();
    const opened = eventToPromise('context-menu-opened', entrypointAndMenu);
    entrypointAndMenu.openMenu();
    await opened;

    window.dispatchEvent(new Event('resize'));
    assertTrue(entrypointAndMenu.$.menu.open);

    entrypointAndMenu.keepOpenOnResize = false;
    await microtasksFinished();
    window.dispatchEvent(new Event('resize'));
    assertFalse(entrypointAndMenu.$.menu.open);
  });

  test('NonModalOpensMenuInPlace', async () => {
    const metrics = fakeMetricsPrivate();
    const clickMetric = 'ContextualSearch.ContextMenuEntry.Clicked.' +
        loadTimeData.getString('composeboxSource');
    entrypointAndMenu.nonModal = true;
    await microtasksFinished();
    let opened = eventToPromise('context-menu-opened', entrypointAndMenu);
    entrypointAndMenu.getMenuAnchor()!.click();
    await opened;
    await microtasksFinished();
    const dialog = entrypointAndMenu.$.menu.getDialog();
    assertTrue(dialog.open);
    assertFalse(dialog.matches(':modal'));
    assertEquals(1, metrics.count(clickMetric));

    // Calling openMenu() while open is a no-op, whereas clicking the
    // entrypoint again toggles the non-modal menu closed without
    // double-counting the entrypoint-clicked metric.
    entrypointAndMenu.openMenu();
    await microtasksFinished();
    assertTrue(dialog.open);

    const closed = eventToPromise('context-menu-closed', entrypointAndMenu);
    entrypointAndMenu.getMenuAnchor()!.click();
    await closed;
    assertFalse(dialog.open);
    assertEquals(1, metrics.count(clickMetric));

    entrypointAndMenu.nonModal = false;
    await microtasksFinished();
    opened = eventToPromise('context-menu-opened', entrypointAndMenu);
    entrypointAndMenu.openMenu();
    await opened;
    assertTrue(dialog.matches(':modal'));
    entrypointAndMenu.closeMenu();
  });

  test('UseScreenBoundsMeasuresAgainstScreen', async () => {
    // A host window much smaller than the menu, like an unbounded element's
    // host, on a tall screen.
    const innerHeight = Object.getOwnPropertyDescriptor(window, 'innerHeight')!;
    const screenY = Object.getOwnPropertyDescriptor(window, 'screenY')!;
    Object.defineProperty(
        window, 'innerHeight', {value: 60, configurable: true});
    Object.defineProperty(window, 'screenY', {value: 0, configurable: true});
    Object.defineProperty(
        window.screen, 'availHeight', {value: 2000, configurable: true});
    try {
      const maxHeight = async () => {
        const opened = eventToPromise('context-menu-opened', entrypointAndMenu);
        entrypointAndMenu.openMenu();
        await opened;
        const value = entrypointAndMenu.$.menu.$.menu.style.getPropertyValue(
            '--contextual-menu-max-height');
        entrypointAndMenu.closeMenu();
        return parseInt(value, 10);
      };

      // Limited to the window, so clamped to the minimum height.
      assertEquals(100, await maxHeight());

      entrypointAndMenu.useScreenBounds = true;
      await microtasksFinished();
      assertTrue(await maxHeight() > 100);
    } finally {
      Object.defineProperty(window, 'innerHeight', innerHeight);
      Object.defineProperty(window, 'screenY', screenY);
      delete (window.screen as {availHeight?: number}).availHeight;
    }
  });

  test('UseScreenBoundsHonorsAvailTop', async () => {
    // A secondary display below the primary one: the window sits at the top
    // of a 300px-tall screen whose top edge is at y=1000.
    const innerHeight = Object.getOwnPropertyDescriptor(window, 'innerHeight')!;
    const screenY = Object.getOwnPropertyDescriptor(window, 'screenY')!;
    Object.defineProperty(
        window, 'innerHeight', {value: 60, configurable: true});
    Object.defineProperty(window, 'screenY', {value: 1000, configurable: true});
    Object.defineProperty(
        window.screen, 'availTop', {value: 1000, configurable: true});
    Object.defineProperty(
        window.screen, 'availHeight', {value: 300, configurable: true});
    entrypointAndMenu.useScreenBounds = true;
    await microtasksFinished();
    try {
      const opened = eventToPromise('context-menu-opened', entrypointAndMenu);
      entrypointAndMenu.openMenu();
      await opened;
      const maxHeight = parseInt(
          entrypointAndMenu.$.menu.$.menu.style.getPropertyValue(
              '--contextual-menu-max-height'),
          10);
      // Without `availTop`, the menu would think the screen ends 700px above
      // the window and open upward, off the screen.
      const dialog = entrypointAndMenu.$.menu.getDialog();
      assertTrue(dialog.getBoundingClientRect().top >= 0);
      assertTrue(maxHeight <= 300);
      entrypointAndMenu.closeMenu();
    } finally {
      Object.defineProperty(window, 'innerHeight', innerHeight);
      Object.defineProperty(window, 'screenY', screenY);
      delete (window.screen as {availTop?: number}).availTop;
      delete (window.screen as {availHeight?: number}).availHeight;
    }
  });

  test('ForwardsScreenOriginToMenu', async () => {
    assertEquals(null, entrypointAndMenu.$.menu.screenOrigin);

    entrypointAndMenu.screenOrigin = {x: 12, y: 34};
    await microtasksFinished();
    assertDeepEquals({x: 12, y: 34}, entrypointAndMenu.$.menu.screenOrigin);

    entrypointAndMenu.screenOrigin = null;
    await microtasksFinished();
    assertEquals(null, entrypointAndMenu.$.menu.screenOrigin);
  });

  test('UseScreenBoundsAlwaysSetsMaxHeightWhenAnchoredRight', async () => {
    // A 300px-tall screen where the menu fits neither above nor below the
    // entrypoint but fits beside it.
    const screenY = Object.getOwnPropertyDescriptor(window, 'screenY')!;
    const screenX = Object.getOwnPropertyDescriptor(window, 'screenX')!;
    Object.defineProperty(window, 'screenY', {value: 0, configurable: true});
    Object.defineProperty(window, 'screenX', {value: 0, configurable: true});
    Object.defineProperty(
        window.screen, 'availTop', {value: 0, configurable: true});
    Object.defineProperty(
        window.screen, 'availLeft', {value: 0, configurable: true});
    Object.defineProperty(
        window.screen, 'availHeight', {value: 300, configurable: true});
    Object.defineProperty(
        window.screen, 'availWidth', {value: 2000, configurable: true});
    entrypointAndMenu.useScreenBounds = true;
    await microtasksFinished();
    const dialog = entrypointAndMenu.$.menu.getDialog();
    try {
      const rect = entrypointAndMenu.getMenuAnchor()!.getBoundingClientRect();
      const spaceAbove = rect.top;
      const spaceBelow = 300 - rect.bottom;
      // Taller than either side with the buffer, but shorter than the screen.
      const menuHeight = Math.max(spaceAbove, spaceBelow) - 16 + 1;
      const availableSpace = 300 - 2 * 16;
      assertTrue(menuHeight <= availableSpace);
      Object.defineProperty(
          dialog, 'scrollHeight', {value: menuHeight, configurable: true});

      const opened = eventToPromise('context-menu-opened', entrypointAndMenu);
      entrypointAndMenu.openMenu();
      await opened;
      assertEquals(
          `${availableSpace}px`,
          entrypointAndMenu.$.menu.$.menu.style.getPropertyValue(
              '--contextual-menu-max-height'));
      entrypointAndMenu.closeMenu();
    } finally {
      delete (dialog as {scrollHeight?: number}).scrollHeight;
      Object.defineProperty(window, 'screenY', screenY);
      Object.defineProperty(window, 'screenX', screenX);
      delete (window.screen as {availTop?: number}).availTop;
      delete (window.screen as {availLeft?: number}).availLeft;
      delete (window.screen as {availHeight?: number}).availHeight;
      delete (window.screen as {availWidth?: number}).availWidth;
    }
  });
});

suite('ContextualEntrypointAndMenuFocusTest', () => {
  let entrypointAndMenu: ContextualEntrypointAndMenuElement;

  setup(async () => {
    entrypointAndMenu = await setupHostApiElement();
  });

  test('RepositionMenuKeepsFocusedItem', async () => {
    const opened = eventToPromise('context-menu-opened', entrypointAndMenu);
    entrypointAndMenu.openMenu();
    await opened;
    const items =
        entrypointAndMenu.$.menu.shadowRoot.querySelectorAll<HTMLElement>(
            'button.dropdown-item:not([disabled])');
    assertTrue(items.length > 1);
    const item = items[1]!;

    const focusOutlineManager = FocusOutlineManager.forDocument(document);
    const wasVisible = focusOutlineManager.visible;
    focusOutlineManager.visible = true;
    try {
      item.focus();
      entrypointAndMenu.repositionMenu();
      assertEquals(item, getDeepActiveElement());
      await new Promise(resolve => requestAnimationFrame(resolve));
      await new Promise(resolve => requestAnimationFrame(resolve));
      assertEquals(item, getDeepActiveElement());
    } finally {
      focusOutlineManager.visible = wasVisible;
      entrypointAndMenu.closeMenu();
    }
  });

  test('RepositionMenuDoesNotRestoreFocusAfterClose', async () => {
    const opened = eventToPromise('context-menu-opened', entrypointAndMenu);
    entrypointAndMenu.openMenu();
    await opened;
    const items =
        entrypointAndMenu.$.menu.shadowRoot.querySelectorAll<HTMLElement>(
            'button.dropdown-item:not([disabled])');
    assertTrue(items.length > 1);
    const item = items[1]!;
    item.focus();

    entrypointAndMenu.repositionMenu();
    let postCloseFocusCalls = 0;
    const origFocus = item.focus.bind(item);
    item.focus = (options?: FocusOptions) => {
      postCloseFocusCalls++;
      origFocus(options);
    };

    entrypointAndMenu.closeMenu();
    await new Promise(resolve => requestAnimationFrame(resolve));
    await new Promise(resolve => requestAnimationFrame(resolve));
    assertFalse(entrypointAndMenu.$.menu.open);
    assertEquals(0, postCloseFocusCalls);
    assertNotEquals(item, getDeepActiveElement());
  });
});
