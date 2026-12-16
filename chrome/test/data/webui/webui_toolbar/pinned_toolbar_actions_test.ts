// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {AnimationTracker, BrowserProxyImpl, PinnedToolbarAction, PinnedToolbarActionEngagedIndicatorStyle, TrackedElementManager} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {BrowserProxy, PinnedToolbarActionsElement, ToolbarUIServiceInterface} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

interface DragChannelMessage {
  type: string;
  itemId?: string;
  aborted?: boolean;
}

suite('PinnedToolbarActions', function() {
  let container: PinnedToolbarActionsElement;
  let moveCalls: Array<{itemId: number, index: number}> = [];
  let moveByCalls: Array<{itemId: number, delta: number}> = [];

  let originalBroadcastChannel: typeof BroadcastChannel;
  let channels: MockBroadcastChannel[] = [];

  class MockBroadcastChannel {
    name: string;
    onmessage: ((e: MessageEvent) => void)|null = null;
    constructor(name: string) {
      this.name = name;
      channels.push(this);
    }
    postMessage(msg: unknown) {
      for (const channel of channels) {
        if (channel !== this && channel.name === this.name &&
            channel.onmessage) {
          channel.onmessage(new MessageEvent('message', {data: msg}));
        }
      }
    }
    close() {
      const idx = channels.indexOf(this);
      if (idx !== -1) {
        channels.splice(idx, 1);
      }
    }
  }

  suiteSetup(() => {
    originalBroadcastChannel = window.BroadcastChannel;
    window.BroadcastChannel =
        MockBroadcastChannel as unknown as typeof BroadcastChannel;
  });

  suiteTeardown(() => {
    window.BroadcastChannel = originalBroadcastChannel;
  });

  teardown(() => {
    AnimationTracker.resetForTesting();
  });

  setup(async () => {
    // Explicitly enable animations, so that behavior does not depend on the
    // host's `prefers-reduced-motion` setting. With animations enabled,
    // removed actions are temporarily retained in `keyedStates` as "exiting"
    // states, which affects indices, and thus the position of the divider.
    AnimationTracker.showAnimations = true;
    channels = [];  // Reset active channels
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    moveCalls = [];
    moveByCalls = [];

    const mockHandler: Partial<ToolbarUIServiceInterface> = {
      movePinnedToolbarAction: (itemId: number, index: number) => {
        moveCalls.push({itemId, index});
      },
      movePinnedToolbarActionBy: (itemId: number, delta: number) => {
        moveByCalls.push({itemId, delta});
      },
    };
    BrowserProxyImpl.setInstance({
      toolbarUIHandler: mockHandler as ToolbarUIServiceInterface,
    } as BrowserProxy);

    const mockTrackedElementManager: Partial<TrackedElementManager> = {
      startTracking: () => {},
      stopTracking: () => {},
      notifyElementActivated: () => {},
    };
    TrackedElementManager.setInstance(
        mockTrackedElementManager as TrackedElementManager);

    container = document.createElement('pinned-toolbar-actions');
    document.body.appendChild(container);

    // Initial state with 3 items and a divider
    container.states = [
      {
        action: 1,  // kNewIncognitoWindow
        highlighted: false,
        enabled: true,
        reorderable: true,
        activated: false,
        tooltip: 'Action 1',
        accessibilityText: '',
        elementId: 'action-1',
        icon: {handleId: 1n},
        progressRing: null,
        badgeNumber: null,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
        iconSizeDelta: 0,
        isContextMenuVisible: false,
      },
      {
        action: 2,  // kShowPasswordsBubbleOrPage
        highlighted: false,
        enabled: true,
        reorderable: true,
        activated: false,
        tooltip: 'Action 2',
        accessibilityText: '',
        elementId: 'action-2',
        icon: {handleId: 2n},
        progressRing: null,
        badgeNumber: null,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
        iconSizeDelta: 0,
        isContextMenuVisible: false,
      },
      {
        action: PinnedToolbarAction.kDivider,
        highlighted: false,
        enabled: true,
        reorderable: false,
        activated: false,
        tooltip: '',
        accessibilityText: '',
        elementId: '',
        icon: {handleId: 0n},
        progressRing: null,
        badgeNumber: null,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
        iconSizeDelta: 0,
        isContextMenuVisible: false,
      },
    ];
    await microtasksFinished();
  });

  test('Sets poppedOut property on elements after divider', async () => {
    container.states = [
      {
        action: 1,
        highlighted: false,
        enabled: true,
        reorderable: true,
        activated: false,
        tooltip: 'Action 1',
        accessibilityText: '',
        elementId: 'action-1',
        icon: {handleId: 1n},
        progressRing: null,
        badgeNumber: null,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
        iconSizeDelta: 0,
        isContextMenuVisible: false,
      },
      {
        action: PinnedToolbarAction.kDivider,
        highlighted: false,
        enabled: true,
        reorderable: false,
        activated: false,
        tooltip: '',
        accessibilityText: '',
        elementId: '',
        icon: {handleId: 0n},
        progressRing: null,
        badgeNumber: null,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
        iconSizeDelta: 0,
        isContextMenuVisible: false,
      },
      {
        action: 3,
        highlighted: false,
        enabled: true,
        reorderable: false,
        activated: false,
        tooltip: 'Action 3',
        accessibilityText: '',
        elementId: 'action-3',
        icon: {handleId: 3n},
        progressRing: null,
        badgeNumber: null,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
        iconSizeDelta: 0,
        isContextMenuVisible: false,
      },
    ];
    await microtasksFinished();

    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, actionElements.length);

    const action1 = actionElements[0]!;
    const action3 = actionElements[1]!;

    assertFalse(action1.poppedOut);
    assertTrue(action3.poppedOut);
  });

  test('Reports running width animations', async () => {
    // Transitions are disabled with reduced motion, which the C++ test fixture
    // forces off.
    assertFalse(
        window.matchMedia('(prefers-reduced-motion: reduce)').matches,
        'Test requires reduced motion to be disabled');
    assertFalse(container.hasRunningWidthAnimation());

    // Layout constants are normally provided by the toolbar. Set the ones that
    // affect the actions' widths, so they have widths to transition. Flush
    // style while the container's `initial-load` class still disables
    // transitions, so the existing actions don't transition to their new
    // widths. The update below removes the class.
    container.style.setProperty('--toolbar-button-height', '34px');
    container.style.setProperty('--toolbar-button-icon-size', '20px');
    container.style.setProperty('--toolbar-icon-default-margin', '4px');
    container.getBoundingClientRect();

    // Add an action, which slides in.
    const newState = {
      ...container.states[0]!,
      action: 3,
      elementId: 'action-3',
    };
    container.states = [
      ...container.states.slice(0, 2),
      newState,
      ...container.states.slice(2),
    ];
    await container.updateComplete;
    const newAction = container.shadowRoot.querySelector(
        'pinned-toolbar-action[data-key="3"]')!;
    assertTrue(!!newAction);
    // getAnimations() updates style, which starts the transitions.
    const transitions = newAction.getAnimations() as CSSTransition[];
    assertTrue(transitions.some(t => t.transitionProperty === 'width'));
    assertTrue(container.hasRunningWidthAnimation());

    // Transitions of properties that don't affect the action's width, like
    // opacity, are ignored.
    const opacityTransition =
        transitions.find(t => t.transitionProperty === 'opacity');
    assertTrue(!!opacityTransition);
    // Keep the opacity transition running indefinitely, and finish the others.
    opacityTransition.playbackRate = 0;
    for (const transition of transitions) {
      if (transition !== opacityTransition) {
        transition.finish();
      }
    }
    assertEquals('running', opacityTransition.playState);
    assertFalse(container.hasRunningWidthAnimation());
  });

  test('Prevents overflow of highlighted actions', async () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, actionElements.length);
    const action1 = actionElements[0]!;
    const action2 = actionElements[1]!;
    assertFalse(action1.preventOverflow);
    assertFalse(action2.preventOverflow);

    // Highlight action 2, as happens when its side panel is open. It's pinned,
    // not popped out, but should not be allowed to overflow.
    container.states = container.states.map(
        s => s.action === 2 ? {...s, highlighted: true} : s);
    await microtasksFinished();
    assertFalse(action1.preventOverflow);
    assertFalse(action2.poppedOut);
    assertTrue(action2.preventOverflow);

    // Unhighlight it.
    container.states = container.states.map(
        s => s.action === 2 ? {...s, highlighted: false} : s);
    await microtasksFinished();
    assertFalse(action1.preventOverflow);
    assertFalse(action2.preventOverflow);
  });

  test('Prevents overflow of tracked highlighted actions', async () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, actionElements.length);
    const action1 = actionElements[0]!;
    const action2 = actionElements[1]!;
    assertFalse(action1.preventOverflow);
    assertFalse(action2.preventOverflow);

    // An action highlighted via the TrackedElementManager (e.g., when anchoring
    // a bubble) should not be allowed to overflow.
    action2.trackedHighlighted = true;
    await microtasksFinished();
    assertFalse(action1.preventOverflow);
    assertTrue(action2.preventOverflow);

    action2.trackedHighlighted = false;
    await microtasksFinished();
    assertFalse(action1.preventOverflow);
    assertFalse(action2.preventOverflow);
  });

  test('Elements added after an action stay with it', async () => {
    // Remove actions right away, without an exit animation.
    AnimationTracker.showAnimations = false;
    const action1 =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action')[0]!;
    assertEquals(1, action1.state.action);
    assertEquals(3, container.getActions().length);
    container.setToMinWidth();
    const overflowItemCount = container.controlsToAddToOverflowMenu().length;
    container.setToPreferredWidth();

    // TrackedElementManager adds an element after an action while a dialog is
    // anchored to the action, and relies on it staying there.
    const sentinel = document.createElement('div');
    action1.after(sentinel);

    // Move action 1 after action 2.
    container.states = [
      container.states[1]!,
      container.states[0]!,
      container.states[2]!,
    ];
    await microtasksFinished();
    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, actionElements.length);
    assertEquals(action1, actionElements[1]);
    assertEquals(sentinel, action1.nextElementSibling);

    // The element is not treated as an action.
    const actions = container.getActions();
    assertEquals(3, actions.length);
    assertEquals(actionElements[0], actions[0]);
    assertEquals(action1, actions[1]);
    assertEquals('toolbar-divider', actions[2]!.localName);
    container.setToMinWidth();
    assertFalse(sentinel.classList.contains('overflow-display-none'));
    assertEquals(
        overflowItemCount, container.controlsToAddToOverflowMenu().length);

    // Remove action 1.
    container.states = container.states.filter(s => s.action !== 1);
    await microtasksFinished();
    assertFalse(action1.isConnected);
    assertFalse(sentinel.isConnected);
    assertEquals(2, container.getActions().length);
  });

  test('Pops out all elements when there is no divider', async () => {
    // Without a divider, nothing is pinned, so all actions are popped out into
    // the overflow menu, and none of them may be dragged.
    container.states = [
      {
        action: 1,
        highlighted: false,
        enabled: true,
        reorderable: false,
        activated: false,
        tooltip: 'Action 1',
        accessibilityText: '',
        elementId: 'action-1',
        icon: {handleId: 1n},
        progressRing: null,
        badgeNumber: null,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
        iconSizeDelta: 0,
        isContextMenuVisible: false,
      },
      {
        action: 2,
        highlighted: false,
        enabled: true,
        reorderable: false,
        activated: false,
        tooltip: 'Action 2',
        accessibilityText: '',
        elementId: 'action-2',
        icon: {handleId: 2n},
        progressRing: null,
        badgeNumber: null,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
        iconSizeDelta: 0,
        isContextMenuVisible: false,
      },
    ];
    await microtasksFinished();

    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, actionElements.length);
    for (const action of actionElements) {
      assertTrue(action.poppedOut);
      assertFalse(
          action.shadowRoot.querySelector('toolbar-chip-button')!.draggable);
    }

    // Dragging an action over another one must not reorder them, either.
    const helperChannel = new BroadcastChannel('pinned-action-drag');
    helperChannel.postMessage({type: 'drag-start', itemId: '1'});

    const dragEnterEvent = new DragEvent('dragenter', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEnterEvent, 'dataTransfer', {
      value: {types: ['application/x-webui-pinned-action']},
    });
    container.dispatchEvent(dragEnterEvent);

    const dragOverEvent = new DragEvent('dragover', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragOverEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-pinned-action'],
        dropEffect: 'none',
      },
    });
    actionElements[1]!.dispatchEvent(dragOverEvent);

    const keyedStates = container.keyedStates;
    assertEquals(2, keyedStates.length);
    assertEquals('1', keyedStates[0]!.key);
    assertEquals('2', keyedStates[1]!.key);
  });

  test('Dragging over a popped out action does not reorder', async () => {
    container.states = [
      {
        action: 1,
        highlighted: false,
        enabled: true,
        reorderable: true,
        activated: false,
        tooltip: 'Action 1',
        accessibilityText: '',
        elementId: 'action-1',
        icon: {handleId: 1n},
        progressRing: null,
        badgeNumber: null,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
        iconSizeDelta: 0,
        isContextMenuVisible: false,
      },
      {
        action: PinnedToolbarAction.kDivider,
        highlighted: false,
        enabled: true,
        reorderable: false,
        activated: false,
        tooltip: '',
        accessibilityText: '',
        elementId: '',
        icon: {handleId: 0n},
        progressRing: null,
        badgeNumber: null,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
        iconSizeDelta: 0,
        isContextMenuVisible: false,
      },
      {
        action: 3,
        highlighted: false,
        enabled: true,
        reorderable: false,
        activated: false,
        tooltip: 'Action 3',
        accessibilityText: '',
        elementId: 'action-3',
        icon: {handleId: 3n},
        progressRing: null,
        badgeNumber: null,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
        iconSizeDelta: 0,
        isContextMenuVisible: false,
      },
    ];
    await microtasksFinished();

    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, actionElements.length);
    const poppedOutAction = actionElements[1]!;  // Action 3

    // Start dragging Action 1, which is pinned, and therefore draggable.
    const helperChannel = new BroadcastChannel('pinned-action-drag');
    helperChannel.postMessage({type: 'drag-start', itemId: '1'});

    const dragEnterEvent = new DragEvent('dragenter', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEnterEvent, 'dataTransfer', {
      value: {types: ['application/x-webui-pinned-action']},
    });
    container.dispatchEvent(dragEnterEvent);

    // Hover over Action 3, which is popped out, and thus can't be a drop
    // target.
    const dragOverEvent = new DragEvent('dragover', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragOverEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-pinned-action'],
        dropEffect: 'none',
      },
    });
    poppedOutAction.dispatchEvent(dragOverEvent);

    // Action 1 must not be moved past the divider.
    const keyedStates = container.keyedStates;
    assertEquals(3, keyedStates.length);
    assertEquals('1', keyedStates[0]!.key);
    assertEquals(PinnedToolbarAction.kDivider.toString(), keyedStates[1]!.key);
    assertEquals('3', keyedStates[2]!.key);
  });

  test('Does not reorder actions that are not reorderable', async () => {
    // The browser disallows reordering pinned actions in some windows, e.g.
    // Incognito ones, so that they don't change the original profile.
    container.states = container.states.map(s => ({...s, reorderable: false}));
    await microtasksFinished();

    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, actionElements.length);
    for (const action of actionElements) {
      assertFalse(action.poppedOut);
      assertFalse(
          action.shadowRoot.querySelector('toolbar-chip-button')!.draggable);
    }

    // Keyboard reordering is ignored.
    actionElements[0]!.shadowRoot.querySelector('toolbar-chip-button')!
        .dispatchEvent(new KeyboardEvent('keydown', {
          key: 'ArrowRight',
          ctrlKey: true,
          bubbles: true,
          cancelable: true,
          composed: true,
        }));
    assertEquals(0, moveByCalls.length);

    // Dragging an action over another one doesn't reorder them.
    const helperChannel = new BroadcastChannel('pinned-action-drag');
    helperChannel.postMessage({type: 'drag-start', itemId: '1'});

    const dragEnterEvent = new DragEvent('dragenter', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEnterEvent, 'dataTransfer', {
      value: {types: ['application/x-webui-pinned-action']},
    });
    container.dispatchEvent(dragEnterEvent);

    const dragOverEvent = new DragEvent('dragover', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragOverEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-pinned-action'],
        dropEffect: 'none',
      },
    });
    actionElements[1]!.dispatchEvent(dragOverEvent);

    const keyedStates = container.keyedStates;
    assertEquals(3, keyedStates.length);
    assertEquals('1', keyedStates[0]!.key);
    assertEquals('2', keyedStates[1]!.key);
    assertEquals(PinnedToolbarAction.kDivider.toString(), keyedStates[2]!.key);
  });

  test('Keyboard reorder retains focus', async () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, actionElements.length);
    const firstAction = actionElements[0]!;

    // Focus the first action's button
    firstAction.focus();
    assertEquals(
        firstAction.shadowRoot.activeElement,
        firstAction.shadowRoot.querySelector('toolbar-chip-button'));

    // Trigger keyboard reorder (Ctrl+ArrowRight)
    const button = firstAction.shadowRoot.querySelector('toolbar-chip-button')!;
    button.dispatchEvent(new KeyboardEvent('keydown', {
      key: 'ArrowRight',
      ctrlKey: true,
      bubbles: true,
      composed: true,
    }));

    assertEquals(1, moveByCalls.length);
    assertEquals(1, moveByCalls[0]!.itemId);
    assertEquals(1, moveByCalls[0]!.delta);

    // Simulate model update resulting from the move
    // We move Action 1 to index 1 (after Action 2)
    container.states = [
      {
        action: 2,
        highlighted: false,
        enabled: true,
        reorderable: true,
        activated: false,
        tooltip: 'Action 2',
        accessibilityText: '',
        elementId: 'action-2',
        icon: {handleId: 2n},
        progressRing: null,
        badgeNumber: null,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
        iconSizeDelta: 0,
        isContextMenuVisible: false,
      },
      {
        action: 1,
        highlighted: false,
        enabled: true,
        reorderable: true,
        activated: false,
        tooltip: 'Action 1',
        accessibilityText: '',
        elementId: 'action-1',
        icon: {handleId: 1n},
        progressRing: null,
        badgeNumber: null,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
        iconSizeDelta: 0,
        isContextMenuVisible: false,
      },
      {
        action: PinnedToolbarAction.kDivider,
        highlighted: false,
        enabled: true,
        reorderable: false,
        activated: false,
        tooltip: '',
        accessibilityText: '',
        elementId: '',
        icon: {handleId: 0n},
        progressRing: null,
        badgeNumber: null,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
        iconSizeDelta: 0,
        isContextMenuVisible: false,
      },
    ];
    await microtasksFinished();

    // Verify focus is restored to Action 1 (which is now the second element in
    // DOM)
    const newActionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, newActionElements.length);
    const newSecondAction = newActionElements[1]!;
    assertEquals(
        1, newSecondAction.state.action);  // Verify it is indeed Action 1
    assertEquals(
        newSecondAction.shadowRoot.activeElement,
        newSecondAction.shadowRoot.querySelector('toolbar-chip-button'));
  });

  test('Cross-window dragover identifies action from broadcast', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, actionElements.length);
    const secondAction = actionElements[1]!;  // Action 2

    // Simulate broadcast from another window
    const helperChannel = new BroadcastChannel('pinned-action-drag');
    helperChannel.postMessage(
        {type: 'drag-start', itemId: '1'});  // Action 1 is dragged

    // Simulate dragenter on the container first to initialize placeholder
    const dragEnterEvent = new DragEvent('dragenter', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEnterEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-pinned-action'],
      },
    });
    container.dispatchEvent(dragEnterEvent);

    // Create a fake dragover event coming from another window
    const dragEvent = new DragEvent('dragover', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-pinned-action'],
        dropEffect: 'none',
      },
    });

    // Hover over Action 2
    secondAction.dispatchEvent(dragEvent);


    // Verify dragover was accepted
    assertTrue(dragEvent.defaultPrevented);
    assertEquals('move', dragEvent.dataTransfer!.dropEffect);

    // Verify that keyedStates was updated to show placeholder for Action 1 at
    // the hovered position
    const keyedStates = container.keyedStates;
    assertEquals(3, keyedStates.length);
    assertEquals('2', keyedStates[0]!.key);  // Action 2 is now first
    assertEquals('1', keyedStates[1]!.key);  // Action 1 is now second
    assertTrue(!!keyedStates[1]!.dragPlaceholder);
  });

  test('Local drag start broadcasts', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, actionElements.length);
    const firstAction = actionElements[0]!;

    const receivedMessages: DragChannelMessage[] = [];
    const listenerChannel = new BroadcastChannel('pinned-action-drag');
    listenerChannel.onmessage = (e) => {
      receivedMessages.push(e.data);
    };

    // Trigger dragstart on first action
    firstAction.fire('toolbar-action-drag-start', {itemId: '1'});

    assertEquals(1, receivedMessages.length);
    assertEquals('drag-start', receivedMessages[0]!.type);
    assertEquals('1', receivedMessages[0]!.itemId);
  });

  test('Local drag end broadcasts', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, actionElements.length);
    const firstAction = actionElements[0]!;

    // Start drag first
    firstAction.fire('toolbar-action-drag-start', {itemId: '1'});

    const receivedMessages: DragChannelMessage[] = [];
    const listenerChannel = new BroadcastChannel('pinned-action-drag');
    listenerChannel.onmessage = (e) => {
      receivedMessages.push(e.data);
    };

    // Trigger dragend
    container.fire('toolbar-action-drag-end');

    assertEquals(1, receivedMessages.length);
    assertEquals('drag-end', receivedMessages[0]!.type);
  });

  test('Cross-window dragover on itself marks as placeholder', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, actionElements.length);
    const firstAction = actionElements[0]!;

    const helperChannel = new BroadcastChannel('pinned-action-drag');
    helperChannel.postMessage({type: 'drag-start', itemId: '1'});

    // Simulate dragenter on the container first to initialize placeholder
    const dragEnterEvent = new DragEvent('dragenter', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEnterEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-pinned-action'],
      },
    });
    container.dispatchEvent(dragEnterEvent);

    const dragEvent = new DragEvent('dragover', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-pinned-action'],
        dropEffect: 'none',
      },
    });

    firstAction.dispatchEvent(dragEvent);


    assertTrue(dragEvent.defaultPrevented);

    const keyedStates = container.keyedStates;
    assertEquals(3, keyedStates.length);
    assertEquals('1', keyedStates[0]!.key);
    assertTrue(!!keyedStates[0]!.dragPlaceholder);
  });

  test(
      'Cross-window dragenter before broadcast sets placeholder on broadcast',
      () => {
        // 1. Dispatch dragenter first (no broadcast has happened yet)
        const dragEnterEvent = new DragEvent('dragenter', {
          bubbles: true,
          cancelable: true,
          composed: true,
        });
        Object.defineProperty(dragEnterEvent, 'dataTransfer', {
          value: {
            types: ['application/x-webui-pinned-action'],
          },
        });
        container.dispatchEvent(dragEnterEvent);

        // Verify no placeholder is set yet (since we don't know the action ID)
        let keyedStates = container.keyedStates;
        assertEquals(3, keyedStates.length);
        assertTrue(!keyedStates[0]!.dragPlaceholder);
        assertTrue(!keyedStates[1]!.dragPlaceholder);
        assertTrue(!keyedStates[2]!.dragPlaceholder);

        // 2. Simulate broadcast arriving now
        const helperChannel = new BroadcastChannel('pinned-action-drag');
        helperChannel.postMessage({type: 'drag-start', itemId: '1'});

        // Verify that the placeholder is now set for Action 1
        keyedStates = container.keyedStates;
        assertEquals('1', keyedStates[0]!.key);
        assertTrue(!!keyedStates[0]!.dragPlaceholder);
      });

  test('Mousemove during local drag triggers fallback drag-end cleanup', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, actionElements.length);
    const firstAction = actionElements[0]!;

    // 1. Start a local drag
    firstAction.fire('toolbar-action-drag-start', {itemId: '1'});

    // Verify it is marked as dragging/placeholder locally
    let keyedStates = container.keyedStates;
    assertTrue(!!keyedStates[0]!.dragPlaceholder);
    assertEquals('1', (container as any).draggedItemId_);

    // Set up broadcast listener to verify it broadcasts drag-end
    const receivedMessages: DragChannelMessage[] = [];
    const listenerChannel = new BroadcastChannel('pinned-action-drag');
    listenerChannel.onmessage = (e) => {
      receivedMessages.push(e.data);
    };

    // 2. Dispatch a window-level mousemove event
    window.dispatchEvent(new MouseEvent('mousemove'));

    // Verify cleanup occurred
    assertEquals(null, (container as any).draggedItemId_);
    keyedStates = container.keyedStates;
    assertTrue(!keyedStates[0]!.dragPlaceholder);

    // Verify broadcast occurred
    assertEquals(1, receivedMessages.length);
    assertEquals('drag-end', receivedMessages[0]!.type);
  });

  test(
      'Mousemove with buttons pressed does not trigger fallback cleanup',
      () => {
        const actionElements =
            container.shadowRoot.querySelectorAll('pinned-toolbar-action');
        assertEquals(2, actionElements.length);
        const firstAction = actionElements[0]!;

        // 1. Start a local drag
        firstAction.fire('toolbar-action-drag-start', {itemId: '1'});

        // Verify it is marked as dragging/placeholder locally
        let keyedStates = container.keyedStates;
        assertTrue(keyedStates[0]!.dragPlaceholder === true);
        assertEquals('1', (container as any).draggedItemId_);

        // 2. Dispatch a window-level mousemove event with buttons pressed
        window.dispatchEvent(new MouseEvent('mousemove', {buttons: 1}));

        // Verify cleanup did NOT occur
        assertEquals('1', (container as any).draggedItemId_);
        keyedStates = container.keyedStates;
        assertTrue(keyedStates[0]!.dragPlaceholder === true);
      });

  test('Drop on child button triggers Mojo movePinnedToolbarAction', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, actionElements.length);
    const secondAction = actionElements[1]!;  // Action 2

    // 1. Simulate cross-window drag enter of Action 1
    const helperChannel = new BroadcastChannel('pinned-action-drag');
    helperChannel.postMessage({type: 'drag-start', itemId: '1'});

    const dragEnterEvent = new DragEvent('dragenter', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEnterEvent, 'dataTransfer', {
      value: {types: ['application/x-webui-pinned-action']},
    });
    container.dispatchEvent(dragEnterEvent);

    // 2. Simulate dragover over Action 2 to calculate reorder position
    const dragOverEvent = new DragEvent('dragover', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragOverEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-pinned-action'],
        dropEffect: 'none',
      },
    });
    secondAction.dispatchEvent(dragOverEvent);

    // Verify reorder happened locally (Action 1 is now second, i.e., index 1)
    const keyedStates = container.keyedStates;
    assertEquals('1', keyedStates[1]!.key);

    // 3. Simulate drop on Action 2 (which is now at index 0)
    const dropEvent = new DragEvent('drop', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dropEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-pinned-action'],
        getData: (type: string) => {
          if (type === 'application/x-webui-pinned-action') {
            return JSON.stringify({itemId: '1'});
          }
          return '';
        },
      },
    });

    secondAction.dispatchEvent(dropEvent);

    // 4. Simulate broadcast drag-end (successful drop) from the other window
    helperChannel.postMessage({type: 'drag-end', aborted: false});


    // Verify Mojo call was made to move Action 1 to the placeholder position
    // (index 1)
    assertEquals(1, moveCalls.length);
    assertEquals(1, moveCalls[0]!.itemId);
    assertEquals(1, moveCalls[0]!.index);

    // Verify layout remains in the new order after drop
    // (Action 2 remains at index 0, Action 1 at index 1 with placeholder
    // cleared)
    const postDropKeyedStates = container.keyedStates;
    assertEquals('2', postDropKeyedStates[0]!.key);
    assertEquals('1', postDropKeyedStates[1]!.key);
    assertTrue(!postDropKeyedStates[1]!.dragPlaceholder);
  });

  test('Drop on container (empty space) commits reordering', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    assertEquals(2, actionElements.length);
    const secondAction = actionElements[1]!;  // Action 2

    // 1. Simulate cross-window drag enter and reorder
    const helperChannel = new BroadcastChannel('pinned-action-drag');
    helperChannel.postMessage({type: 'drag-start', itemId: '1'});

    const dragEnterEvent = new DragEvent('dragenter', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEnterEvent, 'dataTransfer', {
      value: {types: ['application/x-webui-pinned-action']},
    });
    container.dispatchEvent(dragEnterEvent);

    const dragOverEvent = new DragEvent('dragover', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragOverEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-pinned-action'],
        dropEffect: 'none',
      },
    });
    secondAction.dispatchEvent(dragOverEvent);

    // Verify local reorder happened
    let keyedStates = container.keyedStates;
    assertEquals('2', keyedStates[0]!.key);
    assertEquals('1', keyedStates[1]!.key);

    // 2. Dispatch drop on the container itself (simulating drop on empty
    // space)
    const dropEvent = new DragEvent('drop', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dropEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-pinned-action'],
        getData: (type: string) => {
          if (type === 'application/x-webui-pinned-action') {
            return JSON.stringify({itemId: '1'});
          }
          return '';
        },
      },
    });
    container.dispatchEvent(dropEvent);

    // Verify Mojo call was made to move Action 1 to the placeholder position
    // (index 1)
    assertEquals(1, moveCalls.length);
    assertEquals(1, moveCalls[0]!.itemId);
    assertEquals(1, moveCalls[0]!.index);

    // 3. Simulate broadcast drag-end (successful drop) from the other window
    helperChannel.postMessage({type: 'drag-end', aborted: false});

    // Verify layout remains in the new order after drop
    // (Action 2 remains at index 0, Action 1 at index 1 with placeholder
    // cleared)
    keyedStates = container.keyedStates;
    assertEquals('2', keyedStates[0]!.key);
    assertEquals('1', keyedStates[1]!.key);
    assertTrue(!keyedStates[1]!.dragPlaceholder);
  });

  test('Cross-window drag abort clears placeholder in target window', () => {
    // 1. Simulate cross-window drag enter of Action 1
    const helperChannel = new BroadcastChannel('pinned-action-drag');
    helperChannel.postMessage({type: 'drag-start', itemId: '1'});

    const dragEnterEvent = new DragEvent('dragenter', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEnterEvent, 'dataTransfer', {
      value: {types: ['application/x-webui-pinned-action']},
    });
    container.dispatchEvent(dragEnterEvent);

    // Verify Action 1 is placeholder
    let keyedStates = container.keyedStates;
    assertTrue(!!keyedStates[0]!.dragPlaceholder);

    // 2. Simulate broadcast drag-end (aborted)
    helperChannel.postMessage({type: 'drag-end'});

    // Verify placeholder is cleared
    keyedStates = container.keyedStates;
    assertTrue(!keyedStates[0]!.dragPlaceholder);
  });

  test(
      'Drop with mismatched action ID is ignored and layout is reverted',
      () => {
        const actionElements =
            container.shadowRoot.querySelectorAll('pinned-toolbar-action');
        assertEquals(2, actionElements.length);
        const firstAction = actionElements[0]!;

        // 1. Simulate local drag start of Action 1 on its internal button
        const firstActionButton =
            firstAction.shadowRoot.querySelector('toolbar-chip-button')!;
        const dragStartEvent = new DragEvent('dragstart', {
          bubbles: true,
          cancelable: true,
          composed: true,
        });
        Object.defineProperty(dragStartEvent, 'dataTransfer', {
          value: {
            setData: () => {},
            effectAllowed: 'none',
          },
        });
        firstActionButton.dispatchEvent(dragStartEvent);


        // 2. Simulate dragover Action 2 to reorder locally
        const secondAction = actionElements[1]!;
        const dragOverEvent = new DragEvent('dragover', {
          bubbles: true,
          cancelable: true,
          composed: true,
        });
        Object.defineProperty(dragOverEvent, 'dataTransfer', {
          value: {
            types: ['application/x-webui-pinned-action'],
            dropEffect: 'none',
          },
        });
        secondAction.dispatchEvent(dragOverEvent);

        // Verify local reorder happened (Action 1 is at index 1)
        let keyedStates = container.keyedStates;
        assertEquals('1', keyedStates[1]!.key);

        // 3. Simulate drop on Action 2 with mismatched Action ID (999)
        const dropEvent = new DragEvent('drop', {
          bubbles: true,
          cancelable: true,
          composed: true,
        });
        Object.defineProperty(dropEvent, 'dataTransfer', {
          value: {
            types: ['application/x-webui-pinned-action'],
            getData: (type: string) => {
              if (type === 'application/x-webui-pinned-action') {
                return JSON.stringify({itemId: '999'});  // Mismatched!
              }
              return '';
            },
          },
        });
        secondAction.dispatchEvent(dropEvent);

        // Verify NO Mojo calls were made
        assertEquals(0, moveCalls.length);

        // 4. Simulate dragend (browser will report aborted since we didn't call
        // preventDefault)
        firstAction.fire(
            'toolbar-action-drag-end',
            {itemId: '1', dropEffect: 'none'});  // none = aborted

        // Verify layout was reverted to original
        keyedStates = container.keyedStates;
        assertEquals('1', keyedStates[0]!.key);
        assertEquals('2', keyedStates[1]!.key);
        assertTrue(!keyedStates[0]!.dragPlaceholder);
      });

  test(
      'State updates during drag do not abort if dragged item not removed',
      async () => {
        const actionElements =
            container.shadowRoot.querySelectorAll('pinned-toolbar-action');
        assertEquals(2, actionElements.length);
        const firstAction = actionElements[0]!;

        // Set up broadcast listener
        const receivedMessages: DragChannelMessage[] = [];
        const listenerChannel = new BroadcastChannel('pinned-action-drag');
        listenerChannel.onmessage = (e) => {
          receivedMessages.push(e.data);
        };

        // 1. Simulate local drag start of Action 1 on its internal button
        const firstActionButton =
            firstAction.shadowRoot.querySelector('toolbar-chip-button')!;
        const dragStartEvent = new DragEvent('dragstart', {
          bubbles: true,
          cancelable: true,
          composed: true,
        });
        Object.defineProperty(dragStartEvent, 'dataTransfer', {
          value: {
            setData: () => {},
            effectAllowed: 'none',
          },
        });
        firstActionButton.dispatchEvent(dragStartEvent);

        // Verify Action 1 is marked as placeholder and dragged ID is set
        let keyedStates = container.keyedStates;
        assertTrue(!!keyedStates[0]!.dragPlaceholder);
        assertEquals('1', (container as any).draggedItemId_);

        // Verify drag-start was broadcast
        assertEquals(1, receivedMessages.length);
        assertEquals('drag-start', receivedMessages[0]!.type);

        // 2. Simulate a backend state update during drag (removing Action 2)
        container.states = [
          container.states[0]!,
          container.states[2]!,
        ];
        await microtasksFinished();

        // Verify drag is NOT aborted
        assertEquals('1', (container as any).draggedItemId_);
        keyedStates = container.keyedStates;
        assertEquals(2, keyedStates.length);  // Action 1, Divider
        assertEquals('1', keyedStates[0]!.key);
        assertTrue(keyedStates[0]!.dragPlaceholder === true);

        // Verify NO abort message was broadcasted yet
        assertEquals(1, receivedMessages.length);

        // 3. Simulate dragend (aborted)
        firstAction.fire(
            'toolbar-action-drag-end', {itemId: '1', dropEffect: 'none'});
        await microtasksFinished();

        // Verify layout is updated after drag ends
        assertEquals(null, (container as any).draggedItemId_);
        keyedStates = container.keyedStates;
        assertEquals(2, keyedStates.length);  // Action 1, Divider
        assertFalse(keyedStates[0]!.dragPlaceholder === true);

        // Verify abort message was broadcasted now
        assertEquals(2, receivedMessages.length);
        assertEquals('drag-end', receivedMessages[1]!.type);
        assertTrue(!!receivedMessages[1]!.aborted);

        listenerChannel.close();
      });

  test('State updates that remove dragged item abort the drag', async () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('pinned-toolbar-action');
    const firstAction = actionElements[0]!;

    // 1. Simulate local drag start of Action 1
    const firstActionButton =
        firstAction.shadowRoot.querySelector('toolbar-chip-button')!;
    const dragStartEvent = new DragEvent('dragstart', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragStartEvent, 'dataTransfer', {
      value: {
        setData: () => {},
        effectAllowed: 'none',
      },
    });
    firstActionButton.dispatchEvent(dragStartEvent);

    assertEquals('1', (container as any).draggedItemId_);

    // 2. Simulate removing Action 1 (dragged item)
    container.states = [
      container.states[1]!,
      container.states[2]!,
    ];
    await microtasksFinished();

    // Verify drag is aborted immediately and element is set to display: 'none'
    assertEquals(null, (container as any).draggedItemId_);
    assertEquals('none', firstAction.style.display);

    // Verify layout is updated immediately (Action 1 removed)
    const keyedStates = container.keyedStates;
    assertEquals(2, keyedStates.length);  // Action 2, Divider
    assertEquals('2', keyedStates[0]!.key);
  });
});
