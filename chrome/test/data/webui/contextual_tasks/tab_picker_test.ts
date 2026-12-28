// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://contextual-tasks/strings.m.js';
import 'chrome://contextual-tasks/contextual_tasks_extension/tab_picker.js';

import {ExtensionBrowserProxyImpl} from 'chrome://contextual-tasks/contextual_tasks_browser_proxy.js';
import type {TabPickerAppElement} from 'chrome://contextual-tasks/contextual_tasks_extension/tab_picker.js';
import {TabPickerBrowserProxyImpl, TabPickerUnboundedPresentationResult} from 'chrome://contextual-tasks/contextual_tasks_extension/tab_picker.js';
import type {TabPickerBrowserProxy} from 'chrome://contextual-tasks/contextual_tasks_extension/tab_picker.js';
import {SingleTabMenuItemAction} from 'chrome://resources/cr_components/composebox/common.js';
import {assert} from 'chrome://resources/js/assert.js';
import {getUrlForCss} from 'chrome://resources/js/icon.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {PageCallbackRouter as SearchboxPageCallbackRouter} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {PageRemote as SearchboxPageRemote, TabInfo} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {InputType} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {InputState} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {MockInputState} from 'chrome://webui-test/cr_components/searchbox/searchbox_test_utils.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestExtensionBrowserProxy} from './test_contextual_tasks_browser_proxy.js';

class TestTabPickerBrowserProxy extends TestBrowserProxy implements
    TabPickerBrowserProxy {
  private recentTabs_: TabInfo[] = [];
  private inputState_: InputState = new MockInputState({maxTotalInputs: 10});
  private callbackRouter_: SearchboxPageCallbackRouter =
      new SearchboxPageCallbackRouter();
  readonly callbackRouterRemote: SearchboxPageRemote =
      this.callbackRouter_.$.bindNewPipeAndPassRemote();
  private smartTabSharingActive_: boolean = false;
  private waitForTabFaviconLoadHandler_:
      (tabId: number) => Promise<{faviconDataUrl: string | null}> = () => {
        return Promise.resolve({faviconDataUrl: null});
      };

  constructor() {
    super([
      'getRecentTabs',
      'getPluralString',
      'addTabContext',
      'deleteTabContext',
      'getInputState',
      'setSmartTabSharingActive',
      'getSmartTabSharingActive',
      'waitForTabFaviconLoad',
    ]);
  }

  getSearchboxCallbackRouter(): SearchboxPageCallbackRouter {
    return this.callbackRouter_;
  }

  setRecentTabs(tabs: TabInfo[]) {
    this.recentTabs_ = tabs;
  }

  setInputState(state: InputState) {
    this.inputState_ = state;
  }

  getInputState(): Promise<{state: InputState}> {
    this.methodCalled('getInputState');
    return Promise.resolve({state: this.inputState_});
  }

  getRecentTabs() {
    this.methodCalled('getRecentTabs');
    return Promise.resolve({tabs: this.recentTabs_});
  }

  getPluralString(messageName: string, count: number) {
    this.methodCalled('getPluralString', messageName, count);
    if (messageName === 'sharingTabs') {
      return Promise.resolve(
          count === 1 ? 'Sharing 1 tab' : `Sharing ${count} tabs`);
    }
    return Promise.resolve('');
  }

  addTabContext(tabId: number) {
    this.methodCalled('addTabContext', tabId);
  }

  deleteTabContext(tabId: number) {
    this.methodCalled('deleteTabContext', tabId);
  }

  setSmartTabSharingActive(active: boolean) {
    this.smartTabSharingActive_ = active;
    this.methodCalled('setSmartTabSharingActive', active);
  }

  getSmartTabSharingActive() {
    this.methodCalled('getSmartTabSharingActive');
    return Promise.resolve({active: this.smartTabSharingActive_});
  }

  setWaitForTabFaviconLoadHandler(
      handler: (tabId: number) => Promise<{faviconDataUrl: string | null}>) {
    this.waitForTabFaviconLoadHandler_ = handler;
  }

  waitForTabFaviconLoad(tabId: number) {
    this.methodCalled('waitForTabFaviconLoad', tabId);
    return this.waitForTabFaviconLoadHandler_(tabId);
  }
}

function createTabInfo(
    id: number, title: string, url: string, recentTab = false): TabInfo {
  return {
    tabId: id,
    showInCurrentTabChip: false,
    showInPreviousTabChip: false,
    isLoading: false,
    recentTab,
    title,
    url,
    lastActive: {internalValue: 0n},
  };
}

suite('TabPickerTest', () => {
  let app: TabPickerAppElement;
  let testProxy: TestTabPickerBrowserProxy;
  let extensionBrowserProxy: TestExtensionBrowserProxy;
  let metrics: MetricsTracker;

  const tab0 =
      createTabInfo(1, 'Tab One', 'https://example.com/1', /*recentTab=*/ true);
  const tab1 = createTabInfo(2, 'Tab Two', 'https://example.com/2');
  const tab2 = createTabInfo(3, 'Tab Three', 'https://example.com/3');
  const mockTabs: TabInfo[] = [tab0, tab1, tab2];

  suiteSetup(() => {
    // tab-picker-app opens and closes its menu on hover, and cr-action-menu
    // focuses items on mouseover. The bot's real mouse cursor can rest over
    // the test window (seen on win-rel), so Blink dispatches trusted hover
    // events whenever the trigger or menu is laid out under it. These race
    // with the synthetic events the tests dispatch and flip the menu state.
    // Disable hit testing for the page so the real cursor never targets it.
    // dispatchEvent() and click() are not affected by `pointer-events`.
    document.body.style.pointerEvents = 'none';
  });

  suiteTeardown(() => {
    document.body.style.pointerEvents = '';
  });

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    metrics = fakeMetricsPrivate();

    // Stub the Unbounded Element API in unit tests so opening the menu does
    // not create an OS-level UnboundedSurfaceWindow (which can be dismissed by
    // background window focus changes when browser_tests run in parallel),
    // while setting visibility: visible to override the UA stylesheet rule
    // `[unbounded]:not(:unbounded) { visibility: hidden }` so menu items remain
    // focusable.
    const proto = HTMLElement.prototype as UnboundedElement;
    proto.showUnboundedElement = function(this: HTMLElement) {
      this.style.visibility = 'visible';
      return Promise.resolve();
    };
    proto.hideUnboundedElement = function(this: HTMLElement) {
      this.style.visibility = '';
      return Promise.resolve();
    };

    loadTimeData.overrideValues({
      shareTabs: 'Add tabs',
      stsMegaplusShareRelevantOpenTabs: 'Share relevant tabs',
      contextualTasksUnboundedMenuEnabled: true,
      contextualTasksSingleTabMenuItemEnabled: false,
      ShowContextMenuHeaders: true,
      composeboxTabsHeaderEnabled: true,
      tabsHeader: 'Tabs',
    });

    extensionBrowserProxy = new TestExtensionBrowserProxy();
    ExtensionBrowserProxyImpl.setInstance(extensionBrowserProxy);

    testProxy = new TestTabPickerBrowserProxy();
    testProxy.setRecentTabs(mockTabs);
    TabPickerBrowserProxyImpl.setInstance(testProxy);

    app = document.createElement('tab-picker-app');
    document.body.appendChild(app);

    await testProxy.whenCalled('getRecentTabs');
    await microtasksFinished();
  });

  test('Component renders trigger button', () => {
    assertTrue(isVisible(app.$.shareTabsTrigger));
    const label = app.$.shareTabsTrigger.querySelector('.tab-title');
    assertTrue(isVisible(label));
    assert(label);
    assertEquals('Add tabs', label.textContent.trim());

    const triggerStyle = window.getComputedStyle(app.$.shareTabsTrigger);
    assertEquals('Arial, sans-serif', triggerStyle.fontFamily);
    assertEquals('14px', triggerStyle.fontSize);
    assertEquals(
        '20px', triggerStyle.getPropertyValue('--iron-icon-height').trim());
    assertEquals(
        '20px', triggerStyle.getPropertyValue('--iron-icon-width').trim());
  });

  test('Hides dogfood feedback button by default', () => {
    assertFalse(app.dogfoodFeedbackEnabled);
    assertFalse(app.hasAttribute('dogfood-feedback-enabled'));
    assertEquals(null, app.shadowRoot.querySelector('#dogfoodFeedbackButton'));
  });

  test('Shows dogfood feedback button when attribute is set', async () => {
    // tab_picker.html sets the attribute through a template replacement.
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const dogfoodApp = document.createElement('tab-picker-app');
    dogfoodApp.setAttribute('dogfood-feedback-enabled', '');
    document.body.appendChild(dogfoodApp);
    await microtasksFinished();

    assertTrue(dogfoodApp.dogfoodFeedbackEnabled);
    const button = dogfoodApp.shadowRoot.querySelector<HTMLElement>(
        '#dogfoodFeedbackButton');
    assertTrue(!!button);
    assertTrue(isVisible(button));
    assertFalse(dogfoodApp.$.shareTabsTrigger.contains(button));
    assertEquals('Submit Contextual Tasks Dogfood Feedback', button.title);
    assertEquals(
        'Submit Contextual Tasks Dogfood Feedback',
        button.getAttribute('aria-label'));
  });

  test('Places dogfood feedback button to the left of the arrow', async () => {
    app.dogfoodFeedbackEnabled = true;
    await microtasksFinished();
    assertTrue(app.hasAttribute('dogfood-feedback-enabled'));

    const button =
        app.shadowRoot.querySelector<HTMLElement>('#dogfoodFeedbackButton');
    const faviconGroup = app.$.shareTabsTrigger.querySelector<HTMLElement>(
        'composebox-favicon-group');
    const arrow =
        app.$.shareTabsTrigger.querySelector<HTMLElement>('.share-tabs-arrow');
    assertTrue(!!button);
    assertTrue(!!faviconGroup);
    assertTrue(!!arrow);
    const faviconRect = faviconGroup.getBoundingClientRect();
    const buttonRect = button.getBoundingClientRect();
    const arrowRect = arrow.getBoundingClientRect();
    assertTrue(Math.round(faviconRect.right) <= Math.round(buttonRect.left));
    assertTrue(Math.round(buttonRect.right) <= Math.round(arrowRect.left));

    assertEquals(
        'rgba(31,31,31,0.08)',
        getComputedStyle(button)
            .getPropertyValue('--cr-icon-button-hover-background-color')
            .replace(/\s+/g, ''));
    app.setAttribute('dark-mode', '');
    assertEquals(
        'rgba(227,227,227,0.1)',
        getComputedStyle(button)
            .getPropertyValue('--cr-icon-button-hover-background-color')
            .replace(/\s+/g, ''));
  });

  test(
      'Dogfood feedback button opens feedback form and keeps menu closed',
      async () => {
        app.dogfoodFeedbackEnabled = true;
        await microtasksFinished();

        const button =
            app.shadowRoot.querySelector<HTMLElement>('#dogfoodFeedbackButton');
        assertTrue(!!button);

        // Moving the pointer across the trigger onto the feedback button
        // cancels the in-flight menu open, and pointerdown + click opens the
        // feedback form without opening #tabMenu.
        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerleave'));
        button.dispatchEvent(new PointerEvent('pointerenter'));
        button.dispatchEvent(new PointerEvent('pointerdown'));
        button.click();

        await extensionBrowserProxy.handler.whenCalled('openDogfoodFeedback');
        assertEquals(
            1,
            extensionBrowserProxy.handler.getCallCount('openDogfoodFeedback'));
        await microtasksFinished();
        assertFalse(app.$.tabMenu.open);

        // If #tabMenu is already open, interacting with the feedback button
        // closes it, and pressing ArrowRight while focused does not reopen it.
        await app.openTabMenuForTesting();
        assertTrue(app.$.tabMenu.open);
        button.dispatchEvent(new PointerEvent('pointerenter'));
        assertFalse(app.$.tabMenu.open);

        button.focus();
        button.dispatchEvent(
            new KeyboardEvent('keydown', {key: 'ArrowRight', bubbles: true}));
        await microtasksFinished();
        assertFalse(app.$.tabMenu.open);
      });

  test(
      'Opens tab menu on pointerenter and closes on pointerleave with delay',
      async () => {
        assertFalse(app.$.tabMenu.open);

        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
        await microtasksFinished();
        assertTrue(app.$.tabMenu.open);

        const originalSetTimeout = window.setTimeout.bind(window);
        const scheduledTimeouts: Array<number|undefined> = [];
        window.setTimeout =
            ((handler: TimerHandler, timeout?: number, ...args: unknown[]) => {
              scheduledTimeouts.push(timeout);
              return originalSetTimeout(handler, timeout, ...args);
            }) as typeof window.setTimeout;

        try {
          app.$.shareTabsTrigger.dispatchEvent(
              new PointerEvent('pointerleave'));
          assertEquals(1, scheduledTimeouts.length);
          assertEquals(50, scheduledTimeouts[0]);
          // Menu remains open immediately after pointer leave due to close
          // delay.
          assertTrue(app.$.tabMenu.open);

          // Cancel timer with pointerenter on trigger.
          app.$.shareTabsTrigger.dispatchEvent(
              new PointerEvent('pointerenter'));
          assertTrue(app.$.tabMenu.open);

          // Handoff from trigger to menu cancels close timer, and leaving menu
          // schedules close timer.
          app.$.shareTabsTrigger.dispatchEvent(
              new PointerEvent('pointerleave'));
          assertEquals(2, scheduledTimeouts.length);
          assertEquals(50, scheduledTimeouts[1]);
          app.$.tabMenu.dispatchEvent(new PointerEvent('pointerenter'));
          await new Promise(resolve => originalSetTimeout(resolve, 60));
          assertTrue(app.$.tabMenu.open);

          const closePromise = eventToPromise('close', app.$.tabMenu);
          app.$.tabMenu.dispatchEvent(new PointerEvent('pointerleave'));
          assertEquals(3, scheduledTimeouts.length);
          assertEquals(50, scheduledTimeouts[2]);
          assertTrue(app.$.tabMenu.open);
          await closePromise;
          assertFalse(app.$.tabMenu.open);
        } finally {
          window.setTimeout = originalSetTimeout;
        }
      });

  test(
      'Does not open unbounded menu if pointer leaves while setUnbounded ' +
          'is pending',
      async () => {
        const dialog = app.$.tabMenu.getDialog();
        dialog.removeAttribute('unbounded');

        let setUnboundedResolver = new PromiseResolver<boolean>();
        const originalSetUnbounded =
            app.$.tabMenu.setUnbounded.bind(app.$.tabMenu);
        const originalShowAt = app.$.tabMenu.showAt.bind(app.$.tabMenu);
        let showAtCalls = 0;
        app.$.tabMenu.setUnbounded = async () => {
          const result = await setUnboundedResolver.promise;
          dialog.setAttribute('unbounded', '');
          return result;
        };
        app.$.tabMenu.showAt = (...args) => {
          showAtCalls++;
          originalShowAt(...args);
        };

        try {
          // Pointer enters and then leaves while setUnbounded() is still
          // pending.
          app.$.shareTabsTrigger.dispatchEvent(
              new PointerEvent('pointerenter'));
          app.$.shareTabsTrigger.dispatchEvent(
              new PointerEvent('pointerleave'));

          // Wait for the close timer to fire while setUnbounded() is still in
          // flight, then resolve setUnbounded().
          await new Promise(resolve => window.setTimeout(resolve, 60));
          setUnboundedResolver.resolve(true);
          await microtasksFinished();

          assertFalse(app.$.tabMenu.open);
          assertFalse(app.tabMenuOpen);
          assertEquals(0, showAtCalls);

          // Concurrent pointerenter and keyboard activation after a completed
          // close timer open the menu once when setUnbounded() resolves.
          dialog.removeAttribute('unbounded');
          setUnboundedResolver = new PromiseResolver<boolean>();
          app.$.shareTabsTrigger.dispatchEvent(
              new PointerEvent('pointerenter'));
          app.$.shareTabsTrigger.dispatchEvent(
              new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
          setUnboundedResolver.resolve(true);
          await microtasksFinished();

          assertTrue(app.$.tabMenu.open);
          assertTrue(app.tabMenuOpen);
          assertEquals(1, showAtCalls);
        } finally {
          app.$.tabMenu.setUnbounded = originalSetUnbounded;
          app.$.tabMenu.showAt = originalShowAt;
        }
      });

  test(
      'Clears focus and active state when pointer leaves and menu closes',
      async () => {
        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
        await microtasksFinished();
        assertTrue(app.$.tabMenu.open);
        assertEquals(
            'true', app.$.shareTabsTrigger.getAttribute('aria-expanded'));

        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerleave'));
        assertFalse(document.activeElement === app.$.shareTabsTrigger);

        const closePromise = eventToPromise('close', app.$.tabMenu);
        app.$.tabMenu.close();
        await closePromise;
        await new Promise(resolve => requestAnimationFrame(resolve));
        await microtasksFinished();

        assertFalse(app.$.tabMenu.open);
        assertEquals(
            'false', app.$.shareTabsTrigger.getAttribute('aria-expanded'));
        assertFalse(document.activeElement === app.$.shareTabsTrigger);
      });

  test('Toggles tab menu on trigger click', async () => {
    assertFalse(app.$.tabMenu.open);

    app.$.shareTabsTrigger.click();
    await microtasksFinished();
    assertTrue(app.$.tabMenu.open);

    app.$.shareTabsTrigger.click();
    await microtasksFinished();
    assertFalse(app.$.tabMenu.open);
  });

  test('Opens tab menu with keyboard shortcuts', async () => {
    assertFalse(app.$.tabMenu.open);

    app.$.shareTabsTrigger.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'ArrowRight', bubbles: true}));
    await microtasksFinished();
    assertTrue(app.$.tabMenu.open);

    app.$.tabMenu.close();
    await microtasksFinished();
    assertFalse(app.$.tabMenu.open);

    app.$.shareTabsTrigger.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
    await microtasksFinished();
    assertTrue(app.$.tabMenu.open);
  });

  test('Cycles through tab menu items with Tab and Shift+Tab', async () => {
    app.$.shareTabsTrigger.focus();
    app.$.shareTabsTrigger.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
    await microtasksFinished();
    assertTrue(app.$.tabMenu.open);

    const items =
        app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
    assertEquals(3, items.length);
    assertEquals(items[0], app.shadowRoot.activeElement);

    // Tab forward through items and wrap around.
    items[0]!.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Tab', bubbles: true}));
    assertTrue(app.$.tabMenu.open);
    assertEquals(items[1], app.shadowRoot.activeElement);

    items[1]!.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Tab', bubbles: true}));
    assertTrue(app.$.tabMenu.open);
    assertEquals(items[2], app.shadowRoot.activeElement);

    items[2]!.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Tab', bubbles: true}));
    assertTrue(app.$.tabMenu.open);
    assertEquals(items[0], app.shadowRoot.activeElement);

    // Shift+Tab backward and wrap around.
    items[0]!.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Tab', shiftKey: true, bubbles: true}));
    assertTrue(app.$.tabMenu.open);
    assertEquals(items[2], app.shadowRoot.activeElement);

    // Escape closes the menu and restores focus to trigger.
    items[2]!.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Escape', bubbles: true}));
    await microtasksFinished();
    assertFalse(app.$.tabMenu.open);
    assertEquals(app.$.shareTabsTrigger, app.shadowRoot.activeElement);
  });

  test(
      'Scrolls tab menu container on keyboard navigation without scrolling ' +
          'host',
      async () => {
        const initialHostScrollTop = 200;
        const manyTabs = Array.from({length: 20}, (_, i) => {
          return createTabInfo(
              i + 1, `Tab ${i + 1}`, `https://example.com/${i + 1}`, i === 0);
        });
        testProxy.setRecentTabs(manyTabs);

        // Place `app` inside a scrollable host container shorter than the
        // 344px flyout dialog. `transform: translate(0)` makes the host
        // container the containing block for the fixed-positioned unbounded
        // dialog so `scrollIntoView()` without `container: 'nearest'` bubbles
        // to and scrolls `hostContainer` when navigating to items past its
        // bottom edge.
        const hostContainer = document.createElement('div');
        hostContainer.style.height = '200px';
        hostContainer.style.overflowY = 'auto';
        hostContainer.style.transform = 'translate(0)';
        const hostContent = document.createElement('div');
        hostContent.style.height = '2000px';
        hostContent.style.paddingTop = `${initialHostScrollTop}px`;
        testProxy.resetResolver('getRecentTabs');
        hostContent.appendChild(app);
        hostContainer.appendChild(hostContent);
        document.body.appendChild(hostContainer);
        await testProxy.whenCalled('getRecentTabs');
        await microtasksFinished();
        hostContainer.scrollTop = initialHostScrollTop;

        function assertItemVisibleInDialog(
            dialog: HTMLDialogElement, item: HTMLElement) {
          const dialogRect = dialog.getBoundingClientRect();
          const itemRect = item.getBoundingClientRect();
          assertTrue(
              itemRect.top >= dialogRect.top - 1,
              `Expected item top (${itemRect.top}) >= dialog top (${
                  dialogRect.top})`);
          assertTrue(
              itemRect.bottom <= dialogRect.bottom + 1,
              `Expected item bottom (${itemRect.bottom}) <= dialog bottom (${
                  dialogRect.bottom})`);
        }

        try {
          app.$.shareTabsTrigger.focus();
          app.$.shareTabsTrigger.dispatchEvent(
              new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
          await microtasksFinished();
          assertTrue(app.$.tabMenu.open);

          const dialog = app.$.tabMenu.getDialog();
          const items = app.$.tabMenu.querySelectorAll<HTMLButtonElement>(
              'button.dropdown-item');
          assertEquals(20, items.length);
          assertTrue(dialog.scrollHeight > dialog.clientHeight);
          assertTrue(
              dialog.getBoundingClientRect().bottom >
                  hostContainer.getBoundingClientRect().bottom,
              'Expected menu dialog to extend past bottom of host container');
          assertEquals(0, dialog.scrollTop);
          assertEquals(items[0], app.shadowRoot.activeElement);
          assertEquals(initialHostScrollTop, hostContainer.scrollTop);

          // ArrowDown through all items scrolls the menu dialog so each
          // focused item is visible while keeping host scroll position fixed.
          for (let i = 1; i < items.length; ++i) {
            items[i - 1]!.dispatchEvent(new KeyboardEvent(
                'keydown', {key: 'ArrowDown', bubbles: true}));
            assertEquals(items[i], app.shadowRoot.activeElement);
            assertItemVisibleInDialog(dialog, items[i]!);
            assertEquals(initialHostScrollTop, hostContainer.scrollTop);
          }
          assertTrue(dialog.scrollTop > 0);
          assertTrue(
              Math.abs(
                  dialog.scrollTop -
                  (dialog.scrollHeight - dialog.clientHeight)) <= 1);

          // Wrapping from the last item back to the first via Tab scrolls the
          // menu back to the top.
          items[items.length - 1]!.dispatchEvent(
              new KeyboardEvent('keydown', {key: 'Tab', bubbles: true}));
          assertEquals(items[0], app.shadowRoot.activeElement);
          assertEquals(0, dialog.scrollTop);
          assertItemVisibleInDialog(dialog, items[0]!);
          assertEquals(initialHostScrollTop, hostContainer.scrollTop);

          // Tab forward past the fold scrolls down to keep items visible.
          for (let i = 1; i <= 15; ++i) {
            items[i - 1]!.dispatchEvent(
                new KeyboardEvent('keydown', {key: 'Tab', bubbles: true}));
            assertEquals(items[i], app.shadowRoot.activeElement);
            assertItemVisibleInDialog(dialog, items[i]!);
            assertEquals(initialHostScrollTop, hostContainer.scrollTop);
          }
          assertTrue(dialog.scrollTop > 0);

          // Shift+Tab backward scrolls back up to the first item.
          for (let i = 14; i >= 0; --i) {
            items[i + 1]!.dispatchEvent(new KeyboardEvent(
                'keydown', {key: 'Tab', shiftKey: true, bubbles: true}));
            assertEquals(items[i], app.shadowRoot.activeElement);
            assertItemVisibleInDialog(dialog, items[i]!);
            assertEquals(initialHostScrollTop, hostContainer.scrollTop);
          }
          assertEquals(0, dialog.scrollTop);

          // ArrowUp from the first item wraps to the last item and scrolls it
          // into view.
          items[0]!.dispatchEvent(
              new KeyboardEvent('keydown', {key: 'ArrowUp', bubbles: true}));
          assertEquals(items[items.length - 1], app.shadowRoot.activeElement);
          assertTrue(dialog.scrollTop > 0);
          assertItemVisibleInDialog(dialog, items[items.length - 1]!);
          assertEquals(initialHostScrollTop, hostContainer.scrollTop);

          // ArrowUp all the way back to the first item keeps every item visible
          // and returns scrollTop to 0.
          for (let i = items.length - 2; i >= 0; --i) {
            items[i + 1]!.dispatchEvent(
                new KeyboardEvent('keydown', {key: 'ArrowUp', bubbles: true}));
            assertEquals(items[i], app.shadowRoot.activeElement);
            assertItemVisibleInDialog(dialog, items[i]!);
            assertEquals(initialHostScrollTop, hostContainer.scrollTop);
          }
          assertEquals(0, dialog.scrollTop);
        } finally {
          if (app.$.tabMenu.open) {
            app.$.tabMenu.close();
          }
          hostContainer.remove();
        }
      });

  test(
      'Resets tab menu scroll to top when focusing first item under Smart ' +
          'Tab Sharing header',
      async () => {
        const manyTabs = Array.from({length: 20}, (_, i) => {
          return createTabInfo(
              i + 1, `Tab ${i + 1}`, `https://example.com/${i + 1}`, i === 0);
        });
        testProxy.setRecentTabs(manyTabs);

        extensionBrowserProxy.callbackRouterRemote.onTabContextUpdated(
            [], [], {active: false, visible: true});
        await extensionBrowserProxy.callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();
        assertTrue(app.smartTabSharingVisible);

        try {
          app.$.shareTabsTrigger.focus();
          app.$.shareTabsTrigger.dispatchEvent(
              new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
          await microtasksFinished();
          assertTrue(app.$.tabMenu.open);

          const dialog = app.$.tabMenu.getDialog();
          const autoHeader = app.$.tabMenu.querySelector<HTMLElement>(
              '#automaticallyAddTabsHeader');
          const items = app.$.tabMenu.querySelectorAll<HTMLButtonElement>(
              'button.dropdown-item');
          assert(autoHeader);
          assertEquals('smartTabSharingItemFlyout', items[0]!.id);
          assertEquals(manyTabs.length + 1, items.length);
          assertTrue(dialog.scrollHeight > dialog.clientHeight);
          assertEquals(items[0], app.shadowRoot.activeElement);
          assertEquals(0, dialog.scrollTop);

          // Wrap to the last item so the dialog scrolls to the bottom.
          items[0]!.dispatchEvent(
              new KeyboardEvent('keydown', {key: 'ArrowUp', bubbles: true}));
          assertEquals(items[items.length - 1], app.shadowRoot.activeElement);
          assertTrue(dialog.scrollTop > 0);

          // Wrapping back to `#smartTabSharingItemFlyout` resets `scrollTop`
          // to 0 so `#automaticallyAddTabsHeader` is completely visible.
          items[items.length - 1]!.dispatchEvent(
              new KeyboardEvent('keydown', {key: 'ArrowDown', bubbles: true}));
          assertEquals(items[0], app.shadowRoot.activeElement);
          assertEquals(0, dialog.scrollTop);
          assertTrue(
              autoHeader.getBoundingClientRect().top >=
              dialog.getBoundingClientRect().top - 1);

          // Scrolling back up step-by-step to `#smartTabSharingItemFlyout`
          // also resets `scrollTop` to 0.
          items[0]!.dispatchEvent(
              new KeyboardEvent('keydown', {key: 'ArrowUp', bubbles: true}));
          assertTrue(dialog.scrollTop > 0);
          for (let i = items.length - 2; i >= 0; --i) {
            items[i + 1]!.dispatchEvent(
                new KeyboardEvent('keydown', {key: 'ArrowUp', bubbles: true}));
          }
          assertEquals(items[0], app.shadowRoot.activeElement);
          assertEquals(0, dialog.scrollTop);
          assertTrue(
              autoHeader.getBoundingClientRect().top >=
              dialog.getBoundingClientRect().top - 1);
        } finally {
          if (app.$.tabMenu.open) {
            app.$.tabMenu.close();
          }
        }
      });

  test('Selects tabs and updates trigger text and fires event', async () => {
    app.$.shareTabsTrigger.click();
    await microtasksFinished();

    const items =
        app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
    assertEquals(3, items.length);

    const [item0, item1] = items;
    assert(item0);
    assert(item1);

    // Verify no recent tab suffix is rendered in the flyout.
    assertEquals(null, item0.querySelector('.recent-tabs-suffix'));

    // Select first tab.
    const selectPromise1 =
        eventToPromise<CustomEvent<{tab: TabInfo, selected: boolean}>>(
            'tab-selected', app);
    item0.click();
    const event1 = await selectPromise1;
    assertEquals(tab0.tabId, event1.detail.tab.tabId);
    assertTrue(event1.detail.selected);
    const addedTabId1 = await testProxy.whenCalled('addTabContext');
    assertEquals(tab0.tabId, addedTabId1);
    testProxy.resetResolver('addTabContext');
    await microtasksFinished();

    const label = app.$.shareTabsTrigger.querySelector('.tab-title');
    assertTrue(isVisible(label));
    assert(label);
    assertEquals('Sharing 1 tab', label.textContent.trim());

    // Select second tab.
    const selectPromise2 =
        eventToPromise<CustomEvent<{tab: TabInfo, selected: boolean}>>(
            'tab-selected', app);
    item1.click();
    const event2 = await selectPromise2;
    assertEquals(tab1.tabId, event2.detail.tab.tabId);
    assertTrue(event2.detail.selected);
    const addedTabId2 = await testProxy.whenCalled('addTabContext');
    assertEquals(tab1.tabId, addedTabId2);
    testProxy.resetResolver('addTabContext');
    await microtasksFinished();

    assertEquals('Sharing 2 tabs', label.textContent.trim());
    assertEquals(2, app.selectedTabs.length);
    assertEquals(tab1.tabId, app.selectedTabs[0]!.tabId);
    assertEquals(tab0.tabId, app.selectedTabs[1]!.tabId);

    // Deselect first tab.
    const deselectPromise1 =
        eventToPromise<CustomEvent<{tab: TabInfo, selected: boolean}>>(
            'tab-selected', app);
    item0.click();
    const deselectEvent1 = await deselectPromise1;
    assertEquals(tab0.tabId, deselectEvent1.detail.tab.tabId);
    assertFalse(deselectEvent1.detail.selected);
    const deletedTabId1 = await testProxy.whenCalled('deleteTabContext');
    assertEquals(tab0.tabId, deletedTabId1);
    testProxy.resetResolver('deleteTabContext');
    await microtasksFinished();

    assertEquals('Sharing 1 tab', label.textContent.trim());

    // Deselect second tab.
    const deselectPromise2 =
        eventToPromise<CustomEvent<{tab: TabInfo, selected: boolean}>>(
            'tab-selected', app);
    item1.click();
    const deselectEvent2 = await deselectPromise2;
    assertEquals(tab1.tabId, deselectEvent2.detail.tab.tabId);
    assertFalse(deselectEvent2.detail.selected);
    const deletedTabId2 = await testProxy.whenCalled('deleteTabContext');
    assertEquals(tab1.tabId, deletedTabId2);
    testProxy.resetResolver('deleteTabContext');
    await microtasksFinished();

    assertEquals('Add tabs', label.textContent.trim());
  });

  test(
      'Disables unselected tabs when flagged maxTotalInputs is reached',
      async () => {
        app.inputState = new MockInputState({
          disabledInputTypes: [],
          maxTotalInputs: 2,
        });
        await microtasksFinished();

        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
        await microtasksFinished();

        const items = app.$.tabMenu.querySelectorAll<HTMLButtonElement>(
            'button.dropdown-item');
        assertEquals(3, items.length);
        const item0 = items[0]!;
        const item1 = items[1]!;
        const item2 = items[2]!;

        assertFalse(item0.disabled);
        assertFalse(item1.disabled);
        assertFalse(item2.disabled);

        // Select tab0.
        item0.click();
        await testProxy.whenCalled('addTabContext');
        testProxy.resetResolver('addTabContext');
        await microtasksFinished();

        assertFalse(item0.disabled);
        assertFalse(item1.disabled);
        assertFalse(item2.disabled);

        // Select tab1 to reach limit of 2.
        item1.click();
        await testProxy.whenCalled('addTabContext');
        testProxy.resetResolver('addTabContext');
        await microtasksFinished();

        // Selected tabs remain enabled for deselection.
        assertFalse(item0.disabled);
        assertFalse(item1.disabled);
        // Unselected tab2 is disabled.
        assertTrue(item2.disabled);

        // Clicking disabled tab2 does not select it or call addTabContext.
        item2.click();
        await microtasksFinished();
        assertEquals(0, testProxy.getCallCount('addTabContext'));
        assertEquals(2, app.selectedTabs.length);

        // Deselect tab1.
        item1.click();
        await testProxy.whenCalled('deleteTabContext');
        testProxy.resetResolver('deleteTabContext');
        await microtasksFinished();

        // tab2 is now enabled again.
        assertFalse(item2.disabled);
      });

  test(
      'Does not disable tabs when maxTotalInputs is unflagged (0)',
      async () => {
        app.inputState = new MockInputState({
          disabledInputTypes: [],
          maxTotalInputs: 0,
        });
        await microtasksFinished();

        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
        await microtasksFinished();

        const items = app.$.tabMenu.querySelectorAll<HTMLButtonElement>(
            'button.dropdown-item');
        const item0 = items[0]!;
        const item1 = items[1]!;
        const item2 = items[2]!;

        item0.click();
        await testProxy.whenCalled('addTabContext');
        testProxy.resetResolver('addTabContext');
        await microtasksFinished();

        item1.click();
        await testProxy.whenCalled('addTabContext');
        testProxy.resetResolver('addTabContext');
        await microtasksFinished();

        // With maxTotalInputs = 0 (unflagged), remaining tab is NOT disabled.
        assertFalse(item2.disabled);
      });

  test(
      'Disables unselected tabs when browser tab input type is disabled',
      async () => {
        app.selectedTabs = [tab0];
        app.inputState = new MockInputState({
          disabledInputTypes: [InputType.kBrowserTab],
          maxTotalInputs: 0,
        });
        await microtasksFinished();

        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
        await microtasksFinished();

        const items = app.$.tabMenu.querySelectorAll<HTMLButtonElement>(
            'button.dropdown-item');
        const item0 = items[0]!;
        const item1 = items[1]!;

        // Already selected tab0 remains enabled for deselection.
        assertFalse(item0.disabled);
        // Unselected tab1 is disabled.
        assertTrue(item1.disabled);
      });

  test(
      'Initializes inputState on connect and updates on onInputStateChanged',
      async () => {
        await testProxy.whenCalled('getInputState');
        await microtasksFinished();
        assertEquals(10, app.inputState?.maxTotalInputs);

        const updatedState = new MockInputState({
          disabledInputTypes: [InputType.kBrowserTab],
          maxTotalInputs: 5,
        });
        testProxy.callbackRouterRemote.onInputStateChanged(updatedState);
        await testProxy.callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertTrue(!!app.inputState);
        assertEquals(5, app.inputState.maxTotalInputs);
        assertTrue(
            app.inputState.disabledInputTypes.includes(InputType.kBrowserTab));
      });

  test('Resets inputState to null on disconnectedCallback', async () => {
    await testProxy.whenCalled('getInputState');
    await microtasksFinished();
    assertTrue(!!app.inputState);

    app.remove();
    assertEquals(null, app.inputState);
  });

  test(
      'Late-resolving getInputState does not overwrite existing inputState',
      async () => {
        let resolveInputState: (value: {state: InputState}) => void;
        testProxy.getInputState = () => {
          testProxy.methodCalled('getInputState');
          return new Promise(resolve => {
            resolveInputState = resolve;
          });
        };

        const freshApp = document.createElement('tab-picker-app');
        document.body.appendChild(freshApp);
        await testProxy.whenCalled('getInputState');

        const pushedState = new MockInputState({
          disabledInputTypes: [InputType.kBrowserTab],
          maxTotalInputs: 3,
        });
        testProxy.callbackRouterRemote.onInputStateChanged(pushedState);
        await testProxy.callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(3, freshApp.inputState?.maxTotalInputs);

        // Resolve getInputState with an older snapshot.
        resolveInputState!({
          state: new MockInputState({maxTotalInputs: 10}),
        });
        await microtasksFinished();

        // Fresh state from onInputStateChanged should not be overwritten.
        assertEquals(3, freshApp.inputState?.maxTotalInputs);
        freshApp.remove();
      });

  test(
      'Stale getInputState from prior connection is ignored after reconnect',
      async () => {
        const firstResolver = new PromiseResolver<{state: InputState}>();
        const secondResolver = new PromiseResolver<{state: InputState}>();
        const resolvers = [firstResolver, secondResolver];
        testProxy.resetResolver('getInputState');
        testProxy.getInputState = () => {
          testProxy.methodCalled('getInputState');
          return resolvers.shift()!.promise;
        };

        const freshApp = document.createElement('tab-picker-app');
        document.body.appendChild(freshApp);
        await testProxy.whenCalled('getInputState');

        testProxy.resetResolver('getInputState');
        freshApp.remove();
        document.body.appendChild(freshApp);
        await testProxy.whenCalled('getInputState');

        firstResolver.resolve({state: new MockInputState({maxTotalInputs: 1})});
        await microtasksFinished();
        assertEquals(null, freshApp.inputState);

        secondResolver.resolve(
            {state: new MockInputState({maxTotalInputs: 6})});
        await microtasksFinished();
        assertEquals(6, freshApp.inputState?.maxTotalInputs);
        freshApp.remove();
      });

  test(
      'Opens flyout menu as unbounded menu when useUnbounded is enabled',
      async () => {
        let showUnboundedCalled = false;
        let hideUnboundedCalled = false;

        const dialog = app.$.tabMenu.getDialog();
        (dialog as unknown as Record<string, unknown>)['showUnboundedElement'] =
            () => {
              showUnboundedCalled = true;
              return Promise.resolve();
            };
        (dialog as unknown as Record<string, unknown>)['hideUnboundedElement'] =
            () => {
              hideUnboundedCalled = true;
              return Promise.resolve();
            };

        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
        await microtasksFinished();

        assertTrue(app.$.tabMenu.open);
        assertTrue(dialog.hasAttribute('unbounded'));
        assertTrue(showUnboundedCalled);

        app.$.tabMenu.close();
        await microtasksFinished();

        assertFalse(app.$.tabMenu.open);
        assertTrue(hideUnboundedCalled);
      });

  test('Closes unbounded menu on beforetoggle closed event', async () => {
    app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
    await microtasksFinished();

    assertTrue(app.$.tabMenu.open);
    assertTrue(app.$.tabMenu.getDialog().hasAttribute('unbounded'));

    const toggleEvent = new CustomEvent('beforetoggle');
    Object.assign(toggleEvent, {oldState: 'open', newState: 'closed'});
    app.$.tabMenu.getDialog().dispatchEvent(toggleEvent);
    await microtasksFinished();

    assertFalse(app.$.tabMenu.open);
  });

  test('Does not use unbounded menu when disabled', async () => {
    app.remove();

    app = document.createElement('tab-picker-app');
    app.useUnbounded = false;
    document.body.appendChild(app);
    await testProxy.whenCalled('getRecentTabs');
    await microtasksFinished();

    assertFalse(app.$.tabMenu.getDialog().hasAttribute('unbounded'));
  });

  test(
      'Anchors unbounded flyout menu to trigger via CSS anchor positioning',
      async () => {
        const dialog = app.$.tabMenu.getDialog() as UnboundedDialogElement;
        let passedSource: Element|null|undefined;
        dialog.showUnboundedElement = function(
            this: HTMLElement, options?: ShowUnboundedElementOptions) {
          passedSource = options?.source;
          this.style.visibility = 'visible';
          return Promise.resolve();
        };

        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
        await microtasksFinished();

        assertTrue(app.$.tabMenu.open);
        assertEquals(app.$.shareTabsTrigger, passedSource);
        assertEquals('auto', dialog.style.positionAnchor);
        assertEquals(
            'span-self-block-end self-inline-end', dialog.style.positionArea);
        assertTrue(
            window.getComputedStyle(dialog).positionTryFallbacks.includes(
                'flip-inline'));

        // Host window/iframe resize (e.g. browser zoom or requestResize) must
        // not close the open unbounded flyout.
        window.dispatchEvent(new CustomEvent('resize'));
        await microtasksFinished();
        assertTrue(app.$.tabMenu.open);
      });

  test(
      'Tab selection remains sticky across menu close and reopen', async () => {
        app.$.shareTabsTrigger.click();
        await microtasksFinished();

        const items =
            app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
        const [item0] = items;
        assert(item0);

        item0.click();
        await microtasksFinished();

        assertTrue(isVisible(item0.querySelector('.share-tabs-check')));

        app.$.tabMenu.close();
        await microtasksFinished();
        assertFalse(app.$.tabMenu.open);

        app.$.shareTabsTrigger.click();
        await microtasksFinished();
        assertTrue(app.$.tabMenu.open);

        const reopenedItems =
            app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
        const [reopenedItem0] = reopenedItems;
        assert(reopenedItem0);
        assertTrue(isVisible(reopenedItem0.querySelector('.share-tabs-check')));
      });

  test('Dark mode reflects attribute correctly', async () => {
    assertFalse(app.darkMode);
    assertFalse(app.hasAttribute('dark-mode'));

    app.darkMode = true;
    await microtasksFinished();
    assertTrue(app.hasAttribute('dark-mode'));

    app.darkMode = false;
    await microtasksFinished();
    assertFalse(app.hasAttribute('dark-mode'));
  });

  test('Flyout item text color adapts in dark mode', async () => {
    const tab3 = createTabInfo(4, 'Tab Four', 'https://example.com/4');
    app.selectedTabs = [tab0, tab1, tab2, tab3];
    await microtasksFinished();

    app.$.shareTabsTrigger.click();
    await microtasksFinished();
    assertTrue(app.$.tabMenu.open);

    const dialog = app.$.tabMenu.getDialog();
    const items =
        app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
    const [item0] = items;
    assert(item0);
    const faviconGroup =
        app.$.shareTabsTrigger.querySelector('composebox-favicon-group');
    assert(faviconGroup);
    const faviconItem =
        faviconGroup.shadowRoot.querySelector<HTMLElement>('.favicon-item');
    assert(faviconItem);
    const moreItems =
        faviconGroup.shadowRoot.querySelector<HTMLElement>('#more-items');
    assert(moreItems);

    assertEquals('light', window.getComputedStyle(app).colorScheme);
    assertEquals(
        'rgb(255, 255, 255)', window.getComputedStyle(dialog).backgroundColor);
    assertEquals('rgb(10, 10, 10)', window.getComputedStyle(item0).color);
    assertEquals(
        'rgba(10, 10, 10, 0.08)',
        window.getComputedStyle(app.$.shareTabsTrigger).backgroundColor);
    assertEquals(
        '#336ef3',
        window.getComputedStyle(app)
            .getPropertyValue('--cr-focus-outline-color')
            .trim());
    assertEquals(
        'rgb(255, 255, 255)', window.getComputedStyle(faviconItem).borderColor);
    assertEquals('rgb(71, 71, 71)', window.getComputedStyle(moreItems).color);

    app.darkMode = true;
    await microtasksFinished();

    assertEquals('dark', window.getComputedStyle(app).colorScheme);
    assertEquals(
        'rgb(44, 46, 54)', window.getComputedStyle(dialog).backgroundColor);
    assertEquals('rgb(230, 232, 240)', window.getComputedStyle(item0).color);
    assertEquals(
        'rgba(230, 232, 240, 0.08)',
        window.getComputedStyle(app.$.shareTabsTrigger).backgroundColor);
    assertEquals(
        '#336ef3',
        window.getComputedStyle(app)
            .getPropertyValue('--cr-focus-outline-color')
            .trim());
    assertEquals(
        'rgb(44, 46, 54)', window.getComputedStyle(faviconItem).borderColor);
    assertEquals(
        'rgb(199, 199, 199)', window.getComputedStyle(moreItems).color);
  });

  test('Initializes darkMode from cs URL query param', async () => {
    const originalUrl = window.location.href;
    let lightApp: TabPickerAppElement|undefined;
    let darkApp: TabPickerAppElement|undefined;
    try {
      window.history.replaceState({}, '', '?cs=0');
      lightApp = document.createElement('tab-picker-app');
      document.body.appendChild(lightApp);
      await microtasksFinished();
      assertFalse(lightApp.darkMode);
      assertFalse(lightApp.hasAttribute('dark-mode'));
      assertEquals('light', window.getComputedStyle(lightApp).colorScheme);

      window.history.replaceState({}, '', '?cs=1');
      darkApp = document.createElement('tab-picker-app');
      document.body.appendChild(darkApp);
      await microtasksFinished();
      assertTrue(darkApp.darkMode);
      assertTrue(darkApp.hasAttribute('dark-mode'));
      assertEquals('dark', window.getComputedStyle(darkApp).colorScheme);
    } finally {
      lightApp?.remove();
      darkApp?.remove();
      window.history.replaceState({}, '', originalUrl);
    }
  });

  test('Flyout items use Arial', async () => {
    app.$.shareTabsTrigger.click();
    await microtasksFinished();
    assertTrue(app.$.tabMenu.open);

    const [item0] =
        app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
    assert(item0);

    assertEquals(
        'Arial, sans-serif', window.getComputedStyle(item0).fontFamily);
  });

  test('Applies font family from font URL query param', async () => {
    const originalUrl = window.location.href;
    const cases: Array<{
      query: string,
      expectedFont: string,
      expectedAttr: string,
      expectedFontFamily: string,
    }> =
        [
          {
            query: '?font=google_sans',
            expectedFont: 'google_sans',
            expectedAttr: 'google_sans',
            expectedFontFamily: '"Google Sans", Roboto, Arial, sans-serif',
          },
          {
            query: '?font=google_sans_flex',
            expectedFont: 'google_sans_flex',
            expectedAttr: 'google_sans_flex',
            expectedFontFamily: '"Google Sans Flex", Roboto, Arial, sans-serif',
          },
          {
            query: '?font=arial',
            expectedFont: 'arial',
            expectedAttr: 'arial',
            expectedFontFamily: 'Arial, sans-serif',
          },
          {
            query: '?font=roboto',
            expectedFont: 'roboto',
            expectedAttr: 'roboto',
            expectedFontFamily: 'Roboto, sans-serif',
          },
          {
            query: '?cs=0',
            expectedFont: '',
            expectedAttr: '',
            expectedFontFamily: 'Arial, sans-serif',
          },
          {
            query: '?font=invalid',
            expectedFont: '',
            expectedAttr: '',
            expectedFontFamily: 'Arial, sans-serif',
          },
        ];

    app.remove();
    loadTimeData.overrideValues({
      contextualTasksSingleTabMenuItemEnabled: true,
    });
    let fontApp: TabPickerAppElement|undefined;
    try {
      for (const testCase of cases) {
        window.history.replaceState({}, '', testCase.query);
        testProxy.resetResolver('getRecentTabs');
        fontApp = document.createElement('tab-picker-app');
        document.body.appendChild(fontApp);
        await testProxy.whenCalled('getRecentTabs');
        fontApp.smartTabSharingVisible = true;
        await microtasksFinished();

        assertEquals(testCase.expectedFont, fontApp.font, testCase.query);
        assertEquals(
            testCase.expectedAttr, fontApp.getAttribute('font'),
            testCase.query);

        const singleTabItem =
            fontApp.shadowRoot.querySelector<HTMLElement>('#singleTabItem');
        assert(singleTabItem);

        fontApp.$.shareTabsTrigger.click();
        await microtasksFinished();
        assertTrue(fontApp.$.tabMenu.open);

        const flyoutItems =
            fontApp.$.tabMenu.querySelectorAll<HTMLElement>('.dropdown-item');
        assertEquals(4, flyoutItems.length);
        const autoHeader = fontApp.$.tabMenu.querySelector<HTMLElement>(
            '#automaticallyAddTabsHeader');
        const manualHeader = fontApp.$.tabMenu.querySelector<HTMLElement>(
            '#manuallyAddTabsHeader');
        assert(autoHeader);
        assert(manualHeader);

        assertEquals(
            testCase.expectedFontFamily,
            window.getComputedStyle(fontApp.$.shareTabsTrigger).fontFamily,
            testCase.query);
        assertEquals(
            testCase.expectedFontFamily,
            window.getComputedStyle(singleTabItem).fontFamily, testCase.query);
        for (const flyoutItem of flyoutItems) {
          assertEquals(
              testCase.expectedFontFamily,
              window.getComputedStyle(flyoutItem).fontFamily, testCase.query);
        }
        assertEquals(
            testCase.expectedFontFamily,
            window.getComputedStyle(autoHeader).fontFamily, testCase.query);
        assertEquals(
            testCase.expectedFontFamily,
            window.getComputedStyle(manualHeader).fontFamily, testCase.query);

        fontApp.$.tabMenu.close();
        fontApp.remove();
        fontApp = undefined;
      }
    } finally {
      fontApp?.remove();
      loadTimeData.overrideValues({
        contextualTasksSingleTabMenuItemEnabled: false,
      });
      window.history.replaceState({}, '', originalUrl);
    }
  });

  test(
      'Records ContextualSearch.TabPicker.SelectedTabPosition.ContextualTasksExtension',
      async () => {
        app.tabSuggestions = [tab0, tab1, tab2];
        await microtasksFinished();

        app.$.shareTabsTrigger.click();
        await microtasksFinished();

        const items =
            app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
        assertEquals(3, items.length);

        const positionMetric =
            'ContextualSearch.TabPicker.SelectedTabPosition.' +
            'ContextualTasksExtension';
        const isActiveMetric =
            'ContextualSearch.TabPicker.SelectedTabIsActive.' +
            'ContextualTasksExtension';
        const tabSelectedMetric =
            'ContextualTasks.TabPicker.UserAction.TabSelected';
        const tabDeselectedMetric =
            'ContextualTasks.TabPicker.UserAction.TabDeselected';

        for (const expectedPosition of [0, 1, 2]) {
          metrics = fakeMetricsPrivate();
          items[expectedPosition]!.click();
          await microtasksFinished();

          assertEquals(1, metrics.count(positionMetric, expectedPosition));

          // No active tab candidate exists in suggestions, so
          // SelectedTabIsActive is omitted.
          assertEquals(0, metrics.count(isActiveMetric));

          assertEquals(1, metrics.count(tabSelectedMetric, true));
          assertEquals(0, metrics.count(tabDeselectedMetric));
        }

        // Deselecting a tab should not record ContextualSearch.TabPicker.*,
        // and should record ContextualTasks.TabPicker.UserAction.TabDeselected.
        metrics = fakeMetricsPrivate();
        items[0]!.click();
        await microtasksFinished();

        assertEquals(0, metrics.count(positionMetric));
        assertEquals(0, metrics.count(isActiveMetric));
        assertEquals(1, metrics.count(tabDeselectedMetric, true));
        assertEquals(0, metrics.count(tabSelectedMetric));
      });

  test(
      'Records ContextualSearch.TabPicker.SelectedTabIsActive.ContextualTasksExtension independently of position',
      async () => {
        const positionMetric =
            'ContextualSearch.TabPicker.SelectedTabPosition.' +
            'ContextualTasksExtension';
        const isActiveMetric =
            'ContextualSearch.TabPicker.SelectedTabIsActive.' +
            'ContextualTasksExtension';
        const recentTab = createTabInfo(
            1, 'Recent Tab', 'https://example.com/recent',
            /*recentTab=*/ true);
        const activeTab =
            createTabInfo(10, 'Active Tab', 'https://example.com/active');
        activeTab.showInCurrentTabChip = true;

        // Deliberately put the active tab at position 1 rather than 0, so that
        // the two axes disagree and the test would fail if they were conflated.
        testProxy.setRecentTabs([recentTab, activeTab]);
        app.tabSuggestions = [recentTab, activeTab];
        app.recentTabId = recentTab.tabId;
        await microtasksFinished();

        app.$.shareTabsTrigger.click();
        await microtasksFinished();

        const items =
            app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
        assertEquals(2, items.length);

        // Position 0, not the active tab.
        metrics = fakeMetricsPrivate();
        items[0]!.click();
        await microtasksFinished();

        assertEquals(1, metrics.count(isActiveMetric, false));
        assertEquals(1, metrics.count(positionMetric, 0));

        // Position 1, and it is the active tab.
        metrics = fakeMetricsPrivate();
        items[1]!.click();
        await microtasksFinished();

        assertEquals(1, metrics.count(isActiveMetric, true));
        assertEquals(1, metrics.count(positionMetric, 1));
      });

  test(
      'Repopulates selected tabs when onTabContextUpdated is dispatched',
      async () => {
        extensionBrowserProxy.callbackRouterRemote.onTabContextUpdated(
            [tab0, tab2], [], {active: false, visible: false});
        await extensionBrowserProxy.callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertEquals(2, app.selectedTabs.length);
        assertEquals(tab0.tabId, app.selectedTabs[0]!.tabId);
        assertEquals(tab2.tabId, app.selectedTabs[1]!.tabId);

        const label = app.$.shareTabsTrigger.querySelector('.tab-title');
        assert(label);
        assertEquals('Sharing 2 tabs', label.textContent.trim());

        app.$.shareTabsTrigger.click();
        await microtasksFinished();

        const items =
            app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
        assertEquals(3, items.length);
        assertTrue(isVisible(items[0]!.querySelector('.share-tabs-check')));
        assertFalse(isVisible(items[1]!.querySelector('.share-tabs-check')));
        assertTrue(isVisible(items[2]!.querySelector('.share-tabs-check')));

        // Deselecting a repopulated tab deletes it from context.
        items[0]!.click();
        const deletedTabId = await testProxy.whenCalled('deleteTabContext');
        assertEquals(tab0.tabId, deletedTabId);
        await microtasksFinished();
        assertEquals('Sharing 1 tab', label.textContent.trim());

        // If onTabContextUpdated fires while the tab menu is open (e.g. an
        // attached tab navigates or closes), tab suggestions are refreshed.
        const updatedTab2 =
            createTabInfo(3, 'Tab Three Navigated', 'https://example.com/3b');
        testProxy.resetResolver('getRecentTabs');
        testProxy.setRecentTabs([tab1, updatedTab2]);
        extensionBrowserProxy.callbackRouterRemote.onTabContextUpdated(
            [], [], {active: false, visible: false});
        await extensionBrowserProxy.callbackRouterRemote.$.flushForTesting();
        await testProxy.whenCalled('getRecentTabs');
        await microtasksFinished();

        const refreshedItems =
            app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
        assertEquals(2, refreshedItems.length);
        assertEquals(
            'Tab Three Navigated',
            refreshedItems[1]!.querySelector('.tab-title')!.textContent.trim());

        // If all eligible tabs are closed while the menu is open, the menu
        // closes automatically.
        testProxy.resetResolver('getRecentTabs');
        testProxy.setRecentTabs([]);
        extensionBrowserProxy.callbackRouterRemote.onTabContextUpdated(
            [], [], {active: false, visible: false});
        await extensionBrowserProxy.callbackRouterRemote.$.flushForTesting();
        await testProxy.whenCalled('getRecentTabs');
        await microtasksFinished();
        assertFalse(app.$.tabMenu.open);
      });

  test(
      'Hides focus outline on pointer hover and shows on keyboard navigation',
      async () => {
        // Focus outlines start hidden when the element connects.
        assertFalse(document.documentElement.classList.contains(
            'focus-outline-visible'));

        // Focusing the trigger row without a pointer press (e.g. via Tab)
        // enables the focus outline on the trigger button.
        app.$.shareTabsTrigger.focus();
        if (!document.hasFocus()) {
          app.$.shareTabsTrigger.dispatchEvent(new FocusEvent('focus'));
        }
        assertEquals(app.$.shareTabsTrigger, app.shadowRoot.activeElement);
        assertTrue(document.documentElement.classList.contains(
            'focus-outline-visible'));
        assertEquals(
            'rgba(0, 0, 0, 0)',
            window.getComputedStyle(app.$.shareTabsTrigger).backgroundColor);
        if (document.hasFocus()) {
          assertEquals(
              'solid',
              window.getComputedStyle(app.$.shareTabsTrigger).outlineStyle);
        }

        // Opening via pointerenter clears focus outlines and does not
        // auto-focus the first tab item.
        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
        await microtasksFinished();
        await new Promise(resolve => requestAnimationFrame(resolve));
        assertTrue(app.$.tabMenu.open);
        assertFalse(document.documentElement.classList.contains(
            'focus-outline-visible'));
        assertEquals(
            'none',
            window.getComputedStyle(app.$.shareTabsTrigger).outlineStyle);

        const items =
            app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
        const [item0, item1] = items;
        assert(item0);
        assert(item1);
        assertFalse(app.shadowRoot.activeElement === item0);
        assertEquals('none', window.getComputedStyle(item0).outlineStyle);

        // Hovering a tab item focuses it via cr-action-menu mouseover without
        // showing a keyboard focus outline.
        item0.dispatchEvent(
            new MouseEvent('mouseover', {bubbles: true, composed: true}));
        await microtasksFinished();
        assertEquals(item0, app.shadowRoot.activeElement);
        assertFalse(document.documentElement.classList.contains(
            'focus-outline-visible'));
        assertEquals('none', window.getComputedStyle(item0).outlineStyle);

        const closePromise1 = eventToPromise('close', app.$.tabMenu);
        app.$.tabMenu.close();
        await closePromise1;
        await microtasksFinished();
        assertFalse(app.$.tabMenu.open);
        assertFalse(document.documentElement.classList.contains(
            'focus-outline-visible'));

        // Pointer press on the trigger row suppresses the focus outline when
        // the browser focuses the button on pointerdown, and clicking clears
        // focus-outline-visible.
        app.$.shareTabsTrigger.focus();
        if (!document.hasFocus()) {
          app.$.shareTabsTrigger.dispatchEvent(new FocusEvent('focus'));
        }
        assertTrue(document.documentElement.classList.contains(
            'focus-outline-visible'));
        app.$.shareTabsTrigger.blur();
        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerdown'));
        app.$.shareTabsTrigger.focus();
        if (!document.hasFocus()) {
          app.$.shareTabsTrigger.dispatchEvent(new FocusEvent('focus'));
        }
        assertFalse(document.documentElement.classList.contains(
            'focus-outline-visible'));

        app.$.shareTabsTrigger.dispatchEvent(
            new KeyboardEvent('keydown', {key: 'Tab', bubbles: true}));
        assertTrue(document.documentElement.classList.contains(
            'focus-outline-visible'));
        app.$.shareTabsTrigger.click();
        await microtasksFinished();
        await new Promise(resolve => requestAnimationFrame(resolve));
        assertTrue(app.$.tabMenu.open);
        assertFalse(document.documentElement.classList.contains(
            'focus-outline-visible'));
        assertFalse(app.shadowRoot.activeElement === item0);

        const closePromise2 = eventToPromise('close', app.$.tabMenu);
        app.$.tabMenu.close();
        await closePromise2;
        await microtasksFinished();
        assertFalse(app.$.tabMenu.open);

        // Opening via keyboard enables focus outlines and focuses the first
        // tab item.
        app.$.shareTabsTrigger.dispatchEvent(
            new KeyboardEvent('keydown', {key: 'ArrowRight', bubbles: true}));
        await microtasksFinished();
        await new Promise(resolve => requestAnimationFrame(resolve));
        assertTrue(app.$.tabMenu.open);
        assertTrue(document.documentElement.classList.contains(
            'focus-outline-visible'));
        assertEquals(item0, app.shadowRoot.activeElement);
        if (document.hasFocus()) {
          assertEquals('solid', window.getComputedStyle(item0).outlineStyle);
        }

        // Moving the pointer over the menu clears the keyboard focus outline.
        app.$.tabMenu.dispatchEvent(
            new PointerEvent('pointermove', {bubbles: true}));
        await microtasksFinished();
        assertFalse(document.documentElement.classList.contains(
            'focus-outline-visible'));
        assertEquals('none', window.getComputedStyle(item0).outlineStyle);

        // Pressing ArrowDown inside the menu re-enables the keyboard focus
        // outline and advances focus to the second tab item.
        app.$.tabMenu.dispatchEvent(
            new KeyboardEvent('keydown', {key: 'ArrowDown', bubbles: true}));
        await microtasksFinished();
        assertTrue(document.documentElement.classList.contains(
            'focus-outline-visible'));
        assertEquals(item1, app.shadowRoot.activeElement);
        if (document.hasFocus()) {
          assertEquals('solid', window.getComputedStyle(item1).outlineStyle);
        }

        // Pressing ArrowLeft inside the menu closes the cascading submenu and
        // preserves keyboard focus and outline on the trigger button.
        const arrowLeftClosePromise = eventToPromise('close', app.$.tabMenu);
        app.$.tabMenu.dispatchEvent(
            new KeyboardEvent('keydown', {key: 'ArrowLeft', bubbles: true}));
        await arrowLeftClosePromise;
        await new Promise(resolve => requestAnimationFrame(resolve));
        await microtasksFinished();
        assertFalse(app.$.tabMenu.open);
        assertEquals(app.$.shareTabsTrigger, app.shadowRoot.activeElement);
        assertTrue(document.documentElement.classList.contains(
            'focus-outline-visible'));
        assertEquals(
            'rgba(0, 0, 0, 0)',
            window.getComputedStyle(app.$.shareTabsTrigger).backgroundColor);
        if (document.hasFocus()) {
          assertEquals(
              'solid',
              window.getComputedStyle(app.$.shareTabsTrigger).outlineStyle);
        }

        // Pressing Escape inside the menu also preserves keyboard focus and
        // outline on the trigger button.
        app.$.shareTabsTrigger.dispatchEvent(
            new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
        await microtasksFinished();
        await new Promise(resolve => requestAnimationFrame(resolve));
        assertTrue(app.$.tabMenu.open);

        const escapeClosePromise = eventToPromise('close', app.$.tabMenu);
        app.$.tabMenu.dispatchEvent(
            new KeyboardEvent('keydown', {key: 'Escape', bubbles: true}));
        await escapeClosePromise;
        await new Promise(resolve => requestAnimationFrame(resolve));
        await microtasksFinished();
        assertFalse(app.$.tabMenu.open);
        assertEquals(app.$.shareTabsTrigger, app.shadowRoot.activeElement);
        assertTrue(document.documentElement.classList.contains(
            'focus-outline-visible'));

        // Moving the pointer over the trigger row clears the keyboard focus
        // outline.
        app.$.shareTabsTrigger.dispatchEvent(
            new PointerEvent('pointermove', {bubbles: true}));
        await microtasksFinished();
        assertFalse(document.documentElement.classList.contains(
            'focus-outline-visible'));
        assertEquals(
            'none',
            window.getComputedStyle(app.$.shareTabsTrigger).outlineStyle);
      });

  test(
      'Refreshes tab suggestions when hovering over trigger or menu',
      async () => {
        const newTab = createTabInfo(
            4, 'Tab Four', 'https://example.com/4', /*recentTab=*/ true);
        testProxy.resetResolver('getRecentTabs');
        testProxy.setRecentTabs(
            [newTab, {...tab0, recentTab: false}, tab1, tab2]);

        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
        await testProxy.whenCalled('getRecentTabs');
        await microtasksFinished();

        assertTrue(app.$.tabMenu.open);
        assertEquals(newTab.tabId, app.recentTabId);
        let items =
            app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
        assertEquals(4, items.length);
        assertEquals(
            'Tab Four',
            items[0]!.querySelector('.tab-title')!.textContent.trim());

        // While the menu remains open, another tab is opened and the pointer
        // enters the menu.
        const newerTab = createTabInfo(
            5, 'Tab Five', 'https://example.com/5', /*recentTab=*/ true);
        testProxy.resetResolver('getRecentTabs');
        testProxy.setRecentTabs([
          newerTab,
          {...newTab, recentTab: false},
          {...tab0, recentTab: false},
          tab1,
          tab2,
        ]);

        app.$.tabMenu.dispatchEvent(new PointerEvent('pointerenter'));
        await testProxy.whenCalled('getRecentTabs');
        await microtasksFinished();

        assertEquals(newerTab.tabId, app.recentTabId);
        items =
            app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
        assertEquals(5, items.length);
        assertEquals(
            'Tab Five',
            items[0]!.querySelector('.tab-title')!.textContent.trim());

        // If all eligible tabs are closed before hovering the menu, the menu
        // closes and clears recentTabId.
        testProxy.resetResolver('getRecentTabs');
        testProxy.setRecentTabs([]);

        app.$.tabMenu.dispatchEvent(new PointerEvent('pointerenter'));
        await testProxy.whenCalled('getRecentTabs');
        await microtasksFinished();

        assertFalse(app.$.tabMenu.open);
        assertEquals(null, app.recentTabId);
      });

  test(
      'Opens tab menu on hover when tabs are added after empty initial load',
      async () => {
        app.remove();
        testProxy.resetResolver('getRecentTabs');
        testProxy.setRecentTabs([]);

        app = document.createElement('tab-picker-app');
        document.body.appendChild(app);
        await testProxy.whenCalled('getRecentTabs');
        await microtasksFinished();

        assertEquals(0, app.tabSuggestions.length);
        assertEquals(null, app.recentTabId);

        // Hovering when there are still no tabs does not open the menu.
        testProxy.resetResolver('getRecentTabs');
        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
        await testProxy.whenCalled('getRecentTabs');
        await microtasksFinished();
        assertFalse(app.$.tabMenu.open);

        // A new tab is opened while the outer menu remains mounted, and the
        // user hovers over the trigger again.
        const newTab = createTabInfo(
            10, 'New Tab', 'https://example.com/new', /*recentTab=*/ true);
        testProxy.resetResolver('getRecentTabs');
        testProxy.setRecentTabs([newTab]);

        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
        await testProxy.whenCalled('getRecentTabs');
        await microtasksFinished();

        assertTrue(app.$.tabMenu.open);
        assertEquals(newTab.tabId, app.recentTabId);
        const items =
            app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
        assertEquals(1, items.length);
        assertEquals(
            'New Tab',
            items[0]!.querySelector('.tab-title')!.textContent.trim());
      });

  test(
      'Uses recentTab signal on TabInfo independently of list order',
      async () => {
        const firstTab = createTabInfo(
            1, 'First Tab', 'https://example.com/first', /*recentTab=*/ false);
        const secondTab = createTabInfo(
            2, 'Second Tab', 'https://example.com/second', /*recentTab=*/ true);
        testProxy.resetResolver('getRecentTabs');
        testProxy.setRecentTabs([firstTab, secondTab]);

        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
        await testProxy.whenCalled('getRecentTabs');
        await microtasksFinished();

        assertTrue(app.$.tabMenu.open);
        assertEquals(secondTab.tabId, app.recentTabId);
        const items =
            app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
        assertEquals(2, items.length);
        assertEquals(null, items[0]!.querySelector('.recent-tabs-suffix'));
        assertEquals(null, items[1]!.querySelector('.recent-tabs-suffix'));
      });

  test(
      'Records SHOWN_UNBOUNDED and MenuOpenLatencyMs on successful open',
      async () => {
        app.tabSuggestions = mockTabs;
        await microtasksFinished();

        metrics = fakeMetricsPrivate();
        const shownPromise = eventToPromise('unbounded-shown', app.$.tabMenu);
        await app.openTabMenuForTesting();
        await shownPromise;

        assertEquals(
            1,
            metrics.count(
                'ContextualTasks.TabPicker.UnboundedPresentationResult',
                TabPickerUnboundedPresentationResult.SHOWN_UNBOUNDED));
        assertEquals(
            1, metrics.count('ContextualTasks.TabPicker.MenuOpenLatencyMs'));
      });

  test(
      'Records FALLBACK_API_UNSUPPORTED and MenuOpenLatencyMs when API is unsupported',
      async () => {
        const originalDescriptor = Object.getOwnPropertyDescriptor(
            HTMLElement.prototype, 'showUnboundedElement');
        Reflect.deleteProperty(HTMLElement.prototype, 'showUnboundedElement');

        try {
          const unsuppApp = document.createElement('tab-picker-app');
          document.body.appendChild(unsuppApp);
          await microtasksFinished();

          unsuppApp.tabSuggestions = mockTabs;
          await microtasksFinished();

          metrics = fakeMetricsPrivate();
          await unsuppApp.openTabMenuForTesting();

          assertEquals(
              1,
              metrics.count(
                  'ContextualTasks.TabPicker.UnboundedPresentationResult',
                  TabPickerUnboundedPresentationResult
                      .FALLBACK_API_UNSUPPORTED));
          assertEquals(
              1, metrics.count('ContextualTasks.TabPicker.MenuOpenLatencyMs'));

          unsuppApp.remove();
        } finally {
          if (originalDescriptor) {
            Object.defineProperty(
                HTMLElement.prototype, 'showUnboundedElement',
                originalDescriptor);
          }
        }
      });

  test(
      'Records SHOW_UNBOUNDED_ELEMENT_FAILED and no latency when presentation rejects',
      async () => {
        const failingApp = document.createElement('tab-picker-app');
        document.body.appendChild(failingApp);
        await microtasksFinished();

        failingApp.tabSuggestions = mockTabs;
        (failingApp.$.tabMenu.getDialog() as UnboundedDialogElement)
            .showUnboundedElement = () =>
            Promise.reject(new Error('Internal popup failure'));

        metrics = fakeMetricsPrivate();
        const originalConsoleError = console.error;
        console.error = () => {};
        try {
          await failingApp.openTabMenuForTesting();
        } finally {
          console.error = originalConsoleError;
        }

        assertEquals(
            1,
            metrics.count(
                'ContextualTasks.TabPicker.UnboundedPresentationResult',
                TabPickerUnboundedPresentationResult
                    .SHOW_UNBOUNDED_ELEMENT_FAILED));
        assertEquals(
            0, metrics.count('ContextualTasks.TabPicker.MenuOpenLatencyMs'));

        failingApp.remove();
      });

  test(
      'Does not record failure or latency when showUnboundedElement rejects with AbortError',
      async () => {
        const abortApp = document.createElement('tab-picker-app');
        document.body.appendChild(abortApp);
        await microtasksFinished();

        abortApp.tabSuggestions = mockTabs;
        (abortApp.$.tabMenu.getDialog() as UnboundedDialogElement)
            .showUnboundedElement = () =>
            Promise.reject(new DOMException('User dismissed', 'AbortError'));

        metrics = fakeMetricsPrivate();
        await abortApp.openTabMenuForTesting();

        assertEquals(
            0,
            metrics.count(
                'ContextualTasks.TabPicker.UnboundedPresentationResult'));
        assertEquals(
            0, metrics.count('ContextualTasks.TabPicker.MenuOpenLatencyMs'));

        abortApp.remove();
      });

  test(
      'Records IframeRenderLatencyMs and SuggestionsLoadLatencyMs once on load',
      async () => {
        assertEquals(
            1,
            metrics.count('ContextualTasks.TabPicker.IframeRenderLatencyMs'));
        assertEquals(
            1,
            metrics.count(
                'ContextualTasks.TabPicker.SuggestionsLoadLatencyMs'));

        // Subsequent property updates should not re-record either load metric.
        metrics = fakeMetricsPrivate();
        app.darkMode = true;
        app.selectedTabs = [tab0];
        await microtasksFinished();

        assertEquals(
            0,
            metrics.count('ContextualTasks.TabPicker.IframeRenderLatencyMs'));
        assertEquals(
            0,
            metrics.count(
                'ContextualTasks.TabPicker.SuggestionsLoadLatencyMs'));
      });

  test(
      'Does not record SuggestionsLoadLatencyMs when getRecentTabs rejects',
      async () => {
        app.remove();
        testProxy.getRecentTabs = () => Promise.reject(new Error('Mojo error'));

        metrics = fakeMetricsPrivate();
        const errorApp = document.createElement('tab-picker-app');
        document.body.appendChild(errorApp);
        await microtasksFinished();

        assertEquals(
            1,
            metrics.count('ContextualTasks.TabPicker.IframeRenderLatencyMs'));
        assertEquals(
            0,
            metrics.count(
                'ContextualTasks.TabPicker.SuggestionsLoadLatencyMs'));

        errorApp.remove();
      });

  test(
      'Calls window.requestResize on resize and ignores NotAllowedError',
      async () => {
        let resizeCalled = false;
        const resizePromise = new Promise<void>(resolve => {
          window.requestResize = () => {
            resizeCalled = true;
            setTimeout(resolve, 0);
            throw new DOMException('Not allowed', 'NotAllowedError');
          };
        });

        try {
          app.style.height = '76px';
          await resizePromise;
          assertTrue(resizeCalled);
        } finally {
          delete window.requestResize;
        }
      });

  test(
      'Renders Smart Tab Sharing option in flyout and toggles ON when clicked',
      async () => {
        extensionBrowserProxy.callbackRouterRemote.onTabContextUpdated(
            [tab0], [], {active: false, visible: true});
        await extensionBrowserProxy.callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertTrue(app.smartTabSharingVisible);
        assertFalse(app.smartTabSharingActive);

        app.$.shareTabsTrigger.click();
        await microtasksFinished();
        assertTrue(app.$.tabMenu.open);

        const autoHeader =
            app.$.tabMenu.querySelector('#automaticallyAddTabsHeader');
        assertTrue(isVisible(autoHeader));
        assertEquals('Automatically add tabs', autoHeader!.textContent.trim());

        const manualHeader =
            app.$.tabMenu.querySelector('#manuallyAddTabsHeader');
        assertTrue(isVisible(manualHeader));
        assertEquals('Manually add tabs', manualHeader!.textContent.trim());

        const stsItem = app.$.tabMenu.querySelector<HTMLButtonElement>(
            '#smartTabSharingItemFlyout');
        assertTrue(isVisible(stsItem));
        assertEquals('false', stsItem!.getAttribute('aria-checked'));

        assertEquals(
            1,
            metrics.count(
                'ContextualSearch.SmartTabSharing.MenuOptionShown', 1));

        // Clicking the flyout option activates Smart Tab Sharing, clears
        // manual tabs, and closes the flyout.
        stsItem!.click();
        const activeArg =
            await testProxy.whenCalled('setSmartTabSharingActive');
        assertTrue(activeArg);
        await microtasksFinished();

        assertTrue(app.smartTabSharingActive);
        assertEquals(0, app.selectedTabs.length);
        assertFalse(app.$.tabMenu.open);
      });

  test(
      'Renders active Smart Tab Sharing row on trigger and toggles OFF when clicked',
      async () => {
        extensionBrowserProxy.callbackRouterRemote.onTabContextUpdated(
            [], [], {active: true, visible: true});
        await extensionBrowserProxy.callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertTrue(app.smartTabSharingActive);
        assertEquals(
            'menuitemcheckbox', app.$.shareTabsTrigger.getAttribute('role'));
        assertEquals(
            'true', app.$.shareTabsTrigger.getAttribute('aria-checked'));
        const label = app.$.shareTabsTrigger.querySelector('.tab-title');
        assert(label);
        assertEquals('Share relevant tabs', label.textContent.trim());
        assertTrue(isVisible(app.$.shareTabsTrigger.querySelector(
            '#smartTabSharingActiveCheck')));

        // Hovering the active STS row does not open the flyout.
        app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
        await microtasksFinished();
        assertFalse(app.$.tabMenu.open);

        // Clicking the active STS row toggles Smart Tab Sharing OFF.
        app.$.shareTabsTrigger.click();
        const activeArg =
            await testProxy.whenCalled('setSmartTabSharingActive');
        assertFalse(activeArg);
        await microtasksFinished();

        assertFalse(app.smartTabSharingActive);
        assertEquals('menuitem', app.$.shareTabsTrigger.getAttribute('role'));
        assertEquals('Add tabs', label.textContent.trim());
      });

  suite('SingleTabMenuItem', () => {
    async function createSingleTabApp(enabled: boolean) {
      app.remove();
      loadTimeData.overrideValues({
        contextualTasksSingleTabMenuItemEnabled: enabled,
      });
      testProxy.resetResolver('getRecentTabs');
      app = document.createElement('tab-picker-app');
      document.body.appendChild(app);
      await testProxy.whenCalled('getRecentTabs');
      await microtasksFinished();
    }

    test('Item hidden when param is disabled', async () => {
      await createSingleTabApp(/*enabled=*/ false);
      const item =
          app.shadowRoot.querySelector<HTMLButtonElement>('#singleTabItem');
      assertFalse(isVisible(item));
      assertTrue(isVisible(app.$.shareTabsTrigger));
    });

    test('Forwards wait-for-tab-load for singleTabItem favicon', async () => {
      const liveFaviconDataUrl =
          'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfF' +
          'cSJAAAAC0lEQVQI12NgAAIAAAUAAeImBZsAAAAASUVORK5CYII=';
      let bubbledEvents = 0;
      const bodyListener = () => {
        bubbledEvents++;
      };
      document.body.addEventListener('wait-for-tab-load', bodyListener);
      try {
        testProxy.resetResolver('waitForTabFaviconLoad');
        testProxy.setWaitForTabFaviconLoadHandler(
            () => Promise.resolve({faviconDataUrl: liveFaviconDataUrl}));
        testProxy.setRecentTabs([createTabInfo(
            77, 'Single Tab', 'https://example.com/single',
            /*recentTab=*/ true)]);

        await createSingleTabApp(/*enabled=*/ true);

        assertEquals(77, await testProxy.whenCalled('waitForTabFaviconLoad'));
        // Only one IPC fires while #tabMenu is closed (flyout row deferred).
        assertEquals(1, testProxy.getCallCount('waitForTabFaviconLoad'));
        assertEquals(0, bubbledEvents);
        await microtasksFinished();

        const favicon = app.shadowRoot.querySelector<HTMLElement>(
            '#singleTabItem cr-composebox-tab-favicon');
        assertTrue(isVisible(favicon));
        assertEquals(
            `url("${liveFaviconDataUrl}")`,
            favicon!.style.getPropertyValue('background-image').trim());
      } finally {
        document.body.removeEventListener('wait-for-tab-load', bodyListener);
      }
    });

    test('Item rendered above Add tabs trigger when enabled', async () => {
      await createSingleTabApp(/*enabled=*/ true);

      const item =
          app.shadowRoot.querySelector<HTMLButtonElement>('#singleTabItem');
      assertTrue(isVisible(item));
      assert(item);
      assertFalse(item.disabled);
      assertEquals('menuitemcheckbox', item.getAttribute('role'));
      assertEquals('false', item.getAttribute('aria-checked'));
      assertEquals(tab0.title, item.getAttribute('aria-label'));
      assertEquals(
          tab0.title, item.querySelector('.tab-title')!.textContent.trim());
      assertFalse(isVisible(item.querySelector('.share-tabs-check')));
      const favicon = item.querySelector('cr-composebox-tab-favicon');
      assertTrue(isVisible(favicon));
      assert(favicon);
      const faviconStyle = window.getComputedStyle(favicon);
      assertEquals('16px', faviconStyle.width);
      assertEquals('16px', faviconStyle.height);

      const itemStyle = window.getComputedStyle(item);
      assertEquals('Arial, sans-serif', itemStyle.fontFamily);
      assertEquals('14px', itemStyle.fontSize);
      assertEquals(
          '20px', itemStyle.getPropertyValue('--iron-icon-height').trim());
      assertEquals(
          '20px', itemStyle.getPropertyValue('--iron-icon-width').trim());

      // DOM order: singleTabItem precedes shareTabsTrigger.
      assertTrue(Boolean(
          item.compareDocumentPosition(app.$.shareTabsTrigger) &
          Node.DOCUMENT_POSITION_FOLLOWING));

      // The flyout still lists all tabs including the recent tab.
      app.$.shareTabsTrigger.click();
      await microtasksFinished();
      const flyoutItems =
          app.$.tabMenu.querySelectorAll<HTMLButtonElement>('.dropdown-item');
      assertEquals(3, flyoutItems.length);
    });

    test('Tabs header rendered above item when enabled', async () => {
      await createSingleTabApp(/*enabled=*/ true);

      const header = app.shadowRoot.querySelector<HTMLElement>('#tabHeader');
      assertTrue(isVisible(header));
      assert(header);
      assertEquals('Tabs', header.textContent.trim());
      assertEquals('true', header.getAttribute('aria-hidden'));
      const headerStyle = window.getComputedStyle(header);
      assertEquals('Arial, sans-serif', headerStyle.fontFamily);
      assertEquals('11px', headerStyle.fontSize);
      assertEquals('700', headerStyle.fontWeight);

      const item =
          app.shadowRoot.querySelector<HTMLButtonElement>('#singleTabItem');
      assert(item);
      assertTrue(Boolean(
          header.compareDocumentPosition(item) &
          Node.DOCUMENT_POSITION_FOLLOWING));
    });

    test('Tabs header hidden when headers are disabled', async () => {
      loadTimeData.overrideValues({ShowContextMenuHeaders: false});
      await createSingleTabApp(/*enabled=*/ true);

      assertTrue(isVisible(
          app.shadowRoot.querySelector<HTMLElement>('#singleTabItem')));
      assertFalse(
          isVisible(app.shadowRoot.querySelector<HTMLElement>('#tabHeader')));
    });

    test(
        'Tabs header hidden when composeboxTabsHeaderEnabled is false',
        async () => {
          loadTimeData.overrideValues({composeboxTabsHeaderEnabled: false});
          await createSingleTabApp(/*enabled=*/ true);

          assertTrue(isVisible(
              app.shadowRoot.querySelector<HTMLElement>('#singleTabItem')));
          assertFalse(isVisible(
              app.shadowRoot.querySelector<HTMLElement>('#tabHeader')));
        });

    test('Item hidden when recentTabId is not a suggestion', async () => {
      await createSingleTabApp(/*enabled=*/ true);
      app.recentTabId = 999;
      await microtasksFinished();

      const item =
          app.shadowRoot.querySelector<HTMLButtonElement>('#singleTabItem');
      assertFalse(isVisible(item));
      assertTrue(isVisible(app.$.shareTabsTrigger));
    });

    test('Item follows recentTabId when suggestions update', async () => {
      await createSingleTabApp(/*enabled=*/ true);
      let item =
          app.shadowRoot.querySelector<HTMLButtonElement>('#singleTabItem');
      assertTrue(isVisible(item));
      assert(item);
      assertEquals('0', item.dataset['index']);

      app.tabSuggestions = [tab1, tab0, tab2];
      await microtasksFinished();
      item = app.shadowRoot.querySelector<HTMLButtonElement>('#singleTabItem');
      assertTrue(isVisible(item));
      assert(item);
      assertEquals('1', item.dataset['index']);
      assertEquals(
          tab0.title, item.querySelector('.tab-title')!.textContent.trim());

      app.recentTabId = tab1.tabId;
      await microtasksFinished();
      item = app.shadowRoot.querySelector<HTMLButtonElement>('#singleTabItem');
      assertTrue(isVisible(item));
      assert(item);
      assertEquals('0', item.dataset['index']);
      assertEquals(
          tab1.title, item.querySelector('.tab-title')!.textContent.trim());
    });

    test('Item hidden while Smart Tab Sharing is active', async () => {
      await createSingleTabApp(/*enabled=*/ true);
      assertTrue(isVisible(
          app.shadowRoot.querySelector<HTMLElement>('#singleTabItem')));

      // Smart Tab Sharing active: the backend sends no attached tabs, so the
      // single tab menu item is hidden rather than showing a stale state.
      extensionBrowserProxy.callbackRouterRemote.onTabContextUpdated(
          [], [], {active: true, visible: true});
      await extensionBrowserProxy.callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
      assertFalse(isVisible(
          app.shadowRoot.querySelector<HTMLElement>('#singleTabItem')));
      assertFalse(
          isVisible(app.shadowRoot.querySelector<HTMLElement>('#tabHeader')));
      assertTrue(isVisible(app.$.shareTabsTrigger));

      // Active but not visible (feature unavailable) keeps the item shown,
      // matching ContextualActionMenuElement.
      extensionBrowserProxy.callbackRouterRemote.onTabContextUpdated(
          [], [], {active: true, visible: false});
      await extensionBrowserProxy.callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
      assertTrue(isVisible(
          app.shadowRoot.querySelector<HTMLElement>('#singleTabItem')));

      // Turning Smart Tab Sharing off brings the item back.
      extensionBrowserProxy.callbackRouterRemote.onTabContextUpdated(
          [], [], {active: false, visible: true});
      await extensionBrowserProxy.callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
      assertTrue(isVisible(
          app.shadowRoot.querySelector<HTMLElement>('#singleTabItem')));
    });

    test(
        'Click toggles tab context and records SingleTabMenuItem metrics',
        async () => {
          await createSingleTabApp(/*enabled=*/ true);
          const item =
              app.shadowRoot.querySelector<HTMLButtonElement>('#singleTabItem');
          assertTrue(isVisible(item));
          assert(item);

          metrics = fakeMetricsPrivate();
          const selectPromise =
              eventToPromise<CustomEvent<{tab: TabInfo, selected: boolean}>>(
                  'tab-selected', app);
          item.click();
          const selectEvent = await selectPromise;
          assertEquals(tab0.tabId, selectEvent.detail.tab.tabId);
          assertTrue(selectEvent.detail.selected);
          const addedTabId = await testProxy.whenCalled('addTabContext');
          assertEquals(tab0.tabId, addedTabId);
          testProxy.resetResolver('addTabContext');
          await microtasksFinished();

          assertEquals('true', item.getAttribute('aria-checked'));
          assertTrue(isVisible(item.querySelector('.share-tabs-check')));
          const triggerLabel =
              app.$.shareTabsTrigger.querySelector('.tab-title');
          assert(triggerLabel);
          assertEquals('Sharing 1 tab', triggerLabel.textContent.trim());

          assertEquals(
              1,
              metrics.count(
                  'ContextualSearch.SingleTabMenuItem.Action.ContextualTasks',
                  SingleTabMenuItemAction.CURRENT_TAB_SELECTED));

          // Click again to deselect.
          metrics = fakeMetricsPrivate();
          const deselectPromise =
              eventToPromise<CustomEvent<{tab: TabInfo, selected: boolean}>>(
                  'tab-selected', app);
          item.click();
          const deselectEvent = await deselectPromise;
          assertEquals(tab0.tabId, deselectEvent.detail.tab.tabId);
          assertFalse(deselectEvent.detail.selected);
          const deletedTabId = await testProxy.whenCalled('deleteTabContext');
          assertEquals(tab0.tabId, deletedTabId);
          testProxy.resetResolver('deleteTabContext');
          await microtasksFinished();

          assertEquals('false', item.getAttribute('aria-checked'));
          assertFalse(isVisible(item.querySelector('.share-tabs-check')));
          assertEquals('Add tabs', triggerLabel.textContent.trim());

          assertEquals(
              1,
              metrics.count(
                  'ContextualSearch.SingleTabMenuItem.Action.ContextualTasks',
                  SingleTabMenuItemAction.CURRENT_TAB_DESELECTED));
        });

    test('Triggers window.requestResize when singleTabItem shows', async () => {
      testProxy.setRecentTabs([]);
      await createSingleTabApp(/*enabled=*/ true);
      assertFalse(isVisible(
          app.shadowRoot.querySelector<HTMLElement>('#singleTabItem')));

      const resizePromise = new Promise<void>(resolve => {
        window.requestResize = () => {
          setTimeout(resolve, 0);
        };
      });

      try {
        testProxy.setRecentTabs(mockTabs);
        app.tabSuggestions = mockTabs;
        app.recentTabId = tab0.tabId;
        await resizePromise;
        assertTrue(isVisible(
            app.shadowRoot.querySelector<HTMLElement>('#singleTabItem')));
      } finally {
        delete window.requestResize;
      }
    });

    test('Navigates between singleTabItem and shareTabsTrigger', async () => {
      await createSingleTabApp(/*enabled=*/ true);
      const item =
          app.shadowRoot.querySelector<HTMLButtonElement>('#singleTabItem');
      assertTrue(isVisible(item));
      assert(item);

      item.focus();
      if (!document.hasFocus()) {
        item.dispatchEvent(new FocusEvent('focus'));
      }
      assertEquals(item, app.shadowRoot.activeElement);
      assertTrue(
          document.documentElement.classList.contains('focus-outline-visible'));

      // ArrowDown moves focus from singleTabItem to shareTabsTrigger.
      item.dispatchEvent(
          new KeyboardEvent('keydown', {key: 'ArrowDown', bubbles: true}));
      assertEquals(app.$.shareTabsTrigger, app.shadowRoot.activeElement);

      // ArrowUp moves focus from shareTabsTrigger back to singleTabItem.
      app.$.shareTabsTrigger.dispatchEvent(
          new KeyboardEvent('keydown', {key: 'ArrowUp', bubbles: true}));
      assertEquals(item, app.shadowRoot.activeElement);

      // Pointer hover clears keyboard focus outline.
      item.dispatchEvent(new PointerEvent('pointermove', {bubbles: true}));
      assertFalse(
          document.documentElement.classList.contains('focus-outline-visible'));
    });

    test('Hovering item closes the flyout without close delay', async () => {
      await createSingleTabApp(/*enabled=*/ true);
      const item =
          app.shadowRoot.querySelector<HTMLButtonElement>('#singleTabItem');
      assertTrue(isVisible(item));
      assert(item);

      app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerenter'));
      await microtasksFinished();
      assertTrue(app.$.tabMenu.open);
      assertEquals(
          'true', app.$.shareTabsTrigger.getAttribute('aria-expanded'));

      // Moving from the trigger onto the single tab row schedules the delayed
      // close, then closes the flyout right away so the trigger does not stay
      // highlighted next to the hovered row while the timer is pending.
      const closePromise = eventToPromise('close', app.$.tabMenu);
      app.$.shareTabsTrigger.dispatchEvent(new PointerEvent('pointerleave'));
      assertTrue(app.$.tabMenu.open);
      item.dispatchEvent(new PointerEvent('pointerenter'));
      assertFalse(app.$.tabMenu.open);
      await closePromise;
      await microtasksFinished();
      assertFalse(app.tabMenuOpen);
      assertEquals(
          'false', app.$.shareTabsTrigger.getAttribute('aria-expanded'));
      assertFalse(app.shadowRoot.activeElement === app.$.shareTabsTrigger);

      // The flyout stays closed after the original close delay would have
      // elapsed, and hovering the row again with the flyout closed is a no-op.
      await new Promise(resolve => window.setTimeout(resolve, 60));
      item.dispatchEvent(new PointerEvent('pointerenter'));
      await microtasksFinished();
      assertFalse(app.$.tabMenu.open);
    });
  });

  suite('RTL', () => {
    let originalDir: string;

    setup(() => {
      originalDir = document.documentElement.dir;
    });

    teardown(() => {
      document.documentElement.dir = originalDir;
    });

    test(
        'Mirrors chevron, padding, alignment, and feedback button order in RTL',
        async () => {
          const arrow = app.$.shareTabsTrigger.querySelector<HTMLElement>(
              '.share-tabs-arrow');
          assert(arrow);

          document.documentElement.dir = 'ltr';
          await microtasksFinished();
          let triggerStyle = window.getComputedStyle(app.$.shareTabsTrigger);
          assertEquals('ltr', triggerStyle.direction);
          assertEquals('2px', triggerStyle.paddingLeft);
          assertEquals('20px', triggerStyle.paddingRight);
          assertEquals('start', triggerStyle.textAlign);
          assertEquals('none', window.getComputedStyle(arrow).transform);

          document.documentElement.dir = 'rtl';
          app.dogfoodFeedbackEnabled = true;
          app.selectedTabs = [tab0];
          await microtasksFinished();

          triggerStyle = window.getComputedStyle(app.$.shareTabsTrigger);
          assertEquals('rtl', triggerStyle.direction);
          assertEquals('20px', triggerStyle.paddingLeft);
          assertEquals('2px', triggerStyle.paddingRight);
          assertEquals('start', triggerStyle.textAlign);
          assertEquals(
              'matrix(-1, 0, 0, 1, 0, 0)',
              window.getComputedStyle(arrow).transform);

          const button = app.shadowRoot.querySelector<HTMLElement>(
              '#dogfoodFeedbackButton');
          const faviconGroup =
              app.$.shareTabsTrigger.querySelector<HTMLElement>(
                  'composebox-favicon-group');
          assert(button);
          assert(faviconGroup);
          const arrowRect = arrow.getBoundingClientRect();
          const buttonRect = button.getBoundingClientRect();
          const faviconRect = faviconGroup.getBoundingClientRect();
          assertTrue(
              Math.round(arrowRect.right) <= Math.round(buttonRect.left));
          assertTrue(
              Math.round(buttonRect.right) <= Math.round(faviconRect.left));

          // Open the flyout and verify start alignment in RTL.
          testProxy.resetResolver('getRecentTabs');
          app.$.shareTabsTrigger.click();
          await testProxy.whenCalled('getRecentTabs');
          await microtasksFinished();
          assertTrue(app.$.tabMenu.open);

          const [item0] = app.$.tabMenu.querySelectorAll<HTMLButtonElement>(
              '.dropdown-item');
          assert(item0);
          assertEquals('start', window.getComputedStyle(item0).textAlign);
        });

    test(
        'Opens menu with ArrowLeft and closes with ArrowRight in RTL',
        async () => {
          document.documentElement.dir = 'rtl';
          await microtasksFinished();

          app.$.shareTabsTrigger.focus();
          assertFalse(app.$.tabMenu.open);

          // ArrowRight does not open the menu in RTL.
          app.$.shareTabsTrigger.dispatchEvent(
              new KeyboardEvent('keydown', {key: 'ArrowRight', bubbles: true}));
          await microtasksFinished();
          assertFalse(app.$.tabMenu.open);

          // ArrowLeft opens the menu and focuses the first item in RTL.
          testProxy.resetResolver('getRecentTabs');
          app.$.shareTabsTrigger.dispatchEvent(
              new KeyboardEvent('keydown', {key: 'ArrowLeft', bubbles: true}));
          await testProxy.whenCalled('getRecentTabs');
          await microtasksFinished();
          await new Promise(resolve => requestAnimationFrame(resolve));
          assertTrue(app.$.tabMenu.open);

          const items = app.$.tabMenu.querySelectorAll<HTMLButtonElement>(
              '.dropdown-item');
          assertEquals(3, items.length);
          assertEquals(items[0], app.shadowRoot.activeElement);

          // ArrowLeft inside the menu does not close it in RTL.
          app.$.tabMenu.dispatchEvent(
              new KeyboardEvent('keydown', {key: 'ArrowLeft', bubbles: true}));
          await microtasksFinished();
          assertTrue(app.$.tabMenu.open);

          // ArrowRight inside the menu closes it and restores focus to the
          // trigger in RTL.
          const closePromise = eventToPromise('close', app.$.tabMenu);
          app.$.tabMenu.dispatchEvent(
              new KeyboardEvent('keydown', {key: 'ArrowRight', bubbles: true}));
          await closePromise;
          await new Promise(resolve => requestAnimationFrame(resolve));
          await microtasksFinished();
          assertFalse(app.$.tabMenu.open);
          assertEquals(app.$.shareTabsTrigger, app.shadowRoot.activeElement);
        });
  });

  test(
      'Renders debug UI border on host and flyout dialog when root ' +
          'attribute is set',
      () => {
        assertEquals('none', getComputedStyle(app, '::after').content);
        assertEquals(
            'none', getComputedStyle(app.$.tabMenu.getDialog()).outlineStyle);

        try {
          document.documentElement.setAttribute('debug-ui-borders', '');
          const afterStyle = getComputedStyle(app, '::after');
          assertEquals('2px', afterStyle.borderTopWidth);
          assertEquals('dashed', afterStyle.borderTopStyle);
          assertEquals('rgb(255, 0, 0)', afterStyle.borderTopColor);
          assertEquals('0px', afterStyle.borderRadius);
          assertEquals('none', afterStyle.pointerEvents);
          assertEquals('fixed', afterStyle.position);

          const dialogStyle = getComputedStyle(app.$.tabMenu.getDialog());
          assertEquals('2px', dialogStyle.outlineWidth);
          assertEquals('dashed', dialogStyle.outlineStyle);
          assertEquals('rgb(255, 0, 0)', dialogStyle.outlineColor);
          assertEquals('-2px', dialogStyle.outlineOffset);
        } finally {
          document.documentElement.removeAttribute('debug-ui-borders');
        }
      });

  test(
      'Applies debug UI borders on documentElement and flyout dialog when ' +
          'enabled',
      async () => {
        assertFalse(document.documentElement.hasAttribute('debug-ui-borders'));
        assertEquals(
            'none', getComputedStyle(app.$.tabMenu.getDialog()).outlineStyle);

        app.remove();
        loadTimeData.overrideValues({debugUiBordersEnabled: true});
        const enabledApp = document.createElement('tab-picker-app');
        try {
          document.body.appendChild(enabledApp);
          await microtasksFinished();
          assertTrue(document.documentElement.hasAttribute('debug-ui-borders'));

          const afterStyle = getComputedStyle(enabledApp, '::after');
          assertEquals('2px', afterStyle.borderTopWidth);
          assertEquals('dashed', afterStyle.borderTopStyle);
          assertEquals('rgb(255, 0, 0)', afterStyle.borderTopColor);
          assertEquals('0px', afterStyle.borderRadius);

          const dialogStyle =
              getComputedStyle(enabledApp.$.tabMenu.getDialog());
          assertEquals('2px', dialogStyle.outlineWidth);
          assertEquals('dashed', dialogStyle.outlineStyle);
          assertEquals('rgb(255, 0, 0)', dialogStyle.outlineColor);
          assertEquals('-2px', dialogStyle.outlineOffset);

          enabledApp.remove();
          assertFalse(
              document.documentElement.hasAttribute('debug-ui-borders'));
        } finally {
          enabledApp.remove();
          loadTimeData.overrideValues({debugUiBordersEnabled: false});
        }
      });

  test(
      'Renders inline SVGs and explicit chrome://resources icon URLs',
      async () => {
        app.dogfoodFeedbackEnabled = true;
        app.smartTabSharingVisible = true;
        app.tabSuggestions = mockTabs;
        app.selectedTabs = [tab0];
        await app.openTabMenuForTesting();
        await microtasksFinished();

        const expectedIcons = [
          app.$.shareTabsTrigger.querySelector(
              'cr-icon[icon="composebox:tab"]'),
          app.$.shareTabsTrigger.querySelector(
              'cr-icon[icon="cr:chevron-right"]'),
          app.$.tabMenu.querySelector(
              'cr-icon[icon="composebox:screensaverAuto"]'),
          app.$.tabMenu.querySelector('cr-icon[icon="cr:check"]'),
        ];
        for (const icon of expectedIcons) {
          assertTrue(isVisible(icon));
          const svg = icon!.shadowRoot?.querySelector('svg');
          assertTrue(Boolean(svg && svg.querySelector('g')));
        }

        const dogfoodButton =
            app.shadowRoot.querySelector<HTMLElement>('#dogfoodFeedbackButton');
        assertTrue(isVisible(dogfoodButton));
        assertEquals(
            'url(chrome://resources/cr_components/searchbox/icons/dogfood.svg)',
            getComputedStyle(dogfoodButton!)
                .getPropertyValue('--cr-icon-image')
                .trim());
      });

  test(
      'Forwards wait-for-tab-load and applies live favicon data URL',
      async () => {
        const liveFaviconDataUrl =
            'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfF' +
            'cSJAAAAC0lEQVQI12NgAAIAAAUAAeImBZsAAAAASUVORK5CYII=';
        let bubbledEvents = 0;
        const bodyListener = () => {
          bubbledEvents++;
        };
        document.body.addEventListener('wait-for-tab-load', bodyListener);
        try {
          testProxy.resetResolver('waitForTabFaviconLoad');
          testProxy.setWaitForTabFaviconLoadHandler(
              () => Promise.resolve({faviconDataUrl: liveFaviconDataUrl}));

          const liveTab = createTabInfo(
              42, 'Live Tab', 'https://en.wikipedia.org/wiki/Cat');
          app.selectedTabs = [liveTab];
          await microtasksFinished();

          assertEquals(42, await testProxy.whenCalled('waitForTabFaviconLoad'));
          assertEquals(0, bubbledEvents);
          await microtasksFinished();

          const faviconGroup =
              app.$.shareTabsTrigger.querySelector('composebox-favicon-group');
          assert(faviconGroup);
          const groupItem = faviconGroup.shadowRoot.querySelector<HTMLElement>(
              '.favicon-item');
          assert(groupItem);
          assertEquals(
              getUrlForCss(liveFaviconDataUrl),
              groupItem.style.getPropertyValue('--favicon-image').trim());

          // Flyout requests are deferred while #tabMenu is closed and flushed
          // once opened.
          testProxy.resetResolver('waitForTabFaviconLoad');
          const flyoutTab =
              createTabInfo(99, 'Flyout Tab', 'https://example.com/flyout');
          app.tabSuggestions = [flyoutTab];
          await microtasksFinished();
          assertEquals(0, testProxy.getCallCount('waitForTabFaviconLoad'));
          assertEquals(0, bubbledEvents);

          testProxy.setRecentTabs([flyoutTab]);
          await app.openTabMenuForTesting();
          await microtasksFinished();
          assertEquals(99, await testProxy.whenCalled('waitForTabFaviconLoad'));
          assertEquals(0, bubbledEvents);
          await microtasksFinished();

          const flyoutFavicon = app.$.tabMenu.querySelector<HTMLElement>(
              'cr-composebox-tab-favicon');
          assertTrue(isVisible(flyoutFavicon));
          // Unlike custom properties, CSSOM serializes standard `url(...)`
          // values without the comma escape produced by `getUrlForCss()`.
          assertEquals(
              `url("${liveFaviconDataUrl}")`,
              flyoutFavicon!.style.getPropertyValue('background-image').trim());
        } finally {
          document.body.removeEventListener('wait-for-tab-load', bodyListener);
        }
      });

  test(
      'Passes undefined to onTabLoaded on null, empty string, or rejection',
      async () => {
        const faviconGroup =
            app.$.shareTabsTrigger.querySelector('composebox-favicon-group');
        assert(faviconGroup);

        const cases: Array<() => Promise<{faviconDataUrl: string | null}>> = [
          () => Promise.resolve({faviconDataUrl: null}),
          () => Promise.resolve({faviconDataUrl: ''}),
          () => Promise.reject(new Error('No live favicon')),
        ];
        for (const handler of cases) {
          testProxy.resetResolver('waitForTabFaviconLoad');
          testProxy.setWaitForTabFaviconLoadHandler(handler);
          const received: Array<string|undefined> = [];
          faviconGroup.fire('wait-for-tab-load', {
            tabId: 55,
            onTabLoaded: (url?: string) => received.push(url),
          });
          assertEquals(55, await testProxy.whenCalled('waitForTabFaviconLoad'));
          await microtasksFinished();
          assertEquals(1, received.length);
          assertEquals(undefined, received[0]);
        }
      });

  test('Ignores wait-for-tab-load completion after disconnect', async () => {
    const liveFaviconDataUrl =
        'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfF' +
        'cSJAAAAC0lEQVQI12NgAAIAAAUAAeImBZsAAAAASUVORK5CYII=';

    for (const shouldReject of [false, true]) {
      const resolver = new PromiseResolver<{faviconDataUrl: string | null}>();
      testProxy.resetResolver('waitForTabFaviconLoad');
      testProxy.setWaitForTabFaviconLoadHandler(() => resolver.promise);

      const isolatedApp = document.createElement('tab-picker-app');
      document.body.appendChild(isolatedApp);
      await microtasksFinished();

      const faviconGroup = isolatedApp.$.shareTabsTrigger.querySelector(
          'composebox-favicon-group');
      assert(faviconGroup);
      let callbackCount = 0;
      faviconGroup.fire('wait-for-tab-load', {
        tabId: 66,
        onTabLoaded: () => callbackCount++,
      });
      assertEquals(66, await testProxy.whenCalled('waitForTabFaviconLoad'));
      isolatedApp.remove();

      if (shouldReject) {
        resolver.reject(new Error('disconnected'));
      } else {
        resolver.resolve({faviconDataUrl: liveFaviconDataUrl});
      }
      await microtasksFinished();
      assertEquals(0, callbackCount);
    }
  });

  test(
      'Deduplicates concurrent in-flight waitForTabFaviconLoad IPCs',
      async () => {
        const liveFaviconDataUrl =
            'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfF' +
            'cSJAAAAC0lEQVQI12NgAAIAAAUAAeImBZsAAAAASUVORK5CYII=';
        const resolver = new PromiseResolver<{faviconDataUrl: string | null}>();
        testProxy.resetResolver('waitForTabFaviconLoad');
        testProxy.setWaitForTabFaviconLoadHandler(() => resolver.promise);

        const faviconGroup =
            app.$.shareTabsTrigger.querySelector('composebox-favicon-group');
        assert(faviconGroup);
        const results: Array<string|undefined> = [];
        for (let i = 0; i < 2; i++) {
          faviconGroup.fire('wait-for-tab-load', {
            tabId: 88,
            onTabLoaded: (url?: string) => results.push(url),
          });
        }
        await testProxy.whenCalled('waitForTabFaviconLoad');
        assertEquals(1, testProxy.getCallCount('waitForTabFaviconLoad'));

        resolver.resolve({faviconDataUrl: liveFaviconDataUrl});
        await microtasksFinished();
        assertEquals(2, results.length);
        assertEquals(liveFaviconDataUrl, results[0]);
        assertEquals(liveFaviconDataUrl, results[1]);
      });

  test(
      'Preserves submitted tab favicons while updating unsubmitted tabs',
      async () => {
        const liveFaviconDataUrl =
            'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfF' +
            'cSJAAAAC0lEQVQI12NgAAIAAAUAAeImBZsAAAAASUVORK5CYII=';
        const requestedIds: number[] = [];
        testProxy.resetResolver('waitForTabFaviconLoad');
        testProxy.setWaitForTabFaviconLoadHandler((tabId: number) => {
          requestedIds.push(tabId);
          return Promise.resolve({faviconDataUrl: liveFaviconDataUrl});
        });

        const submittedSnapshot =
            createTabInfo(101, 'Submitted Tab', 'https://site-a.example/');
        const unsubmittedSelected =
            createTabInfo(102, 'Unsubmitted Tab', 'https://site-b.example/');
        extensionBrowserProxy.callbackRouterRemote.onTabContextUpdated(
            [submittedSnapshot, unsubmittedSelected], [101],
            {active: false, visible: false});
        await extensionBrowserProxy.callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        const faviconGroup =
            app.$.shareTabsTrigger.querySelector('composebox-favicon-group');
        assert(faviconGroup);
        assertTrue(faviconGroup.submittedTabIds.has(101));
        assertFalse(faviconGroup.submittedTabIds.has(102));
        // Submitted snapshot coin does not request live favicon; unsubmitted
        // selected tab does.
        assertFalse(requestedIds.includes(101));
        assertTrue(requestedIds.includes(102));

        // Same-tab URL mismatch does not reuse the stale in-flight IPC and
        // drops the stale onTabLoaded response on the flyout row.
        const staleResolver =
            new PromiseResolver<{faviconDataUrl: string | null}>();
        const afterResolver =
            new PromiseResolver<{faviconDataUrl: string | null}>();
        let navCallCount = 0;
        testProxy.setWaitForTabFaviconLoadHandler(() => {
          navCallCount++;
          return navCallCount === 1 ? staleResolver.promise :
                                      afterResolver.promise;
        });
        const tabBeforeNav =
            createTabInfo(202, 'Before Nav', 'https://before.example/');
        testProxy.setRecentTabs([tabBeforeNav]);
        await app.openTabMenuForTesting();
        await microtasksFinished();
        assertEquals(1, navCallCount);

        const tabAfterNav =
            createTabInfo(202, 'After Nav', 'https://after.example/');
        app.tabSuggestions = [tabAfterNav];
        await microtasksFinished();
        assertEquals(2, navCallCount);

        staleResolver.resolve({faviconDataUrl: liveFaviconDataUrl});
        await microtasksFinished();

        const flyoutFavicon = app.$.tabMenu.querySelector<HTMLElement>(
            'cr-composebox-tab-favicon');
        assertTrue(isVisible(flyoutFavicon));
        assertFalse(
            flyoutFavicon!.style.getPropertyValue('background-image')
                .includes(liveFaviconDataUrl));
        assertTrue(
            flyoutFavicon!.style.getPropertyValue('background-image')
                .includes(encodeURIComponent('https://after.example/')));

        const afterFaviconDataUrl =
            'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfF' +
            'cSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==';
        afterResolver.resolve({faviconDataUrl: afterFaviconDataUrl});
        await microtasksFinished();
        assertEquals(
            `url("${afterFaviconDataUrl}")`,
            flyoutFavicon!.style.getPropertyValue('background-image'));
      });
});
