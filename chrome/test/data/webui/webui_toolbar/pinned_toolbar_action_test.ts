// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {BrowserProxyImpl, DownloadProgressRingStatus, IconTable, IconType, PinnedToolbarActionEngagedIndicatorStyle, TrackedElementManager} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {BrowserProxy, PinnedToolbarActionElement, ToolbarUIServiceInterface} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

suite('PinnedToolbarAction', function() {
  let action: PinnedToolbarActionElement;
  let startTrackingCalls: Array<[HTMLElement, string]> = [];
  let stopTrackingCalls: HTMLElement[] = [];

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    startTrackingCalls = [];
    stopTrackingCalls = [];

    const mockManager: Partial<TrackedElementManager> = {
      startTracking: (element: HTMLElement, nativeId: string) => {
        startTrackingCalls.push([element, nativeId]);
      },
      stopTracking: (element: HTMLElement) => {
        stopTrackingCalls.push(element);
      },
      notifyElementActivated: () => {},
    };
    TrackedElementManager.setInstance(mockManager as TrackedElementManager);

    action = document.createElement('pinned-toolbar-action');
    // Set state before appending to avoid assertNotReached() in getIcon_()
    // during initial render.
    action.state = {
      ...action.state,
      action: 1,  // PinnedToolbarAction.kNewIncognitoWindow
      isActive: false,
      enabled: true,
      reorderable: true,
      elementId: null,
    };
    document.body.appendChild(action);
    await microtasksFinished();
  });

  test('Start tracking when elementId is set', async () => {
    action.state = {
      ...action.state,
      elementId: 'test-id',
    };
    await microtasksFinished();

    assertEquals(1, startTrackingCalls.length);
    assertEquals(action, startTrackingCalls[0]![0]);
    assertEquals('test-id', startTrackingCalls[0]![1]);
  });

  test('Stop tracking when elementId is cleared', async () => {
    action.state = {
      ...action.state,
      elementId: 'test-id',
    };
    await microtasksFinished();
    assertEquals(1, startTrackingCalls.length);

    action.state = {
      ...action.state,
      elementId: null,
    };
    await microtasksFinished();

    assertEquals(1, startTrackingCalls.length);
    assertEquals(1, stopTrackingCalls.length);
    assertEquals(action, stopTrackingCalls[0]!);
  });

  test('Stop tracking and start tracking when elementId changes', async () => {
    action.state = {
      ...action.state,
      elementId: 'test-id-1',
    };
    await microtasksFinished();
    assertEquals(1, startTrackingCalls.length);

    action.state = {
      ...action.state,
      elementId: 'test-id-2',
    };
    await microtasksFinished();

    assertEquals(1, stopTrackingCalls.length);
    assertEquals(action, stopTrackingCalls[0]!);
    assertEquals(2, startTrackingCalls.length);
    assertEquals(action, startTrackingCalls[1]![0]);
    assertEquals('test-id-2', startTrackingCalls[1]![1]);
  });

  test('Stop tracking on disconnected', async () => {
    action.state = {
      ...action.state,
      elementId: 'test-id',
    };
    await microtasksFinished();
    assertEquals(1, startTrackingCalls.length);

    action.remove();
    assertEquals(1, stopTrackingCalls.length);
    assertEquals(action, stopTrackingCalls[0]!);
  });

  test('Sets draggable attribute based on enabled state', async () => {
    const button = action.shadowRoot.querySelector('toolbar-chip-button')!;
    assertEquals('true', button.getAttribute('draggable'));

    action.state = {
      ...action.state,
      enabled: false,
    };
    await microtasksFinished();
    assertEquals('false', button.getAttribute('draggable'));
  });

  test('Sets draggable attribute based on reorderable state', async () => {
    const button = action.shadowRoot.querySelector('toolbar-chip-button')!;
    assertEquals('true', button.getAttribute('draggable'));

    // The browser disallows reordering, e.g. in Incognito windows.
    action.state = {
      ...action.state,
      reorderable: false,
    };
    await microtasksFinished();
    assertEquals('false', button.getAttribute('draggable'));

    const dragStartEvent = new DragEvent('dragstart', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    button.dispatchEvent(dragStartEvent);
    assertTrue(dragStartEvent.defaultPrevented);
  });

  test('Renders the progress ring', async () => {
    // `action` is untyped, so hold the shadow root in a typed local to be able
    // to use querySelector()'s type parameter.
    const shadowRoot: ShadowRoot = action.shadowRoot;
    const getRing = () =>
        shadowRoot.querySelector<SVGElement>('.progress-ring');
    const getFillDashArray = () =>
        getRing()!.querySelector<SVGElement>('.fill')!.style.strokeDasharray;

    // No ring is rendered unless the state asks for one.
    assertEquals(null, getRing());

    // DownloadProgressRingStatus.kDownloading
    action.state = {
      ...action.state,
      progressRing: {
        status: DownloadProgressRingStatus.kDownloading,
        progressPercentage: 40,
      },
    };
    await microtasksFinished();
    assertEquals('downloading', getRing()!.getAttribute('status'));
    assertEquals(40, parseFloat(getFillDashArray()));

    // DownloadProgressRingStatus.kScanning. The percentage doesn't apply to
    // indeterminate rings, so the dash pattern comes from the stylesheet.
    action.state = {
      ...action.state,
      progressRing: {
        status: DownloadProgressRingStatus.kScanning,
        progressPercentage: null,
      },
    };
    await microtasksFinished();
    assertEquals('scanning', getRing()!.getAttribute('status'));
    assertEquals('', getFillDashArray());

    // DownloadProgressRingStatus.kDormant
    action.state = {
      ...action.state,
      progressRing: {
        status: DownloadProgressRingStatus.kDormant,
        progressPercentage: null,
      },
    };
    await microtasksFinished();
    assertEquals('dormant', getRing()!.getAttribute('status'));

    action.state = {
      ...action.state,
      progressRing: null,
    };
    await microtasksFinished();
    assertEquals(null, getRing());
  });

  test('Renders the badge', async () => {
    const shadowRoot: ShadowRoot = action.shadowRoot;
    const getBadge = () => shadowRoot.querySelector<HTMLElement>('.badge');

    // No badge rendered by default.
    assertEquals(null, getBadge());

    action.state = {
      ...action.state,
      badgeNumber: 1,
    };
    await microtasksFinished();
    assertEquals('1', getBadge()!.textContent.trim());

    action.state = {
      ...action.state,
      badgeNumber: 2,
    };
    await microtasksFinished();
    assertEquals('2', getBadge()!.textContent.trim());

    action.state = {
      ...action.state,
      badgeNumber: 5,
    };
    await microtasksFinished();
    assertEquals('5', getBadge()!.textContent.trim());

    // Count greater than 9 renders 9+.
    action.state = {
      ...action.state,
      badgeNumber: 10,
    };
    await microtasksFinished();
    assertEquals('9+', getBadge()!.textContent.trim());

    // Setting badgeNumber to null removes the badge.
    action.state = {
      ...action.state,
      badgeNumber: null,
    };
    await microtasksFinished();
    assertEquals(null, getBadge());
  });

  test('Applies the icon size delta', async () => {
    action.style.setProperty('--toolbar-button-icon-size', '20px');
    const icon: HTMLElement =
        action.shadowRoot.querySelector('icon-from-table')!;
    const getIconSize = () => {
      const style = getComputedStyle(icon);
      return [style.width, style.height];
    };

    // By default, the icon is drawn at the toolbar button icon size.
    await microtasksFinished();
    assertEquals('20px', getIconSize()[0]);
    assertEquals('20px', getIconSize()[1]);

    // A negative delta shrinks the icon.
    action.state = {
      ...action.state,
      iconSizeDelta: -2,
    };
    await microtasksFinished();
    assertEquals('18px', getIconSize()[0]);
    assertEquals('18px', getIconSize()[1]);

    // Clearing the delta restores the default size.
    action.state = {
      ...action.state,
      iconSizeDelta: 0,
    };
    await microtasksFinished();
    assertEquals('20px', getIconSize()[0]);
    assertEquals('20px', getIconSize()[1]);
  });

  test('Sets draggable attribute based on poppedOut state', async () => {
    const button = action.shadowRoot.querySelector('toolbar-chip-button')!;
    assertEquals('true', button.getAttribute('draggable'));

    action.poppedOut = true;
    await microtasksFinished();
    assertEquals('false', button.getAttribute('draggable'));

    // Verify dragstart is prevented when poppedOut is true.
    const dragStartEvent = new DragEvent('dragstart', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    button.dispatchEvent(dragStartEvent);
    assertTrue(dragStartEvent.defaultPrevented);
  });

  test('Keyboard left/right arrows move pinned action', () => {
    const movedByCalls: Array<[number, number]> = [];

    const mockHandler: Partial<ToolbarUIServiceInterface> = {
      movePinnedToolbarActionBy: (actionId: number, delta: number) => {
        movedByCalls.push([actionId, delta]);
      },
      invokePinnedToolbarAction: () => {},
    };
    BrowserProxyImpl.setInstance({
      toolbarUIHandler: mockHandler as ToolbarUIServiceInterface,
    } as BrowserProxy);

    const button = action.shadowRoot.querySelector('toolbar-chip-button')!;
    button.dispatchEvent(new KeyboardEvent('keydown', {
      key: 'ArrowLeft',
      ctrlKey: true,
      bubbles: true,
      composed: true,
    }));
    assertEquals(1, movedByCalls.length);
    assertEquals(1, movedByCalls[0]![0]);
    assertEquals(-1, movedByCalls[0]![1]);

    button.dispatchEvent(new KeyboardEvent('keydown', {
      key: 'ArrowRight',
      ctrlKey: true,
      bubbles: true,
      composed: true,
    }));
    assertEquals(2, movedByCalls.length);
    assertEquals(1, movedByCalls[1]![0]);
    assertEquals(1, movedByCalls[1]![1]);
  });

  test('Keyboard left/right arrows are mirrored in RTL', () => {
    const movedByCalls: Array<[number, number]> = [];

    const mockHandler: Partial<ToolbarUIServiceInterface> = {
      movePinnedToolbarActionBy: (actionId: number, delta: number) => {
        movedByCalls.push([actionId, delta]);
      },
      invokePinnedToolbarAction: () => {},
    };
    BrowserProxyImpl.setInstance({
      toolbarUIHandler: mockHandler as ToolbarUIServiceInterface,
    } as BrowserProxy);

    const oldDir = document.documentElement.dir;
    try {
      // In RTL the actions are laid out right to left, so ArrowLeft moves the
      // action visually left by moving it toward the end of the model.
      document.documentElement.dir = 'rtl';

      const button = action.shadowRoot.querySelector('toolbar-chip-button')!;
      button.dispatchEvent(new KeyboardEvent('keydown', {
        key: 'ArrowLeft',
        ctrlKey: true,
        bubbles: true,
        composed: true,
      }));
      assertEquals(1, movedByCalls.length);
      assertEquals(1, movedByCalls[0]![0]);
      assertEquals(1, movedByCalls[0]![1]);

      button.dispatchEvent(new KeyboardEvent('keydown', {
        key: 'ArrowRight',
        ctrlKey: true,
        bubbles: true,
        composed: true,
      }));
      assertEquals(2, movedByCalls.length);
      assertEquals(1, movedByCalls[1]![0]);
      assertEquals(-1, movedByCalls[1]![1]);
    } finally {
      document.documentElement.dir = oldDir;
    }
  });

  test('Keyboard left/right arrows do not move popped-out action', async () => {
    let moveByCalls = 0;
    const mockHandler: Partial<ToolbarUIServiceInterface> = {
      movePinnedToolbarActionBy: () => {
        moveByCalls++;
      },
      invokePinnedToolbarAction: () => {},
    };
    BrowserProxyImpl.setInstance({
      toolbarUIHandler: mockHandler as ToolbarUIServiceInterface,
    } as BrowserProxy);

    action.poppedOut = true;
    await microtasksFinished();

    let reorderEvents = 0;
    action.addEventListener('toolbar-action-keyboard-reorder', () => {
      reorderEvents++;
    });

    const button = action.shadowRoot.querySelector('toolbar-chip-button')!;
    for (const key of ['ArrowLeft', 'ArrowRight']) {
      const event = new KeyboardEvent('keydown', {
        key,
        ctrlKey: true,
        bubbles: true,
        cancelable: true,
        composed: true,
      });
      button.dispatchEvent(event);
      // The event is consumed so it isn't handled as arrow key navigation.
      assertTrue(event.defaultPrevented);
    }
    assertEquals(0, moveByCalls);
    assertEquals(0, reorderEvents);
  });

  test(
      'Keyboard left/right arrows do not move non-reorderable action',
      async () => {
        let moveByCalls = 0;
        const mockHandler: Partial<ToolbarUIServiceInterface> = {
          movePinnedToolbarActionBy: () => {
            moveByCalls++;
          },
          invokePinnedToolbarAction: () => {},
        };
        BrowserProxyImpl.setInstance({
          toolbarUIHandler: mockHandler as ToolbarUIServiceInterface,
        } as BrowserProxy);

        // The browser disallows reordering, e.g. in Incognito windows.
        action.state = {
          ...action.state,
          reorderable: false,
        };
        await microtasksFinished();

        let reorderEvents = 0;
        action.addEventListener('toolbar-action-keyboard-reorder', () => {
          reorderEvents++;
        });

        const button = action.shadowRoot.querySelector('toolbar-chip-button')!;
        for (const key of ['ArrowLeft', 'ArrowRight']) {
          button.dispatchEvent(new KeyboardEvent('keydown', {
            key,
            ctrlKey: true,
            bubbles: true,
            cancelable: true,
            composed: true,
          }));
        }
        assertEquals(0, moveByCalls);
        assertEquals(0, reorderEvents);
      });

  test('Sets aria-pressed only when the action is active', async () => {
    const chipButton = action.shadowRoot.querySelector('toolbar-chip-button')!;
    const button = chipButton.$.button;
    assertEquals('false', button.getAttribute('aria-pressed'));
    assertFalse(chipButton.hasAttribute('is-menu-open'));

    action.state = {
      ...action.state,
      isActive: true,
    };
    await microtasksFinished();
    assertEquals('true', button.getAttribute('aria-pressed'));
    assertTrue(chipButton.hasAttribute('is-menu-open'));

    action.state = {
      ...action.state,
      isActive: false,
    };
    await microtasksFinished();
    assertEquals('false', button.getAttribute('aria-pressed'));
    assertFalse(chipButton.hasAttribute('is-menu-open'));

    // An anchored bubble highlights the button without marking it pressed,
    // matching native views::Button::AddAnchorHighlight().
    action.trackedHighlighted = true;
    await microtasksFinished();
    assertEquals('false', button.getAttribute('aria-pressed'));
    assertTrue(chipButton.hasAttribute('is-menu-open'));

    action.trackedHighlighted = false;
    await microtasksFinished();
    assertEquals('false', button.getAttribute('aria-pressed'));
    assertFalse(chipButton.hasAttribute('is-menu-open'));

    // So does an open context menu.
    action.state = {
      ...action.state,
      isContextMenuVisible: true,
    };
    await microtasksFinished();
    assertEquals('false', button.getAttribute('aria-pressed'));
    assertTrue(chipButton.hasAttribute('is-menu-open'));

    // An active action stays pressed while its context menu is open.
    action.state = {
      ...action.state,
      isActive: true,
    };
    await microtasksFinished();
    assertEquals('true', button.getAttribute('aria-pressed'));
    assertTrue(chipButton.hasAttribute('is-menu-open'));

    action.state = {
      ...action.state,
      isActive: false,
      isContextMenuVisible: false,
    };
    await microtasksFinished();
    assertEquals('false', button.getAttribute('aria-pressed'));
    assertFalse(chipButton.hasAttribute('is-menu-open'));
  });

  test('Sets preventOverflow based on highlighted state', async () => {
    assertFalse(action.preventOverflow);

    let layoutRequested = 0;
    action.addEventListener('request-layout', () => {
      layoutRequested++;
    });

    action.state = {
      ...action.state,
      isActive: true,
    };
    await microtasksFinished();
    assertTrue(action.preventOverflow);
    assertEquals(1, layoutRequested);

    action.state = {
      ...action.state,
      isActive: false,
    };
    await microtasksFinished();
    assertFalse(action.preventOverflow);
    assertEquals(2, layoutRequested);

    action.trackedHighlighted = true;
    await microtasksFinished();
    assertTrue(action.preventOverflow);
    assertEquals(3, layoutRequested);

    action.trackedHighlighted = false;
    await microtasksFinished();
    assertFalse(action.preventOverflow);
    assertEquals(4, layoutRequested);

    action.state = {
      ...action.state,
      isContextMenuVisible: true,
    };
    await microtasksFinished();
    assertTrue(action.preventOverflow);
    assertEquals(5, layoutRequested);

    action.state = {
      ...action.state,
      isContextMenuVisible: false,
    };
    await microtasksFinished();
    assertFalse(action.preventOverflow);
    assertEquals(6, layoutRequested);
  });

  test('Skips click execution when active bubble is highlighted', async () => {
    let invokeCalls = 0;
    const mockHandler: Partial<ToolbarUIServiceInterface> = {
      invokePinnedToolbarAction: () => {
        invokeCalls++;
      },
    };
    BrowserProxyImpl.setInstance({
      toolbarUIHandler: mockHandler as ToolbarUIServiceInterface,
    } as BrowserProxy);

    const button = action.shadowRoot.querySelector('toolbar-chip-button')!;
    // `HighlightTracker` initializes `lastUnhighlightedTime` to 0 and skips
    // clicks when `performance.now() - lastUnhighlightedTime < 100`. Ensure the
    // initial click is outside that 100ms suppression window even if the test
    // runs within the first 100ms of page load.
    action.highlightTracker.lastUnhighlightedTime = performance.now() - 200;

    // When not highlighted, pointerdown + click invokes the action.
    button.dispatchEvent(new PointerEvent(
        'pointerdown', {button: 0, pointerType: 'mouse', bubbles: true}));
    button.dispatchEvent(new PointerEvent(
        'click', {button: 0, pointerType: 'mouse', bubbles: true}));
    assertEquals(1, invokeCalls);

    // When highlightTracker is highlighted on pointerdown, the following click
    // is skipped.
    action.highlightTracker.onHighlightChanged(true);
    action.trackedHighlighted = true;
    await microtasksFinished();
    button.dispatchEvent(new PointerEvent(
        'pointerdown', {button: 0, pointerType: 'mouse', bubbles: true}));
    button.dispatchEvent(new PointerEvent(
        'click', {button: 0, pointerType: 'mouse', bubbles: true}));
    assertEquals(1, invokeCalls);

    // Subsequent click when no longer highlighted invokes the action again.
    // Advance `lastUnhighlightedTime` past the 100ms post-close suppression
    // window that `onHighlightChanged(false)` starts at `performance.now()`.
    action.highlightTracker.onHighlightChanged(false);
    action.highlightTracker.lastUnhighlightedTime = performance.now() - 200;
    action.trackedHighlighted = false;
    await microtasksFinished();
    button.dispatchEvent(new PointerEvent(
        'pointerdown', {button: 0, pointerType: 'mouse', bubbles: true}));
    button.dispatchEvent(new PointerEvent(
        'click', {button: 0, pointerType: 'mouse', bubbles: true}));
    assertEquals(2, invokeCalls);
  });

  test(
      'Skips reopening context menu when right-click dismissed it',
      async () => {
        let showContextMenuCalls = 0;
        const mockHandler: Partial<ToolbarUIServiceInterface> = {
          showContextMenu: () => {
            showContextMenuCalls++;
          },
        };
        BrowserProxyImpl.setInstance({
          toolbarUIHandler: mockHandler as ToolbarUIServiceInterface,
        } as BrowserProxy);

        const button = action.shadowRoot.querySelector('toolbar-chip-button')!;
        const rightClick = () => {
          button.dispatchEvent(new PointerEvent(
              'pointerdown', {button: 2, pointerType: 'mouse', bubbles: true}));
          button.dispatchEvent(new PointerEvent('contextmenu', {
            button: 2,
            pointerType: 'mouse',
            bubbles: true,
            cancelable: true,
          }));
        };

        // When the context menu isn't showing, a right-click opens it.
        rightClick();
        assertEquals(1, showContextMenuCalls);

        // A right-click while the context menu is showing doesn't reopen it.
        action.state = {...action.state, isContextMenuVisible: true};
        await microtasksFinished();
        rightClick();
        assertEquals(1, showContextMenuCalls);

        // Nor does a right-click arriving just after the menu closed, as the
        // closing state may arrive before the dismissing right-click.
        action.state = {...action.state, isContextMenuVisible: false};
        await microtasksFinished();
        rightClick();
        assertEquals(1, showContextMenuCalls);

        // A right-click well after the menu closed opens it again.
        action.contextMenuTracker.lastUnhighlightedTime =
            performance.now() - 200;
        rightClick();
        assertEquals(2, showContextMenuCalls);

        // Keyboard-initiated context menus are never skipped, even after a
        // right press while the menu is showing.
        action.state = {...action.state, isContextMenuVisible: true};
        await microtasksFinished();
        button.dispatchEvent(new PointerEvent(
            'pointerdown', {button: 2, pointerType: 'mouse', bubbles: true}));
        button.dispatchEvent(new PointerEvent('contextmenu', {
          pointerType: '',
          bubbles: true,
          cancelable: true,
        }));
        assertEquals(3, showContextMenuCalls);
      });

  test('Skips invoking action while showing a bubble', async () => {
    let invokeCalls = 0;
    const mockHandler: Partial<ToolbarUIServiceInterface> = {
      invokePinnedToolbarAction: () => {
        invokeCalls++;
      },
    };
    BrowserProxyImpl.setInstance({
      toolbarUIHandler: mockHandler as ToolbarUIServiceInterface,
    } as BrowserProxy);

    const button = action.shadowRoot.querySelector('toolbar-chip-button')!;
    const leftClick = () => {
      button.dispatchEvent(new PointerEvent(
          'pointerdown', {button: 0, pointerType: 'mouse', bubbles: true}));
      button.dispatchEvent(new PointerEvent(
          'click', {button: 0, pointerType: 'mouse', bubbles: true}));
    };

    // When no bubble is showing, a pointer click invokes the action.
    leftClick();
    assertEquals(1, invokeCalls);

    // While isShowingBubble is true, a pointer click does not invoke the
    // action.
    action.state = {...action.state, isShowingBubble: true};
    await microtasksFinished();
    leftClick();
    assertEquals(1, invokeCalls);

    // Keyboard activation still invokes the action even while isShowingBubble
    // is true and after a suppressed pointerdown.
    button.dispatchEvent(new PointerEvent(
        'pointerdown', {button: 0, pointerType: 'mouse', bubbles: true}));
    button.dispatchEvent(
        new PointerEvent('click', {pointerType: '', bubbles: true}));
    assertEquals(2, invokeCalls);

    // A pointer click arriving immediately after isShowingBubble becomes false
    // is still suppressed by the post-close window.
    action.state = {...action.state, isShowingBubble: false};
    await microtasksFinished();
    leftClick();
    assertEquals(2, invokeCalls);

    // Once past the post-close suppression window, pointer clicks invoke the
    // action again.
    action.bubbleTracker.lastUnhighlightedTime = performance.now() - 200;
    leftClick();
    assertEquals(3, invokeCalls);
  });

  test('Disabled action ignores pointer events', async () => {
    const button = action.shadowRoot.querySelector('toolbar-chip-button')!;
    assertFalse(getComputedStyle(button).pointerEvents === 'none');

    action.state = {
      ...action.state,
      enabled: false,
    };
    await microtasksFinished();
    // Prevents hover/pressed highlights, clicks and context menus.
    assertEquals('none', getComputedStyle(button).pointerEvents);

    action.state = {
      ...action.state,
      enabled: true,
    };
    await microtasksFinished();
    assertFalse(getComputedStyle(button).pointerEvents === 'none');
  });

  test('Does not set an accessible description', () => {
    const button =
        action.shadowRoot.querySelector('toolbar-chip-button')!.$.button;
    assertEquals('', button.getAttribute('aria-description'));
  });

  test('Icon uses the button foreground color', async () => {
    const iconTable = IconTable.getInstance();
    iconTable.applyUpdates([{
      handleId: 1n,
      iconUrlOrName: 'puppy.svg',
      iconType: IconType.kMaskUrl,
      color: {value: 0xFFFF0000},
    }]);

    const button = action.shadowRoot.querySelector('toolbar-chip-button')!;
    button.style.setProperty('--toolbar-chip-fg-color', 'rgb(0, 255, 0)');
    action.state = {
      ...action.state,
      icon: {handleId: 1n},
    };
    await microtasksFinished();

    const iconFromTable = action.shadowRoot.querySelector('icon-from-table')!;
    await iconFromTable.updateComplete;
    const renderer =
        iconFromTable.shadowRoot.querySelector('#maskIconContainer');
    assertTrue(!!renderer);
    // The icon table's color is ignored in favor of the button's foreground
    // color, as in native PinnedActionToolbarButton.
    assertEquals('rgb(0, 255, 0)', getComputedStyle(renderer).color);

    iconTable.reset();
  });

  test(
      'Disabled action uses inactive icon color without extra opacity',
      async () => {
        const rootStyle = document.documentElement.style;
        rootStyle.setProperty('--color-toolbar-button-icon', 'rgb(1, 2, 3)');
        rootStyle.setProperty(
            '--color-toolbar-button-icon-inactive', 'rgb(4, 5, 6)');
        try {
          const button =
              action.shadowRoot.querySelector('toolbar-chip-button')!;
          const innerButton = button.$.button;

          action.state = {
            ...action.state,
            enabled: false,
          };
          await microtasksFinished();

          let style = getComputedStyle(button);
          assertEquals('rgb(4, 5, 6)', style.color);
          assertEquals('none', style.forcedColorAdjust);
          assertEquals('1', getComputedStyle(innerButton).opacity);

          action.state = {
            ...action.state,
            enabled: true,
          };
          await microtasksFinished();

          style = getComputedStyle(button);
          assertEquals('rgb(1, 2, 3)', style.color);
          assertEquals('none', style.forcedColorAdjust);
          assertEquals('1', getComputedStyle(innerButton).opacity);
        } finally {
          rootStyle.removeProperty('--color-toolbar-button-icon');
          rootStyle.removeProperty('--color-toolbar-button-icon-inactive');
        }
      });

  test('Renders engaged indicator styles', async () => {
    const rootStyle = document.documentElement.style;
    rootStyle.setProperty('--color-toolbar-button-icon', 'rgb(1, 2, 3)');
    rootStyle.setProperty(
        '--color-toolbar-action-item-engaged', 'rgb(10, 20, 30)');
    rootStyle.setProperty(
        '--color-avatar-button-highlight-default', 'rgb(40, 50, 60)');
    rootStyle.setProperty(
        '--color-toolbar-feature-promo-highlight', 'rgb(70, 80, 90)');
    try {
      const button = action.shadowRoot.querySelector('toolbar-chip-button')!;
      const background = button.$.background;
      const indicator =
          action.shadowRoot.querySelector<HTMLElement>('.status-indicator')!;

      // Default unengaged state: no underline indicator or circle highlight.
      assertTrue(indicator.hidden);
      assertFalse(button.hasAttribute('is-activated'));
      assertFalse(button.hasAttribute('has-circle-highlight'));

      // Underline engaged indicator style shows the underline and uses the
      // engaged foreground color.
      action.state = {
        ...action.state,
        activated: true,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
      };
      await microtasksFinished();
      assertFalse(indicator.hidden);
      assertTrue(button.hasAttribute('is-activated'));
      assertFalse(button.hasAttribute('has-circle-highlight'));
      assertEquals('rgb(10, 20, 30)', getComputedStyle(button).color);

      // Circle highlight engaged indicator style hides the underline, keeps the
      // normal icon color, and paints the circular background highlight.
      action.state = {
        ...action.state,
        activated: true,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kCircleHighlight,
      };
      await microtasksFinished();
      assertTrue(indicator.hidden);
      assertFalse(button.hasAttribute('is-activated'));
      assertTrue(button.hasAttribute('has-circle-highlight'));
      assertEquals('rgb(1, 2, 3)', getComputedStyle(button).color);
      assertEquals(
          'rgb(40, 50, 60)', getComputedStyle(background).backgroundColor);

      // During an IPH, the circle highlight background is suppressed by the
      // pulsing IPH highlight and the icon uses the feature promo highlight
      // color.
      action.hasHelpBubble = true;
      await microtasksFinished();
      assertTrue(button.classList.contains('help-anchor-highlight'));
      assertEquals('rgb(70, 80, 90)', getComputedStyle(button).color);
      assertEquals(
          'rgba(0, 0, 0, 0)', getComputedStyle(background).backgroundColor);

      action.hasHelpBubble = false;
      await microtasksFinished();
      assertFalse(button.classList.contains('help-anchor-highlight'));
      assertEquals('rgb(1, 2, 3)', getComputedStyle(button).color);
      assertEquals(
          'rgb(40, 50, 60)', getComputedStyle(background).backgroundColor);

      // Highlighting the button (e.g. open side panel or bubble) suppresses
      // the circle highlight background, matching native !IsActive().
      action.state = {
        ...action.state,
        isActive: true,
      };
      await microtasksFinished();
      assertFalse(button.hasAttribute('has-circle-highlight'));

      action.state = {
        ...action.state,
        isActive: false,
      };
      action.trackedHighlighted = true;
      await microtasksFinished();
      assertFalse(button.hasAttribute('has-circle-highlight'));

      action.trackedHighlighted = false;
      await microtasksFinished();
      assertTrue(button.hasAttribute('has-circle-highlight'));

      action.state = {
        ...action.state,
        isContextMenuVisible: true,
      };
      await microtasksFinished();
      assertFalse(button.hasAttribute('has-circle-highlight'));

      action.state = {
        ...action.state,
        isContextMenuVisible: false,
      };
      await microtasksFinished();
      assertTrue(button.hasAttribute('has-circle-highlight'));
    } finally {
      rootStyle.removeProperty('--color-toolbar-button-icon');
      rootStyle.removeProperty('--color-toolbar-action-item-engaged');
      rootStyle.removeProperty('--color-avatar-button-highlight-default');
      rootStyle.removeProperty('--color-toolbar-feature-promo-highlight');
    }
  });

  test('ScanningProgressRingRespectsReducedMotion', async () => {
    const prefersReducedMotion =
        window.matchMedia('(prefers-reduced-motion: reduce)').matches;

    action.state = {
      ...action.state,
      progressRing: {
        status: DownloadProgressRingStatus.kScanning,
        progressPercentage: null,
      },
    };
    await action.updateComplete;

    const shadowRoot: ShadowRoot = action.shadowRoot;
    const fill = shadowRoot.querySelector<SVGElement>(
        '.progress-ring[status="scanning"] .fill')!;
    assertTrue(!!fill);
    if (prefersReducedMotion) {
      assertEquals('none', window.getComputedStyle(fill).animationName);
      assertEquals('0s', window.getComputedStyle(fill).animationDuration);
      assertEquals(0, fill.getAnimations().length);
    } else {
      assertEquals(
          'progress-ring-spin', window.getComputedStyle(fill).animationName);
      assertEquals(1, fill.getAnimations().length);
    }
  });
});
