// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://actor-overlay/app.js';

import {browserProxyFactory} from 'chrome://actor-overlay/actor_overlay.mojom-webui.js';
import type {ActorOverlayPageRemote} from 'chrome://actor-overlay/actor_overlay.mojom-webui.js';
import type {ActorOverlayAppElement} from 'chrome://actor-overlay/app.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {MockTimer} from 'chrome://webui-test/mock_timer.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestActorOverlayPageHandler} from './test_page_handler.js';

suite('Scrim', function() {
  let page: ActorOverlayAppElement;
  let testHandler: TestActorOverlayPageHandler;
  let testRemote: ActorOverlayPageRemote;

  suiteSetup(function() {
    loadTimeData.overrideValues({
      isMagicCursorEnabled: false,
    });
    testHandler = new TestActorOverlayPageHandler();
    const {instance, remote} = browserProxyFactory.createForTest(testHandler);
    browserProxyFactory.setInstance(instance);
    testRemote = remote;
  });

  setup(function() {
    testHandler.reset();
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    page = document.createElement('actor-overlay-app');
    document.body.appendChild(page);
  });

  teardown(function() {
    page.remove();
  });

  test('PointerEnterAndLeave', async function() {
    page.dispatchEvent(new PointerEvent('pointerenter'));
    assertTrue(await testHandler.whenCalled('onHoverStatusChanged'));
    testHandler.resetResolver('onHoverStatusChanged');
    page.dispatchEvent(new PointerEvent('pointerleave'));
    assertFalse(await testHandler.whenCalled('onHoverStatusChanged'));
  });

  test('SetScrimBackground', async function() {
    // Initial state should not contain the background-visible class.
    assertFalse(page.classList.contains('background-visible'));

    testRemote.setScrimBackground(true);
    await microtasksFinished();
    assertTrue(page.classList.contains('background-visible'));

    testRemote.setScrimBackground(false);
    await microtasksFinished();
    assertFalse(page.classList.contains('background-visible'));
  });

  test('SetTheme', async function() {
    const mockTheme = {
      borderColor: {value: 0xFFFF0000},
      borderGlowColor: {value: 0xFF0000FF},
      scrimColors: [
        {value: 0xFF00FF00},
        {value: 0xFFFFFF00},
        {value: 0xFF00FFFF},
      ],
      magicCursorColor: {value: 0xFFFF00FF},
      chipBackgroundColor: {value: 0xFF0B57D0},
      chipForegroundColor: {value: 0xFFFFFFFF},
    };
    testRemote.setTheme(mockTheme);
    await microtasksFinished();

    assertEquals(
        'rgba(255, 0, 0, 1.00)',
        page.style.getPropertyValue('--actor-border-color'));
    assertEquals(
        'rgba(0, 0, 255, 1.00)',
        page.style.getPropertyValue('--actor-border-glow-color'));
    assertEquals(
        'rgba(0, 255, 0, 1.00)',
        page.style.getPropertyValue('--actor-scrim-background-val1'));
    assertEquals(
        'rgba(255, 255, 0, 1.00)',
        page.style.getPropertyValue('--actor-scrim-background-val2'));
    assertEquals(
        'rgba(0, 255, 255, 1.00)',
        page.style.getPropertyValue('--actor-scrim-background-val3'));
    assertEquals(
        'drop-shadow(0px 3px 5px rgba(255, 0, 255, 1.00))',
        page.style.getPropertyValue('--actor-magic-cursor-filter'));
    assertEquals(
        'rgba(11, 87, 208, 1.00)',
        page.style.getPropertyValue('--actor-chip-background-color'));
    assertEquals(
        'rgba(255, 255, 255, 1.00)',
        page.style.getPropertyValue('--actor-chip-foreground-color'));
  });

  test('MagicCursorDisabled', async function() {
    const magicCursor = page.$.magicCursor;
    assertEquals('', magicCursor.style.opacity);
    assertEquals('', magicCursor.style.transform);

    const point = {x: 100, y: 150};
    const movePromise = testRemote.moveCursorTo(point);
    await microtasksFinished();
    assertEquals('', magicCursor.style.opacity);
    assertEquals('', magicCursor.style.transform);
    await movePromise;
  });

  test('NoDockedChipWhenMagicCursorDisabled', async function() {
    testRemote.setCursorChip('Navigating');
    await microtasksFinished();
    // #cursorChip renders inside #magicCursor, which stays at opacity 0 while
    // the magic cursor is disabled. The presence of #cursorChip proves that
    // the page received the text.
    assertTrue(!!page.shadowRoot.querySelector('#cursorChip'));
    assertFalse(!!page.shadowRoot.querySelector('#dockedChip'));
  });

  test('PreventsDefaultOnWheelEvent', async function() {
    // WheelEvent needs to be cancelable to allow e.preventDefault() to work.
    const wheelEvent = new WheelEvent('wheel', {cancelable: true});
    assertFalse(wheelEvent.defaultPrevented);
    page.dispatchEvent(wheelEvent);
    await microtasksFinished();
    assertTrue(wheelEvent.defaultPrevented);
  });
});

suite('BorderGlow', function() {
  let page: ActorOverlayAppElement;
  let testHandler: TestActorOverlayPageHandler;
  let testRemote: ActorOverlayPageRemote;

  suiteSetup(function() {
    loadTimeData.overrideValues({
      isMagicCursorEnabled: false,
    });
    testHandler = new TestActorOverlayPageHandler();
    const {instance, remote} = browserProxyFactory.createForTest(testHandler);
    browserProxyFactory.setInstance(instance);
    testRemote = remote;
  });

  setup(async function() {
    testHandler.reset();
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    page = document.createElement('actor-overlay-app');
    document.body.appendChild(page);
    await microtasksFinished();
  });

  teardown(function() {
    page.remove();
  });

  test('InitialState', function() {
    const borderGlow =
        page.shadowRoot.querySelector<HTMLElement>('#border-glow');
    assertTrue(!!borderGlow);
    assertTrue(borderGlow.parentElement!.hidden);
  });

  test('SetBorderGlowVisibility', async function() {
    const borderGlow =
        page.shadowRoot.querySelector<HTMLElement>('#border-glow');
    assertTrue(!!borderGlow);

    testRemote.setBorderGlowVisibility(true);
    await microtasksFinished();
    assertFalse(borderGlow.parentElement!.hidden);

    testRemote.setBorderGlowVisibility(false);
    await microtasksFinished();
    assertTrue(borderGlow.parentElement!.hidden);
  });

  test('InitialStateIsTrueWhenHandlerReturnsTrue', async function() {
    testHandler.setBorderGlowVisibilityForTesting(true);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const pageWithGlow = document.createElement('actor-overlay-app');
    document.body.appendChild(pageWithGlow);
    await microtasksFinished();

    const borderGlow =
        pageWithGlow.shadowRoot.querySelector<HTMLElement>('#border-glow');
    assertTrue(!!borderGlow);
    assertFalse(borderGlow.parentElement!.hidden);
  });
});

// Cache the real setTimeout before MockTimer overrides it.
const realSetTimeout = window.setTimeout;

// microtasksFinished() uses setTimeout, which hangs indefinitely when MockTimer
// is installed. This bypasses MockTimer using the real setTimeout to safely
// flush pending mojo messages.
function flushTasks(): Promise<void> {
  return new Promise(resolve => realSetTimeout(resolve, 0));
}

// Long enough to reach the 200px max width of #cursorChip and #dockedChip.
const LONG_CHIP_TEXT =
    'Scrolling down to view more product details on the page';

// Long enough to wrap to more than 2 lines at the 200px max width.
const OVER_TWO_LINES_CHIP_TEXT =
    'Checking every seller for the best price on wireless noise cancelling ' +
    'headphones, then adding the cheapest one with free two day shipping to ' +
    'the cart';

suite('MagicCursor', function() {
  let page: ActorOverlayAppElement;
  let testRemote: ActorOverlayPageRemote;
  // Store original window params to restore it after tests.
  const originalDpr = window.devicePixelRatio;
  const originalInnerWindowWidth = window.innerWidth;
  const originalInnerWindowHeight = window.innerHeight;
  const originalMatchMedia = window.matchMedia;
  const originalDir = document.documentElement.dir;

  suiteSetup(function() {
    loadTimeData.overrideValues({
      isMagicCursorEnabled: true,
      magicCursorSpeed: 0.667,
      magicCursorMinDurationMs: 50,
      magicCursorMaxDurationMs: 675,
    });
    const handler = new TestActorOverlayPageHandler();
    const {instance, remote} = browserProxyFactory.createForTest(handler);
    browserProxyFactory.setInstance(instance);
    testRemote = remote;
  });

  setup(function() {
    // Force a standard 1.0 DPR for all tests.
    Object.defineProperty(window, 'devicePixelRatio', {
      writable: true,
      configurable: true,
      value: 1.0,
    });
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    page = document.createElement('actor-overlay-app');
    document.body.appendChild(page);
  });

  teardown(function() {
    page.remove();
    // Restore original DPR.
    Object.defineProperty(window, 'devicePixelRatio', {
      writable: true,
      configurable: true,
      value: originalDpr,
    });
    // Restore original inner window width
    Object.defineProperty(window, 'innerWidth', {
      writable: true,
      configurable: true,
      value: originalInnerWindowWidth,
    });
    // Restore original inner window height
    Object.defineProperty(window, 'innerHeight', {
      writable: true,
      configurable: true,
      value: originalInnerWindowHeight,
    });
    // Restore original window match media.
    window.matchMedia = originalMatchMedia;
    // Restore original text direction.
    document.documentElement.dir = originalDir;
  });

  async function moveCursorAndWait(x: number, y: number): Promise<void> {
    const movePromise = testRemote.moveCursorTo({x, y});
    await flushTasks();
    const magicCursor = page.$.magicCursor;
    magicCursor.dispatchEvent(new Event('transitionend'));
    await movePromise;
  }

  function setInnerWidth(width: number) {
    Object.defineProperty(
        window, 'innerWidth',
        {writable: true, configurable: true, value: width});
  }

  function setInnerHeight(height: number) {
    Object.defineProperty(
        window, 'innerHeight',
        {writable: true, configurable: true, value: height});
  }

  // #cursorChip is a child of #magicCursor, so a running cursor glide moves
  // them together and keeps their relative position. The 24px #magicCursor box
  // is used because the click animation scales #cursorImage. The chip keeps an
  // 8px gap from the cursor on either side.
  function assertCursorChipSide(side: 'left'|'right') {
    const cursorChip =
        page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!cursorChip);
    const chipRect = cursorChip.getBoundingClientRect();
    const cursorRect = page.$.magicCursor.getBoundingClientRect();
    if (side === 'left') {
      assertEquals(8, Math.round(cursorRect.left - chipRect.right));
    } else {
      assertEquals(8, Math.round(chipRect.left - cursorRect.right));
    }
  }

  // Uses the #magicCursor box because the loading animation moves
  // #cursorImage up and down. Without the above-cursor class, the chip top sits
  // 4px above the cursor top.
  function assertCursorChipVerticalSide(side: 'above'|'below') {
    const cursorChip =
        page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!cursorChip);
    const chipRect = cursorChip.getBoundingClientRect();
    const cursorRect = page.$.magicCursor.getBoundingClientRect();
    if (side === 'above') {
      assertTrue(Math.round(chipRect.bottom) <= Math.round(cursorRect.top));
    } else {
      assertEquals(4, Math.round(cursorRect.top - chipRect.top));
    }
  }

  test('MoveCursorAndVerifyLocation_StandardDPI', async function() {
    // Force 1.0 scale.
    Object.defineProperty(window, 'devicePixelRatio', {
      writable: true,
      configurable: true,
      value: 1.0,
    });

    const magicCursor = page.$.magicCursor;
    assertEquals('', magicCursor.style.opacity);
    assertEquals('', magicCursor.style.transform);

    // Input: 100, 150 (Physical)
    // Expected Output: 100 / 1.0 = 100px, 150 / 1.0 = 150px (Logical)
    await moveCursorAndWait(100, 150);
    assertEquals('translate(100px, 150px)', magicCursor.style.transform);
    assertEquals('1', magicCursor.style.opacity);
  });

  test('MoveCursorAndVerifyLocation_HighDPI', async function() {
    // Force 1.5 scale (High DPI).
    Object.defineProperty(window, 'devicePixelRatio', {
      writable: true,
      configurable: true,
      value: 1.5,
    });

    const magicCursor = page.$.magicCursor;
    assertEquals('', magicCursor.style.opacity);
    assertEquals('', magicCursor.style.transform);

    // Input: 150, 300 (Physical)
    // Expected Output: 150 / 1.5 = 100px, 300 / 1.5 = 200px (Logical)
    await moveCursorAndWait(150, 300);
    assertEquals('translate(100px, 200px)', magicCursor.style.transform);
  });

  test('MoveCursorAndVerifyLocation_LowDPI', async function() {
    // Force 0.5 scale (Low DPI)
    Object.defineProperty(window, 'devicePixelRatio', {
      writable: true,
      configurable: true,
      value: 0.5,
    });

    const magicCursor = page.$.magicCursor;
    assertEquals('', magicCursor.style.opacity);
    assertEquals('', magicCursor.style.transform);

    // Input: 50, 100 (Physical)
    // Expected Output: 50 / 0.5 = 100px, 100 / 0.5 = 200px (Logical)
    await moveCursorAndWait(50, 100);
    assertEquals('translate(100px, 200px)', magicCursor.style.transform);
  });

  test('MoveCursorTwiceAndVerifyLocation', async function() {
    const magicCursor = page.$.magicCursor;
    assertEquals('', magicCursor.style.opacity);
    assertEquals('', magicCursor.style.transform);

    await moveCursorAndWait(100, 150);
    assertEquals('translate(100px, 150px)', magicCursor.style.transform);
    assertEquals('1', magicCursor.style.opacity);

    await moveCursorAndWait(50, 100);
    assertEquals('translate(50px, 100px)', magicCursor.style.transform);
    assertEquals('1', magicCursor.style.opacity);
  });

  test('VerifyStyleProperties', async function() {
    const magicCursor = page.$.magicCursor;

    // Verify default style
    const style = magicCursor.computedStyleMap();
    assertEquals(
        'cubic-bezier(0.6, 0, 0.4, 1)',
        (style.get('transition-timing-function') as CSSStyleValue).toString());
    assertEquals(
        'transform',
        (style.get('transition-property') as CSSKeywordValue).value);
    assertEquals('', magicCursor.style.transitionDuration);

    /* Verify that cursor movements don't modify the transition animation
     * properties. */
    await moveCursorAndWait(100, 100);
    assertEquals(
        'cubic-bezier(0.6, 0, 0.4, 1)',
        (style.get('transition-timing-function') as CSSStyleValue).toString());
    assertEquals(
        'transform',
        (style.get('transition-property') as CSSKeywordValue).value);

    await moveCursorAndWait(400, 100);
    assertEquals('450ms', magicCursor.style.transitionDuration);
    assertEquals(
        'cubic-bezier(0.6, 0, 0.4, 1)',
        (style.get('transition-timing-function') as CSSStyleValue).toString());
    assertEquals(
        'transform',
        (style.get('transition-property') as CSSKeywordValue).value);
  });

  test('DynamicDurationCalculation', async function() {
    const magicCursor = page.$.magicCursor;
    assertEquals('', magicCursor.style.opacity);
    assertEquals('', magicCursor.style.transform);

    // First cursor move.
    await moveCursorAndWait(100, 100);
    assertEquals(magicCursor.style.transitionDuration, '212ms');

    // Start: (100, 100). Target: (400, 100). Distance: 300px.
    // Calculation: 300px / 0.667 px/ms = 450ms.
    await moveCursorAndWait(400, 100);
    assertEquals(magicCursor.style.transitionDuration, '450ms');

    // Start: (400, 100). Target: (267, 233). Distance: hypot(133, 133) ≈ 188px.
    // Calculation: 188px / 0.667 px/ms ≈ 282ms.
    await moveCursorAndWait(267, 233);
    assertEquals(magicCursor.style.transitionDuration, '282ms');

    // Start: (267, 233). Target: (270, 236). Distance: hypot(3, 3) ≈ 4.24px.
    // Natural Time: 4.24 / 0.667 ≈ 6.35ms. Expected Capped Time: 50ms.
    await moveCursorAndWait(270, 236);
    assertEquals(magicCursor.style.transitionDuration, '50ms');

    // Start: (270, 236). Target: (1800, 236). Distance: 1530px.
    // Natural Time: 1530 / 0.667 ≈ 2293ms. Expected Capped Time: 675ms.
    await moveCursorAndWait(1800, 236);
    assertEquals(magicCursor.style.transitionDuration, '675ms');
  });

  async function verifyInitialCursorMove(
      targetX: number, targetY: number, expectedStartX: number,
      expectedStartY: number) {
    // Force innerWidth to be 1000px for testing.
    Object.defineProperty(window, 'innerWidth', {
      writable: true,
      configurable: true,
      value: 1000,
    });

    const isReducedMotion =
        window.matchMedia('(prefers-reduced-motion: reduce)').matches;

    // Spy on the private `setCursorTransform` method to verify the sequence
    // of coordinate updates (edge start -> target). We call the original
    // method to ensure the UI still updates.
    const transformCalls: Array<{x: number, y: number}> = [];
    const originalSetTransform = page.setCursorTransform.bind(page);
    page.setCursorTransform = (x: number, y: number) => {
      transformCalls.push({x, y});
      originalSetTransform(x, y);
    };

    // Trigger Move.
    await moveCursorAndWait(targetX, targetY);

    if (isReducedMotion) {
      // Expect ONLY 1 call (Directly to Target).
      assertEquals(1, transformCalls.length);
      assertEquals(targetX, transformCalls[0]!.x);
      assertEquals(targetY, transformCalls[0]!.y);
    } else {
      // Expect 2 calls: [0]: Start Position, [1]: End Position.
      assertEquals(2, transformCalls.length);

      // Check start position.
      assertEquals(expectedStartX, transformCalls[0]!.x);
      assertEquals(expectedStartY, transformCalls[0]!.y);

      // Check end position.
      assertEquals(targetX, transformCalls[1]!.x);
      assertEquals(targetY, transformCalls[1]!.y);
    }
  }

  test('InitialMoveFromLeftEdge', async function() {
    // Target (100, 100) is closer to left edge (0, 0).
    await verifyInitialCursorMove(100, 100, 0, 0);
  });

  test('InitialMoveFromRightEdge', async function() {
    // Target (900, 100) is closer to right edge (1000, 0).
    await verifyInitialCursorMove(900, 100, 1000, 0);
  });

  test('TriggerClickAnimation', async function() {
    const magicCursor = page.$.magicCursor;

    // Move the cursor first to initialize it.
    await moveCursorAndWait(100, 150);

    // Trigger click animation. It should resolve immediately without waiting
    // for animationend to trigger.
    await testRemote.triggerClickAnimation();
    await microtasksFinished();

    // Verify the class is added and the abort signal is active while the
    // animation is still running.
    assertTrue(magicCursor.classList.contains('clicking'));
    const signal = page.getClickAnimationAbortSignal();
    assertTrue(!!signal);
    assertFalse(signal.aborted);

    // Finish animation and verify cleanup.
    page.$.cursorImage.dispatchEvent(new Event('animationend'));
    await microtasksFinished();
    assertFalse(magicCursor.classList.contains('clicking'));
    assertFalse(signal.aborted);
    assertEquals(null, page.getClickAnimationAbortSignal());
  });

  test('TriggerClickAnimation_CancelledByMoveCursor', async function() {
    const magicCursor = page.$.magicCursor;

    await moveCursorAndWait(100, 150);

    // Trigger click animation.
    await testRemote.triggerClickAnimation();
    await microtasksFinished();
    assertTrue(magicCursor.classList.contains('clicking'));
    const signal = page.getClickAnimationAbortSignal();
    assertTrue(!!signal);
    assertFalse(signal.aborted);

    // Start moving cursor to a new position before click animation finishes.
    const movePromise = testRemote.moveCursorTo({x: 200, y: 250});
    await microtasksFinished();

    // Verify clicking class is immediately removed and signal is aborted.
    assertFalse(magicCursor.classList.contains('clicking'));
    assertTrue(signal.aborted);
    assertEquals(null, page.getClickAnimationAbortSignal());

    magicCursor.dispatchEvent(new Event('transitionend'));
    await movePromise;
  });

  test('TriggerClickAnimation_RestartedBySecondClick', async function() {
    const magicCursor = page.$.magicCursor;

    await moveCursorAndWait(100, 150);

    // Trigger first click animation.
    await testRemote.triggerClickAnimation();
    await microtasksFinished();
    assertTrue(magicCursor.classList.contains('clicking'));
    const firstSignal = page.getClickAnimationAbortSignal();
    assertTrue(!!firstSignal);
    assertFalse(firstSignal.aborted);

    // Trigger second click animation before first finishes.
    await testRemote.triggerClickAnimation();
    await microtasksFinished();
    assertTrue(magicCursor.classList.contains('clicking'));
    assertTrue(firstSignal.aborted);
    const secondSignal = page.getClickAnimationAbortSignal();
    assertTrue(!!secondSignal);
    assertFalse(secondSignal.aborted);

    // Dispatching animationend once finishes the restarted animation.
    page.$.cursorImage.dispatchEvent(new Event('animationend'));
    await microtasksFinished();
    assertFalse(magicCursor.classList.contains('clicking'));
    assertFalse(secondSignal.aborted);
    assertEquals(null, page.getClickAnimationAbortSignal());
  });

  test('TriggerClickAnimation_IgnoredIfUninitialized', async function() {
    const magicCursor = page.$.magicCursor;

    // Ensure cursor is not initialized (opacity is 0).
    assertEquals('', magicCursor.style.opacity);

    // Attempt to click.
    const clickPromise = testRemote.triggerClickAnimation();
    await microtasksFinished();

    // Verify the animation class was never added because the cursor hasn't been
    // initialized by a movement first.
    assertFalse(magicCursor.classList.contains('clicking'));
    // The promise should still resolve immediately.
    await clickPromise;
  });

  test('ClickAnimationTimingMatchesCSS', function() {
    const magicCursor = page.$.magicCursor;

    magicCursor.classList.add('clicking');
    const style = page.$.cursorImage.computedStyleMap();

    assertEquals(0.4, (style.get('animation-duration') as CSSUnitValue).value);
    assertEquals(
        'ease-out',
        (style.get('animation-timing-function') as CSSKeywordValue).value);
    assertTrue((style.get('animation-name') as CSSKeywordValue)
                   .value.includes('cursor-click'));
  });

  test('ClickAnimationDoesNotScaleCursorChip', async function() {
    await moveCursorAndWait(100, 150);
    testRemote.setCursorChip('Searching');
    await microtasksFinished();
    const cursorChip =
        page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!cursorChip);

    await testRemote.triggerClickAnimation();
    await microtasksFinished();
    const clickAnimation = page.shadowRoot.getAnimations().find(
        a => a instanceof CSSAnimation && a.animationName === 'cursor-click');
    assertTrue(!!clickAnimation);
    clickAnimation.pause();

    // Read both states in one task so the running move transition cannot
    // shift the chip between reads. 160ms is the 40% keyframe.
    clickAnimation.currentTime = 0;
    const imageAtRest = page.$.cursorImage.getBoundingClientRect();
    const chipAtRest = cursorChip.getBoundingClientRect();
    clickAnimation.currentTime = 160;
    assertTrue(
        page.$.cursorImage.getBoundingClientRect().width < imageAtRest.width);
    assertDeepEquals(
        chipAtRest.toJSON(), cursorChip.getBoundingClientRect().toJSON());
  });

  test('CursorImageStructure', function() {
    const magicCursor = page.$.magicCursor;

    const cursorImage = magicCursor.querySelector<HTMLElement>('#cursorImage');
    assertTrue(!!cursorImage);

    const style = cursorImage.computedStyleMap();
    assertEquals('transform', style.get('will-change')?.toString());
    assertTrue(
        style.get('background-image')
            ?.toString()
            .includes('magic_cursor.svg') ??
        false);
  });

  test('SetCursorChipShowsPlainText', async function() {
    assertFalse(!!page.shadowRoot.querySelector('#cursorChip'));

    testRemote.setCursorChip('<b>Searching</b>');
    await microtasksFinished();
    const cursorChip =
        page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!cursorChip);
    assertEquals('<b>Searching</b>', cursorChip.textContent.trim());
  });

  test('SetCursorChipWithEmptyTextHidesChip', async function() {
    testRemote.setCursorChip('Searching');
    await microtasksFinished();
    assertTrue(!!page.shadowRoot.querySelector('#cursorChip'));

    testRemote.setCursorChip('');
    await microtasksFinished();
    assertFalse(!!page.shadowRoot.querySelector('#cursorChip'));
  });

  test('CursorChipHasNoTransition', async function() {
    // onMoveCursorTo_() ignores bubbled transitionend events, and the chip has
    // no transition either, so a chip change can never end a cursor move early.
    testRemote.setCursorChip('Searching');
    await microtasksFinished();
    const cursorChip =
        page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!cursorChip);
    assertEquals(
        0,
        (cursorChip.computedStyleMap().get('transition-duration') as
         CSSUnitValue)
            .value);
  });

  test('LongCursorChipTextWrapsAtMaxWidth', async function() {
    testRemote.setCursorChip('Searching');
    await microtasksFinished();
    const shortChip = page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!shortChip);
    const shortChipRect = shortChip.getBoundingClientRect();
    assertTrue(shortChipRect.width < 200);

    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    const longChip = page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!longChip);
    const longChipRect = longChip.getBoundingClientRect();
    assertEquals(200, longChipRect.width);
    assertTrue(longChipRect.height > shortChipRect.height);
  });

  test('LongCursorChipUrlWrapsAtMaxWidth', async function() {
    // The part of the URL after '?' has no line break point and is wider than
    // the 200px chip, so the URL fits only if overflow-wrap on .chip-text
    // breaks it inside a word.
    testRemote.setCursorChip(
        'amazon.com/s?k=mens+waterproof+hiking+shoes&crid=2M3XYZABCDEF');
    await microtasksFinished();
    const chip = page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!chip);
    assertEquals(200, chip.getBoundingClientRect().width);
    const chipText = chip.querySelector<HTMLElement>('.chip-text');
    assertTrue(!!chipText);
    assertTrue(chipText.scrollWidth <= chipText.clientWidth);
  });

  test('LongChipTextStopsAtTwoLines', async function() {
    // Before the first move, both #cursorChip and #dockedChip render the text.
    testRemote.setCursorChip(OVER_TWO_LINES_CHIP_TEXT);
    await microtasksFinished();

    for (const selector of ['#cursorChip', '#dockedChip']) {
      const chip = page.shadowRoot.querySelector<HTMLElement>(selector);
      assertTrue(!!chip, selector);
      // 4px top padding, 2 lines of 18px, and 4px bottom padding.
      assertEquals(44, chip.getBoundingClientRect().height, selector);
      const chipText = chip.querySelector<HTMLElement>('.chip-text');
      assertTrue(!!chipText, selector);
      // Unpadded span clips at 2 lines (36px), keeping line 3 out of padding.
      assertEquals(36, chipText.getBoundingClientRect().height, selector);
      assertEquals(
          'hidden',
          (chipText.computedStyleMap().get('overflow-y') as CSSKeywordValue)
              .value,
          selector);
      assertTrue(chipText.scrollHeight > chipText.clientHeight, selector);
    }
  });

  test('CursorChipMovesLeftOfCursorNearRightEdge', async function() {
    setInnerWidth(1000);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();

    // 900px + 32px offset + 200px chip passes the 1000px right edge. Check the
    // side before transitionend fires, because the chip moves left when the
    // glide starts.
    const movePromise = testRemote.moveCursorTo({x: 900, y: 100});
    await microtasksFinished();
    assertCursorChipSide('left');
    page.$.magicCursor.dispatchEvent(new Event('transitionend'));
    await movePromise;

    await moveCursorAndWait(100, 100);
    assertCursorChipSide('right');
  });

  test('CursorChipMovesLeftOfCursorWhenLongerTextOverflows', async function() {
    setInnerWidth(1000);
    await moveCursorAndWait(800, 100);
    testRemote.setCursorChip('Searching');
    await microtasksFinished();
    assertCursorChipSide('right');

    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    assertCursorChipSide('left');
  });

  test('CursorChipStaysRightOfCursorWhenLeftHasLessRoom', async function() {
    // The chip overflows the 300px overlay on both sides, and the right side of
    // the cursor has more room: 168px versus 92px on the left.
    setInnerWidth(300);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    await moveCursorAndWait(100, 100);
    assertCursorChipSide('right');
  });

  test('CursorChipMovesLeftOfCursorWhenLeftHasMoreRoom', async function() {
    // The cursor at 210px is left of the middle of the 430px overlay. The chip
    // right of the cursor would span 242-442px and pass the right edge, but
    // the chip left of the cursor spans 2-202px and fits.
    setInnerWidth(430);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    await moveCursorAndWait(210, 100);
    assertCursorChipSide('left');
  });

  test('CursorChipMovesLeftOfCursorAfterResize', async function() {
    setInnerWidth(1000);
    await moveCursorAndWait(700, 100);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    assertCursorChipSide('right');

    // Opening the side panel narrows the overlay. The chip side updates when
    // the 250ms resize timer ends.
    const mockTimer = new MockTimer();
    mockTimer.install();
    setInnerWidth(800);
    window.dispatchEvent(new Event('resize'));
    mockTimer.tick(250);
    mockTimer.uninstall();
    await microtasksFinished();
    assertCursorChipSide('left');
  });

  test('CursorChipMovesAboveCursorNearBottomEdge', async function() {
    setInnerHeight(600);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();

    // The chip below the cursor at 580px passes the 600px bottom edge.
    await moveCursorAndWait(100, 580);
    assertCursorChipVerticalSide('above');

    await moveCursorAndWait(100, 100);
    assertCursorChipVerticalSide('below');
  });

  test('CursorChipMovesAboveCursorWhenLongerTextOverflows', async function() {
    setInnerHeight(600);
    testRemote.setCursorChip('Searching');
    await microtasksFinished();
    const chip = page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!chip);
    // The one-line chip starts 4px above the cursor top, so it ends at the
    // 600px bottom edge and still fits without the above-cursor flip.
    await moveCursorAndWait(100, 600 - chip.offsetHeight + 4);
    assertCursorChipVerticalSide('below');

    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    assertCursorChipVerticalSide('above');
  });

  test('CursorChipStaysBelowCursorWhenAboveHasLessRoom', async function() {
    // The chip passes the bottom of the 20px overlay. The cursor is in the top
    // half, so there is more room below.
    setInnerHeight(20);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    await moveCursorAndWait(100, 5);
    assertCursorChipVerticalSide('below');
  });

  test('CursorChipMovesAboveCursorAfterResize', async function() {
    setInnerHeight(600);
    await moveCursorAndWait(100, 500);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    assertCursorChipVerticalSide('below');

    // A shorter overlay moves the chip above the cursor when the 250ms resize
    // timer ends.
    const mockTimer = new MockTimer();
    mockTimer.install();
    setInnerHeight(520);
    window.dispatchEvent(new Event('resize'));
    mockTimer.tick(250);
    mockTimer.uninstall();
    await microtasksFinished();
    assertCursorChipVerticalSide('above');
  });

  test('CursorChipMovesAboveAndLeftNearBottomRightCorner', async function() {
    setInnerWidth(1000);
    setInnerHeight(600);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    await moveCursorAndWait(900, 580);
    assertCursorChipSide('left');
    assertCursorChipVerticalSide('above');

    // The next move starts with the chip already flipped. The chip stays
    // flipped only if the overlay measures it in its default place.
    await moveCursorAndWait(890, 590);
    assertCursorChipSide('left');
    assertCursorChipVerticalSide('above');

    // ActorUiStateManager can clear the chip text between acts, for example on
    // a pause, so the next text creates a new #cursorChip node next to the
    // parked cursor.
    testRemote.setCursorChip('');
    await microtasksFinished();
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    assertCursorChipSide('left');
    assertCursorChipVerticalSide('above');
  });

  test('ResizeHidesCursorChip', async function() {
    await moveCursorAndWait(100, 100);
    testRemote.setCursorChip('Searching');
    await microtasksFinished();
    const cursorChip =
        page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!cursorChip);
    assertEquals(
        'visible',
        (cursorChip.computedStyleMap().get('visibility') as CSSKeywordValue)
            .value);

    window.dispatchEvent(new Event('resize'));
    assertEquals(
        'hidden',
        (cursorChip.computedStyleMap().get('visibility') as CSSKeywordValue)
            .value);
  });

  test('DockedChipShowsTextBeforeFirstMove', async function() {
    testRemote.setCursorChip('Navigating');
    await microtasksFinished();
    const dockedChip =
        page.shadowRoot.querySelector<HTMLElement>('#dockedChip');
    assertTrue(!!dockedChip);
    assertEquals('Navigating', dockedChip.textContent.trim());
    // Finish the fade-in, which starts #dockedChip at opacity 0.
    dockedChip.getAnimations().forEach(animation => animation.finish());
    // opacityProperty makes checkVisibility() return false if an ancestor has
    // opacity 0, as #magicCursor has before the first move.
    assertTrue(dockedChip.checkVisibility(
        {opacityProperty: true, visibilityProperty: true}));
    const chipRect = dockedChip.getBoundingClientRect();
    assertEquals(16, Math.round(chipRect.top));
    assertEquals(
        document.documentElement.clientWidth - 16, Math.round(chipRect.right));

    // #cursorChip holds the same text inside #magicCursor, which stays at
    // opacity 0 until the first move.
    const cursorChip =
        page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!cursorChip);
    assertFalse(cursorChip.checkVisibility({opacityProperty: true}));
  });

  function assertDockedChipFadesIn() {
    const dockedChip =
        page.shadowRoot.querySelector<HTMLElement>('#dockedChip');
    assertTrue(!!dockedChip);
    const [fadeIn] = dockedChip.getAnimations();
    assertTrue(!!fadeIn);
    // The fade-in may already have advanced, and checkVisibility() treats any
    // opacity above 0 as visible, so seek to the start before checking.
    fadeIn.pause();
    fadeIn.currentTime = 0;
    assertFalse(dockedChip.checkVisibility({opacityProperty: true}));
    fadeIn.finish();
    assertTrue(dockedChip.checkVisibility({opacityProperty: true}));
  }

  test('DockedChipFadesInEachTimeItAppears', async function() {
    testRemote.setCursorChip('Navigating');
    await microtasksFinished();
    assertDockedChipFadesIn();

    // Clearing the text removes #dockedChip. The next text renders a new
    // #dockedChip, which fades in again.
    testRemote.setCursorChip('');
    await microtasksFinished();
    testRemote.setCursorChip('Searching');
    await microtasksFinished();
    assertDockedChipFadesIn();
  });

  test('DockedChipShowsAtTopLeftInRtl', async function() {
    document.documentElement.dir = 'rtl';
    testRemote.setCursorChip('Navigating');
    await microtasksFinished();
    const dockedChip =
        page.shadowRoot.querySelector<HTMLElement>('#dockedChip');
    assertTrue(!!dockedChip);
    const chipRect = dockedChip.getBoundingClientRect();
    assertEquals(16, Math.round(chipRect.top));
    assertEquals(16, Math.round(chipRect.left));
  });

  function getZIndex(selector: string): number {
    const element = page.shadowRoot.querySelector<HTMLElement>(selector);
    assertTrue(!!element);
    return (element.computedStyleMap().get('z-index') as CSSUnitValue).value;
  }

  test('DockedChipPaintsAboveBorder', async function() {
    testRemote.setCursorChip('Navigating');
    await microtasksFinished();
    const dockedChipZIndex = getZIndex('#dockedChip');
    assertTrue(dockedChipZIndex > getZIndex('#border-stroke'));
    assertTrue(dockedChipZIndex > getZIndex('#border-glow'));
  });

  test('LongDockedChipTextWrapsAtMaxWidth', async function() {
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    const dockedChip =
        page.shadowRoot.querySelector<HTMLElement>('#dockedChip');
    assertTrue(!!dockedChip);
    assertEquals(200, dockedChip.getBoundingClientRect().width);
    const chipText = dockedChip.querySelector<HTMLElement>('.chip-text');
    assertTrue(!!chipText);
    assertTrue(chipText.scrollWidth <= chipText.clientWidth);
  });

  test('LongDockedChipFitsNarrowOverlay', async function() {
    // Layout containment makes the host the containing block of the fixed
    // #dockedChip, so the 150px host acts as a narrow overlay.
    page.style.contain = 'layout';
    page.style.width = '150px';
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    const dockedChip =
        page.shadowRoot.querySelector<HTMLElement>('#dockedChip');
    assertTrue(!!dockedChip);
    const hostRect = page.getBoundingClientRect();
    const chipRect = dockedChip.getBoundingClientRect();
    assertEquals(Math.round(hostRect.left) + 16, Math.round(chipRect.left));
    assertEquals(Math.round(hostRect.right) - 16, Math.round(chipRect.right));
    const chipText = dockedChip.querySelector<HTMLElement>('.chip-text');
    assertTrue(!!chipText);
    assertTrue(chipText.scrollWidth <= chipText.clientWidth);
  });

  test('DockedChipHidesWhenTextClears', async function() {
    testRemote.setCursorChip('Navigating');
    await microtasksFinished();
    assertTrue(!!page.shadowRoot.querySelector('#dockedChip'));

    testRemote.setCursorChip('');
    await microtasksFinished();
    assertFalse(!!page.shadowRoot.querySelector('#dockedChip'));
  });

  function isFadeIn(animation: Animation): animation is CSSAnimation {
    return animation instanceof CSSAnimation &&
        animation.animationName === 'fade-in';
  }

  function getFadeIn(element: Element): CSSAnimation|undefined {
    return element.getAnimations().find(isFadeIn);
  }

  // Finishes running fade-in animations without affecting glide transitions.
  function finishFadeIns() {
    page.shadowRoot.getAnimations().filter(isFadeIn).forEach(
        animation => animation.finish());
  }

  function assertFadesIn(element: Element, durationMs: number) {
    const fadeIn = getFadeIn(element);
    assertTrue(!!fadeIn);
    assertEquals(durationMs, fadeIn.effect?.getTiming().duration);
    // Seek to the start in case the fade-in has already advanced.
    fadeIn.pause();
    fadeIn.currentTime = 0;
    assertEquals(
        0, (element.computedStyleMap().get('opacity') as CSSUnitValue).value);
    fadeIn.finish();
    assertEquals(
        1, (element.computedStyleMap().get('opacity') as CSSUnitValue).value);
  }

  test('DockedChipHidesAfterFirstMove', async function() {
    testRemote.setCursorChip('Navigating');
    await microtasksFinished();
    assertTrue(!!page.shadowRoot.querySelector('#dockedChip'));

    // Before transitionend fires, #dockedChip is hidden and #cursorChip has
    // the text but stays hidden until the glide ends.
    const movePromise = testRemote.moveCursorTo({x: 100, y: 500});
    await microtasksFinished();
    assertFalse(!!page.shadowRoot.querySelector('#dockedChip'));
    const cursorChip =
        page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!cursorChip);
    assertEquals('Navigating', cursorChip.textContent.trim());
    assertFalse(cursorChip.checkVisibility({visibilityProperty: true}));

    page.$.magicCursor.dispatchEvent(new Event('transitionend'));
    await movePromise;
    assertFalse(!!page.shadowRoot.querySelector('#dockedChip'));
    finishFadeIns();
    assertTrue(cursorChip.checkVisibility(
        {opacityProperty: true, visibilityProperty: true}));
  });

  test('MagicCursorFadesInOnFirstMove', async function() {
    // Use a long glide (675ms max) so transitionend does not fire before the
    // checks below.
    let moveResolved = false;
    const movePromise = testRemote.moveCursorTo({x: 100, y: 500}).then(() => {
      moveResolved = true;
    });
    await microtasksFinished();
    assertFadesIn(page.$.magicCursor, 200);
    // The move still waits for the transitionend of the glide.
    await microtasksFinished();
    assertFalse(moveResolved);

    page.$.magicCursor.dispatchEvent(new Event('transitionend'));
    await movePromise;

    // Later moves do not fade the cursor in again.
    const secondMovePromise = testRemote.moveCursorTo({x: 200, y: 200});
    await microtasksFinished();
    assertFalse(!!getFadeIn(page.$.magicCursor));
    page.$.magicCursor.dispatchEvent(new Event('transitionend'));
    await secondMovePromise;
  });

  test('CursorChipFadesInAfterFirstGlide', async function() {
    testRemote.setCursorChip('Navigating');
    await microtasksFinished();
    const movePromise = testRemote.moveCursorTo({x: 100, y: 500});
    await microtasksFinished();
    const cursorChip =
        page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!cursorChip);
    assertFalse(!!getFadeIn(cursorChip));

    page.$.magicCursor.dispatchEvent(new Event('transitionend'));
    await movePromise;
    assertFadesIn(cursorChip, 200);
  });

  test('CursorChipStaysVisibleOnLaterMoves', async function() {
    testRemote.setCursorChip('Navigating');
    await microtasksFinished();
    await moveCursorAndWait(100, 100);
    finishFadeIns();

    const movePromise = testRemote.moveCursorTo({x: 300, y: 300});
    await microtasksFinished();
    const cursorChip =
        page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!cursorChip);
    assertTrue(cursorChip.checkVisibility(
        {opacityProperty: true, visibilityProperty: true}));
    page.$.magicCursor.dispatchEvent(new Event('transitionend'));
    await movePromise;
    assertFalse(!!getFadeIn(cursorChip));

    // Clearing and re-setting chip text does not replay the fade-in.
    testRemote.setCursorChip('');
    await microtasksFinished();
    testRemote.setCursorChip('Searching');
    await microtasksFinished();
    const nextChip = page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!nextChip);
    assertTrue(nextChip.checkVisibility(
        {opacityProperty: true, visibilityProperty: true}));
    assertFalse(!!getFadeIn(nextChip));
  });

  test('CursorChipFadesInWhenSetWithNoGlideFirstMove', async function() {
    // ApplyOverlayState() sends SetCursorChip and MoveCursorTo on the same
    // Mojo pipe, so both handlers run before Lit renders #cursorChip.
    setReducedMotion(true);
    testRemote.setCursorChip('Navigating');
    await testRemote.moveCursorTo({x: 100, y: 100});
    await microtasksFinished();
    const cursorChip =
        page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!cursorChip);
    assertFadesIn(cursorChip, 200);
  });

  test(
      'CursorChipShowsWhenReducedMotionInterruptsFirstGlide', async function() {
        testRemote.setCursorChip('Navigating');
        await microtasksFinished();
        const firstMovePromise = testRemote.moveCursorTo({x: 100, y: 500});
        await microtasksFinished();
        const firstSignal = page.getMoveAbortSignal();
        assertTrue(!!firstSignal);
        assertFalse(firstSignal.aborted);
        const cursorChip =
            page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
        assertTrue(!!cursorChip);
        assertFalse(cursorChip.checkVisibility({visibilityProperty: true}));

        // Enabling reduced motion skips transitionend, so the second move must
        // abort the first glide listener and reveal #cursorChip itself.
        setReducedMotion(true);
        await testRemote.moveCursorTo({x: 200, y: 200});
        assertTrue(firstSignal.aborted);
        assertEquals(null, page.getMoveAbortSignal());
        await firstMovePromise;
        await microtasksFinished();
        assertFadesIn(cursorChip, 200);
        finishFadeIns();
        assertTrue(cursorChip.checkVisibility(
            {opacityProperty: true, visibilityProperty: true}));
      });

  test(
      'CursorImageTransitionEndDoesNotRevealCursorChipEarly', async function() {
        testRemote.setCursorChip('Navigating');
        await microtasksFinished();
        let moveResolved = false;
        const movePromise =
            testRemote.moveCursorTo({x: 100, y: 500}).then(() => {
              moveResolved = true;
            });
        await microtasksFinished();
        const cursorChip =
            page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
        assertTrue(!!cursorChip);

        // Window resize transitions #cursorImage's opacity, bubbling
        // transitionend to #magicCursor.
        page.$.cursorImage.dispatchEvent(
            new Event('transitionend', {bubbles: true}));
        await microtasksFinished();
        assertFalse(moveResolved);
        assertFalse(cursorChip.checkVisibility({visibilityProperty: true}));
        assertFalse(!!getFadeIn(cursorChip));

        page.$.magicCursor.dispatchEvent(new Event('transitionend'));
        await movePromise;
        assertTrue(moveResolved);
        assertFadesIn(cursorChip, 200);
      });

  test(
      'DuplicateMoveDuringFirstGlideDoesNotRevealCursorChipEarly',
      async function() {
        testRemote.setCursorChip('Navigating');
        await microtasksFinished();
        const movePromise = testRemote.moveCursorTo({x: 100, y: 500});
        await microtasksFinished();
        const firstSignal = page.getMoveAbortSignal();
        assertTrue(!!firstSignal);
        assertFalse(firstSignal.aborted);
        const cursorChip =
            page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
        assertTrue(!!cursorChip);

        // ApplyOverlayState() can re-send the same target during the first
        // glide; returning early must leave the active glide listener intact.
        await testRemote.moveCursorTo({x: 100, y: 500});
        await microtasksFinished();
        assertFalse(firstSignal.aborted);
        assertEquals(firstSignal, page.getMoveAbortSignal());
        assertFalse(cursorChip.checkVisibility({visibilityProperty: true}));
        assertFalse(!!getFadeIn(cursorChip));

        page.$.magicCursor.dispatchEvent(new Event('transitionend'));
        await movePromise;
        assertFalse(firstSignal.aborted);
        assertEquals(null, page.getMoveAbortSignal());
        assertFadesIn(cursorChip, 200);
      });

  test(
      'MoveCursorTo_AbortsPreviousGlideListenerWhenInterrupted',
      async function() {
        testRemote.setCursorChip('Navigating');
        await microtasksFinished();
        const firstMovePromise = testRemote.moveCursorTo({x: 100, y: 500});
        await microtasksFinished();
        const firstSignal = page.getMoveAbortSignal();
        assertTrue(!!firstSignal);
        assertFalse(firstSignal.aborted);
        const cursorChip =
            page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
        assertTrue(!!cursorChip);

        // Interrupt the in-flight glide with a move to a new target.
        const secondMovePromise = testRemote.moveCursorTo({x: 300, y: 200});
        await microtasksFinished();
        assertTrue(firstSignal.aborted);
        await firstMovePromise;
        const secondSignal = page.getMoveAbortSignal();
        assertTrue(!!secondSignal);
        assertTrue(secondSignal !== firstSignal);
        assertFalse(secondSignal.aborted);
        assertFalse(cursorChip.checkVisibility({visibilityProperty: true}));
        assertFalse(!!getFadeIn(cursorChip));

        page.$.magicCursor.dispatchEvent(new Event('transitionend'));
        await secondMovePromise;
        assertFalse(secondSignal.aborted);
        assertEquals(null, page.getMoveAbortSignal());
        assertFadesIn(cursorChip, 200);
      });

  test('MoveCursorTo_AbortsGlideListenerOnDisconnect', async function() {
    const movePromise = testRemote.moveCursorTo({x: 100, y: 500});
    await microtasksFinished();
    const signal = page.getMoveAbortSignal();
    assertTrue(!!signal);
    assertFalse(signal.aborted);

    page.remove();
    assertTrue(signal.aborted);
    assertEquals(null, page.getMoveAbortSignal());
    // The aborted glide ignores a transitionend that arrives after disconnect.
    page.$.magicCursor.dispatchEvent(new Event('transitionend'));
    assertTrue(page.$.magicCursor.classList.contains('entering'));
    await movePromise;
  });

  test('CursorChipDoesNotFadeInWhenSetAfterEmptyFirstMove', async function() {
    await moveCursorAndWait(100, 100);
    finishFadeIns();

    testRemote.setCursorChip('Searching');
    await microtasksFinished();
    const cursorChip =
        page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!cursorChip);
    assertTrue(cursorChip.checkVisibility(
        {opacityProperty: true, visibilityProperty: true}));
    assertFalse(!!getFadeIn(cursorChip));
  });

  test('CursorChipAndDockedChipUseThemedStyle', async function() {
    testRemote.setTheme({
      borderColor: {value: 0xFFFF0000},
      borderGlowColor: {value: 0xFF0000FF},
      scrimColors: [
        {value: 0xFF00FF00},
        {value: 0xFFFFFF00},
        {value: 0xFF00FFFF},
      ],
      magicCursorColor: {value: 0xFFFF00FF},
      chipBackgroundColor: {value: 0xFF0F5223},
      // Differs from the #fff CSS fallback, so the color checks below fail if
      // --actor-chip-foreground-color is not set.
      chipForegroundColor: {value: 0xFF1F1F1F},
    });
    // Before the first move, both #cursorChip and #dockedChip render the text.
    testRemote.setCursorChip('Navigating');
    await microtasksFinished();

    for (const selector of ['#cursorChip', '#dockedChip']) {
      const chip = page.shadowRoot.querySelector<HTMLElement>(selector);
      assertTrue(!!chip, selector);
      const styleMap = chip.computedStyleMap();
      assertEquals(
          'rgb(15, 82, 35)',
          (styleMap.get('background-color') as CSSStyleValue).toString(),
          selector);
      assertEquals(
          'rgb(31, 31, 31)',
          (styleMap.get('color') as CSSStyleValue).toString(), selector);
    }
  });

  test('LoadingState_TriggersAfterMoveAndDelay', async function() {
    const mockTimer = new MockTimer();
    mockTimer.install();
    const magicCursor = page.$.magicCursor;

    // Initialize the cursor with the first movement.
    await moveCursorAndWait(100, 100);

    // Verify that we aren't in the loading state yet.
    assertFalse(magicCursor.classList.contains('loading'));

    // Verify that we still aren't in the loading state yet after 100ms.
    mockTimer.tick(100);
    await page.updateComplete;
    assertFalse(magicCursor.classList.contains('loading'));

    // Wait another 150ms, total time is 250ms, which is greater than the 200ms
    // delay. Verify that we are now in the loading state.
    mockTimer.tick(150);
    await page.updateComplete;
    assertTrue(magicCursor.classList.contains('loading'));
    mockTimer.uninstall();
  });

  test('LoadingState_RemovedImmediatelyOnNewMove', async function() {
    const mockTimer = new MockTimer();
    mockTimer.install();
    const magicCursor = page.$.magicCursor;

    // Initialize the cursor with the first movement.
    await moveCursorAndWait(100, 100);
    mockTimer.tick(250);  // Wait for delay
    await page.updateComplete;
    assertTrue(magicCursor.classList.contains('loading'));

    // Move the cursor again.
    await moveCursorAndWait(200, 200);

    // Verify the loading class is removed immediately.
    assertFalse(magicCursor.classList.contains('loading'));
    mockTimer.uninstall();
  });

  test('LoadingState_DelayCancelledByInterruption', async function() {
    const mockTimer = new MockTimer();
    mockTimer.install();
    const magicCursor = page.$.magicCursor;

    // Initialize the cursor with the first movement.
    await moveCursorAndWait(100, 100);

    // Verify that we aren't in the loading state yet.
    mockTimer.tick(50);
    await page.updateComplete;
    assertFalse(magicCursor.classList.contains('loading'));

    // Trigger a click animation, which should kill the first loading timer.
    await testRemote.triggerClickAnimation();
    await flushTasks();

    // Wait another 200ms, total time would be 250ms. Verify that we are still
    // not in the loading state yet. This verifies that the first timer was
    // killed once the click animation was triggered.
    mockTimer.tick(200);
    await page.updateComplete;
    assertFalse(magicCursor.classList.contains('loading'));

    // Finish click animation
    page.$.cursorImage.dispatchEvent(new Event('animationend'));
    await flushTasks();

    // Wait 250ms, which should complete the new timer, verifying that we are in
    // the loading state.
    mockTimer.tick(250);
    await page.updateComplete;
    assertTrue(magicCursor.classList.contains('loading'));
    mockTimer.uninstall();
  });

  function setReducedMotion(enabled: boolean) {
    window.matchMedia = (query) => {
      return {
        matches: enabled && query === '(prefers-reduced-motion: reduce)',
        addListener: () => {},
        removeListener: () => {},
        addEventListener: () => {},
        removeEventListener: () => {},
      } as unknown as MediaQueryList;
    };
  }

  test('ReducedMotion_SpawnsAtTarget', async function() {
    setReducedMotion(true);
    await verifyInitialCursorMove(500, 500, 0, 0);
  });

  test('ReducedMotion_DockedChipHidesAfterFirstMove', async function() {
    setReducedMotion(true);
    testRemote.setCursorChip('Navigating');
    await microtasksFinished();
    assertTrue(!!page.shadowRoot.querySelector('#dockedChip'));

    // Reduced motion skips the glide, so #cursorChip reveals without
    // transitionend.
    await testRemote.moveCursorTo({x: 100, y: 100});
    await microtasksFinished();
    assertFalse(!!page.shadowRoot.querySelector('#dockedChip'));
    const cursorChip =
        page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!cursorChip);
    assertEquals('Navigating', cursorChip.textContent.trim());
    assertFadesIn(cursorChip, 200);
    finishFadeIns();
    assertTrue(cursorChip.checkVisibility(
        {opacityProperty: true, visibilityProperty: true}));
  });

  test('ReducedMotion_MoveCursor', async function() {
    const mockTimer = new MockTimer();
    mockTimer.install();
    setReducedMotion(true);
    const magicCursor = page.$.magicCursor;

    // Initialize cursor.
    await moveCursorAndWait(100, 100);

    // Trigger a second move.
    await moveCursorAndWait(800, 800);

    // Verify transition duration is 0ms.
    assertEquals('0ms', magicCursor.style.transitionDuration);
    assertEquals('translate(800px, 800px)', magicCursor.style.transform);

    // Verify that we don't enter loading state immediately after new cursor
    // location and after the 200ms delay.
    assertFalse(magicCursor.classList.contains('loading'));
    mockTimer.tick(250);
    await page.updateComplete;
    assertFalse(magicCursor.classList.contains('loading'));

    setReducedMotion(false);

    // Trigger a third move
    await moveCursorAndWait(100, 100);

    // Verify transition duration is restored (NOT 0ms).
    assertEquals('675ms', magicCursor.style.transitionDuration);
    assertEquals('translate(100px, 100px)', magicCursor.style.transform);

    // Verify loading state now appears after the delay.
    mockTimer.tick(250);
    await page.updateComplete;
    assertTrue(magicCursor.classList.contains('loading'));
    mockTimer.uninstall();
  });

  test('ReducedMotion_ClickAnimation', async function() {
    const mockTimer = new MockTimer();
    mockTimer.install();
    setReducedMotion(true);
    const magicCursor = page.$.magicCursor;

    // Initialize cursor.
    await moveCursorAndWait(100, 100);

    // Trigger Click.
    await testRemote.triggerClickAnimation();
    await flushTasks();

    // Verify click still occurs.
    assertTrue(magicCursor.classList.contains('clicking'));
    page.$.cursorImage.dispatchEvent(new Event('animationend'));
    await flushTasks();
    assertFalse(magicCursor.classList.contains('clicking'));

    // Verify that we don't enter loading state immediately after new cursor
    // location and after the 200ms delay.
    assertFalse(magicCursor.classList.contains('loading'));
    mockTimer.tick(250);
    await page.updateComplete;
    assertFalse(magicCursor.classList.contains('loading'));
    mockTimer.uninstall();
  });

  test('ResizeIgnoredWhenCursorUninitialized', async function() {
    assertFalse(page.classList.contains('is-resizing'));
    window.dispatchEvent(new Event('resize'));
    await microtasksFinished();
    assertFalse(page.classList.contains('is-resizing'));
  });

  test('ResizeHidesCursorAndRestoresAfterDelay', async function() {
    const mockTimer = new MockTimer();
    mockTimer.install();
    // Initialize the cursor
    await moveCursorAndWait(100, 100);
    assertFalse(page.classList.contains('is-resizing'));

    window.dispatchEvent(new Event('resize'));
    await page.updateComplete;

    assertTrue(page.classList.contains('is-resizing'));
    mockTimer.tick(100);
    await page.updateComplete;
    assertTrue(page.classList.contains('is-resizing'));
    // Wait another 160ms (100 + 160 > 250ms)
    mockTimer.tick(160);
    await page.updateComplete;

    assertFalse(page.classList.contains('is-resizing'));
    mockTimer.uninstall();
  });

  test('ContinuousResizeKeepsCursorHidden', async function() {
    const mockTimer = new MockTimer();
    mockTimer.install();
    // Initialize the cursor
    await moveCursorAndWait(100, 100);
    assertFalse(page.classList.contains('is-resizing'));

    window.dispatchEvent(new Event('resize'));
    await page.updateComplete;
    assertTrue(page.classList.contains('is-resizing'));

    mockTimer.tick(150);
    await page.updateComplete;
    window.dispatchEvent(new Event('resize'));
    await page.updateComplete;
    assertTrue(page.classList.contains('is-resizing'));

    mockTimer.tick(150);
    await page.updateComplete;
    assertTrue(page.classList.contains('is-resizing'));

    // Wait past the final 250ms timer (150ms + 110ms = 260ms)
    mockTimer.tick(110);
    await page.updateComplete;
    assertFalse(page.classList.contains('is-resizing'));
    mockTimer.uninstall();
  });
});
