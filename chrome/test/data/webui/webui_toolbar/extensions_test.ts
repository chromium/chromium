// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import type {HelpBubbleClientRemote, HelpBubbleHandlerInterface} from 'chrome://resources/cr_components/help_bubble/help_bubble.mojom-webui.js';
import {MenuSourceType} from 'chrome://resources/mojo/ui/base/mojom/menu_source_type.mojom-webui.js';
import type {TrackedElementIdentifier} from 'chrome://resources/mojo/ui/webui/resources/js/tracked_element/tracked_element.mojom-webui.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {AnimationTracker, BrowserProxyImpl, ExtensionHoverCardUpdateType, FlatEdge, helpBubbleBrowserProxyFactory, IconTable, IconType, TrackedElementManager} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {BrowserProxy, ExtensionActionId, ExtensionActionInfo, ExtensionsElement, ToolbarUIServiceInterface} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

interface DragChannelMessage {
  type: string;
  itemId?: string;
  aborted?: boolean;
}

class TestHelpBubbleHandler extends TestBrowserProxy implements
    HelpBubbleHandlerInterface {
  constructor() {
    super([
      'bindTrackedElementHandler',
      'helpBubbleButtonPressed',
      'helpBubbleClosed',
    ]);
  }

  bindTrackedElementHandler() {
    this.methodCalled('bindTrackedElementHandler');
  }

  helpBubbleButtonPressed(id: TrackedElementIdentifier, button: number) {
    this.methodCalled('helpBubbleButtonPressed', id, button);
  }

  helpBubbleClosed(id: TrackedElementIdentifier, reason: number) {
    this.methodCalled('helpBubbleClosed', id, reason);
  }
}

suite('Extensions', function() {
  let container: ExtensionsElement;
  let helpBubbleRemote: HelpBubbleClientRemote;
  let executeCalls: ExtensionActionId[] = [];
  let contextMenuCalls: Array<{id: ExtensionActionId, source: MenuSourceType}> =
      [];
  let moveCalls: Array<{extensionId: string, index: number}> = [];
  let moveByCalls: Array<{extensionId: string, delta: number}> = [];
  let hoverCardCalls: Array<
      {extensionId: string | null, updateType: ExtensionHoverCardUpdateType}> =
      [];
  let startTrackingCalls:
      Array<[HTMLElement, string, {secondaryId?: string} | undefined]> = [];
  let stopTrackingCalls: HTMLElement[] = [];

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

  setup(async () => {
    channels = [];  // Reset active channels
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    executeCalls = [];
    contextMenuCalls = [];
    moveCalls = [];
    moveByCalls = [];
    hoverCardCalls = [];
    startTrackingCalls = [];
    stopTrackingCalls = [];

    const mockHandler: Partial<ToolbarUIServiceInterface> = {
      executeExtensionAction: (id: ExtensionActionId) => {
        executeCalls.push(id);
      },
      showExtensionContextMenu:
          (id: ExtensionActionId, source: MenuSourceType) => {
            contextMenuCalls.push({id, source});
          },
      moveExtensionAction: (extensionId: string, index: number) => {
        moveCalls.push({extensionId, index});
      },
      moveExtensionActionBy: (extensionId: string, delta: number) => {
        moveByCalls.push({extensionId, delta});
      },
      updateExtensionHoverCard:
          (extensionId: string|null,
           updateType: ExtensionHoverCardUpdateType) => {
            hoverCardCalls.push({extensionId, updateType});
          },
    };
    BrowserProxyImpl.setInstance({
      toolbarUIHandler: mockHandler as ToolbarUIServiceInterface,
    } as BrowserProxy);

    const {instance, remote} = helpBubbleBrowserProxyFactory.createForTest(
        new TestHelpBubbleHandler());
    helpBubbleBrowserProxyFactory.setInstance(instance);
    helpBubbleRemote = remote;

    const mockTrackedElementManager: Partial<TrackedElementManager> = {
      startTracking:
          (el: HTMLElement, nativeId: string,
           options?: {secondaryId?: string}) => {
            startTrackingCalls.push([el, nativeId, options]);
          },
      stopTracking: (el: HTMLElement) => {
        stopTrackingCalls.push(el);
      },
      notifyElementActivated: () => {},
    };
    TrackedElementManager.setInstance(
        mockTrackedElementManager as TrackedElementManager);

    container = document.createElement('webui-toolbar-extensions');
    container.style.setProperty('--animations-enabled', '0');
    document.body.appendChild(container);

    // Initial state with 2 extensions and the menu button
    container.states = [
      {
        id: {extensionId: 'action-1'},
        accessibleName: 'Action 1',
        tooltip: 'Action 1 Tooltip',
        isVisible: true,
        forceVisible: false,
        reorderable: true,
        icon: {handleId: 1n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
      {
        id: {extensionId: 'action-2'},
        accessibleName: 'Action 2',
        tooltip: 'Action 2 Tooltip',
        isVisible: true,
        forceVisible: false,
        reorderable: true,
        icon: {handleId: 2n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
      {
        id: {extensionsMenuButton: {}},
        accessibleName: 'Extensions Button',
        tooltip: 'Extensions Button Tooltip',
        isVisible: true,
        forceVisible: true,
        reorderable: false,
        icon: {handleId: 3n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
    ];
    await container.updateComplete;
    // Simulate the app having rendered the browser's initial state.
    container.markInitialStateRendered();
  });

  teardown(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    AnimationTracker.resetForTesting();
    TrackedElementManager.setInstance(undefined);
  });

  test('Keyboard reorder retains focus', async () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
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
    assertEquals('action-1', moveByCalls[0]!.extensionId);
    assertEquals(1, moveByCalls[0]!.delta);

    // Simulate model update resulting from the move
    // We move Action 1 to index 1 (after Action 2)
    container.states = [
      {
        id: {extensionId: 'action-2'},
        accessibleName: 'Action 2',
        tooltip: 'Action 2 Tooltip',
        isVisible: true,
        forceVisible: false,
        reorderable: true,
        icon: {handleId: 2n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
      {
        id: {extensionId: 'action-1'},
        accessibleName: 'Action 1',
        tooltip: 'Action 1 Tooltip',
        isVisible: true,
        forceVisible: false,
        reorderable: true,
        icon: {handleId: 1n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
      {
        id: {extensionsMenuButton: {}},
        accessibleName: 'Extensions Button',
        tooltip: 'Extensions Button Tooltip',
        isVisible: true,
        forceVisible: true,
        reorderable: false,
        icon: {handleId: 3n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
    ];
    await microtasksFinished();

    // Verify focus is restored to Action 1 (which is now the second element in
    // DOM)
    const newActionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    const newSecondAction = newActionElements[1]!;
    assertEquals(
        'action-1',
        newSecondAction.state.id.extensionId);  // Verify it is indeed Action 1
    assertEquals(
        newSecondAction.shadowRoot.activeElement,
        newSecondAction.shadowRoot.querySelector('toolbar-chip-button'));
  });

  test('Keyboard reorder is mirrored in RTL', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    const button =
        actionElements[0]!.shadowRoot.querySelector('toolbar-chip-button')!;

    const oldDir = document.documentElement.dir;
    try {
      // In RTL the actions are laid out right to left, so ArrowLeft moves the
      // action visually left by moving it toward the end of the model.
      document.documentElement.dir = 'rtl';

      button.dispatchEvent(new KeyboardEvent('keydown', {
        key: 'ArrowLeft',
        ctrlKey: true,
        bubbles: true,
        composed: true,
      }));
      assertEquals(1, moveByCalls.length);
      assertEquals('action-1', moveByCalls[0]!.extensionId);
      assertEquals(1, moveByCalls[0]!.delta);

      button.dispatchEvent(new KeyboardEvent('keydown', {
        key: 'ArrowRight',
        ctrlKey: true,
        bubbles: true,
        composed: true,
      }));
      assertEquals(2, moveByCalls.length);
      assertEquals('action-1', moveByCalls[1]!.extensionId);
      assertEquals(-1, moveByCalls[1]!.delta);
    } finally {
      document.documentElement.dir = oldDir;
    }
  });

  test('Cross-window dragover identifies action from broadcast', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    const secondAction = actionElements[1]!;  // Action 2

    // Simulate broadcast from another window
    const helperChannel = new BroadcastChannel('extension-action-drag');
    helperChannel.postMessage(
        {type: 'drag-start', itemId: 'action-1'});  // Action 1 is dragged

    // Simulate dragenter on the container first to initialize placeholder
    const dragEnterEvent = new DragEvent('dragenter', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEnterEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-extension-action'],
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
        types: ['application/x-webui-extension-action'],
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
    assertEquals('action-2', keyedStates[0]!.key);  // Action 2 is now first
    assertEquals('action-1', keyedStates[1]!.key);  // Action 1 is now second
    assertTrue(!!keyedStates[1]!.dragPlaceholder);
  });

  test('Local drag start broadcasts', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    const firstAction = actionElements[0]!;

    const receivedMessages: DragChannelMessage[] = [];
    const listenerChannel = new BroadcastChannel('extension-action-drag');
    listenerChannel.onmessage = (e) => {
      receivedMessages.push(e.data);
    };

    // Trigger dragstart on first action
    firstAction.fire('toolbar-action-drag-start', {itemId: 'action-1'});

    assertEquals(1, receivedMessages.length);
    assertEquals('drag-start', receivedMessages[0]!.type);
    assertEquals('action-1', receivedMessages[0]!.itemId);
  });

  test('Local drag end broadcasts', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    const firstAction = actionElements[0]!;

    // Start drag first
    firstAction.fire('toolbar-action-drag-start', {itemId: 'action-1'});

    const receivedMessages: DragChannelMessage[] = [];
    const listenerChannel = new BroadcastChannel('extension-action-drag');
    listenerChannel.onmessage = (e) => {
      receivedMessages.push(e.data);
    };

    // Trigger dragend
    container.fire(
        'toolbar-action-drag-end', {itemId: 'action-1', dropEffect: 'move'});

    assertEquals(1, receivedMessages.length);
    assertEquals('drag-end', receivedMessages[0]!.type);
  });

  test('Cross-window dragover on itself marks as placeholder', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    const firstAction = actionElements[0]!;

    const helperChannel = new BroadcastChannel('extension-action-drag');
    helperChannel.postMessage({type: 'drag-start', itemId: 'action-1'});

    // Simulate dragenter on the container first to initialize placeholder
    const dragEnterEvent = new DragEvent('dragenter', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEnterEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-extension-action'],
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
        types: ['application/x-webui-extension-action'],
        dropEffect: 'none',
      },
    });

    firstAction.dispatchEvent(dragEvent);

    assertTrue(dragEvent.defaultPrevented);

    const keyedStates = container.keyedStates;
    assertEquals(3, keyedStates.length);
    assertEquals('action-1', keyedStates[0]!.key);
    assertTrue(!!keyedStates[0]!.dragPlaceholder);
  });

  test(
      'Cross-window dragenter before broadcast sets placeholder on broadcast',
      () => {
        // This test simulates a fast drag where the native dragenter event
        // is dispatched before the BroadcastChannel message is processed by
        // the target window.
        // 1. Dispatch dragenter first (no broadcast has happened yet)
        const dragEnterEvent = new DragEvent('dragenter', {
          bubbles: true,
          cancelable: true,
          composed: true,
        });
        Object.defineProperty(dragEnterEvent, 'dataTransfer', {
          value: {
            types: ['application/x-webui-extension-action'],
          },
        });
        container.dispatchEvent(dragEnterEvent);

        // Verify no placeholder is set yet
        let keyedStates = container.keyedStates;
        assertEquals(3, keyedStates.length);
        assertTrue(!keyedStates[0]!.dragPlaceholder);
        assertTrue(!keyedStates[1]!.dragPlaceholder);
        assertTrue(!keyedStates[2]!.dragPlaceholder);

        // 2. Simulate broadcast arriving now
        const helperChannel = new BroadcastChannel('extension-action-drag');
        helperChannel.postMessage({type: 'drag-start', itemId: 'action-1'});

        // Verify that the placeholder is now set for Action 1
        keyedStates = container.keyedStates;
        assertEquals('action-1', keyedStates[0]!.key);
        assertTrue(!!keyedStates[0]!.dragPlaceholder);
      });

  test('Mousemove during local drag triggers fallback drag-end cleanup', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    const firstAction = actionElements[0]!;

    // 1. Start a local drag
    firstAction.fire('toolbar-action-drag-start', {itemId: 'action-1'});

    // Verify it is marked as dragging/placeholder locally
    let keyedStates = container.keyedStates;
    assertTrue(!!keyedStates[0]!.dragPlaceholder);

    // Set up broadcast listener to verify it broadcasts drag-end
    const receivedMessages: DragChannelMessage[] = [];
    const listenerChannel = new BroadcastChannel('extension-action-drag');
    listenerChannel.onmessage = (e) => {
      receivedMessages.push(e.data);
    };

    // 2. Dispatch a window-level mousemove event
    window.dispatchEvent(new MouseEvent('mousemove'));

    // Verify cleanup occurred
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
            container.shadowRoot.querySelectorAll('webui-toolbar-extension');
        assertEquals(3, actionElements.length);
        const firstAction = actionElements[0]!;

        // 1. Start a local drag
        firstAction.fire('toolbar-action-drag-start', {itemId: 'action-1'});

        // Verify it is marked as dragging/placeholder locally
        let keyedStates = container.keyedStates;
        assertTrue(keyedStates[0]!.dragPlaceholder === true);

        // 2. Dispatch a window-level mousemove event with buttons pressed
        window.dispatchEvent(new MouseEvent('mousemove', {buttons: 1}));

        // Verify cleanup did NOT occur
        keyedStates = container.keyedStates;
        assertTrue(keyedStates[0]!.dragPlaceholder === true);
      });

  test('Drop on child button triggers Mojo moveExtensionAction', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    const secondAction = actionElements[1]!;  // Action 2

    // 1. Simulate cross-window drag enter of Action 1
    const helperChannel = new BroadcastChannel('extension-action-drag');
    helperChannel.postMessage({type: 'drag-start', itemId: 'action-1'});

    const dragEnterEvent = new DragEvent('dragenter', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEnterEvent, 'dataTransfer', {
      value: {types: ['application/x-webui-extension-action']},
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
        types: ['application/x-webui-extension-action'],
        dropEffect: 'none',
      },
    });
    secondAction.dispatchEvent(dragOverEvent);

    // Verify reorder happened locally (Action 1 is now second, i.e., index 1)
    const keyedStates = container.keyedStates;
    assertEquals('action-1', keyedStates[1]!.key);

    // 3. Simulate drop on Action 2 (which is now at index 0)
    const dropEvent = new DragEvent('drop', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dropEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-extension-action'],
        getData: (type: string) => {
          if (type === 'application/x-webui-extension-action') {
            return JSON.stringify({itemId: 'action-1'});
          }
          return '';
        },
      },
    });

    secondAction.dispatchEvent(dropEvent);

    // 4. Simulate broadcast drag-end (successful drop) from the other window
    helperChannel.postMessage({type: 'drag-end', aborted: false});

    // Verify Mojo call was made
    assertEquals(1, moveCalls.length);
    assertEquals('action-1', moveCalls[0]!.extensionId);
    assertEquals(1, moveCalls[0]!.index);

    // Verify layout remains in the new order after drop
    const postDropKeyedStates = container.keyedStates;
    assertEquals('action-2', postDropKeyedStates[0]!.key);
    assertEquals('action-1', postDropKeyedStates[1]!.key);
    assertTrue(!postDropKeyedStates[1]!.dragPlaceholder);
  });

  test('Drop on container (empty space) commits reordering', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    const secondAction = actionElements[1]!;  // Action 2

    // 1. Simulate cross-window drag enter and reorder
    const helperChannel = new BroadcastChannel('extension-action-drag');
    helperChannel.postMessage({type: 'drag-start', itemId: 'action-1'});

    const dragEnterEvent = new DragEvent('dragenter', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEnterEvent, 'dataTransfer', {
      value: {types: ['application/x-webui-extension-action']},
    });
    container.dispatchEvent(dragEnterEvent);

    const dragOverEvent = new DragEvent('dragover', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragOverEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-extension-action'],
        dropEffect: 'none',
      },
    });
    secondAction.dispatchEvent(dragOverEvent);

    // Verify local reorder happened
    let keyedStates = container.keyedStates;
    assertEquals('action-2', keyedStates[0]!.key);
    assertEquals('action-1', keyedStates[1]!.key);

    // 2. Dispatch drop on the container itself (simulating drop on empty
    // space)
    const dropEvent = new DragEvent('drop', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dropEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-extension-action'],
        getData: (type: string) => {
          if (type === 'application/x-webui-extension-action') {
            return JSON.stringify({itemId: 'action-1'});
          }
          return '';
        },
      },
    });
    container.dispatchEvent(dropEvent);

    // Verify Mojo call was made to move Action 1 to the placeholder position
    // (index 1)
    assertEquals(1, moveCalls.length);
    assertEquals('action-1', moveCalls[0]!.extensionId);
    assertEquals(1, moveCalls[0]!.index);

    // 3. Simulate broadcast drag-end (successful drop) from the other window
    helperChannel.postMessage({type: 'drag-end', aborted: false});

    // Verify layout remains in the new order after drop
    keyedStates = container.keyedStates;
    assertEquals('action-2', keyedStates[0]!.key);
    assertEquals('action-1', keyedStates[1]!.key);
    assertTrue(!keyedStates[1]!.dragPlaceholder);
  });

  test('Extension action is draggable', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    const firstAction = actionElements[0]!;
    assertTrue(firstAction.isDraggable());
    const button = firstAction.shadowRoot.querySelector('toolbar-chip-button')!;
    assertEquals('true', button.getAttribute('draggable'));
  });

  test('Extension action dragstart is not cancelled', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    const firstAction = actionElements[0]!;
    const button = firstAction.shadowRoot.querySelector('toolbar-chip-button')!;

    const dragStartEvent = new DragEvent('dragstart', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    let dataSet = false;
    Object.defineProperty(dragStartEvent, 'dataTransfer', {
      value: {
        setData: (type: string, value: string) => {
          assertEquals('application/x-webui-extension-action', type);
          const data = JSON.parse(value);
          assertEquals('action-1', data.itemId);
          dataSet = true;
        },
        effectAllowed: 'none',
      },
    });
    button.dispatchEvent(dragStartEvent);

    assertTrue(!dragStartEvent.defaultPrevented);
    assertTrue(dataSet);
  });

  test('Does not reorder extensions that are not reorderable', async () => {
    // The browser disallows reordering extensions when they aren't pinned
    // (e.g. popped out), are force-pinned, or in off-the-record windows (e.g.
    // Incognito).
    container.states = container.states.map(s => ({...s, reorderable: false}));
    await microtasksFinished();

    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    for (const action of actionElements) {
      assertFalse(action.isDraggable());
      const button = action.shadowRoot.querySelector('toolbar-chip-button')!;
      assertEquals('false', button.getAttribute('draggable'));

      const dragStartEvent = new DragEvent('dragstart', {
        bubbles: true,
        cancelable: true,
        composed: true,
      });
      button.dispatchEvent(dragStartEvent);
      assertTrue(dragStartEvent.defaultPrevented);
    }

    // Keyboard reordering is ignored.
    let reorderEvents = 0;
    actionElements[0]!.addEventListener(
        'toolbar-action-keyboard-reorder', () => {
          reorderEvents++;
        });
    const firstButton =
        actionElements[0]!.shadowRoot.querySelector('toolbar-chip-button')!;
    for (const key of ['ArrowLeft', 'ArrowRight']) {
      firstButton.dispatchEvent(new KeyboardEvent('keydown', {
        key,
        ctrlKey: true,
        bubbles: true,
        cancelable: true,
        composed: true,
      }));
    }
    assertEquals(0, moveByCalls.length);
    assertEquals(0, reorderEvents);

    // Dragging an extension over another one doesn't reorder them.
    const helperChannel = new BroadcastChannel('extension-action-drag');
    helperChannel.postMessage({type: 'drag-start', itemId: 'action-1'});

    const dragEnterEvent = new DragEvent('dragenter', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEnterEvent, 'dataTransfer', {
      value: {types: ['application/x-webui-extension-action']},
    });
    container.dispatchEvent(dragEnterEvent);

    const dragOverEvent = new DragEvent('dragover', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragOverEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-extension-action'],
        dropEffect: 'none',
      },
    });
    actionElements[1]!.dispatchEvent(dragOverEvent);

    const keyedStates = container.keyedStates;
    assertEquals(3, keyedStates.length);
    assertEquals('action-1', keyedStates[0]!.key);
    assertEquals('action-2', keyedStates[1]!.key);
    assertEquals('', keyedStates[2]!.key);
  });

  test(
      'Dragging over a non-reorderable extension does not reorder',
      async () => {
        container.states = container.states.map((s, i) => {
          return {...s, reorderable: i === 0};
        });
        await microtasksFinished();

        const actionElements =
            container.shadowRoot.querySelectorAll('webui-toolbar-extension');
        assertEquals(3, actionElements.length);
        assertTrue(actionElements[0]!.isDraggable());
        assertFalse(actionElements[1]!.isDraggable());

        // Start dragging Action 1, which is reorderable.
        const helperChannel = new BroadcastChannel('extension-action-drag');
        helperChannel.postMessage({type: 'drag-start', itemId: 'action-1'});

        const dragEnterEvent = new DragEvent('dragenter', {
          bubbles: true,
          cancelable: true,
          composed: true,
        });
        Object.defineProperty(dragEnterEvent, 'dataTransfer', {
          value: {types: ['application/x-webui-extension-action']},
        });
        container.dispatchEvent(dragEnterEvent);

        // Hover over Action 2, which is not reorderable (e.g. popped out), and
        // thus can't be a drop target.
        const dragOverEvent = new DragEvent('dragover', {
          bubbles: true,
          cancelable: true,
          composed: true,
        });
        Object.defineProperty(dragOverEvent, 'dataTransfer', {
          value: {
            types: ['application/x-webui-extension-action'],
            dropEffect: 'none',
          },
        });
        actionElements[1]!.dispatchEvent(dragOverEvent);

        const keyedStates = container.keyedStates;
        assertEquals(3, keyedStates.length);
        assertEquals('action-1', keyedStates[0]!.key);
        assertEquals('action-2', keyedStates[1]!.key);
        assertEquals('', keyedStates[2]!.key);
      });

  test('State updates during pointerdown are applied immediately', async () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    const firstAction = actionElements[0]!;

    // 1. Dispatch pointerdown on the action
    const pointerDownEvent = new PointerEvent('pointerdown', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(pointerDownEvent, 'isPrimary', {value: true});
    firstAction.dispatchEvent(pointerDownEvent);

    // 2. Update state
    container.states = [
      {
        id: {extensionId: 'action-1'},
        accessibleName: 'Action 1',
        tooltip: 'Action 1 Tooltip',
        isVisible: true,
        forceVisible: false,
        reorderable: true,
        icon: {handleId: 1n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
      {
        id: {extensionId: 'action-2'},
        accessibleName: 'Action 2',
        tooltip: 'Action 2 Tooltip',
        isVisible: true,
        forceVisible: false,
        reorderable: true,
        icon: {handleId: 2n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
      {
        id: {extensionId: 'action-3'},
        accessibleName: 'Action 3',
        tooltip: 'Action 3 Tooltip',
        isVisible: true,
        forceVisible: false,
        reorderable: true,
        icon: {handleId: 4n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
      {
        id: {extensionsMenuButton: {}},
        accessibleName: 'Extensions Button',
        tooltip: 'Extensions Button Tooltip',
        isVisible: true,
        forceVisible: true,
        reorderable: false,
        icon: {handleId: 3n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
    ];

    await microtasksFinished();

    // Verify update is applied immediately (length is 4)
    const keyedStates = container.keyedStates;
    assertEquals(4, keyedStates.length);
    assertEquals('action-3', keyedStates[2]!.key);
  });

  test(
      'State updates during drag are applied immediately without aborting',
      async () => {
        const actionElements =
            container.shadowRoot.querySelectorAll('webui-toolbar-extension');
        const firstAction = actionElements[0]!;
        const button =
            firstAction.shadowRoot.querySelector('toolbar-chip-button')!;

        // 1. Start drag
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
        button.dispatchEvent(dragStartEvent);

        assertTrue(container.keyedStates[0]!.dragPlaceholder === true);

        // 2. Update state (add action-3)
        container.states = [
          {
            id: {extensionId: 'action-1'},
            accessibleName: 'Action 1',
            tooltip: 'Action 1 Tooltip',
            isVisible: true,
            forceVisible: false,
            reorderable: true,
            icon: {handleId: 1n},
            isPinnedByDefaultIphAnchor: false,
            isContextMenuVisible: false,
            text: '',
            flatEdge: FlatEdge.kNone,
          },
          {
            id: {extensionId: 'action-2'},
            accessibleName: 'Action 2',
            tooltip: 'Action 2 Tooltip',
            isVisible: true,
            forceVisible: false,
            reorderable: true,
            icon: {handleId: 2n},
            isPinnedByDefaultIphAnchor: false,
            isContextMenuVisible: false,
            text: '',
            flatEdge: FlatEdge.kNone,
          },
          {
            id: {extensionId: 'action-3'},
            accessibleName: 'Action 3',
            tooltip: 'Action 3 Tooltip',
            isVisible: true,
            forceVisible: false,
            reorderable: true,
            icon: {handleId: 4n},
            isPinnedByDefaultIphAnchor: false,
            isContextMenuVisible: false,
            text: '',
            flatEdge: FlatEdge.kNone,
          },
          {
            id: {extensionsMenuButton: {}},
            accessibleName: 'Extensions Button',
            tooltip: 'Extensions Button Tooltip',
            isVisible: true,
            forceVisible: true,
            reorderable: false,
            icon: {handleId: 3n},
            isPinnedByDefaultIphAnchor: false,
            isContextMenuVisible: false,
            text: '',
            flatEdge: FlatEdge.kNone,
          },
        ];

        await microtasksFinished();

        // Verify drag is NOT aborted, update is applied (length is 4), and
        // placeholder is preserved
        const keyedStates = container.keyedStates;
        assertEquals(4, keyedStates.length);
        assertEquals('action-1', keyedStates[0]!.key);
        assertTrue(keyedStates[0]!.dragPlaceholder === true);
        assertEquals('action-3', keyedStates[2]!.key);

        // 3. End drag
        const dragEndEvent = new DragEvent('dragend', {
          bubbles: true,
          composed: true,
        });
        Object.defineProperty(dragEndEvent, 'dataTransfer', {
          value: {
            dropEffect: 'none',
          },
        });
        button.dispatchEvent(dragEndEvent);

        await microtasksFinished();
        assertFalse(container.keyedStates[0]!.dragPlaceholder === true);
      });

  test(
      'Property updates are applied immediately during pointerdown',
      async () => {
        const actionElements =
            container.shadowRoot.querySelectorAll('webui-toolbar-extension');
        const firstAction = actionElements[0]!;

        // 1. Dispatch pointerdown on the action
        const pointerDownEvent = new PointerEvent('pointerdown', {
          bubbles: true,
          cancelable: true,
          composed: true,
        });
        Object.defineProperty(pointerDownEvent, 'isPrimary', {value: true});
        firstAction.dispatchEvent(pointerDownEvent);

        // 2. Update state (change tooltip)
        container.states = [
          {
            id: {extensionId: 'action-1'},
            accessibleName: 'Action 1',
            tooltip: 'Action 1 Tooltip Changed',
            isVisible: true,
            forceVisible: false,
            reorderable: true,
            icon: {handleId: 1n},
            isPinnedByDefaultIphAnchor: false,
            isContextMenuVisible: false,
            text: '',
            flatEdge: FlatEdge.kNone,
          },
          {
            id: {extensionId: 'action-2'},
            accessibleName: 'Action 2',
            tooltip: 'Action 2 Tooltip',
            isVisible: true,
            forceVisible: false,
            reorderable: true,
            icon: {handleId: 2n},
            isPinnedByDefaultIphAnchor: false,
            isContextMenuVisible: false,
            text: '',
            flatEdge: FlatEdge.kNone,
          },
          {
            id: {extensionsMenuButton: {}},
            accessibleName: 'Extensions Button',
            tooltip: 'Extensions Button Tooltip',
            isVisible: true,
            forceVisible: true,
            reorderable: false,
            icon: {handleId: 3n},
            isPinnedByDefaultIphAnchor: false,
            isContextMenuVisible: false,
            text: '',
            flatEdge: FlatEdge.kNone,
          },
        ];

        await microtasksFinished();

        // Verify update is applied immediately (has new tooltip)
        const keyedStates = container.keyedStates;
        assertEquals('Action 1 Tooltip Changed', keyedStates[0]!.state.tooltip);
      });

  test('Property updates are applied immediately during drag', async () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    const firstAction = actionElements[0]!;
    const button = firstAction.shadowRoot.querySelector('toolbar-chip-button')!;

    // 1. Start drag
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
    button.dispatchEvent(dragStartEvent);

    // 2. Update state (change tooltip)
    container.states = [
      {
        id: {extensionId: 'action-1'},
        accessibleName: 'Action 1',
        tooltip: 'Action 1 Tooltip Changed',
        isVisible: true,
        forceVisible: false,
        reorderable: true,
        icon: {handleId: 1n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
      {
        id: {extensionId: 'action-2'},
        accessibleName: 'Action 2',
        tooltip: 'Action 2 Tooltip',
        isVisible: true,
        forceVisible: false,
        reorderable: true,
        icon: {handleId: 2n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
      {
        id: {extensionsMenuButton: {}},
        accessibleName: 'Extensions Button',
        tooltip: 'Extensions Button Tooltip',
        isVisible: true,
        forceVisible: true,
        reorderable: false,
        icon: {handleId: 3n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
    ];

    await microtasksFinished();

    // Verify update is NOT deferred (has new tooltip)
    const keyedStates = container.keyedStates;
    assertEquals('Action 1 Tooltip Changed', keyedStates[0]!.state.tooltip);

    // 3. End drag
    const dragEndEvent = new DragEvent('dragend', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEndEvent, 'dataTransfer', {
      value: {
        dropEffect: 'none',
      },
    });
    button.dispatchEvent(dragEndEvent);
  });


  test(
      'State updates that change order do not abort the drag if dragged item is not removed',
      async () => {
        const actionElements =
            container.shadowRoot.querySelectorAll('webui-toolbar-extension');
        const firstAction = actionElements[0]!;
        const button =
            firstAction.shadowRoot.querySelector('toolbar-chip-button')!;

        // 1. Start drag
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
        button.dispatchEvent(dragStartEvent);

        assertTrue(container.keyedStates[0]!.dragPlaceholder === true);

        // 2. Update state changing order (swap action-1 and action-2 in Mojo)
        container.states = [
          {
            id: {extensionId: 'action-2'},
            accessibleName: 'Action 2',
            tooltip: 'Action 2 Tooltip',
            isVisible: true,
            forceVisible: false,
            reorderable: true,
            icon: {handleId: 2n},
            isPinnedByDefaultIphAnchor: false,
            isContextMenuVisible: false,
            text: '',
            flatEdge: FlatEdge.kNone,
          },
          {
            id: {extensionId: 'action-1'},
            accessibleName: 'Action 1',
            tooltip: 'Action 1 Tooltip',
            isVisible: true,
            forceVisible: false,
            reorderable: true,
            icon: {handleId: 1n},
            isPinnedByDefaultIphAnchor: false,
            isContextMenuVisible: false,
            text: '',
            flatEdge: FlatEdge.kNone,
          },
          {
            id: {extensionsMenuButton: {}},
            accessibleName: 'Extensions Button',
            tooltip: 'Extensions Button Tooltip',
            isVisible: true,
            forceVisible: true,
            reorderable: false,
            icon: {handleId: 3n},
            isPinnedByDefaultIphAnchor: false,
            isContextMenuVisible: false,
            text: '',
            flatEdge: FlatEdge.kNone,
          },
        ];

        await microtasksFinished();

        // Verify drag is NOT aborted and layout is NOT updated immediately to
        // the new Mojo order, preserving local placeholder index 0.
        let keyedStates = container.keyedStates;
        assertEquals('action-1', keyedStates[0]!.key);
        assertTrue(keyedStates[0]!.dragPlaceholder === true);
        assertEquals('action-2', keyedStates[1]!.key);

        // 3. End drag (aborted)
        const dragEndEvent = new DragEvent('dragend', {
          bubbles: true,
          composed: true,
        });
        Object.defineProperty(dragEndEvent, 'dataTransfer', {
          value: {
            dropEffect: 'none',
          },
        });
        button.dispatchEvent(dragEndEvent);

        await microtasksFinished();

        // Verify drag is now ended and layout updated to the deferred Mojo
        // order
        keyedStates = container.keyedStates;
        assertEquals('action-2', keyedStates[0]!.key);
        assertEquals('action-1', keyedStates[1]!.key);
        assertFalse(keyedStates[1]!.dragPlaceholder === true);
      });

  test('State updates that remove dragged item abort the drag', async () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    const firstAction = actionElements[0]!;
    const button = firstAction.shadowRoot.querySelector('toolbar-chip-button')!;

    // 1. Start drag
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
    button.dispatchEvent(dragStartEvent);

    assertTrue(container.keyedStates[0]!.dragPlaceholder === true);

    // 2. Update state removing action-1
    container.states = [
      {
        id: {extensionId: 'action-2'},
        accessibleName: 'Action 2',
        tooltip: 'Action 2 Tooltip',
        isVisible: true,
        forceVisible: false,
        reorderable: true,
        icon: {handleId: 2n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
      {
        id: {extensionsMenuButton: {}},
        accessibleName: 'Extensions Button',
        tooltip: 'Extensions Button Tooltip',
        isVisible: true,
        forceVisible: true,
        reorderable: false,
        icon: {handleId: 3n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
    ];

    await microtasksFinished();

    // Verify drag is aborted immediately and layout is updated (action-1
    // removed).
    let keyedStates = container.keyedStates;
    assertEquals(2, keyedStates.length);  // action-2, button
    assertEquals('action-2', keyedStates[0]!.key);
    assertFalse(keyedStates.some(s => !!s.dragPlaceholder));

    // 3. Re-add action-1 to states
    container.states = [
      {
        id: {extensionId: 'action-1'},
        accessibleName: 'Action 1',
        tooltip: 'Action 1 Tooltip',
        isVisible: true,
        forceVisible: false,
        reorderable: true,
        icon: {handleId: 1n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
      ...container.states,
    ];
    await microtasksFinished();

    // Verify action-1 is restored in the layout
    keyedStates = container.keyedStates;
    assertEquals(3, keyedStates.length);
    assertEquals('action-1', keyedStates[0]!.key);
    // And it should have a DOM element
    const restoredAction =
        container.shadowRoot.querySelector('[data-key="action-1"]');
    assertTrue(!!restoredAction);
  });

  test('Extensions menu button is not draggable', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    const menuButton = actionElements[2]!;
    assertTrue(!!menuButton.state.id.extensionsMenuButton);

    // Verify it returns false for isDraggable
    assertTrue(!menuButton.isDraggable());

    const button = menuButton.shadowRoot.querySelector('toolbar-chip-button')!;
    assertEquals('false', button.getAttribute('draggable'));

    // Try to trigger dragstart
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
    button.dispatchEvent(dragStartEvent);

    // Verify dragstart was cancelled
    assertTrue(dragStartEvent.defaultPrevented);
  });

  test('Can drag over extensions menu button to place at end', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    const menuButton = actionElements[2]!;

    // 1. Simulate cross-window drag enter of Action 1
    const helperChannel = new BroadcastChannel('extension-action-drag');
    helperChannel.postMessage({type: 'drag-start', itemId: 'action-1'});

    const dragEnterEvent = new DragEvent('dragenter', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragEnterEvent, 'dataTransfer', {
      value: {types: ['application/x-webui-extension-action']},
    });
    container.dispatchEvent(dragEnterEvent);

    // 2. Simulate dragover over Extensions Button
    const dragOverEvent = new DragEvent('dragover', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dragOverEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-extension-action'],
        dropEffect: 'none',
      },
    });
    menuButton.dispatchEvent(dragOverEvent);

    // Verify reorder happened locally. Action 1 should be moved before
    // Extensions Button. Order should be Action 2, Action 1, Extensions Button.
    const keyedStates = container.keyedStates;
    assertEquals('action-2', keyedStates[0]!.key);
    assertEquals('action-1', keyedStates[1]!.key);
    assertEquals('', keyedStates[2]!.key);
    assertTrue(!!keyedStates[1]!.dragPlaceholder);

    // 3. Simulate drop on Extensions Button
    const dropEvent = new DragEvent('drop', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    Object.defineProperty(dropEvent, 'dataTransfer', {
      value: {
        types: ['application/x-webui-extension-action'],
        getData: (type: string) => {
          if (type === 'application/x-webui-extension-action') {
            return JSON.stringify({itemId: 'action-1'});
          }
          return '';
        },
      },
    });
    menuButton.dispatchEvent(dropEvent);

    // Verify Mojo call was made to move to index 1.
    // In WebUI, this inserts the item before the Extensions Menu Button.
    // In the C++ model (which doesn't include the menu button), index 1
    // corresponds to the end of the pinned extensions list.
    assertEquals(1, moveCalls.length);
    assertEquals('action-1', moveCalls[0]!.extensionId);
    assertEquals(1, moveCalls[0]!.index);
  });

  test('Only extension actions have the extension-action attribute', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);

    // The container outline CSS distinguishes the pinned actions from the
    // extensions menu button (the puzzle icon) via `[extension-action]`.
    assertEquals('action-1', actionElements[0]!.getAttribute('data-key'));
    assertTrue(actionElements[0]!.hasAttribute('extension-action'));
    assertEquals('action-2', actionElements[1]!.getAttribute('data-key'));
    assertTrue(actionElements[1]!.hasAttribute('extension-action'));
    assertEquals('', actionElements[2]!.getAttribute('data-key'));
    assertFalse(actionElements[2]!.hasAttribute('extension-action'));
  });

  test('getActions', () => {
    const actions = container.getActions();
    assertEquals(4, actions.length);
    assertEquals('action-1', actions[0]!.getAttribute('data-key'));
    assertEquals('action-2', actions[1]!.getAttribute('data-key'));
    assertEquals('', actions[2]!.getAttribute('data-key'));
    assertFalse(actions[2]!.isDivider);
    assertTrue(actions[3]!.isDivider);
  });

  test('getActions ignores other elements', async () => {
    const action1 = container.getActions()[0]!;
    // TrackedElementManager adds an element after an action while a dialog is
    // anchored to the action.
    const sentinel = document.createElement('div');
    action1.after(sentinel);
    container.requestUpdate();
    await microtasksFinished();

    const actions = container.getActions();
    assertEquals(4, actions.length);
    assertEquals(action1, actions[0]);
    assertEquals('action-2', actions[1]!.getAttribute('data-key'));
    // The extensions menu button and the divider.
    assertEquals('webui-toolbar-extension', actions[2]!.localName);
    assertEquals('', actions[2]!.getAttribute('data-key'));
    assertEquals('toolbar-divider', actions[3]!.localName);

    // The element is not treated as an action that can overflow either.
    container.setToMinWidth();
    assertFalse(sentinel.classList.contains('overflow-display-none'));
    assertEquals(0, container.controlsToAddToOverflowMenu().length);
  });

  test('Prevents overflow of force-visible actions', async () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    const action1 = actionElements[0]!;
    const action2 = actionElements[1]!;
    const menuButton = actionElements[2]!;
    assertFalse(action1.preventOverflow);
    assertFalse(action2.preventOverflow);
    // The extensions menu button is always force-visible.
    assertTrue(menuButton.preventOverflow);

    // Force action 2 to be visible, as happens when its popup is shown.
    container.states = container.states.map(
        s => s.id.extensionId === 'action-2' ? {...s, forceVisible: true} : s);
    await microtasksFinished();
    assertFalse(action1.preventOverflow);
    assertTrue(action2.preventOverflow);
    assertTrue(menuButton.preventOverflow);

    container.states = container.states.map(
        s => s.id.extensionId === 'action-2' ? {...s, forceVisible: false} : s);
    await microtasksFinished();
    assertFalse(action1.preventOverflow);
    assertFalse(action2.preventOverflow);
    assertTrue(menuButton.preventOverflow);
  });

  test('Prevents overflow of tracked highlighted actions', async () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    const action1 = actionElements[0]!;
    const action2 = actionElements[1]!;
    assertFalse(action1.preventOverflow);
    assertFalse(action2.preventOverflow);

    action2.trackedHighlighted = true;
    await microtasksFinished();
    assertFalse(action1.preventOverflow);
    assertTrue(action2.preventOverflow);

    action2.trackedHighlighted = false;
    await microtasksFinished();
    assertFalse(action1.preventOverflow);
    assertFalse(action2.preventOverflow);
  });

  test('Overflowed actions are not added to the overflow menu', () => {
    // Hide everything that may be hidden. Only the extensions menu button,
    // which may not overflow, and the divider after it, should remain visible.
    container.setToMinWidth();
    const actions = container.getActions();
    assertEquals(4, actions.length);
    assertTrue(actions[0]!.classList.contains('overflow-display-none'));
    assertTrue(actions[1]!.classList.contains('overflow-display-none'));
    assertFalse(actions[2]!.classList.contains('overflow-display-none'));
    assertFalse(actions[3]!.classList.contains('overflow-display-none'));

    // Overflowed extensions are just hidden, and not added to the overflow
    // menu.
    assertEquals(0, container.controlsToAddToOverflowMenu().length);
  });

  test('Click suppression when bubble is open or recently closed', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    const firstAction = actionElements[0]!;
    const button = firstAction.shadowRoot.querySelector('toolbar-chip-button')!;

    const dispatchMouseClick = () => {
      button.dispatchEvent(new PointerEvent(
          'pointerdown', {bubbles: true, button: 0, pointerType: 'mouse'}));
      button.dispatchEvent(new PointerEvent(
          'click', {bubbles: true, button: 0, pointerType: 'mouse'}));
    };

    // 1. Normal click when bubble is closed executes the action.
    dispatchMouseClick();
    assertEquals(1, executeCalls.length);
    assertEquals('action-1', executeCalls[0]!.extensionId);

    // 2. Click while highlighted (bubble open) is suppressed.
    firstAction.highlightTracker.onHighlightChanged(true);
    dispatchMouseClick();
    assertEquals(1, executeCalls.length);

    // 3. Click right after unhighlighting (< 100ms) is suppressed.
    firstAction.highlightTracker.onHighlightChanged(false);
    firstAction.highlightTracker.lastUnhighlightedTime =
        performance.now() + 10000;
    dispatchMouseClick();
    assertEquals(1, executeCalls.length);

    // 4. Keyboard activation (empty pointerType) is not suppressed even after
    // a pointerdown that armed click skipping.
    button.dispatchEvent(new PointerEvent(
        'pointerdown', {bubbles: true, button: 0, pointerType: 'mouse'}));
    button.dispatchEvent(
        new PointerEvent('click', {bubbles: true, button: 0, pointerType: ''}));
    assertEquals(2, executeCalls.length);

    // 5. Click after >= 100ms since bubble closed executes the action.
    firstAction.highlightTracker.lastUnhighlightedTime =
        performance.now() - 200;
    dispatchMouseClick();
    assertEquals(3, executeCalls.length);
  });

  test(
      'Skips reopening context menu when right-click dismissed it',
      async () => {
        const firstAction =
            container.shadowRoot.querySelector('webui-toolbar-extension')!;
        const button =
            firstAction.shadowRoot.querySelector('toolbar-chip-button')!;
        const rightClick = (pointerType: string = 'mouse') => {
          button.dispatchEvent(new PointerEvent(
              'pointerdown', {button: 2, pointerType: 'mouse', bubbles: true}));
          button.dispatchEvent(new PointerEvent('contextmenu', {
            button: 2,
            pointerType,
            bubbles: true,
            cancelable: true,
          }));
        };
        const setContextMenuVisible = async (isContextMenuVisible: boolean) => {
          container.states = container.states.map(
              (state, i) => i === 0 ? {...state, isContextMenuVisible} : state);
          await container.updateComplete;
          await firstAction.updateComplete;
        };

        // When the context menu isn't showing, a right-click opens it.
        rightClick();
        assertEquals(1, contextMenuCalls.length);

        // A right-click while the context menu is showing doesn't reopen it.
        await setContextMenuVisible(true);
        rightClick();
        assertEquals(1, contextMenuCalls.length);

        // Nor does a right-click arriving just after the menu closed.
        await setContextMenuVisible(false);
        rightClick();
        assertEquals(1, contextMenuCalls.length);

        // A right-click well after the menu closed opens it again.
        firstAction.contextMenuTracker.lastUnhighlightedTime =
            performance.now() - 200;
        rightClick();
        assertEquals(2, contextMenuCalls.length);

        // Keyboard-initiated context menus are never skipped.
        await setContextMenuVisible(true);
        rightClick(/*pointerType=*/ '');
        assertEquals(3, contextMenuCalls.length);
      });

  test('Extension buttons have aria-haspopup menu', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);

    for (const element of actionElements) {
      const button = element.shadowRoot.querySelector('toolbar-chip-button')!;
      assertEquals('menu', button.ariaHasPopup);
      assertEquals('menu', button.$.button.getAttribute('aria-haspopup'));
    }
  });

  test('Extensions menu button icon uses the toolbar icon color', async () => {
    const iconTable = IconTable.getInstance();
    const rootStyle = document.documentElement.style;
    rootStyle.setProperty('--color-toolbar-button-icon', 'rgb(0, 255, 0)');
    try {
      iconTable.applyUpdates([{
        handleId: 3n,
        iconUrlOrName: 'puppy.svg',
        iconType: IconType.kMaskUrl,
        color: {value: 0xFFFF0000},
      }]);

      const menuButton =
          container.shadowRoot.querySelectorAll('webui-toolbar-extension')[2]!;
      menuButton.state = {...menuButton.state, icon: {handleId: 3n}};
      await microtasksFinished();

      const iconFromTable =
          menuButton.shadowRoot.querySelector('icon-from-table')!;
      await iconFromTable.updateComplete;
      const renderer =
          iconFromTable.shadowRoot.querySelector('#maskIconContainer');
      assertTrue(!!renderer);
      // The icon table's color (kColorMenuIcon, which follows light/dark mode
      // but not the theme) is ignored in favor of the toolbar icon color, as
      // in native ExtensionsToolbarButton.
      assertEquals('rgb(0, 255, 0)', getComputedStyle(renderer).color);
    } finally {
      rootStyle.removeProperty('--color-toolbar-button-icon');
      iconTable.reset();
    }
  });

  test('Request access button', async () => {
    container.states = [
      ...container.states.slice(0, 2),
      {
        id: {requestAccessButton: 1},
        accessibleName: '',
        tooltip: 'Request Access Tooltip',
        isVisible: true,
        forceVisible: false,
        reorderable: false,
        icon: {handleId: 0n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: 'Allow 1?',
        flatEdge: FlatEdge.kEnd,
      },
      ...container.states.slice(2),
    ];
    await microtasksFinished();

    const requestAccessButton = Array
                                    .from(container.shadowRoot.querySelectorAll(
                                        'webui-toolbar-extension'))
                                    .find(el => {
                                      return el.getAttribute('data-key') ===
                                          'ExtensionsRequestAccessButton';
                                    });
    assertTrue(!!requestAccessButton);

    // The request access button isn't an extension action.
    assertFalse(requestAccessButton.hasAttribute('extension-action'));

    // The flat edge and text are rendered on the chip button.
    const button =
        requestAccessButton.shadowRoot.querySelector('toolbar-chip-button')!;
    assertEquals('end', button.flatEdge);
    assertEquals('end', button.getAttribute('flat-edge'));
    assertTrue(button.hasAttribute('has-label'));
    const text = button.querySelector('#text');
    assertTrue(!!text);
    assertEquals('Allow 1?', text.textContent);
    // There's no icon.
    assertFalse(!!button.querySelector('icon-from-table'));

    // The request access button isn't draggable.
    assertFalse(requestAccessButton.isDraggable());
    assertEquals('false', button.getAttribute('draggable'));

    // The request access button doesn't have a context menu.
    button.dispatchEvent(new PointerEvent(
        'contextmenu', {bubbles: true, cancelable: true, composed: true}));
    assertEquals(0, contextMenuCalls.length);

    // Clicking the request access button sends its ID, including the sequence
    // number, to the browser.
    button.click();
    assertEquals(1, executeCalls.length);
    assertEquals(1, executeCalls[0]!.requestAccessButton);

    // Arrow keys do not open a context menu or activate the request access
    // button.
    for (const key of ['ArrowDown', 'ArrowUp']) {
      const event = new KeyboardEvent(
          'keydown', {key, bubbles: true, cancelable: true, composed: true});
      button.dispatchEvent(event);
      assertFalse(event.defaultPrevented);
    }
    assertEquals(0, contextMenuCalls.length);
    assertEquals(1, executeCalls.length);
  });

  test(
      'Request access button ignores mouse clicks right after it moves',
      async () => {
        // Waits until the button's move observer has been notified of the
        // changes made so far. ResizeObserver notifications are delivered
        // while the next frame is rendered, and IntersectionObserver
        // notifications in a task queued after that frame, so this waits for
        // the frame after next.
        async function waitForPendingNotifications() {
          for (let i = 0; i < 2; ++i) {
            await new Promise<void>(
                resolve => requestAnimationFrame(() => setTimeout(resolve)));
          }
        }

        // Recreate the container with the request access button in its
        // initial state, so that the button doesn't animate in, which would
        // count as moving.
        const states = [
          ...container.states.slice(0, 2),
          {
            id: {requestAccessButton: 1},
            accessibleName: '',
            tooltip: 'Request Access Tooltip',
            isVisible: true,
            forceVisible: true,
            reorderable: false,
            icon: {handleId: 0n},
            isPinnedByDefaultIphAnchor: false,
            isContextMenuVisible: false,
            text: 'Allow 1?',
            flatEdge: FlatEdge.kEnd,
          },
          ...container.states.slice(2),
        ];
        container.remove();
        container = document.createElement('webui-toolbar-extensions');
        container.style.setProperty('--animations-enabled', '0');
        document.body.appendChild(container);
        container.states = states;
        await container.updateComplete;
        container.markInitialStateRendered();
        await waitForPendingNotifications();

        const requestAccessButton =
            Array
                .from(container.shadowRoot.querySelectorAll(
                    'webui-toolbar-extension'))
                .find(el => {
                  return el.getAttribute('data-key') ===
                      'ExtensionsRequestAccessButton';
                });
        assertTrue(!!requestAccessButton);
        const button = requestAccessButton.shadowRoot.querySelector(
            'toolbar-chip-button')!;
        function click(pointerType: string) {
          button.dispatchEvent(new PointerEvent(
              'click', {bubbles: true, composed: true, pointerType}));
        }

        // A mouse click goes through while the button stays put.
        click('mouse');
        assertEquals(1, executeCalls.length);

        // A mouse click right after the button moved, for a reason the
        // browser doesn't know about, is ignored.
        container.style.marginLeft = '60px';
        await waitForPendingNotifications();
        click('mouse');
        assertEquals(1, executeCalls.length);

        // A keyboard-initiated click right after the move still goes
        // through.
        click('');
        assertEquals(2, executeCalls.length);
      });

  test(
      'ArrowDown opens context menu and ArrowUp activates extension action',
      () => {
        const actionElements =
            container.shadowRoot.querySelectorAll('webui-toolbar-extension');
        assertEquals(3, actionElements.length);
        const firstAction = actionElements[0]!;
        const button =
            firstAction.shadowRoot.querySelector('toolbar-chip-button')!;

        const downEvent = new KeyboardEvent('keydown', {
          key: 'ArrowDown',
          bubbles: true,
          cancelable: true,
          composed: true,
        });
        button.dispatchEvent(downEvent);
        assertTrue(downEvent.defaultPrevented);
        assertEquals(1, contextMenuCalls.length);
        assertEquals('action-1', contextMenuCalls[0]!.id.extensionId);
        assertEquals(MenuSourceType.kKeyboard, contextMenuCalls[0]!.source);
        assertEquals(0, executeCalls.length);

        const upEvent = new KeyboardEvent('keydown', {
          key: 'ArrowUp',
          bubbles: true,
          cancelable: true,
          composed: true,
        });
        button.dispatchEvent(upEvent);
        assertTrue(upEvent.defaultPrevented);
        assertEquals(1, contextMenuCalls.length);
        assertEquals(1, executeCalls.length);
        assertEquals('action-1', executeCalls[0]!.extensionId);
      });

  test('ArrowUp and ArrowDown open extensions menu on menu button', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    const menuButton = actionElements[2]!;
    const button = menuButton.shadowRoot.querySelector('toolbar-chip-button')!;

    for (const key of ['ArrowDown', 'ArrowUp']) {
      const event = new KeyboardEvent(
          'keydown', {key, bubbles: true, cancelable: true, composed: true});
      button.dispatchEvent(event);
      assertTrue(event.defaultPrevented);
    }
    assertEquals(2, executeCalls.length);
    assertTrue(executeCalls[0]!.extensionsMenuButton !== undefined);
    assertTrue(executeCalls[1]!.extensionsMenuButton !== undefined);
    assertEquals(0, contextMenuCalls.length);
  });

  function createExtensionsStates(): ExtensionActionInfo[] {
    return [
      {
        id: {extensionId: 'action-1'},
        accessibleName: 'Action 1',
        tooltip: 'Action 1 Tooltip',
        isVisible: true,
        forceVisible: false,
        reorderable: true,
        icon: {handleId: 1n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
      {
        id: {extensionsMenuButton: {}},
        accessibleName: 'Extensions Button',
        tooltip: 'Extensions Button Tooltip',
        isVisible: true,
        forceVisible: true,
        reorderable: false,
        icon: {handleId: 3n},
        isPinnedByDefaultIphAnchor: false,
        isContextMenuVisible: false,
        text: '',
        flatEdge: FlatEdge.kNone,
      },
    ];
  }

  test('Actions in the initial state do not animate in', async () => {
    AnimationTracker.showAnimations = true;
    const newContainer = document.createElement('webui-toolbar-extensions');
    document.body.appendChild(newContainer);
    await microtasksFinished();

    newContainer.states = createExtensionsStates();
    await microtasksFinished();

    assertEquals(2, newContainer.keyedStates.length);
    assertFalse(newContainer.keyedStates.some(s => s.animateIn));
    assertTrue(newContainer.classList.contains('initial-load'));
  });

  test('First action added after the initial state animates in', async () => {
    AnimationTracker.showAnimations = true;
    const newContainer = document.createElement('webui-toolbar-extensions');
    document.body.appendChild(newContainer);
    // The browser's initial state has no extensions.
    newContainer.states = [];
    await microtasksFinished();
    newContainer.markInitialStateRendered();

    newContainer.states = createExtensionsStates();
    await microtasksFinished();

    assertEquals(2, newContainer.keyedStates.length);
    assertTrue(newContainer.keyedStates.every(s => s.animateIn));
    assertFalse(newContainer.classList.contains('initial-load'));
  });

  test(
      'Pinned by default IPH anchor re-registers on reconnect and ' +
          'resets highlight',
      async () => {
        const iphId = 'kExtensionsPinnedByDefaultElementId';
        const firstAction =
            container.shadowRoot.querySelector('webui-toolbar-extension')!;
        startTrackingCalls = [];
        stopTrackingCalls = [];

        container.states = [
          {
            ...container.states[0]!,
            isPinnedByDefaultIphAnchor: true,
          },
          ...container.states.slice(1),
        ];
        await microtasksFinished();

        const iphCalls = startTrackingCalls.filter(([, id]) => id === iphId);
        assertEquals(1, iphCalls.length);
        assertEquals(firstAction.$.button, iphCalls[0]![0]);
        assertEquals('ext:action-1', iphCalls[0]![2]?.secondaryId);

        helpBubbleRemote.externalHelpBubbleUpdated(
            {nativeIdentifier: iphId, secondaryIdentifier: 'ext:action-1'},
            true);
        await microtasksFinished();
        assertTrue(firstAction.hasHelpBubble);
        assertTrue(firstAction.classList.contains('help-anchor-highlight'));
        assertTrue(
            firstAction.$.button.classList.contains('help-anchor-highlight'));

        // Disconnecting clears bubble and highlight state; reattaching
        // re-registers the inner button anchor once.
        container.remove();
        assertFalse(firstAction.hasHelpBubble);
        assertFalse(firstAction.classList.contains('help-anchor-highlight'));
        assertFalse(
            firstAction.$.button.classList.contains('help-anchor-highlight'));
        assertEquals(
            1,
            stopTrackingCalls.filter(el => el === firstAction.$.button).length);

        startTrackingCalls = [];
        document.body.appendChild(container);
        await microtasksFinished();

        const reattachedIphCalls =
            startTrackingCalls.filter(([, id]) => id === iphId);
        assertEquals(1, reattachedIphCalls.length);
        assertEquals(firstAction.$.button, reattachedIphCalls[0]![0]);
      });

  test(
      'Unregistering pinned by default IPH anchor preserves primary ' +
          'bubble state',
      async () => {
        const iphId = 'kExtensionsPinnedByDefaultElementId';
        const firstAction =
            container.shadowRoot.querySelector('webui-toolbar-extension')!;
        container.states = [
          {
            ...container.states[0]!,
            isPinnedByDefaultIphAnchor: true,
          },
          ...container.states.slice(1),
        ];
        await microtasksFinished();

        helpBubbleRemote.externalHelpBubbleUpdated(
            {
              nativeIdentifier: 'kToolbarActionViewElementId',
              secondaryIdentifier: 'ext:action-1',
            },
            true);
        await microtasksFinished();
        assertTrue(firstAction.isHelpBubbleShowing());
        assertTrue(firstAction.hasHelpBubble);

        startTrackingCalls = [];
        stopTrackingCalls = [];
        container.states = [
          {
            ...container.states[0]!,
            isPinnedByDefaultIphAnchor: false,
          },
          ...container.states.slice(1),
        ];
        await microtasksFinished();

        assertEquals(
            0, startTrackingCalls.filter(([, id]) => id === iphId).length);
        assertEquals(
            1,
            stopTrackingCalls.filter(el => el === firstAction.$.button).length);
        assertTrue(firstAction.hasHelpBubble);
        assertTrue(firstAction.classList.contains('help-anchor-highlight'));

        helpBubbleRemote.externalHelpBubbleUpdated(
            {
              nativeIdentifier: 'kToolbarActionViewElementId',
              secondaryIdentifier: 'ext:action-1',
            },
            false);
        await microtasksFinished();
        assertFalse(firstAction.hasHelpBubble);
      });

  test('Hovering extension actions updates hover card', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    const firstButton = actionElements[0]!.$.button;
    const secondButton = actionElements[1]!.$.button;
    const menuButton = actionElements[2]!.$.button;

    firstButton.dispatchEvent(new MouseEvent('mouseenter'));
    assertEquals(1, hoverCardCalls.length);
    assertEquals('action-1', hoverCardCalls[0]!.extensionId);
    assertEquals(
        ExtensionHoverCardUpdateType.kHover, hoverCardCalls[0]!.updateType);

    firstButton.dispatchEvent(new MouseEvent('mouseleave'));
    assertEquals(2, hoverCardCalls.length);
    assertEquals(null, hoverCardCalls[1]!.extensionId);
    assertEquals(
        ExtensionHoverCardUpdateType.kHover, hoverCardCalls[1]!.updateType);

    secondButton.dispatchEvent(new MouseEvent('mouseenter'));
    assertEquals(3, hoverCardCalls.length);
    assertEquals('action-2', hoverCardCalls[2]!.extensionId);
    assertEquals(
        ExtensionHoverCardUpdateType.kHover, hoverCardCalls[2]!.updateType);

    // Extensions menu button should not trigger hover card updates.
    hoverCardCalls = [];
    menuButton.dispatchEvent(new MouseEvent('mouseenter'));
    menuButton.dispatchEvent(new MouseEvent('mouseleave'));
    assertEquals(0, hoverCardCalls.length);
  });

  test('Focusing extension actions updates hover card', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    const firstAction = actionElements[0]!;
    const secondAction = actionElements[1]!;
    const menuAction = actionElements[2]!;

    // Focus first extension action.
    firstAction.focus({focusVisible: true} as FocusOptions);
    assertEquals(1, hoverCardCalls.length);
    assertEquals('action-1', hoverCardCalls[0]!.extensionId);
    assertEquals(
        ExtensionHoverCardUpdateType.kFocus, hoverCardCalls[0]!.updateType);

    // Move focus to second extension action: should transition directly
    // without sending a null focus-clear update in between.
    secondAction.focus({focusVisible: true} as FocusOptions);
    assertEquals(2, hoverCardCalls.length);
    assertEquals('action-2', hoverCardCalls[1]!.extensionId);
    assertEquals(
        ExtensionHoverCardUpdateType.kFocus, hoverCardCalls[1]!.updateType);

    // Move focus to the extensions menu button: should dismiss hover card.
    menuAction.focus({focusVisible: true} as FocusOptions);
    assertEquals(3, hoverCardCalls.length);
    assertEquals(null, hoverCardCalls[2]!.extensionId);
    assertEquals(
        ExtensionHoverCardUpdateType.kFocus, hoverCardCalls[2]!.updateType);
  });

  test('Pointerdown on extension action dismisses hover card', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    const firstButton = actionElements[0]!.$.button;
    const menuButton = actionElements[2]!.$.button;

    firstButton.dispatchEvent(new PointerEvent('pointerdown'));
    assertEquals(1, hoverCardCalls.length);
    assertEquals(null, hoverCardCalls[0]!.extensionId);
    assertEquals(
        ExtensionHoverCardUpdateType.kEvent, hoverCardCalls[0]!.updateType);

    // Menu button should not send hover card updates.
    hoverCardCalls = [];
    menuButton.dispatchEvent(new PointerEvent('pointerdown'));
    assertEquals(0, hoverCardCalls.length);
  });

  test('Pointer-induced focus does not show hover card', () => {
    const actionElements =
        container.shadowRoot.querySelectorAll('webui-toolbar-extension');
    assertEquals(3, actionElements.length);
    const firstAction = actionElements[0]!;
    const secondAction = actionElements[1]!;

    // Simulate pointerdown on first action followed by focusin (even with
    // focusVisible: true, e.g. under always-show-focus accessibility setting).
    firstAction.$.button.dispatchEvent(new PointerEvent('pointerdown'));
    firstAction.focus({focusVisible: true} as FocusOptions);
    window.dispatchEvent(new PointerEvent('pointerup'));
    assertEquals(2, hoverCardCalls.length);
    assertEquals(null, hoverCardCalls[0]!.extensionId);
    assertEquals(
        ExtensionHoverCardUpdateType.kEvent, hoverCardCalls[0]!.updateType);
    assertEquals(null, hoverCardCalls[1]!.extensionId);
    assertEquals(
        ExtensionHoverCardUpdateType.kFocus, hoverCardCalls[1]!.updateType);

    // Subsequent keyboard focus on second action should show its hover card.
    hoverCardCalls = [];
    secondAction.focus({focusVisible: true} as FocusOptions);
    assertEquals(1, hoverCardCalls.length);
    assertEquals('action-2', hoverCardCalls[0]!.extensionId);
    assertEquals(
        ExtensionHoverCardUpdateType.kFocus, hoverCardCalls[0]!.updateType);
  });
});
