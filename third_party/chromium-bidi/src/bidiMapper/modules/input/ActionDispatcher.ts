/**
 * Copyright 2023 Google LLC.
 * Copyright (c) Microsoft Corporation.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

import {
  Input,
  InvalidArgumentException,
  MoveTargetOutOfBoundsException,
  NoSuchElementException,
  type Script,
} from '../../../protocol/protocol.js';
import {assert} from '../../../utils/assert.js';
import {
  isSingleComplexGrapheme,
  isSingleGrapheme,
} from '../../../utils/graphemeTools.js';
import type {BrowsingContextImpl} from '../context/BrowsingContextImpl.js';
import type {BrowsingContextStorage} from '../context/BrowsingContextStorage.js';

import type {ActionOption} from './ActionOption.js';
import {
  ClickContext,
  type KeySource,
  type PointerSource,
  type WheelSource,
} from './InputSource.js';
import type {InputState} from './InputState.js';
import {getKeyCode, getKeyLocation, getNormalizedKey} from './keyUtils.js';
import {KeyToKeyCode} from './USKeyboardLayout.js';

/** https://w3c.github.io/webdriver/#dfn-center-point */
const CALCULATE_IN_VIEW_CENTER_PT_DECL = ((i: Element) => {
  const t = i.getClientRects()[0] as DOMRect,
    e = Math.max(0, Math.min(t.x, t.x + t.width)),
    n = Math.min(window.innerWidth, Math.max(t.x, t.x + t.width)),
    h = Math.max(0, Math.min(t.y, t.y + t.height)),
    m = Math.min(window.innerHeight, Math.max(t.y, t.y + t.height));
  return [e + ((n - e) >> 1), h + ((m - h) >> 1)];
}).toString();

const IS_MAC_DECL = (() => {
  return navigator.platform.toLowerCase().includes('mac');
}).toString();

// Blink's `WebKeyboardEvent::text` and `unmodified_text` are fixed-size
// null-terminated UTF-16 buffers (`kTextLengthCap = 4`), so CDP
// `Input.dispatchKeyEvent` rejects `text` or `unmodifiedText` with >= 4
// UTF-16 code units (e.g. flag, skin-tone, or ZWJ emoji graphemes).
// See `third_party/blink/public/common/input/web_keyboard_event.h` and
// `content/browser/devtools/protocol/input_handler.cc`.
const MAX_CDP_KEY_EVENT_TEXT_LENGTH = 3;

/** Resolves on the next animation frame of a visible document. */
const WAIT_FOR_ANIMATION_FRAME_DECL = (() => {
  return new Promise<void>((resolve) => {
    // Hidden documents run no animation frames; Blink then flushes queued
    // input with a fallback timer instead.
    if (document.visibilityState !== 'visible') {
      resolve();
      return;
    }
    const onVisibilityChange = () => {
      if (document.visibilityState !== 'visible') {
        document.removeEventListener('visibilitychange', onVisibilityChange);
        cancelAnimationFrame(rafId);
        resolve();
      }
    };
    const rafId = requestAnimationFrame(() => {
      document.removeEventListener('visibilitychange', onVisibilityChange);
      resolve();
    });
    document.addEventListener('visibilitychange', onVisibilityChange);
  });
}).toString();

async function getElementCenter(
  context: BrowsingContextImpl,
  element: Script.SharedReference,
) {
  const hiddenSandboxRealm = await context.getOrCreateHiddenSandbox();
  const result = await hiddenSandboxRealm.callFunction(
    CALCULATE_IN_VIEW_CENTER_PT_DECL,
    false,
    {type: 'undefined'},
    [element],
  );
  if (result.type === 'exception') {
    throw new NoSuchElementException(
      `Origin element ${element.sharedId} was not found`,
    );
  }
  assert(result.result.type === 'array');
  assert(result.result.value?.[0]?.type === 'number');
  assert(result.result.value?.[1]?.type === 'number');
  const {
    result: {
      value: [{value: x}, {value: y}],
    },
  } = result;
  return {x: x as number, y: y as number};
}

export class ActionDispatcher {
  // Cached host platform check (`navigator.platform`), evaluated lazily only for key actions.
  // See https://crbug.com/411434092.
  static #isMacOS?: boolean;

  static async #getIsMacOS(context: BrowsingContextImpl): Promise<boolean> {
    if (ActionDispatcher.#isMacOS === undefined) {
      // Query the host platform once via CDP and cache it for subsequent key actions.
      ActionDispatcher.#isMacOS = await (async () => {
        const hiddenSandboxRealm = await context.getOrCreateHiddenSandbox();
        const result = await hiddenSandboxRealm.callFunction(
          IS_MAC_DECL,
          false,
        );
        assert(result.type !== 'exception');
        assert(result.result.type === 'boolean');
        return result.result.value;
      })().catch(() => false);
    }
    return ActionDispatcher.#isMacOS;
  }

  readonly #browsingContextStorage: BrowsingContextStorage;

  #tickStart = 0;
  #tickDuration = 0;
  // Tracks cumulative tick duration (ms) within this `performActions` sequence
  // for `ClickContext` double-click threshold checks. Using wall-clock
  // `performance.now()` would include CDP `Input.dispatchMouseEvent` IPC
  // round-trip latency between ticks, exceeding the 500ms multi-click window
  // on slow/debug builds. (`PointerSource.resetClickCount()` resets click state
  // on each `performActions` call.) See https://crbug.com/575784672.
  #simulatedTime = 0;
  #inputState: InputState;
  #contextId: string;
  // Holds in-flight CDP `Input.dispatchMouseEvent` (`mouseMoved`) promises for
  // zero-duration hover moves so they do not block the next tick. In Chromium's
  // `MainThreadEventQueue`, `kMouseMove` is rAF-aligned (waits up to 16.67ms for
  // 60Hz VSync), whereas `kMouseDown` (`pointerDown`) and `kMouseUp` (`pointerUp`) are
  // non-rAF-aligned and immediately flush queued `kMouseMove` events when pipelined behind them.
  // See https://crbug.com/411434092.
  #pendingMovePromises: Promise<unknown>[] = [];
  /**
   * Set when a `mouseWheel` or `touchMove` CDP command is sent during
   * `dispatchActions`, because those commands can resolve before the renderer
   * main thread dispatches the corresponding DOM event:
   *
   * 1. In Blink, `wheel` listeners on `window`/`document`/`body` default to
   *    `{passive: true}` (`EventTarget::SetDefaultAddEventListenerOptions`),
   *    passive `touchstart`/`touchmove` listeners register as
   *    `EventHandlerRegistry::kTouchStartOrMoveEventPassive`, and `pointermove`
   *    listeners register as `EventHandlerRegistry::kPointerEvent` (which
   *    `EventHandlerRegistry` reports to cc as passive `kTouchStartOrMove`
   *    listeners).
   * 2. When no blocking `wheel` listener, blocking `touchstart`/`touchmove`
   *    listener, or non-`auto` `touch-action` (`EventHandlerRegistry::kTouchAction`,
   *    such as `touch-action: none`) is present, the renderer compositor handles
   *    `kMouseWheel` and `kTouchMove` as non-blocking
   *    (`InputEventResultState::kSetNonBlocking`).
   * 3. `MainThreadEventQueue::HandleEvent` enqueues `kMouseWheel` and
   *    `kTouchMove` as rAF-aligned events (`IsRafAlignedEvent`) to be
   *    dispatched at the next `BeginMainFrame`, and immediately invokes the
   *    browser ack callback on the compositor thread before main-thread DOM
   *    dispatch.
   * 4. Browser `InputHandler` (`OnInputEventAck` / `TouchEmulator`) resolves
   *    `Input.dispatchMouseEvent` / `Input.dispatchTouchEvent` as soon as that
   *    compositor ack arrives, while the event is still sitting in
   *    `MainThreadEventQueue` awaiting `BeginMainFrame`.
   *
   * By contrast, `kMouseMove` is acknowledged only after main-thread dispatch,
   * and discrete events (`keyDown`, `keyUp`, `pointerDown`, `pointerUp`) are
   * non-rAF-aligned and posted immediately to the main thread, flushing any
   * earlier rAF-aligned events queued in the same `MainThreadEventQueue` in
   * FIFO order. See `#flushPendingRafAlignedInput`.
   */
  #hasPendingRafAlignedInput = false;
  #pendingRafFlush?: Promise<void>;
  #inFlightHiddenSandboxWarmup?: Promise<unknown>;

  constructor(
    inputState: InputState,
    browsingContextStorage: BrowsingContextStorage,
    contextId: string,
  ) {
    this.#browsingContextStorage = browsingContextStorage;
    this.#inputState = inputState;
    this.#contextId = contextId;
  }

  /**
   * The context can be disposed between action ticks, so need to get it each time.
   */
  get #context() {
    return this.#browsingContextStorage.getContext(this.#contextId);
  }

  /**
   * Awaits and clears all deferred zero-duration hover `mouseMoved` CDP commands.
   */
  async #flushPendingMovePromises(): Promise<void> {
    if (this.#pendingMovePromises.length === 0) {
      return;
    }
    // Snapshot and clear before awaiting to prevent re-entrant duplicate waits.
    const promises = this.#pendingMovePromises;
    this.#pendingMovePromises = [];
    // Wait for all in-flight move commands to settle even if one fails (e.g. target closed).
    await Promise.allSettled(promises);
  }

  /**
   * Flushes any pending rAF-aligned `wheel` or `touchMove` DOM events queued in
   * `MainThreadEventQueue` (see `#waitForRafAlignedInput`).
   */
  async #flushPendingRafAlignedInput(): Promise<void> {
    if (this.#hasPendingRafAlignedInput) {
      this.#hasPendingRafAlignedInput = false;
      const flush = this.#waitForRafAlignedInput();
      this.#pendingRafFlush = flush;
      try {
        await flush;
      } finally {
        if (this.#pendingRafFlush === flush) {
          this.#pendingRafFlush = undefined;
        }
      }
      return;
    }
    if (this.#pendingRafFlush) {
      await this.#pendingRafFlush;
    }
  }

  /**
   * Flushes deferred `mouseMoved` commands and pending rAF-aligned input in
   * parallel so both can settle in the same animation frame.
   */
  async #flushPendingInput(): Promise<void> {
    await Promise.all([
      this.#flushPendingMovePromises(),
      this.#flushPendingRafAlignedInput(),
    ]);
  }

  /**
   * Starts creating the local-root hidden sandbox so `Page.createIsolatedWorld`
   * overlaps with in-flight input dispatch instead of delaying the first
   * `requestAnimationFrame` flush. Only tracks the in-flight creation so
   * `#waitForRafAlignedInput()` always resolves the live realm from
   * `BrowsingContextImpl`.
   */
  #warmUpLocalRootHiddenSandbox(): void {
    if (this.#hasPendingRafAlignedInput || this.#inFlightHiddenSandboxWarmup) {
      return;
    }
    try {
      const localRootContext = this.#browsingContextStorage.getContext(
        this.#context.cdpTarget.id,
      );
      // Swallow warmup rejections so an aborted command or destroyed context
      // never causes an unhandled rejection; `#waitForRafAlignedInput()`
      // queries `getOrCreateHiddenSandbox()` again after awaiting this promise.
      const warmup = localRootContext
        .getOrCreateHiddenSandbox()
        .catch(() => undefined)
        .finally(() => {
          if (this.#inFlightHiddenSandboxWarmup === warmup) {
            this.#inFlightHiddenSandboxWarmup = undefined;
          }
        });
      this.#inFlightHiddenSandboxWarmup = warmup;
    } catch {
      // Ignore if the context is already gone; `#waitForRafAlignedInput` handles it.
    }
  }

  /** Must be called while holding `InputState.queue`. */
  async dispatchActions(
    optionsByTick: readonly (readonly Readonly<ActionOption>[])[],
  ): Promise<void> {
    this.#hasPendingRafAlignedInput = false;
    this.#inFlightHiddenSandboxWarmup = undefined;
    try {
      for (const options of optionsByTick) {
        await this.dispatchTickActions(options);
      }
    } finally {
      // Ensure any trailing deferred `mouseMoved` commands and queued
      // rAF-aligned `wheel`/`touchMove` DOM events settle before
      // `performActions` completes.
      await this.#flushPendingInput();
      this.#inFlightHiddenSandboxWarmup = undefined;
    }
  }

  /** Must be called while holding `InputState.queue`. */
  async dispatchTickActions(
    options: readonly Readonly<ActionOption>[],
  ): Promise<void> {
    this.#tickDuration = 0;
    for (const {action} of options) {
      if ('duration' in action && action.duration !== undefined) {
        this.#tickDuration = Math.max(this.#tickDuration, action.duration);
      }
    }
    if (this.#tickDuration > 0) {
      // Complete any deferred moves and queued rAF-aligned input before
      // starting a timed tick or pause duration.
      await this.#flushPendingInput();
    }
    // Record tick start after flushing prior input so interpolation timing is accurate.
    this.#tickStart = performance.now();
    const promises: Promise<void>[] = [];
    if (this.#tickDuration > 0) {
      // Zero-duration ticks need no timer wait; setTimeout(0) throttles in background tabs.
      promises.push(
        new Promise((resolve) => setTimeout(resolve, this.#tickDuration)),
      );
    }
    for (const option of options) {
      // In theory we have to wait for each action to happen, but CDP is serial,
      // so as an optimization, we queue all CDP commands at once and await all
      // of them.
      promises.push(this.#dispatchAction(option));
    }
    if (options.some(({action}) => action.type !== 'pointerMove')) {
      // A non-move action (e.g. `pointerDown`) was just queued in CDP behind any deferred
      // `mouseMoved` commands, flushing the renderer queue; await them together now.
      promises.push(this.#flushPendingMovePromises());
    }
    await Promise.all(promises);
    // Advance simulated time by the tick's specified duration, ignoring actual
    // CDP command execution time.
    this.#simulatedTime += this.#tickDuration;
  }

  /**
   * Waits until the target's local-root renderer has processed a
   * `BeginMainFrame` so pending rAF-aligned `wheel` or `touchMove` DOM events
   * queued in `MainThreadEventQueue` are dispatched before subsequent
   * DOM-dependent coordinate queries or `input.performActions` completion:
   * https://w3c.github.io/webdriver/#dfn-dispatch-actions-inner
   *
   * In Blink (`WidgetBase::BeginMainFrame`),
   * `MainThreadEventQueue::DispatchRafAlignedInput` runs at the start of
   * `BeginMainFrame` before `requestAnimationFrame` callbacks execute. Waiting
   * in the local-root context (`this.#context.cdpTarget.id`) targets the
   * widget that owns the `MainThreadEventQueue` for same-target child frames
   * and avoids waiting on a render-throttled same-target child frame.
   *
   * Limitations:
   * - Async `touchmove` throttling: once a touch drag actively scrolls the
   *   page, the browser sends `kTouchMove` events as non-blocking
   *   (`!OriginallyCancelable()`), and with the default
   *   `kUnthrottledWhenGsuUnconsumed` policy (`ShouldThrottleAsyncTouchMoves()`),
   *   `MainThreadEventQueue::DispatchRafAlignedInput` holds back a lone async
   *   `kTouchMove` (`moved_beyond_slop_region && !OriginallyCancelable()`) if
   *   less than 200ms (`kDefaultAsyncTouchMoveInterval`) has elapsed since the
   *   previous one. A `performActions` call that ends mid-drag with the touch
   *   pointer still pressed while scrolling can therefore resolve before that
   *   held-back `pointermove`; sequences ending with `pointerUp` (`touchEnd`)
   *   flush the queue immediately.
   * - Cross-site (out-of-process) iframes: CDP input is dispatched to
   *   `this.#context.cdpTarget` and routed by `InputHandler` to the widget
   *   under the target point (`GetRenderWidgetHostAtPointAsynchronously`). If
   *   that point hits an out-of-process iframe, the event is queued in that
   *   iframe renderer's `MainThreadEventQueue`, which is not covered by this
   *   target's animation frame. Conversely, when `performActions` targets an
   *   OOPIF whose local root is render-throttled (e.g. scrolled out of the
   *   parent viewport, `display: none`, or display-locked), Blink suppresses
   *   `requestAnimationFrame` in that OOPIF even while `document.visibilityState`
   *   remains `'visible'`.
   */
  async #waitForRafAlignedInput(): Promise<void> {
    try {
      await this.#inFlightHiddenSandboxWarmup;
      const localRootContext = this.#browsingContextStorage.getContext(
        this.#context.cdpTarget.id,
      );
      const hiddenSandboxRealm =
        await localRootContext.getOrCreateHiddenSandbox();
      await hiddenSandboxRealm.callFunction(
        WAIT_FOR_ANIMATION_FRAME_DECL,
        true,
      );
    } catch {
      // The input may navigate or close the context, which discards its
      // pending events.
    }
  }

  async #dispatchAction({id, action}: Readonly<ActionOption>) {
    const source = this.#inputState.get(id);
    const keyState = this.#inputState.getGlobalKeyState();
    switch (action.type) {
      case 'keyDown': {
        // SAFETY: The source is validated before.
        await this.#dispatchKeyDownAction(source as KeySource, action);
        this.#inputState.cancelList.push({
          id,
          action: {
            ...action,
            type: 'keyUp',
          },
        });
        break;
      }
      case 'keyUp': {
        // SAFETY: The source is validated before.
        await this.#dispatchKeyUpAction(source as KeySource, action);
        break;
      }
      case 'pause': {
        // TODO: Implement waiting on the input source.
        break;
      }
      case 'pointerDown': {
        // SAFETY: The source is validated before.
        await this.#dispatchPointerDownAction(
          source as PointerSource,
          keyState,
          action,
        );
        this.#inputState.cancelList.push({
          id,
          action: {
            ...action,
            type: 'pointerUp',
          },
        });
        break;
      }
      case 'pointerMove': {
        // SAFETY: The source is validated before.
        await this.#dispatchPointerMoveAction(
          source as PointerSource,
          keyState,
          action,
        );
        break;
      }
      case 'pointerUp': {
        // SAFETY: The source is validated before.
        await this.#dispatchPointerUpAction(
          source as PointerSource,
          keyState,
          action,
        );
        break;
      }
      case 'scroll': {
        // SAFETY: The source is validated before.
        await this.#dispatchScrollAction(
          source as WheelSource,
          keyState,
          action,
        );
        break;
      }
    }
  }

  async #dispatchPointerDownAction(
    source: PointerSource,
    keyState: KeySource,
    action: Readonly<Input.PointerDownAction>,
  ) {
    const {button} = action;
    if (source.pressed.has(button)) {
      return;
    }
    source.pressed.add(button);
    const {x, y, subtype: pointerType} = source;
    const {width, height, pressure, twist, tangentialPressure} = action;
    const {tiltX, tiltY} = getTilt(action);

    // --- Platform-specific code begins here ---
    const {modifiers} = keyState;
    const {radiusX, radiusY} = getRadii(width ?? 1, height ?? 1);
    switch (pointerType) {
      case Input.PointerType.Mouse:
      case Input.PointerType.Pen:
        // TODO: Implement width and height when available.
        await this.#context.cdpTarget.cdpClient.sendCommand(
          'Input.dispatchMouseEvent',
          {
            type: 'mousePressed',
            x,
            y,
            modifiers,
            button: getCdpButton(button),
            buttons: source.buttons,
            clickCount: source.setClickCount(
              button,
              // Use simulated tick time rather than wall-clock `performance.now()`
              // so CDP IPC latency between ticks does not reset multi-click counts.
              new ClickContext(x, y, this.#simulatedTime),
            ),
            pointerType,
            tangentialPressure,
            tiltX,
            tiltY,
            twist,
            force: pressure ?? 0.5,
          },
        );
        break;
      case Input.PointerType.Touch:
        await this.#context.cdpTarget.cdpClient.sendCommand(
          'Input.dispatchTouchEvent',
          {
            type: 'touchStart',
            touchPoints: [
              {
                x,
                y,
                radiusX,
                radiusY,
                tangentialPressure,
                tiltX,
                tiltY,
                twist,
                force: pressure,
                id: source.pointerId,
              },
            ],
            modifiers,
          },
        );
        break;
    }
    // --- Platform-specific code ends here ---

    source.radiusX = radiusX;
    source.radiusY = radiusY;
    source.force = pressure;
  }

  #dispatchPointerUpAction(
    source: PointerSource,
    keyState: KeySource,
    action: Readonly<Input.PointerUpAction>,
  ) {
    const {button} = action;
    if (!source.pressed.has(button)) {
      return;
    }
    source.pressed.delete(button);
    const {x, y, force, radiusX, radiusY, subtype: pointerType} = source;

    // --- Platform-specific code begins here ---
    const {modifiers} = keyState;
    switch (pointerType) {
      case Input.PointerType.Mouse:
      case Input.PointerType.Pen:
        // TODO: Implement width and height when available.
        return this.#context.cdpTarget.cdpClient.sendCommand(
          'Input.dispatchMouseEvent',
          {
            type: 'mouseReleased',
            x,
            y,
            modifiers,
            button: getCdpButton(button),
            buttons: source.buttons,
            clickCount: source.getClickCount(button),
            pointerType,
            force: source.pressed.size === 0 ? 0 : 0.5,
          },
        );
      case Input.PointerType.Touch:
        return this.#context.cdpTarget.cdpClient.sendCommand(
          'Input.dispatchTouchEvent',
          {
            type: 'touchEnd',
            touchPoints: [
              {
                x,
                y,
                id: source.pointerId,
                force,
                radiusX,
                radiusY,
              },
            ],
            modifiers,
          },
        );
    }
    // --- Platform-specific code ends here ---
  }

  async #dispatchPointerMoveAction(
    source: PointerSource,
    keyState: KeySource,
    action: Readonly<Input.PointerMoveAction>,
  ): Promise<void> {
    const {x: startX, y: startY, subtype: pointerType} = source;
    const {
      width,
      height,
      pressure,
      twist,
      tangentialPressure,
      x: offsetX,
      y: offsetY,
      origin = 'viewport',
      duration = this.#tickDuration,
    } = action;
    const {tiltX, tiltY} = getTilt(action);
    const {radiusX, radiusY} = getRadii(width ?? 1, height ?? 1);

    const {targetX, targetY} = await this.#getCoordinateFromOrigin(
      origin,
      offsetX,
      offsetY,
      startX,
      startY,
    );

    if (targetX < 0 || targetY < 0) {
      throw new MoveTargetOutOfBoundsException(
        `Cannot move beyond viewport (x: ${targetX}, y: ${targetY})`,
      );
    }

    let last: boolean;
    do {
      const ratio =
        duration > 0 ? (performance.now() - this.#tickStart) / duration : 1;
      last = ratio >= 1;

      let x: number;
      let y: number;
      if (last) {
        x = targetX;
        y = targetY;
      } else {
        x = Math.round(ratio * (targetX - startX) + startX);
        y = Math.round(ratio * (targetY - startY) + startY);
      }

      if (source.x !== x || source.y !== y) {
        // --- Platform-specific code begins here ---
        const {modifiers} = keyState;
        switch (pointerType) {
          case Input.PointerType.Mouse: {
            if (duration === 0 && source.pressed.size === 0) {
              // Defer awaiting zero-duration hover `mouseMoved` so a subsequent `pointerDown`
              // in the next tick flushes Chromium's rAF-aligned `MainThreadEventQueue` without waiting for VSync.
              // TODO: Implement width and height when available.
              this.#pendingMovePromises.push(
                this.#context.cdpTarget.cdpClient.sendCommand(
                  'Input.dispatchMouseEvent',
                  {
                    type: 'mouseMoved',
                    x,
                    y,
                    modifiers,
                    clickCount: 0,
                    button: getCdpButton(
                      source.pressed.values().next().value ?? 5,
                    ),
                    buttons: source.buttons,
                    pointerType,
                    tangentialPressure,
                    tiltX,
                    tiltY,
                    twist,
                    force: pressure ?? 0,
                  },
                ),
              );
            } else {
              // Flush any deferred hover `mouseMoved` before sending an interpolated or drag `mouseMoved`.
              await this.#flushPendingMovePromises();
              // TODO: Implement width and height when available.
              await this.#context.cdpTarget.cdpClient.sendCommand(
                'Input.dispatchMouseEvent',
                {
                  type: 'mouseMoved',
                  x,
                  y,
                  modifiers,
                  clickCount: 0,
                  button: getCdpButton(
                    source.pressed.values().next().value ?? 5,
                  ),
                  buttons: source.buttons,
                  pointerType,
                  tangentialPressure,
                  tiltX,
                  tiltY,
                  twist,
                  force: pressure ?? (source.pressed.size === 0 ? 0 : 0.5),
                },
              );
            }
            break;
          }
          case Input.PointerType.Pen:
            if (source.pressed.size !== 0) {
              // Ensure any prior deferred mouse moves complete before dispatching pen movement.
              await this.#flushPendingMovePromises();
              // Empty `source.pressed.size` means the pen is not detected by digitizer.
              // Dispatch a mouse event for the pen only if either:
              // 1. the pen is hovering over the digitizer (0);
              // 2. the pen is in contact with the digitizer (1);
              // 3. the pen has at least one button pressed (2, 4, etc).
              // https://www.w3.org/TR/pointerevents/#the-buttons-property
              // TODO: Implement width and height when available.
              await this.#context.cdpTarget.cdpClient.sendCommand(
                'Input.dispatchMouseEvent',
                {
                  type: 'mouseMoved',
                  x,
                  y,
                  modifiers,
                  clickCount: 0,
                  button: getCdpButton(
                    source.pressed.values().next().value ?? 5,
                  ),
                  buttons: source.buttons,
                  pointerType,
                  tangentialPressure,
                  tiltX,
                  tiltY,
                  twist,
                  force: pressure ?? 0.5,
                },
              );
            }
            break;
          case Input.PointerType.Touch:
            if (source.pressed.size !== 0) {
              // Ensure any prior deferred mouse moves complete before dispatching touch movement.
              await this.#flushPendingMovePromises();
              this.#warmUpLocalRootHiddenSandbox();
              await this.#context.cdpTarget.cdpClient.sendCommand(
                'Input.dispatchTouchEvent',
                {
                  type: 'touchMove',
                  touchPoints: [
                    {
                      x,
                      y,
                      radiusX,
                      radiusY,
                      tangentialPressure,
                      tiltX,
                      tiltY,
                      twist,
                      force: pressure,
                      id: source.pointerId,
                    },
                  ],
                  modifiers,
                },
              );
              this.#hasPendingRafAlignedInput = true;
            }
            break;
        }
        // --- Platform-specific code ends here ---

        source.x = x;
        source.y = y;
        source.radiusX = radiusX;
        source.radiusY = radiusY;
        source.force = pressure;
      }
    } while (!last);
  }

  async #getFrameOffset(): Promise<{x: number; y: number}> {
    if (this.#context.id === this.#context.cdpTarget.id) {
      return {x: 0, y: 0};
    }
    // Flush deferred moves and queued rAF-aligned input before querying frame
    // layout in case prior ticks affected it.
    await this.#flushPendingInput();
    // https://github.com/w3c/webdriver/pull/1847 proposes dispatching events from
    // the top-level browsing context. This implementation dispatches it on the top-most
    // same-target frame, which is not top-level one in case of OOPiF.
    // TODO: switch to the top-level browsing context.
    const {backendNodeId} = await this.#context.cdpTarget.cdpClient.sendCommand(
      'DOM.getFrameOwner',
      {frameId: this.#context.id},
    );
    const {model: frameBoxModel} =
      await this.#context.cdpTarget.cdpClient.sendCommand('DOM.getBoxModel', {
        backendNodeId,
      });
    return {x: frameBoxModel.content[0]!, y: frameBoxModel.content[1]!};
  }

  async #getCoordinateFromOrigin(
    origin: Input.Origin,
    offsetX: number,
    offsetY: number,
    startX: number,
    startY: number,
  ) {
    let targetX: number;
    let targetY: number;
    const frameOffset = await this.#getFrameOffset();
    switch (origin) {
      case 'viewport':
        targetX = offsetX + frameOffset.x;
        targetY = offsetY + frameOffset.y;
        break;
      case 'pointer':
        targetX = startX + offsetX + frameOffset.x;
        targetY = startY + offsetY + frameOffset.y;
        break;
      default: {
        // Flush deferred moves and queued rAF-aligned input before querying
        // element bounds so layout/scroll effects from prior ticks apply first.
        await this.#flushPendingInput();
        const {x: posX, y: posY} = await getElementCenter(
          this.#context,
          origin.element,
        );
        // SAFETY: These can never be special numbers.
        targetX = posX + offsetX + frameOffset.x;
        targetY = posY + offsetY + frameOffset.y;
        break;
      }
    }
    return {targetX, targetY};
  }

  async #dispatchScrollAction(
    _source: WheelSource,
    keyState: KeySource,
    action: Readonly<Input.WheelScrollAction>,
  ): Promise<void> {
    const {
      deltaX: targetDeltaX,
      deltaY: targetDeltaY,
      x: offsetX,
      y: offsetY,
      origin = 'viewport',
      duration = this.#tickDuration,
    } = action;

    if (origin === 'pointer') {
      throw new InvalidArgumentException(
        '"pointer" origin is invalid for scrolling.',
      );
    }

    const {targetX, targetY} = await this.#getCoordinateFromOrigin(
      origin,
      offsetX,
      offsetY,
      0,
      0,
    );

    if (targetX < 0 || targetY < 0) {
      throw new MoveTargetOutOfBoundsException(
        `Cannot move beyond viewport (x: ${targetX}, y: ${targetY})`,
      );
    }

    let currentDeltaX = 0;
    let currentDeltaY = 0;
    let last: boolean;
    do {
      const ratio =
        duration > 0 ? (performance.now() - this.#tickStart) / duration : 1;
      last = ratio >= 1;

      let deltaX: number;
      let deltaY: number;
      if (last) {
        deltaX = targetDeltaX - currentDeltaX;
        deltaY = targetDeltaY - currentDeltaY;
      } else {
        deltaX = Math.round(ratio * targetDeltaX - currentDeltaX);
        deltaY = Math.round(ratio * targetDeltaY - currentDeltaY);
      }

      if (deltaX !== 0 || deltaY !== 0) {
        // --- Platform-specific code begins here ---
        const {modifiers} = keyState;
        this.#warmUpLocalRootHiddenSandbox();
        await this.#context.cdpTarget.cdpClient.sendCommand(
          'Input.dispatchMouseEvent',
          {
            type: 'mouseWheel',
            deltaX,
            deltaY,
            x: targetX,
            y: targetY,
            modifiers,
          },
        );
        this.#hasPendingRafAlignedInput = true;
        // --- Platform-specific code ends here ---

        currentDeltaX += deltaX;
        currentDeltaY += deltaY;
      }
    } while (!last);
  }

  async #dispatchKeyDownAction(
    source: KeySource,
    action: Readonly<Input.KeyDownAction>,
  ) {
    const rawKey = action.value;
    if (!isSingleGrapheme(rawKey)) {
      // https://w3c.github.io/webdriver/#dfn-process-a-key-action
      // WebDriver spec allows a grapheme to be used.
      throw new InvalidArgumentException(`Invalid key value: ${rawKey}`);
    }
    const isGrapheme = isSingleComplexGrapheme(rawKey);
    const key = getNormalizedKey(rawKey);
    const repeat = source.pressed.has(key);
    const code = getKeyCode(rawKey);
    const location = getKeyLocation(rawKey);
    switch (key) {
      case 'Alt':
        source.alt = true;
        break;
      case 'Shift':
        source.shift = true;
        break;
      case 'Control':
        source.ctrl = true;
        break;
      case 'Meta':
        source.meta = true;
        break;
    }
    source.pressed.add(key);
    const {modifiers} = source;

    // --- Platform-specific code begins here ---
    // The spread is a little hack so JS gives us an array of unicode characters
    // to measure.
    const eventKey = getKeyEventKey(key, source, isGrapheme);
    const unmodifiedText = getKeyEventUnmodifiedText(key, source, isGrapheme);
    const text = getKeyEventText(code ?? '', source) ?? unmodifiedText;
    let command: string | undefined;
    // Lazily query and cache whether the host platform is macOS (https://crbug.com/411434092).
    const isMacOS = await ActionDispatcher.#getIsMacOS(this.#context);
    // The following commands need to be declared because Chromium doesn't
    // handle them. See
    // https://source.chromium.org/chromium/chromium/src/+/refs/heads/main:third_party/blink/renderer/core/editing/editing_behavior.cc;l=169;drc=b8143cf1dfd24842890fcd831c4f5d909bef4fc4;bpv=0;bpt=1.
    if (isMacOS && source.meta) {
      switch (code) {
        case 'KeyA':
          command = 'SelectAll';
          break;
        case 'KeyC':
          command = 'Copy';
          break;
        case 'KeyV':
          command = source.shift ? 'PasteAndMatchStyle' : 'Paste';
          break;
        case 'KeyX':
          command = 'Cut';
          break;
        case 'KeyZ':
          command = source.shift ? 'Redo' : 'Undo';
          break;
        default:
        // Intentionally empty.
      }
    }
    const insertText =
      text !== undefined && text.length > MAX_CDP_KEY_EVENT_TEXT_LENGTH
        ? text
        : undefined;
    const cdpText = insertText ? undefined : text;
    const cdpUnmodifiedText =
      unmodifiedText !== undefined &&
      unmodifiedText.length > MAX_CDP_KEY_EVENT_TEXT_LENGTH
        ? undefined
        : unmodifiedText;
    const keyDownPromise = this.#context.cdpTarget.cdpClient.sendCommand(
      'Input.dispatchKeyEvent',
      {
        type: cdpText ? 'keyDown' : 'rawKeyDown',
        windowsVirtualKeyCode: KeyToKeyCode[key],
        key: eventKey,
        code,
        text: cdpText,
        unmodifiedText: cdpUnmodifiedText,
        autoRepeat: repeat,
        isSystemKey: source.alt || undefined,
        location: location < 3 ? location : undefined,
        isKeypad: location === 3,
        modifiers,
        commands: command ? [command] : undefined,
      },
    );
    if (insertText) {
      await keyDownPromise;
      await this.#context.cdpTarget.cdpClient.sendCommand('Input.insertText', {
        text: insertText,
      });
    } else {
      const promises: Promise<unknown>[] = [keyDownPromise];
      // Drag cancelling happens on escape.
      if (key === 'Escape') {
        if (
          !source.alt &&
          ((isMacOS && !source.ctrl && !source.meta) || !isMacOS)
        ) {
          promises.push(
            this.#context.cdpTarget.cdpClient.sendCommand(
              'Input.cancelDragging',
            ),
          );
        }
      }
      await Promise.all(promises);
    }
    // --- Platform-specific code ends here ---
  }

  #dispatchKeyUpAction(source: KeySource, action: Readonly<Input.KeyUpAction>) {
    const rawKey = action.value;
    if (!isSingleGrapheme(rawKey)) {
      // https://w3c.github.io/webdriver/#dfn-process-a-key-action
      // WebDriver spec allows a grapheme to be used.
      throw new InvalidArgumentException(`Invalid key value: ${rawKey}`);
    }
    const isGrapheme = isSingleComplexGrapheme(rawKey);
    const key = getNormalizedKey(rawKey);
    if (!source.pressed.has(key)) {
      return;
    }
    const code = getKeyCode(rawKey);
    const location = getKeyLocation(rawKey);
    switch (key) {
      case 'Alt':
        source.alt = false;
        break;
      case 'Shift':
        source.shift = false;
        break;
      case 'Control':
        source.ctrl = false;
        break;
      case 'Meta':
        source.meta = false;
        break;
    }
    source.pressed.delete(key);
    const {modifiers} = source;

    // --- Platform-specific code begins here ---
    // The spread is a little hack so JS gives us an array of unicode characters
    // to measure.
    const eventKey = getKeyEventKey(key, source, isGrapheme);
    const unmodifiedText = getKeyEventUnmodifiedText(key, source, isGrapheme);
    const text = getKeyEventText(code ?? '', source) ?? unmodifiedText;
    const cdpText =
      text !== undefined && text.length > MAX_CDP_KEY_EVENT_TEXT_LENGTH
        ? undefined
        : text;
    const cdpUnmodifiedText =
      unmodifiedText !== undefined &&
      unmodifiedText.length > MAX_CDP_KEY_EVENT_TEXT_LENGTH
        ? undefined
        : unmodifiedText;
    return this.#context.cdpTarget.cdpClient.sendCommand(
      'Input.dispatchKeyEvent',
      {
        type: 'keyUp',
        windowsVirtualKeyCode: KeyToKeyCode[key],
        key: eventKey,
        code,
        text: cdpText,
        unmodifiedText: cdpUnmodifiedText,
        location: location < 3 ? location : undefined,
        isSystemKey: source.alt || undefined,
        isKeypad: location === 3,
        modifiers,
      },
    );
    // --- Platform-specific code ends here ---
  }
}

const getKeyEventKey = (
  key: string,
  source: KeySource,
  isGrapheme: boolean,
): string => {
  if (!isGrapheme && [...key].length === 1 && source.shift) {
    const shifted = key.toLocaleUpperCase('en-US');
    if ([...shifted].length === 1) {
      return shifted;
    }
  }
  return key;
};

/**
 * Translates a non-grapheme key to either an `undefined` for a special keys, or a single
 * character modified by shift if needed.
 */
const getKeyEventUnmodifiedText = (
  key: string,
  source: KeySource,
  isGrapheme: boolean,
) => {
  if (isGrapheme) {
    // Graphemes should be presented as text in the CDP command.
    return key;
  }

  if (key === 'Enter') {
    return '\r';
  }

  // If key is not a single character, it is a normalized key value, and should be
  // presented as key, not text in the CDP command.
  return [...key].length === 1
    ? getKeyEventKey(key, source, isGrapheme)
    : undefined;
};

const getKeyEventText = (code: string, source: KeySource) => {
  if (source.ctrl) {
    switch (code) {
      case 'Digit2':
        if (source.shift) {
          return '\x00';
        }
        break;
      case 'KeyA':
        return '\x01';
      case 'KeyB':
        return '\x02';
      case 'KeyC':
        return '\x03';
      case 'KeyD':
        return '\x04';
      case 'KeyE':
        return '\x05';
      case 'KeyF':
        return '\x06';
      case 'KeyG':
        return '\x07';
      case 'KeyH':
        return '\x08';
      case 'KeyI':
        return '\x09';
      case 'KeyJ':
        return '\x0A';
      case 'KeyK':
        return '\x0B';
      case 'KeyL':
        return '\x0C';
      case 'KeyM':
        return '\x0D';
      case 'KeyN':
        return '\x0E';
      case 'KeyO':
        return '\x0F';
      case 'KeyP':
        return '\x10';
      case 'KeyQ':
        return '\x11';
      case 'KeyR':
        return '\x12';
      case 'KeyS':
        return '\x13';
      case 'KeyT':
        return '\x14';
      case 'KeyU':
        return '\x15';
      case 'KeyV':
        return '\x16';
      case 'KeyW':
        return '\x17';
      case 'KeyX':
        return '\x18';
      case 'KeyY':
        return '\x19';
      case 'KeyZ':
        return '\x1A';
      case 'BracketLeft':
        return '\x1B';
      case 'Backslash':
        return '\x1C';
      case 'BracketRight':
        return '\x1D';
      case 'Digit6':
        if (source.shift) {
          return '\x1E';
        }
        break;
      case 'Minus':
        return '\x1F';
    }
    return '';
  }
  if (source.alt) {
    return '';
  }
  return;
};

function getCdpButton(button: number) {
  // https://www.w3.org/TR/pointerevents/#the-button-property
  switch (button) {
    case 0:
      return 'left';
    case 1:
      return 'middle';
    case 2:
      return 'right';
    case 3:
      return 'back';
    case 4:
      return 'forward';
    default:
      return 'none';
  }
}

function getTilt(action: {azimuthAngle?: number; altitudeAngle?: number}): {
  tiltX: number;
  tiltY: number;
} {
  // https://w3c.github.io/pointerevents/#converting-between-tiltx-tilty-and-altitudeangle-azimuthangle
  const altitudeAngle = action.altitudeAngle ?? Math.PI / 2;
  const azimuthAngle = action.azimuthAngle ?? 0;
  let tiltXRadians = 0;
  let tiltYRadians = 0;

  if (altitudeAngle === 0) {
    // the pen is in the X-Y plane
    if (azimuthAngle === 0 || azimuthAngle === 2 * Math.PI) {
      // pen is on positive X axis
      tiltXRadians = Math.PI / 2;
    }
    if (azimuthAngle === Math.PI / 2) {
      // pen is on positive Y axis
      tiltYRadians = Math.PI / 2;
    }
    if (azimuthAngle === Math.PI) {
      // pen is on negative X axis
      tiltXRadians = -Math.PI / 2;
    }
    if (azimuthAngle === (3 * Math.PI) / 2) {
      // pen is on negative Y axis
      tiltYRadians = -Math.PI / 2;
    }
    if (azimuthAngle > 0 && azimuthAngle < Math.PI / 2) {
      tiltXRadians = Math.PI / 2;
      tiltYRadians = Math.PI / 2;
    }
    if (azimuthAngle > Math.PI / 2 && azimuthAngle < Math.PI) {
      tiltXRadians = -Math.PI / 2;
      tiltYRadians = Math.PI / 2;
    }
    if (azimuthAngle > Math.PI && azimuthAngle < (3 * Math.PI) / 2) {
      tiltXRadians = -Math.PI / 2;
      tiltYRadians = -Math.PI / 2;
    }
    if (azimuthAngle > (3 * Math.PI) / 2 && azimuthAngle < 2 * Math.PI) {
      tiltXRadians = Math.PI / 2;
      tiltYRadians = -Math.PI / 2;
    }
  }

  if (altitudeAngle !== 0) {
    const tanAlt = Math.tan(altitudeAngle);
    tiltXRadians = Math.atan(Math.cos(azimuthAngle) / tanAlt);
    tiltYRadians = Math.atan(Math.sin(azimuthAngle) / tanAlt);
  }

  const factor = 180 / Math.PI;
  return {
    tiltX: tiltXRadians * factor,
    tiltY: tiltYRadians * factor,
  };
}

function getRadii(
  width: number,
  height: number,
): {radiusX: number; radiusY: number} {
  return {
    radiusX: width ? width / 2 : 0.5,
    radiusY: height ? height / 2 : 0.5,
  };
}
