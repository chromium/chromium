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

// Long enough to reach the 240px max width of #cursorChip and #dockedChip.
const LONG_CHIP_TEXT =
    'Scrolling down to view more product details on the page';

// Long enough to wrap to more than 2 lines at the 240px max width.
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

  let defaultMagicCursorSpeed: number;
  let defaultMagicCursorMinDurationMs: number;
  let defaultMagicCursorMaxDurationMs: number;

  suiteSetup(function() {
    defaultMagicCursorSpeed = Number(loadTimeData.getValue('magicCursorSpeed'));
    defaultMagicCursorMinDurationMs =
        loadTimeData.getInteger('magicCursorMinDurationMs');
    defaultMagicCursorMaxDurationMs =
        loadTimeData.getInteger('magicCursorMaxDurationMs');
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

  function getCursorChip(): HTMLElement {
    const cursorChip =
        page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!cursorChip);
    return cursorChip;
  }

  function getCursorImageOpacity(): number {
    page.$.cursorImage.getAnimations()
        .filter(
            (a):
                a is CSSTransition => {
                  return a instanceof CSSTransition &&
                      a.transitionProperty === 'opacity';
                })
        .forEach(a => a.finish());
    return (page.$.cursorImage.computedStyleMap().get('opacity') as
            CSSUnitValue)
        .value;
  }

  function getChipVisibility(selector: string = '#cursorChip'): string {
    const chip = page.shadowRoot.querySelector<HTMLElement>(selector);
    assertTrue(!!chip);
    return (chip.computedStyleMap().get('visibility') as CSSKeywordValue).value;
  }

  // #cursorChip is a child of #magicCursor, so a running cursor glide moves
  // them together and keeps their relative position. The 24px #magicCursor box
  // is used because the click animation scales #cursorImage. The chip keeps an
  // 8px gap from the cursor on either side.
  function assertCursorChipSide(side: 'left'|'right') {
    const chipRect = getCursorChip().getBoundingClientRect();
    const cursorRect = page.$.magicCursor.getBoundingClientRect();
    if (side === 'left') {
      assertEquals(8, Math.round(cursorRect.left - chipRect.right));
    } else {
      assertEquals(8, Math.round(chipRect.left - cursorRect.right));
    }
  }

  // Uses the #magicCursor box because the loading animation moves
  // #cursorImage up and down.
  function assertCursorChipCentered() {
    const chipRect = getCursorChip().getBoundingClientRect();
    const cursorRect = page.$.magicCursor.getBoundingClientRect();
    assertTrue(
        Math.abs(
            (chipRect.top + chipRect.height / 2) -
            (cursorRect.top + cursorRect.height / 2)) <= 1);
  }

  // Checks that the top of #cursorChip lands at expectedTop once #magicCursor
  // reaches targetY.
  function assertCursorChipTop(targetY: number, expectedTop: number) {
    assertEquals(expectedTop, Math.round(targetY + getCursorChip().offsetTop));
  }

  // Checks that the bottom of #cursorChip lands at expectedBottom once
  // #magicCursor reaches targetY.
  function assertCursorChipBottom(targetY: number, expectedBottom: number) {
    const cursorChip = getCursorChip();
    assertEquals(
        expectedBottom,
        Math.round(targetY + cursorChip.offsetTop + cursorChip.offsetHeight));
  }

  // Checks that #cursorChip sits 8px above or below #magicCursor and lands at
  // [expectedLeft, expectedRight] once #magicCursor reaches targetX.
  function assertCursorChipVertical(
      side: 'above'|'below', targetX: number, expectedLeft: number,
      expectedRight: number) {
    const cursorChip = getCursorChip();
    const chipRect = cursorChip.getBoundingClientRect();
    const cursorRect = page.$.magicCursor.getBoundingClientRect();
    const gap = side === 'below' ? chipRect.top - cursorRect.bottom :
                                   cursorRect.top - chipRect.bottom;
    assertEquals(8, Math.round(gap));
    assertEquals(expectedLeft, Math.round(targetX + cursorChip.offsetLeft));
    assertEquals(
        expectedRight,
        Math.round(targetX + cursorChip.offsetLeft + cursorChip.offsetWidth));
  }

  function assertCursorChipBelow(
      targetX: number, expectedLeft: number, expectedRight: number) {
    assertCursorChipVertical('below', targetX, expectedLeft, expectedRight);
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

  test('DefaultTimingValues', function() {
    assertFalse(loadTimeData.getBoolean('isMagicCursorChipEnabled'));
    assertEquals(1.5, defaultMagicCursorSpeed);
    assertEquals(50, defaultMagicCursorMinDurationMs);
    assertEquals(300, defaultMagicCursorMaxDurationMs);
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
    assertTrue(shortChipRect.width < 240);

    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    const longChip = page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!longChip);
    const longChipRect = longChip.getBoundingClientRect();
    assertEquals(240, longChipRect.width);
    assertTrue(longChipRect.height > shortChipRect.height);
  });

  test('LongCursorChipUrlWrapsAtMaxWidth', async function() {
    // The part of the URL after '?' has no line break point and is wider than
    // the 240px chip, so the URL fits only if overflow-wrap on .chip-text
    // breaks it inside a word.
    testRemote.setCursorChip(
        'amazon.com/s?k=mens+waterproof+hiking+shoes&crid=2M3XYZABCDEF');
    await microtasksFinished();
    const chip = page.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    assertTrue(!!chip);
    assertEquals(240, chip.getBoundingClientRect().width);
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
      // 8px top padding, 2 lines of 18px, and 8px bottom padding.
      assertEquals(52, chip.getBoundingClientRect().height, selector);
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

  function assertChipLayout(
      chip: HTMLElement, blockPx: number, inlinePx: number, heightPx: number,
      label: string) {
    const style = chip.computedStyleMap();
    assertEquals(
        blockPx, (style.get('padding-top') as CSSUnitValue).value, label);
    assertEquals(
        blockPx, (style.get('padding-bottom') as CSSUnitValue).value, label);
    assertEquals(
        inlinePx, (style.get('padding-left') as CSSUnitValue).value, label);
    assertEquals(
        inlinePx, (style.get('padding-right') as CSSUnitValue).value, label);
    assertEquals(heightPx, chip.getBoundingClientRect().height, label);
  }

  function assertSingleLineChipLayout(chip: HTMLElement, label: string) {
    assertChipLayout(chip, 4, 12, 26, label);
  }

  function assertMultilineChipLayout(chip: HTMLElement, label: string) {
    assertChipLayout(chip, 8, 20, 52, label);
  }

  test('SingleLineAndMultilineChipPadding', async function() {
    // Before the first move, both #cursorChip and #dockedChip render the text.
    testRemote.setCursorChip('Searching compatibility table');
    await microtasksFinished();
    for (const selector of ['#cursorChip', '#dockedChip']) {
      const chip = page.shadowRoot.querySelector<HTMLElement>(selector);
      assertTrue(!!chip, selector);
      assertSingleLineChipLayout(chip, `${selector} 1-line`);
      assertTrue(chip.getBoundingClientRect().width < 240, selector);
    }

    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    for (const selector of ['#cursorChip', '#dockedChip']) {
      const chip = page.shadowRoot.querySelector<HTMLElement>(selector);
      assertTrue(!!chip, selector);
      assertMultilineChipLayout(chip, `${selector} 2-line`);
      assertEquals(240, chip.getBoundingClientRect().width, selector);
    }

    // Switching back to 1-line text restores compact padding on both chips.
    testRemote.setCursorChip('Searching compatibility table');
    await microtasksFinished();
    for (const selector of ['#cursorChip', '#dockedChip']) {
      const chip = page.shadowRoot.querySelector<HTMLElement>(selector);
      assertTrue(!!chip, selector);
      assertSingleLineChipLayout(chip, `${selector} restored 1-line`);
    }
  });

  test('BorderlineSingleLineChipClearsMultilinePadding', async function() {
    // Find a 1-line label that makes the chip over 224px wide (up to 240px).
    // The label fits with 12px inline padding, but wraps with 20px padding.
    let borderlineText = 'a'.repeat(24);
    for (let i = 0; i < 30; i++) {
      testRemote.setCursorChip(borderlineText);
      await microtasksFinished();
      const width = getCursorChip().getBoundingClientRect().width;
      if (width > 224) {
        break;
      }
      borderlineText += 'a';
    }
    const rect = getCursorChip().getBoundingClientRect();
    assertTrue(rect.width > 224 && rect.width <= 240);
    assertEquals(26, rect.height);

    // Enter multiline padding first, then switch back to the borderline label.
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    for (const selector of ['#cursorChip', '#dockedChip']) {
      const chip = page.shadowRoot.querySelector<HTMLElement>(selector);
      assertTrue(!!chip, selector);
      assertMultilineChipLayout(chip, `${selector} multiline`);
    }

    testRemote.setCursorChip(borderlineText);
    await microtasksFinished();
    for (const selector of ['#cursorChip', '#dockedChip']) {
      const chip = page.shadowRoot.querySelector<HTMLElement>(selector);
      assertTrue(!!chip, selector);
      assertSingleLineChipLayout(chip, `${selector} borderline 1-line`);
    }
  });

  test('DockedChipPaddingUpdatesOnNarrowOverlayResize', async function() {
    // Set layout containment on page so page.style.width sizes #dockedChip.
    page.style.contain = 'layout';
    page.style.width = '300px';
    setInnerWidth(300);
    setInnerHeight(600);
    testRemote.setCursorChip('Searching compatibility table');
    await microtasksFinished();
    const dockedChip =
        page.shadowRoot.querySelector<HTMLElement>('#dockedChip');
    assertTrue(!!dockedChip);
    assertSingleLineChipLayout(dockedChip, 'docked wide');
    const wideWidth = dockedChip.getBoundingClientRect().width;
    assertTrue(wideWidth + 4 <= 240);

    page.style.width = '150px';
    setInnerWidth(150);
    window.dispatchEvent(new Event('resize'));
    assertMultilineChipLayout(dockedChip, 'docked narrow');

    // Widen to 1-line width + 4px (plus 32px docked margins). The label fits
    // with 12px inline padding, but still wraps under 20px multiline padding.
    const borderlineWidth = Math.ceil(wideWidth) + 32 + 4;
    page.style.width = `${borderlineWidth}px`;
    setInnerWidth(borderlineWidth);
    window.dispatchEvent(new Event('resize'));
    assertSingleLineChipLayout(dockedChip, 'docked borderline');
  });

  test('CursorChipPaddingUpdatesOnNarrowOverlayResize', async function() {
    setInnerWidth(1000);
    setInnerHeight(600);
    testRemote.setCursorChip('Searching compatibility table');
    await microtasksFinished();
    await moveCursorAndWait(10, 100);
    const cursorChip = getCursorChip();
    assertSingleLineChipLayout(cursorChip, 'cursor wide');
    const wideWidth = cursorChip.getBoundingClientRect().width;
    assertTrue(wideWidth + 4 <= 240);

    setInnerWidth(150);
    window.dispatchEvent(new Event('resize'));
    assertMultilineChipLayout(cursorChip, 'cursor narrow');

    // Widen to 1-line width + 4px (plus 12px edge margins). The label fits
    // with 12px inline padding, but still wraps under 20px multiline padding.
    const borderlineWidth = Math.ceil(wideWidth) + 12 + 4;
    setInnerWidth(borderlineWidth);
    window.dispatchEvent(new Event('resize'));
    assertSingleLineChipLayout(cursorChip, 'cursor borderline');
  });

  test('CursorChipMovesBelowCursorNearRightEdge', async function() {
    setInnerWidth(1000);
    setInnerHeight(600);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    const chip = getCursorChip();
    // The last cursor position where the chip right of the cursor keeps the 6px
    // right edge margin.
    const breakEvenX = 1000 - 6 - chip.offsetLeft - chip.offsetWidth;

    await moveCursorAndWait(breakEvenX, 100);
    assertCursorChipSide('right');
    assertCursorChipCentered();

    // One pixel further right enters the 6px right margin. Check before
    // transitionend fires, because the chip moves below when the glide starts.
    const movePromise = testRemote.moveCursorTo({x: breakEvenX + 1, y: 100});
    await microtasksFinished();
    assertCursorChipBelow(breakEvenX + 1, 754, 994);
    page.$.magicCursor.dispatchEvent(new Event('transitionend'));
    await movePromise;

    await moveCursorAndWait(950, 100);
    assertCursorChipBelow(950, 754, 994);

    await moveCursorAndWait(100, 100);
    assertCursorChipSide('right');
    assertCursorChipCentered();
  });

  test('CursorChipMeasuresFromRoundedCursorPosition', async function() {
    Object.defineProperty(window, 'devicePixelRatio', {
      writable: true,
      configurable: true,
      value: 3,
    });
    setInnerWidth(1000);
    setInnerHeight(600);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    const chip = getCursorChip();
    const breakEvenX = 1000 - 6 - chip.offsetLeft - chip.offsetWidth;

    // At 3x DPR, +1/3px rounds down to breakEvenX (fits beside the cursor) and
    // +2/3px rounds up to breakEvenX + 1 (enters the 6px right margin).
    await moveCursorAndWait(3 * breakEvenX + 1, 300);
    assertCursorChipSide('right');
    assertCursorChipCentered();

    await moveCursorAndWait(3 * breakEvenX + 2, 300);
    assertCursorChipBelow(breakEvenX + 1, 754, 994);
  });

  test('CursorChipMovesBelowCursorWhenLongerTextOverflows', async function() {
    setInnerWidth(1000);
    setInnerHeight(600);
    await moveCursorAndWait(800, 100);
    testRemote.setCursorChip('Searching');
    await microtasksFinished();
    assertCursorChipSide('right');
    assertCursorChipCentered();

    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    assertCursorChipBelow(800, 754, 994);
  });

  test('CursorChipMovesBelowAndClampsInNarrowOverlay', async function() {
    setInnerWidth(300);
    setInnerHeight(600);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    await moveCursorAndWait(100, 100);
    assertCursorChipBelow(100, 54, 294);
    assertEquals('visible', getChipVisibility());

    // When the overlay is narrower than 252px (240px chip + 12px horizontal
    // margins), cap the chip width so it fits inside the 6px margins.
    setInnerWidth(150);
    await moveCursorAndWait(100, 120);
    assertCursorChipBelow(100, 6, 144);
    assertEquals('visible', getChipVisibility());

    // Growing the overlay back clears the narrow max-width cap.
    setInnerWidth(300);
    window.dispatchEvent(new Event('resize'));
    assertCursorChipBelow(100, 54, 294);
  });

  test('CursorChipMovesBelowCursorAfterResize', async function() {
    setInnerWidth(1000);
    setInnerHeight(600);
    await moveCursorAndWait(700, 100);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    assertCursorChipSide('right');
    assertCursorChipCentered();

    // Opening the side panel narrows the overlay while keeping the cursor
    // clear of the border, so the chip repositions immediately on resize.
    setInnerWidth(800);
    window.dispatchEvent(new Event('resize'));
    assertCursorChipBelow(700, 554, 794);
    assertEquals('visible', getChipVisibility());
  });

  test('CursorChipMovesLeftOfCursorNearBottomRightCorner', async function() {
    setInnerWidth(1000);
    setInnerHeight(600);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    const breakEvenY = 600 - 6 - 32 - getCursorChip().offsetHeight;

    await moveCursorAndWait(900, breakEvenY);
    assertCursorChipBelow(900, 754, 994);

    // One pixel lower, below-cursor enters the 6px bottom margin while beside
    // the cursor still fits vertically, so the chip falls back to left of
    // cursor, vertically centered.
    await moveCursorAndWait(900, breakEvenY + 1);
    assertCursorChipSide('left');
    assertCursorChipCentered();
  });

  test('CursorChipMovesLeftOfCursorWhenLeftHasMoreRoom', async function() {
    // Near the bottom, the chip does not fit below the cursor. The cursor at
    // 254px is left of the middle of the 510px overlay, but the chip right of
    // the cursor would span 286-526px and enter the 6px right margin, while
    // the chip left of the cursor spans 6-246px and fits.
    setInnerWidth(510);
    setInnerHeight(600);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    await moveCursorAndWait(254, 580);
    assertCursorChipSide('left');
    assertCursorChipBottom(580, 594);
  });

  test(
      'CursorChipMovesAboveCursorNearBottomWhenNeitherSideFits',
      async function() {
        setInnerWidth(300);
        setInnerHeight(600);
        testRemote.setCursorChip(LONG_CHIP_TEXT);
        await microtasksFinished();

        // Near the bottom of a 300px overlay, right (132-372), below
        // (612-664), and left (-148-92) all overflow the 6px margins, so the
        // chip moves 8px above the cursor and aligns inside the right margin.
        await moveCursorAndWait(100, 580);
        assertCursorChipVertical('above', 100, 54, 294);
        assertEquals('visible', getChipVisibility());

        // Widening and moving away from the bottom clears above-cursor.
        setInnerWidth(1000);
        await moveCursorAndWait(100, 100);
        assertCursorChipSide('right');
        assertCursorChipCentered();
      });

  test(
      'CursorChipFallsBackToRoomierSideWhenAboveAndBelowOverflow',
      async function() {
        setInnerWidth(300);
        setInnerHeight(80);
        testRemote.setCursorChip(LONG_CHIP_TEXT);
        await microtasksFinished();

        // In a 300x80 overlay, below (72-124) and above (-20-32) both overflow
        // the 6px margin, so the chip chooses the horizontal side with less
        // overflow and stays visible if that side clears the 3px border.
        await moveCursorAndWait(252, 40);
        assertCursorChipSide('left');
        assertEquals('visible', getChipVisibility());

        await moveCursorAndWait(25, 40);
        assertCursorChipSide('right');
        assertEquals('visible', getChipVisibility());
      });

  test('CursorChipClampsNearBottomEdge', async function() {
    setInnerWidth(1000);
    setInnerHeight(600);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    // Measure the centered chip away from the top and bottom edge margins.
    await moveCursorAndWait(100, 100);
    const chip = getCursorChip();
    const breakEvenY = 600 - 6 - chip.offsetTop - chip.offsetHeight;

    await moveCursorAndWait(100, breakEvenY);
    assertCursorChipSide('right');
    assertCursorChipCentered();

    await moveCursorAndWait(100, breakEvenY + 1);
    assertCursorChipSide('right');
    assertCursorChipBottom(breakEvenY + 1, 594);

    await moveCursorAndWait(100, 598);
    assertCursorChipBottom(598, 594);

    await moveCursorAndWait(100, 100);
    assertCursorChipCentered();
  });

  test('CursorChipClampsNearTopEdge', async function() {
    setInnerWidth(1000);
    setInnerHeight(600);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    // Measure the centered chip away from the top and bottom edge margins. The
    // chip is taller than the 24px cursor, so it starts above the cursor top.
    await moveCursorAndWait(100, 100);
    const chip = getCursorChip();
    assertTrue(chip.offsetTop < 0);
    const breakEvenY = 6 - chip.offsetTop;

    await moveCursorAndWait(100, breakEvenY);
    assertCursorChipSide('right');
    assertCursorChipCentered();

    await moveCursorAndWait(100, breakEvenY - 1);
    assertCursorChipSide('right');
    assertCursorChipTop(breakEvenY - 1, 6);

    await moveCursorAndWait(100, 0);
    assertCursorChipTop(0, 6);
  });

  test('CursorChipClampsNearBottomWhenLongerTextOverflows', async function() {
    setInnerWidth(1000);
    setInnerHeight(600);
    testRemote.setCursorChip('Searching');
    await microtasksFinished();
    // Measure the centered chip away from the top and bottom edge margins.
    await moveCursorAndWait(100, 100);
    const chip = getCursorChip();
    const breakEvenY = 600 - 6 - chip.offsetTop - chip.offsetHeight;
    await moveCursorAndWait(100, breakEvenY);
    assertCursorChipCentered();

    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    assertCursorChipSide('right');
    assertCursorChipBottom(breakEvenY, 594);
  });

  test('CursorChipClampsToTopInShortOverlay', async function() {
    setInnerWidth(1000);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    const chipHeight = getCursorChip().offsetHeight;

    // When the overlay fits the chip and the 6px bottom margin but not both
    // margins, the bottom margin wins.
    setInnerHeight(chipHeight + 9);
    await moveCursorAndWait(100, 0);
    assertCursorChipSide('right');
    assertCursorChipTop(0, 3);
    assertCursorChipBottom(0, chipHeight + 3);
    assertEquals('visible', getChipVisibility());

    // Exact 3px top and bottom border clearance still keeps the chip visible.
    setInnerHeight(chipHeight + 6);
    await moveCursorAndWait(100, 5);
    assertCursorChipSide('right');
    assertCursorChipTop(5, 3);
    assertEquals('visible', getChipVisibility());

    // One pixel shorter cannot clear both 3px borders, so the chip hides
    // instead of being cut off, and restores when the overlay grows back.
    setInnerHeight(chipHeight + 5);
    window.dispatchEvent(new Event('resize'));
    assertEquals(1, getCursorImageOpacity());
    assertEquals('hidden', getChipVisibility());

    setInnerHeight(chipHeight + 6);
    window.dispatchEvent(new Event('resize'));
    assertEquals('visible', getChipVisibility());
  });

  test(
      'CursorChipHidesWhenOverlayTooSmallAndRestoresOnResize',
      async function() {
        setInnerWidth(24);
        setInnerHeight(600);
        testRemote.setCursorChip(LONG_CHIP_TEXT);
        await microtasksFinished();

        // At 24px wide, the 40px-padded multiline chip crosses the 3px border,
        // so the chip hides while the cursor stays visible after a move.
        await moveCursorAndWait(3, 100);
        assertEquals(1, getCursorImageOpacity());
        assertEquals('hidden', getChipVisibility());

        setInnerWidth(150);
        window.dispatchEvent(new Event('resize'));
        assertEquals('visible', getChipVisibility());

        // In a 300x80 overlay at (100, 40), all four placements miss the 6px
        // margins. The right fallback (132-372) crosses the 3px border at 297,
        // so the chip hides until height grows to 200.
        setInnerWidth(300);
        setInnerHeight(80);
        await moveCursorAndWait(100, 40);
        assertEquals(1, getCursorImageOpacity());
        assertEquals('hidden', getChipVisibility());

        setInnerHeight(200);
        window.dispatchEvent(new Event('resize'));
        assertEquals('visible', getChipVisibility());
        assertCursorChipBelow(100, 54, 294);
      });

  test(
      'DockedChipHidesWhenTouchingBorderAndRestoresOnResize', async function() {
        testRemote.setCursorChip(LONG_CHIP_TEXT);
        await microtasksFinished();
        const dockedChip =
            page.shadowRoot.querySelector<HTMLElement>('#dockedChip');
        assertTrue(!!dockedChip);
        const minHeight = dockedChip.offsetTop + dockedChip.offsetHeight + 3;

        setInnerHeight(minHeight);
        window.dispatchEvent(new Event('resize'));
        assertEquals('visible', getChipVisibility('#dockedChip'));

        setInnerHeight(minHeight - 1);
        window.dispatchEvent(new Event('resize'));
        assertEquals('hidden', getChipVisibility('#dockedChip'));

        setInnerHeight(minHeight);
        window.dispatchEvent(new Event('resize'));
        assertEquals('visible', getChipVisibility('#dockedChip'));

        // Updating chip text re-evaluates clipping without waiting for a
        // resize: 2-line text hides #dockedChip and 1-line text restores it.
        setInnerHeight(minHeight - 1);
        testRemote.setCursorChip('');
        await microtasksFinished();
        testRemote.setCursorChip(LONG_CHIP_TEXT);
        await microtasksFinished();
        assertEquals('hidden', getChipVisibility('#dockedChip'));

        testRemote.setCursorChip('Searching');
        await microtasksFinished();
        assertEquals('visible', getChipVisibility('#dockedChip'));

        // Layout containment makes the host #dockedChip's containing block
        // (host width drives CSS layout; setInnerWidth() drives the border
        // check). At 59px, the 40px multiline chip clears the 3px border in LTR
        // (left=3) and RTL (right=56); at 58px it touches the border and hides.
        setInnerHeight(600);
        page.style.contain = 'layout';
        page.style.width = '59px';
        setInnerWidth(59);
        window.dispatchEvent(new Event('resize'));
        assertEquals('visible', getChipVisibility('#dockedChip'));

        page.style.width = '58px';
        setInnerWidth(58);
        window.dispatchEvent(new Event('resize'));
        assertEquals('hidden', getChipVisibility('#dockedChip'));

        page.style.width = '59px';
        setInnerWidth(59);
        window.dispatchEvent(new Event('resize'));
        assertEquals('visible', getChipVisibility('#dockedChip'));

        document.documentElement.dir = 'rtl';
        window.dispatchEvent(new Event('resize'));
        assertEquals('visible', getChipVisibility('#dockedChip'));

        page.style.width = '58px';
        setInnerWidth(58);
        window.dispatchEvent(new Event('resize'));
        assertEquals('hidden', getChipVisibility('#dockedChip'));

        page.style.width = '59px';
        setInnerWidth(59);
        window.dispatchEvent(new Event('resize'));
        assertEquals('visible', getChipVisibility('#dockedChip'));
      });

  test('CursorChipClampsNearBottomAfterResize', async function() {
    setInnerWidth(1000);
    setInnerHeight(600);
    await moveCursorAndWait(100, 500);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    assertCursorChipCentered();

    // Shrink height while keeping the 24px cursor clear of the 3px bottom
    // border; the chip clamps 6px above the bottom edge on resize.
    setInnerHeight(530);
    window.dispatchEvent(new Event('resize'));
    assertCursorChipSide('right');
    assertCursorChipBottom(500, 524);
    assertEquals('visible', getChipVisibility());
  });

  test('CursorChipMovesLeftAndClampsNearBottomRightCorner', async function() {
    setInnerWidth(1000);
    setInnerHeight(600);
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    await moveCursorAndWait(900, 598);
    assertCursorChipSide('left');
    assertCursorChipBottom(598, 594);

    // The next move starts with the chip already flipped and clamped. Moving
    // up keeps the chip pinned 6px above the bottom edge only if the overlay
    // measures it in its default place.
    await moveCursorAndWait(890, 580);
    assertCursorChipSide('left');
    assertCursorChipBottom(580, 594);

    // ActorUiStateManager can clear the chip text between acts, for example on
    // a pause, so the next text creates a new #cursorChip node next to the
    // parked cursor.
    testRemote.setCursorChip('');
    await microtasksFinished();
    testRemote.setCursorChip(LONG_CHIP_TEXT);
    await microtasksFinished();
    assertCursorChipSide('left');
    assertCursorChipBottom(580, 594);

    // Leaving the corner clears left-of-cursor and vertical clamping.
    await moveCursorAndWait(900, 100);
    assertCursorChipBelow(900, 754, 994);

    await moveCursorAndWait(100, 100);
    assertCursorChipSide('right');
    assertCursorChipCentered();
  });

  test('ResizeHidesCursorChipOnlyWhenCursorTouchesBorder', async function() {
    setInnerWidth(1000);
    setInnerHeight(600);
    await moveCursorAndWait(100, 100);
    testRemote.setCursorChip('Searching');
    await microtasksFinished();
    assertEquals('visible', getChipVisibility());

    // Resizing while the cursor stays clear of the border keeps the chip
    // visible.
    setInnerWidth(800);
    window.dispatchEvent(new Event('resize'));
    assertEquals('visible', getChipVisibility());

    // Shrinking below 127px (100 + 24px cursor + 3px border) hides both the
    // cursor and chip.
    setInnerWidth(126);
    window.dispatchEvent(new Event('resize'));
    assertEquals('hidden', getChipVisibility());

    // Growing back so the cursor clears the 3px border restores the chip.
    setInnerWidth(127);
    window.dispatchEvent(new Event('resize'));
    assertEquals('visible', getChipVisibility());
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
    assertEquals(240, dockedChip.getBoundingClientRect().width);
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

  // Blink removes a finished fade-in from getAnimations() because it uses the
  // default fill-mode: none, and slow bots can reach this check after it ends.
  // The computed animation-name and animation-duration stay set, so check them
  // first and seek the animation only while getFadeIn() still finds it.
  function assertFadesIn(element: Element, durationMs: number) {
    const style = element.computedStyleMap();
    assertEquals(
        'fade-in', (style.get('animation-name') as CSSStyleValue).toString());
    assertEquals(
        `${durationMs / 1000}s`,
        (style.get('animation-duration') as CSSStyleValue).toString());
    const fadeIn = getFadeIn(element);
    if (!fadeIn) {
      return;
    }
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

  test('ResizeDoesNotClipUninitializedCursor', function() {
    setInnerWidth(10);
    setInnerHeight(10);
    window.dispatchEvent(new Event('resize'));
    assertEquals(1, getCursorImageOpacity());
  });

  test('ResizeKeepsCursorVisibleWhenClearOfBorder', async function() {
    setInnerWidth(1000);
    setInnerHeight(600);
    await moveCursorAndWait(100, 100);
    assertEquals(1, getCursorImageOpacity());

    setInnerWidth(800);
    setInnerHeight(500);
    window.dispatchEvent(new Event('resize'));
    assertEquals(1, getCursorImageOpacity());
  });

  test('ResizeHidesCursorAtBorderAndRestoresOnGrow', async function() {
    setInnerWidth(1000);
    setInnerHeight(600);

    // Right edge: 24px cursor at x=773 ends at 797, clear of the 3px border in
    // an 800px overlay, and touches it at 799px.
    await moveCursorAndWait(773, 100);
    setInnerWidth(800);
    window.dispatchEvent(new Event('resize'));
    assertEquals(1, getCursorImageOpacity());

    const mockTimer = new MockTimer();
    mockTimer.install();
    try {
      setInnerWidth(799);
      window.dispatchEvent(new Event('resize'));
      assertEquals(0, getCursorImageOpacity());
      // Stays hidden after resize stops rather than reappearing clipped.
      mockTimer.tick(500);
      assertEquals(0, getCursorImageOpacity());
    } finally {
      mockTimer.uninstall();
    }

    setInnerWidth(800);
    window.dispatchEvent(new Event('resize'));
    assertEquals(1, getCursorImageOpacity());

    // Bottom edge: 24px cursor at y=573 ends at 597, clear of the 3px border
    // in a 600px overlay, and touches it at 599px.
    await moveCursorAndWait(100, 573);
    setInnerHeight(600);
    window.dispatchEvent(new Event('resize'));
    assertEquals(1, getCursorImageOpacity());

    setInnerHeight(599);
    window.dispatchEvent(new Event('resize'));
    assertEquals(0, getCursorImageOpacity());

    setInnerHeight(600);
    window.dispatchEvent(new Event('resize'));
    assertEquals(1, getCursorImageOpacity());

    // Left and top edges: x=3, y=3 clears the 3px border; x=2 or y=2 touches
    // it.
    await moveCursorAndWait(3, 3);
    window.dispatchEvent(new Event('resize'));
    assertEquals(1, getCursorImageOpacity());

    await moveCursorAndWait(2, 100);
    window.dispatchEvent(new Event('resize'));
    assertEquals(0, getCursorImageOpacity());

    await moveCursorAndWait(100, 2);
    window.dispatchEvent(new Event('resize'));
    assertEquals(0, getCursorImageOpacity());
  });

  test('ResizeHidesCursorUsingRoundedDprCoordinates', async function() {
    Object.defineProperty(window, 'devicePixelRatio', {
      writable: true,
      configurable: true,
      value: 3,
    });
    setInnerWidth(800);
    setInnerHeight(600);

    // At 3x DPR, 773 + 1/3px rounds down to 773 (ends at 797, clear of the 3px
    // right border); 773 + 2/3px rounds up to 774 (ends at 798, touching the
    // border).
    await moveCursorAndWait(3 * 773 + 1, 300);
    window.dispatchEvent(new Event('resize'));
    assertEquals(1, getCursorImageOpacity());

    await moveCursorAndWait(3 * 773 + 2, 300);
    window.dispatchEvent(new Event('resize'));
    assertEquals(0, getCursorImageOpacity());
  });

  test(
      'ResizeClippedCursorRestoresOnNewMoveButNotDuplicateMove',
      async function() {
        setInnerWidth(1000);
        setInnerHeight(600);
        await moveCursorAndWait(790, 100);
        testRemote.setCursorChip('Searching');
        await microtasksFinished();

        setInnerWidth(800);
        window.dispatchEvent(new Event('resize'));
        assertEquals(0, getCursorImageOpacity());
        assertEquals('hidden', getChipVisibility());

        // ActorUiTabController::OnViewBoundsChanged() re-sends the current
        // mouse_target on resize; a duplicate move must not unhide the clipped
        // cursor.
        await testRemote.moveCursorTo({x: 790, y: 100});
        await microtasksFinished();
        assertEquals(0, getCursorImageOpacity());
        assertEquals('hidden', getChipVisibility());

        // Moving to a new position restores both the cursor and chip.
        await moveCursorAndWait(200, 100);
        assertEquals(1, getCursorImageOpacity());
        assertEquals('visible', getChipVisibility());

        // Reduced-motion moves to a new position also restore a clipped cursor.
        setInnerWidth(220);
        window.dispatchEvent(new Event('resize'));
        assertEquals(0, getCursorImageOpacity());
        assertEquals('hidden', getChipVisibility());

        setReducedMotion(true);
        await testRemote.moveCursorTo({x: 50, y: 100});
        await microtasksFinished();
        assertEquals(1, getCursorImageOpacity());
        assertEquals('visible', getChipVisibility());
      });

  test('ResizeDuringGlideChecksDestinationBorder', async function() {
    setInnerWidth(1000);
    setInnerHeight(600);
    await moveCursorAndWait(100, 100);

    // currentX_/currentY_ update to the glide target when the glide starts,
    // so shrinking to clip the destination hides the cursor mid-glide.
    const movePromise = testRemote.moveCursorTo({x: 790, y: 100});
    await flushTasks();
    setInnerWidth(800);
    window.dispatchEvent(new Event('resize'));
    assertEquals(0, getCursorImageOpacity());

    page.$.magicCursor.dispatchEvent(new Event('transitionend'));
    await movePromise;
    assertEquals(0, getCursorImageOpacity());
  });
});

suite('MagicCursorChipGlide', function() {
  let page: ActorOverlayAppElement;
  let testRemote: ActorOverlayPageRemote;
  const originalDpr = window.devicePixelRatio;

  suiteSetup(function() {
    const handler = new TestActorOverlayPageHandler();
    const {instance, remote} = browserProxyFactory.createForTest(handler);
    browserProxyFactory.setInstance(instance);
    testRemote = remote;
  });

  setup(function() {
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
    Object.defineProperty(window, 'devicePixelRatio', {
      writable: true,
      configurable: true,
      value: originalDpr,
    });
  });

  async function moveCursorAndWait(x: number, y: number) {
    const movePromise = testRemote.moveCursorTo({x, y});
    await microtasksFinished();
    page.$.magicCursor.dispatchEvent(new Event('transitionend'));
    await movePromise;
  }

  test('UsesChipTimingAndCurve', async function() {
    assertTrue(loadTimeData.getBoolean('isMagicCursorChipEnabled'));
    assertEquals(0.5, Number(loadTimeData.getValue('magicCursorSpeed')));
    assertEquals(400, loadTimeData.getInteger('magicCursorMinDurationMs'));
    assertEquals(800, loadTimeData.getInteger('magicCursorMaxDurationMs'));

    const magicCursor = page.$.magicCursor;
    const style = magicCursor.computedStyleMap();
    assertEquals(
        'cubic-bezier(0.25, 1, 0.5, 1)',
        (style.get('transition-timing-function') as CSSStyleValue).toString());

    // (0, 0) -> (100, 100): ~141px / 0.5px/ms = ~283ms, clamped to 400ms.
    await moveCursorAndWait(100, 100);
    assertEquals('400ms', magicCursor.style.transitionDuration);
    assertEquals(
        'cubic-bezier(0.25, 1, 0.5, 1)',
        (style.get('transition-timing-function') as CSSStyleValue).toString());

    // (100, 100) -> (400, 100): 300px / 0.5px/ms = 600ms.
    await moveCursorAndWait(400, 100);
    assertEquals('600ms', magicCursor.style.transitionDuration);

    // (400, 100) -> (900, 100): 500px / 0.5px/ms = 1000ms, capped at 800ms.
    await moveCursorAndWait(900, 100);
    assertEquals('800ms', magicCursor.style.transitionDuration);
  });
});
