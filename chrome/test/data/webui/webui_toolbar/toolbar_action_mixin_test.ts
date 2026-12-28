// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {CrLitElement, html} from '//resources/lit/v3_0/lit.rollup.js';
import type {HelpBubbleOptions, Trackable} from 'chrome://resources/cr_components/help_bubble/help_bubble_controller.js';
import {isMac} from 'chrome://resources/js/platform.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {ToolbarActionMixin, TrackedElementManager} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {ToolbarActionMixinInterface} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {createKeyboardReorderEvent} from './test_util.js';

interface ActionState {
  id: string|null;
  secondaryId?: string;
}

const DefaultActionBase =
    ToolbarActionMixin(CrLitElement, {id: 'default'} as ActionState);

/**
 * Minimal action element using default mixin implementations, used to verify
 * that unoverridden identifier methods return undefined.
 */
class DefaultActionElement extends DefaultActionBase {
  static get is() {
    return 'default-action';
  }
}

customElements.define(DefaultActionElement.is, DefaultActionElement);

const TestActionBase =
    ToolbarActionMixin(CrLitElement, {id: null} as ActionState);

/**
 * Action element that intercepts help bubble registrations and exposes
 * callback options to verify element tracking, animation waiting, aborts,
 * and state updates.
 */
class TestActionElement extends TestActionBase {
  static get is() {
    return 'test-action';
  }

  draggableFlag: boolean = true;
  movedDeltas: number[] = [];
  registerCalls: Array<[string, Trackable, HelpBubbleOptions|undefined]> = [];
  unregisterCalls: string[] = [];
  lastRegisterOptions?: HelpBubbleOptions;

  override getElementId(state: ActionState): string|undefined {
    return state.id ?? undefined;
  }

  override getSecondaryElementId(): string|undefined {
    return this.state.secondaryId ?? undefined;
  }

  override getItemId(): string {
    return this.state.id ?? 'item';
  }

  override isDraggable(): boolean {
    return this.draggableFlag;
  }

  override moveItemBy(delta: number) {
    this.movedDeltas.push(delta);
  }

  override registerHelpBubble(
      nativeId: string, trackable: Trackable,
      options?: HelpBubbleOptions): boolean {
    this.registerCalls.push([nativeId, trackable, options]);
    this.lastRegisterOptions = options;
    return super.registerHelpBubble(nativeId, trackable, options);
  }

  override unregisterHelpBubble(nativeId: string): void {
    this.unregisterCalls.push(nativeId);
    super.unregisterHelpBubble(nativeId);
  }

  override render() {
    return html`<div id="button">Action</div>`;
  }
}

customElements.define(TestActionElement.is, TestActionElement);

declare global {
  interface HTMLElementTagNameMap {
    'default-action': DefaultActionElement;
    'test-action': TestActionElement;
  }
}

suite('ToolbarActionMixinTest', function() {
  let element: TestActionElement;
  let startTrackingCalls: Array<[HTMLElement, string]>;
  let stopTrackingCalls: HTMLElement[];

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.documentElement.removeAttribute('dir');
    startTrackingCalls = [];
    stopTrackingCalls = [];

    const mockManager: Partial<TrackedElementManager> = {
      startTracking: (el: HTMLElement, nativeId: string) => {
        startTrackingCalls.push([el, nativeId]);
      },
      stopTracking: (el: HTMLElement) => {
        stopTrackingCalls.push(el);
      },
      notifyElementActivated: () => {},
    };
    TrackedElementManager.setInstance(mockManager as TrackedElementManager);

    element = document.createElement('test-action');
    document.body.appendChild(element);
    await microtasksFinished();
  });

  teardown(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.documentElement.removeAttribute('dir');
    TrackedElementManager.setInstance(undefined);
  });

  test('DefaultMethodsReturnUndefined', function() {
    const defaultEl = document.createElement('default-action');
    assertEquals(undefined, defaultEl.getElementId({id: 'test'}));
    assertEquals(undefined, defaultEl.getSecondaryElementId());
  });

  test('RegisterAndUnregisterOnStateChange', async function() {
    const interfaceCheck: ToolbarActionMixinInterface<ActionState> = element;
    assertTrue(!!interfaceCheck);
    assertEquals(0, element.registerCalls.length);
    assertEquals(0, startTrackingCalls.length);

    element.state = {id: 'action-1', secondaryId: 'sec-1'};
    await microtasksFinished();

    assertEquals(1, element.registerCalls.length);
    assertEquals('action-1', element.registerCalls[0]![0]);
    assertEquals('sec-1', element.registerCalls[0]![2]!.secondaryId);
    assertEquals(1, startTrackingCalls.length);
    assertEquals(element, startTrackingCalls[0]![0]);
    assertEquals('action-1', startTrackingCalls[0]![1]);

    element.state = {id: 'action-2'};
    await microtasksFinished();

    assertEquals(1, element.unregisterCalls.length);
    assertEquals('action-1', element.unregisterCalls[0]);
    assertEquals(2, element.registerCalls.length);
    assertEquals('action-2', element.registerCalls[1]![0]);
    assertEquals(undefined, element.registerCalls[1]![2]!.secondaryId);
    assertEquals(1, stopTrackingCalls.length);
    assertEquals(2, startTrackingCalls.length);

    element.state = {id: null};
    await microtasksFinished();

    assertEquals(2, element.unregisterCalls.length);
    assertEquals('action-2', element.unregisterCalls[1]);
  });

  test('UnregistersOnDisconnect', async function() {
    element.state = {id: 'action-1'};
    await microtasksFinished();

    assertEquals(1, element.registerCalls.length);
    element.remove();
    assertEquals(1, stopTrackingCalls.length);
    assertEquals(element, stopTrackingCalls[0]);
  });

  test('ReregistersOnReattach', async function() {
    element.state = {id: 'action-1'};
    await microtasksFinished();
    assertEquals(1, element.registerCalls.length);
    assertEquals(1, startTrackingCalls.length);

    element.remove();
    assertEquals(1, stopTrackingCalls.length);

    document.body.appendChild(element);
    await microtasksFinished();
    assertEquals(2, element.registerCalls.length);
    assertEquals('action-1', element.registerCalls[1]![0]);
    assertEquals(2, startTrackingCalls.length);
    assertEquals(element, startTrackingCalls[1]![0]);
    assertEquals('action-1', startTrackingCalls[1]![1]);
  });

  test('DoesNotRegisterOnReattachWithoutId', async function() {
    element.remove();
    document.body.appendChild(element);
    await microtasksFinished();
    assertEquals(0, element.registerCalls.length);
  });

  test('WaitsForFiniteAnimationsBeforeRegistering', async function() {
    let layoutNowEvents = 0;
    let registerCallsAtLayoutNow = -1;
    element.addEventListener('layout-now', () => {
      layoutNowEvents++;
      registerCallsAtLayoutNow = element.registerCalls.length;
    });

    const animation =
        element.animate([{opacity: 0}, {opacity: 1}], {duration: 500});
    element.state = {id: 'animated-id'};
    await microtasksFinished();

    assertEquals(0, layoutNowEvents);
    assertEquals(0, element.registerCalls.length);

    animation.finish();
    await microtasksFinished();

    assertEquals(1, layoutNowEvents);
    assertEquals(0, registerCallsAtLayoutNow);
    assertEquals(1, element.registerCalls.length);
    assertEquals('animated-id', element.registerCalls[0]![0]);
  });

  test('IgnoresInfiniteAnimationsWhenRegistering', async function() {
    const animation = element.animate(
        [{opacity: 0}, {opacity: 1}], {duration: 500, iterations: Infinity});
    element.state = {id: 'infinite-id'};
    await microtasksFinished();

    assertEquals(1, element.registerCalls.length);
    assertEquals('infinite-id', element.registerCalls[0]![0]);
    animation.cancel();
  });

  test('AbortsRegistrationIfDisconnectedDuringAnimation', async function() {
    let layoutNowEvents = 0;
    element.addEventListener('layout-now', () => {
      layoutNowEvents++;
    });

    const animation =
        element.animate([{opacity: 0}, {opacity: 1}], {duration: 500});
    element.state = {id: 'aborted-id'};
    await microtasksFinished();
    assertEquals(0, element.registerCalls.length);

    // Disconnecting the element should abort registration and skip layout-now.
    element.remove();

    animation.finish();
    await microtasksFinished();

    assertEquals(0, layoutNowEvents);
    assertEquals(0, element.registerCalls.length);

    // Reattaching afterward registers cleanly.
    document.body.appendChild(element);
    await microtasksFinished();
    assertEquals(1, layoutNowEvents);
    assertEquals(1, element.registerCalls.length);
    assertEquals('aborted-id', element.registerCalls[0]![0]);
  });

  test('ClearsIdAndHandlesCancelledAnimation', async function() {
    let layoutNowEvents = 0;
    element.addEventListener('layout-now', () => {
      layoutNowEvents++;
    });

    const animation1 =
        element.animate([{opacity: 0}, {opacity: 1}], {duration: 500});
    element.state = {id: 'id-1'};
    await microtasksFinished();

    // Clearing the ID mid-animation aborts registration.
    element.state = {id: null};
    await microtasksFinished();
    animation1.finish();
    await microtasksFinished();
    assertEquals(0, layoutNowEvents);
    assertEquals(0, element.registerCalls.length);

    // Cancelling a finite animation while connected still fires layout-now and
    // registers the element.
    const animation2 =
        element.animate([{opacity: 0}, {opacity: 1}], {duration: 500});
    element.state = {id: 'id-2'};
    await microtasksFinished();
    assertEquals(0, element.registerCalls.length);

    animation2.cancel();
    await microtasksFinished();
    assertEquals(1, layoutNowEvents);
    assertEquals(1, element.registerCalls.length);
    assertEquals('id-2', element.registerCalls[0]![0]);
  });

  test('AbortsRegistrationIfStateChangesDuringAnimation', async function() {
    const animation =
        element.animate([{opacity: 0}, {opacity: 1}], {duration: 500});

    // This registration will be aborted because it changes before animations
    // complete.
    element.state = {id: 'id-1'};
    await microtasksFinished();
    assertEquals(0, element.registerCalls.length);

    element.state = {id: 'id-2'};
    await microtasksFinished();
    assertEquals(0, element.registerCalls.length);

    animation.finish();
    await microtasksFinished();

    assertEquals(1, element.registerCalls.length);
    assertEquals('id-2', element.registerCalls[0]![0]);
  });

  test('FiresLayoutNowBeforeRegistering', async function() {
    let registerCallsAtLayoutNow = -1;
    element.addEventListener('layout-now', () => {
      registerCallsAtLayoutNow = element.registerCalls.length;
    });

    element.state = {id: 'action-1'};
    await microtasksFinished();

    assertEquals(0, registerCallsAtLayoutNow);
    assertEquals(1, element.registerCalls.length);
  });

  test('HelpBubbleCallbacksAndUpdateState', async function() {
    element.state = {id: 'action-1'};
    await microtasksFinished();

    const options = element.lastRegisterOptions;
    assertTrue(!!options);

    assertFalse(element.trackedHighlighted);
    options.onHighlightChanged!(true);
    assertTrue(element.trackedHighlighted);
    options.onHighlightChanged!(false);
    assertFalse(element.trackedHighlighted);

    assertFalse(element.hasHelpBubble);
    assertEquals(
        'Original Tooltip',
        element.adjustTooltipForHelpBubble('Original Tooltip'));

    options.onHelpBubbleShown!();
    assertTrue(element.hasHelpBubble);
    // No tooltip when help bubble shown.
    assertEquals('', element.adjustTooltipForHelpBubble('Original Tooltip'));

    options.onHelpBubbleHidden!();
    assertFalse(element.hasHelpBubble);
    assertEquals(
        'Original Tooltip',
        element.adjustTooltipForHelpBubble('Original Tooltip'));

    // Dropping registration on an ID change resets highlight and bubble state.
    options.onHighlightChanged!(true);
    options.onHelpBubbleShown!();
    assertTrue(element.trackedHighlighted);
    assertTrue(element.highlightTracker.highlighted);
    assertTrue(element.hasHelpBubble);

    element.state = {id: 'action-2'};
    await element.updateComplete;
    assertFalse(element.trackedHighlighted);
    assertFalse(element.highlightTracker.highlighted);
    assertFalse(element.hasHelpBubble);
    await microtasksFinished();

    // Disconnecting while highlighted or showing a bubble also resets state.
    element.lastRegisterOptions!.onHighlightChanged!(true);
    element.lastRegisterOptions!.onHelpBubbleShown!();
    assertTrue(element.trackedHighlighted);
    assertTrue(element.highlightTracker.highlighted);
    assertTrue(element.hasHelpBubble);

    element.remove();
    assertFalse(element.trackedHighlighted);
    assertFalse(element.highlightTracker.highlighted);
    assertFalse(element.hasHelpBubble);
  });

  test('RegistersStateSetWhileDetachedBeforeFirstConnect', async function() {
    const detachedEl = document.createElement('test-action');
    detachedEl.state = {id: 'pre-connect-id', secondaryId: 'pre-sec'};
    detachedEl.ensureInitialRender();

    assertEquals(0, detachedEl.registerCalls.length);
    assertEquals(0, startTrackingCalls.length);

    document.body.appendChild(detachedEl);
    await microtasksFinished();

    assertEquals(1, detachedEl.registerCalls.length);
    assertEquals('pre-connect-id', detachedEl.registerCalls[0]![0]);
    assertEquals('pre-sec', detachedEl.registerCalls[0]![2]!.secondaryId);
    assertEquals(1, startTrackingCalls.length);
    assertEquals(detachedEl, startTrackingCalls[0]![0]);
    assertEquals('pre-connect-id', startTrackingCalls[0]![1]);
  });

  test('UpdatesStateWhileDisconnectedBeforeReattach', async function() {
    element.state = {id: 'action-1'};
    await microtasksFinished();
    assertEquals(1, element.registerCalls.length);
    assertEquals(1, startTrackingCalls.length);

    // Changing state across a same-turn detach and reattach must register the
    // new ID once rather than firing again in Lit's queued updated() microtask.
    element.remove();
    element.state = {id: 'action-2', secondaryId: 'sec-2'};
    document.body.appendChild(element);
    await microtasksFinished();

    assertEquals(1, stopTrackingCalls.length);
    assertEquals(2, element.registerCalls.length);
    assertEquals('action-2', element.registerCalls[1]![0]);
    assertEquals('sec-2', element.registerCalls[1]![2]!.secondaryId);
    assertEquals(2, startTrackingCalls.length);
  });

  test('KeyboardReorderRespectsPlatformModifiersAndDraggable', function() {
    const wrongModifier = isMac ? 'ctrlKey' : 'metaKey';
    const reorderItemIds: string[] = [];
    element.addEventListener('toolbar-action-keyboard-reorder', (e: Event) => {
      reorderItemIds.push((e as CustomEvent<{itemId: string}>).detail.itemId);
    });
    element.state = {id: 'action-1'};

    // Unmodified arrow keys do not reorder or consume the event.
    const unmodifiedEvent = new KeyboardEvent('keydown', {
      key: 'ArrowRight',
      cancelable: true,
    });
    element.onKeydown(unmodifiedEvent);
    assertFalse(unmodifiedEvent.defaultPrevented);
    assertEquals(0, element.movedDeltas.length);
    assertEquals(0, reorderItemIds.length);

    // Wrong platform modifier does not reorder or consume the event.
    const wrongModifierEvent = new KeyboardEvent('keydown', {
      key: 'ArrowRight',
      [wrongModifier]: true,
      cancelable: true,
    });
    element.onKeydown(wrongModifierEvent);
    assertFalse(wrongModifierEvent.defaultPrevented);
    assertEquals(0, element.movedDeltas.length);
    assertEquals(0, reorderItemIds.length);

    // LTR: platform modifier + ArrowRight moves +1, ArrowLeft moves -1.
    const rightEvent = createKeyboardReorderEvent('ArrowRight');
    const leftEvent = createKeyboardReorderEvent('ArrowLeft');
    element.onKeydown(rightEvent);
    element.onKeydown(leftEvent);
    assertTrue(rightEvent.defaultPrevented);
    assertTrue(leftEvent.defaultPrevented);
    assertEquals(2, element.movedDeltas.length);
    assertEquals(1, element.movedDeltas[0]);
    assertEquals(-1, element.movedDeltas[1]);
    assertEquals(2, reorderItemIds.length);
    assertEquals('action-1', reorderItemIds[0]);
    assertEquals('action-1', reorderItemIds[1]);

    // Non-draggable actions consume the shortcut without reordering.
    element.movedDeltas = [];
    reorderItemIds.length = 0;
    element.draggableFlag = false;
    const blockedEvent = createKeyboardReorderEvent('ArrowRight');
    element.onKeydown(blockedEvent);
    assertTrue(blockedEvent.defaultPrevented);
    assertEquals(0, element.movedDeltas.length);
    assertEquals(0, reorderItemIds.length);
  });

  test('KeyboardReorderMirrorsInRtl', function() {
    // Document-level dir="rtl": ArrowRight moves -1, ArrowLeft moves +1.
    document.documentElement.setAttribute('dir', 'rtl');
    element.onKeydown(createKeyboardReorderEvent('ArrowRight'));
    element.onKeydown(createKeyboardReorderEvent('ArrowLeft'));
    assertEquals(2, element.movedDeltas.length);
    assertEquals(-1, element.movedDeltas[0]);
    assertEquals(1, element.movedDeltas[1]);
  });

  test('KeyboardReorderShiftHomeEndOnlyOnMac', function() {
    // Unmodified Home/End never reorders on any platform.
    const plainHome = new KeyboardEvent('keydown', {
      key: 'Home',
      cancelable: true,
    });
    element.onKeydown(plainHome);
    assertFalse(plainHome.defaultPrevented);
    assertEquals(0, element.movedDeltas.length);

    // Shift+Home / Shift+End reorders only on macOS (and does not mirror in
    // RTL, matching Views event_utils::GetReorderCommandForKeyboardEvent).
    document.documentElement.setAttribute('dir', 'rtl');
    const shiftHome = new KeyboardEvent('keydown', {
      key: 'Home',
      shiftKey: true,
      cancelable: true,
    });
    const shiftEnd = new KeyboardEvent('keydown', {
      key: 'End',
      shiftKey: true,
      cancelable: true,
    });
    element.onKeydown(shiftHome);
    element.onKeydown(shiftEnd);

    assertEquals(isMac, shiftHome.defaultPrevented);
    assertEquals(isMac, shiftEnd.defaultPrevented);
    if (isMac) {
      assertEquals(2, element.movedDeltas.length);
      assertEquals(-1, element.movedDeltas[0]);
      assertEquals(1, element.movedDeltas[1]);
    } else {
      assertEquals(0, element.movedDeltas.length);
    }
  });
});
