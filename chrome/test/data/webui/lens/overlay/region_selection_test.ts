// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://lens-overlay/selection_overlay.js';

import type {Point, RectF} from '//resources/mojo/ui/gfx/geometry/mojom/geometry.mojom-webui.js';
import {BrowserProxyImpl} from 'chrome-untrusted://lens-overlay/browser_proxy.js';
import {CenterRotatedBox_CoordinateType} from 'chrome-untrusted://lens-overlay/geometry.mojom-webui.js';
import type {CenterRotatedBox} from 'chrome-untrusted://lens-overlay/geometry.mojom-webui.js';
import {UserAction} from 'chrome-untrusted://lens-overlay/lens.mojom-webui.js';
import type {LensPageRemote} from 'chrome-untrusted://lens-overlay/lens.mojom-webui.js';
import type {SelectionOverlayElement} from 'chrome-untrusted://lens-overlay/selection_overlay.js';
import {loadTimeData} from 'chrome-untrusted://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome-untrusted://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome-untrusted://webui-test/metrics_test_support.js';
import {microtasksFinished} from 'chrome-untrusted://webui-test/test_util.js';

import {waitAfterNextRender} from '../utils/render_utils.js';
import {getImageBoundingRect, simulateClick, simulateDrag} from '../utils/selection_utils.js';

import {TestLensOverlayBrowserProxy} from './test_overlay_browser_proxy.js';

const TAP_REGION_WIDTH = 200;
const TAP_REGION_HEIGHT = 200;

suite('ManualRegionSelection', function() {
  let testBrowserProxy: TestLensOverlayBrowserProxy;
  let selectionOverlayElement: SelectionOverlayElement;
  let metrics: MetricsTracker;
  let callbackRouterRemote: LensPageRemote;
  // The scale factor and tap region size the selection overlay uses for the
  // current canvas.
  let tapRegionScaleFactor: number;
  let tapRegionWidth: number;
  let tapRegionHeight: number;

  async function waitForEvent(eventName: string, options = {}) {
    return new Promise((resolve) => {
      const listener = (event: Event) => {
        document.removeEventListener(eventName, listener, options);
        resolve(event);
      };

      document.addEventListener(eventName, listener, options);
    });
  }

  setup(async () => {
    // Resetting the HTML needs to be the first thing we do in setup to
    // guarantee that any singleton instances don't change while any UI is still
    // attached to the DOM.
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    testBrowserProxy = new TestLensOverlayBrowserProxy();
    BrowserProxyImpl.setInstance(testBrowserProxy);

    // Set load time values here so we can test the UI properly.
    loadTimeData.overrideValues({
      ['tapRegionWidth']: TAP_REGION_WIDTH,
      ['tapRegionHeight']: TAP_REGION_HEIGHT,
    });

    // Turn off the shimmer. Since the shimmer is resource intensive, turn off
    // to prevent from causing issues in the tests.
    loadTimeData.overrideValues({'enableShimmer': false});

    selectionOverlayElement = document.createElement('lens-selection-overlay');
    document.body.appendChild(selectionOverlayElement);

    metrics = fakeMetricsPrivate();
    callbackRouterRemote =
        testBrowserProxy.callbackRouter.$.bindNewPipeAndPassRemote();

    // The opening animation shrinks the screenshot canvas's border-radius to
    // 0 while the canvas paints its outline, and painting that outline with a
    // near-zero radius can hit a DCHECK in Blink's BoxBorderPainter. Region
    // selection does not depend on this animation, so finish it before the
    // first frame.
    await selectionOverlayElement.updateComplete;
    for (const animation of
             selectionOverlayElement.$.backgroundImageCanvas.getAnimations()) {
      animation.finish();
    }

    // Wait for the flash animation to finish to avoid racing against the
    // selection overlay setting the canvas size.
    await waitForEvent('initial-flash-animation-end');
    // The first frame triggers our resize handler. Wait another frame for us
    // the changes made by our resize handler to take effect.
    await waitAfterNextRender();
    await waitAfterNextRender();

    // Mirrors RegionSelectionElement.getNormalizedRectangleFromTap(), which
    // scales the tap region by the size of the screenshot canvas relative to
    // the viewport. The canvas is letterboxed whenever the screenshot does not
    // match the viewport size, so scale the expected tap region the same way.
    const imageBounds = getImageBoundingRect(selectionOverlayElement);
    tapRegionScaleFactor = Math.min(
        imageBounds.height / window.innerHeight,
        imageBounds.width / window.innerWidth);
    tapRegionWidth = TAP_REGION_WIDTH * tapRegionScaleFactor;
    tapRegionHeight = TAP_REGION_HEIGHT * tapRegionScaleFactor;
  });

  // Normalizes the given values to the size of selection overlay.
  function normalizedBox(box: RectF): RectF {
    const boundingRect = getImageBoundingRect(selectionOverlayElement);
    return {
      x: box.x / boundingRect.width,
      y: box.y / boundingRect.height,
      width: box.width / boundingRect.width,
      height: box.height / boundingRect.height,
    };
  }

  // Asserts a CenterRotatedBox is equal to the other to a degree of precision.
  function assertEquivalentRectangles(
      expectedRect: CenterRotatedBox, actualRect: CenterRotatedBox,
      precision: number) {
    assertTrue(Math.abs(actualRect.box.x - expectedRect.box.x) <= precision);
    assertTrue(Math.abs(actualRect.box.y - expectedRect.box.y) <= precision);
    assertTrue(
        Math.abs(actualRect.box.width - expectedRect.box.width) <= precision);
    assertTrue(
        Math.abs(actualRect.box.height - expectedRect.box.height) <= precision);
    assertEquals(actualRect.rotation, expectedRect.rotation);
    assertEquals(actualRect.coordinateType, expectedRect.coordinateType);
  }

  // Does a drag and verifies that expectedRect is sent via mojo.
  async function assertDragGestureSendsRequest(
      fromPoint: Point, toPoint: Point, expectedRect: CenterRotatedBox) {
    // Ensures the whenCalled method returns because of our drag, not a leftover
    // call that already happened.
    testBrowserProxy.handler.resetResolver('issueLensRegionRequest');

    await simulateDrag(selectionOverlayElement, fromPoint, toPoint);
    await testBrowserProxy.handler.whenCalled('issueLensRegionRequest');
    const requestRegion =
        testBrowserProxy.handler.getArgs('issueLensRegionRequest')[0][0];
    const isClick =
        testBrowserProxy.handler.getArgs('issueLensRegionRequest')[0][1];
    assertEquivalentRectangles(
        expectedRect, requestRegion, /*precision=*/ 0.001);
    assertFalse(isClick);
    assertEquals(1, metrics.count('Lens.Overlay.Overlay.UserAction'));
    assertEquals(
        1,
        metrics.count(
            'Lens.Overlay.Overlay.UserAction', UserAction.kRegionSelection));
    assertEquals(
        1,
        metrics.count(
            'Lens.Overlay.Overlay.ByInvocationSource.AppMenu.UserAction',
            UserAction.kRegionSelection));
    const action = await testBrowserProxy.handler.whenCalled(
        'recordUkmAndTaskCompletionForLensOverlayInteraction');
    assertEquals(UserAction.kRegionSelection, action);
  }

  // Does a click and verifies that expectedRect is sent via mojo.
  async function assertClickSendsRequest(
      point: Point, expectedRect: CenterRotatedBox) {
    // Ensures the whenCalled method returns because of our drag, not a leftover
    // call that already happened.
    testBrowserProxy.handler.resetResolver('issueLensRegionRequest');

    await simulateClick(selectionOverlayElement, point);
    await testBrowserProxy.handler.whenCalled('issueLensRegionRequest');
    const requestRegion =
        testBrowserProxy.handler.getArgs('issueLensRegionRequest')[0][0];
    const isClick =
        testBrowserProxy.handler.getArgs('issueLensRegionRequest')[0][1];

    // Since tap to select can scale depending on the size of the canvas causing
    // slight inaccuracies in our expected rectangle, compare the rectangles to
    // a degree of precision rather than a deep equals.
    assertEquivalentRectangles(
        expectedRect, requestRegion, /*precision=*/ 0.001);
    assertTrue(isClick);
    assertEquals(1, metrics.count('Lens.Overlay.Overlay.UserAction'));
    assertEquals(
        1,
        metrics.count(
            'Lens.Overlay.Overlay.UserAction', UserAction.kTapRegionSelection));
    assertEquals(
        1,
        metrics.count(
            'Lens.Overlay.Overlay.ByInvocationSource.AppMenu.UserAction',
            UserAction.kTapRegionSelection));
    const action = await testBrowserProxy.handler.whenCalled(
        'recordUkmAndTaskCompletionForLensOverlayInteraction');
    assertEquals(UserAction.kTapRegionSelection, action);
  }

  test('ClickShowsRegion', async () => {
    const imageBounds = getImageBoundingRect(selectionOverlayElement);
    const pointInOverlay = {
      x: imageBounds.left + tapRegionWidth / 2,
      y: imageBounds.top + tapRegionHeight / 2,
    };

    const expectedRect: CenterRotatedBox = {
      box: normalizedBox({
        x: tapRegionWidth / 2,
        y: tapRegionHeight / 2,
        width: tapRegionWidth,
        height: tapRegionHeight,
      }),
      rotation: 0,
      coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
    };
    await assertClickSendsRequest(pointInOverlay, expectedRect);
  });

  test('ClickShowsScaledTapRegionOnResize', async () => {
    const imageBounds = getImageBoundingRect(selectionOverlayElement);
    const pointInOverlay = {
      x: imageBounds.left,
      y: imageBounds.top,
    };

    const expectedRect: CenterRotatedBox = {
      box: normalizedBox({
        x: tapRegionWidth / 2,
        y: tapRegionHeight / 2,
        width: tapRegionWidth,
        height: tapRegionHeight,
      }),
      rotation: 0,
      coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
    };
    await assertClickSendsRequest(pointInOverlay, expectedRect);

    // Resize the selection overlay but keep its proportions.
    selectionOverlayElement.style.width = 'calc(100vw - 100px)';
    selectionOverlayElement.style.height = 'calc(100vh - 100px)';
    // The ResizeObserver fires on the first frame, and the resize handler
    // resizes the canvas and updates its cached bounds on the next frame.
    await waitAfterNextRender();
    await waitAfterNextRender();

    const newImageBounds = getImageBoundingRect(selectionOverlayElement);
    const newPointInOverlay = {
      x: newImageBounds.left,
      y: newImageBounds.top,
    };
    const scaleFactor = Math.min(
        newImageBounds.height / imageBounds.height,
        newImageBounds.width / imageBounds.width);
    // The new rectangle should just be a scaled version of the first expected
    // rectangle.
    const newRect: CenterRotatedBox = {
      box: normalizedBox({
        x: (tapRegionWidth / 2) * scaleFactor,
        y: (tapRegionHeight / 2) * scaleFactor,
        width: tapRegionWidth * scaleFactor,
        height: tapRegionHeight * scaleFactor,
      }),
      rotation: 0,
      coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
    };
    // Reset metrics so we do not get events from previous click.
    metrics = fakeMetricsPrivate();
    await assertClickSendsRequest(newPointInOverlay, newRect);
  });

  test('ClickShowsRegionWhenTapRegionLargerThanOverlay', async () => {
    const imageBounds = getImageBoundingRect(selectionOverlayElement);
    // Reset load time values to represent a region larger than our current
    // bounds once the overlay scales it to the canvas. Load time data verifies
    // these numbers are always an integer so we should round them up.
    loadTimeData.overrideValues({
      ['tapRegionWidth']:
          Math.ceil((imageBounds.width + 1) / tapRegionScaleFactor),
      ['tapRegionHeight']:
          Math.ceil((imageBounds.height + 1) / tapRegionScaleFactor),
    });
    await microtasksFinished();

    const pointInOverlay = {
      x: imageBounds.left,
      y: imageBounds.top,
    };

    // The expected rect should be the entire canvas.
    const expectedRect: CenterRotatedBox = {
      box: {
        x: 0.5,
        y: 0.5,
        width: 1,
        height: 1,
      },
      rotation: 0,
      coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
    };
    await assertClickSendsRequest(pointInOverlay, expectedRect);
  });

  test('KeyboardSelectsEntireRegion', async () => {
    // Ensures the whenCalled method returns because of keypress, not a leftover
    // call that already happened.
    testBrowserProxy.handler.resetResolver('issueLensRegionRequest');

    const keyUpEvent = new KeyboardEvent('keyup', {
      key: 'Enter',
      code: 'Enter',
    });
    selectionOverlayElement.$.regionSelectionLayer.$.keyboardSelection
        .dispatchEvent(keyUpEvent);

    await testBrowserProxy.handler.whenCalled('issueLensRegionRequest');
    const requestRegion =
        testBrowserProxy.handler.getArgs('issueLensRegionRequest')[0][0];
    const isClick =
        testBrowserProxy.handler.getArgs('issueLensRegionRequest')[0][1];

    // The expected rect should be the entire canvas.
    const expectedRect: CenterRotatedBox = {
      box: {
        x: 0.5,
        y: 0.5,
        width: 1,
        height: 1,
      },
      rotation: 0,
      coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
    };
    assertEquivalentRectangles(
        expectedRect, requestRegion, /*precision=*/ 0.001);
    assertFalse(isClick);
    assertEquals(1, metrics.count('Lens.Overlay.Overlay.UserAction'));
    assertEquals(
        1,
        metrics.count(
            'Lens.Overlay.Overlay.UserAction',
            UserAction.kFullScreenshotRegionSelection));
    assertEquals(
        1,
        metrics.count(
            'Lens.Overlay.Overlay.ByInvocationSource.AppMenu.UserAction',
            UserAction.kFullScreenshotRegionSelection));
    const action = await testBrowserProxy.handler.whenCalled(
        'recordUkmAndTaskCompletionForLensOverlayInteraction');
    assertEquals(UserAction.kFullScreenshotRegionSelection, action);
  });

  test('KeyboardSelectionHidesAccordingToPostSelectionUpdates', async () => {
    // Should be displayed at start.
    assertNotEquals(
        getComputedStyle(
            selectionOverlayElement.$.regionSelectionLayer.$.keyboardSelection)
            .display,
        'none');

    const imageBounds = getImageBoundingRect(selectionOverlayElement);
    const pointInOverlay = {
      x: imageBounds.left + tapRegionWidth / 2,
      y: imageBounds.top + tapRegionHeight / 2,
    };
    const expectedRect: CenterRotatedBox = {
      box: normalizedBox({
        x: tapRegionWidth / 2,
        y: tapRegionHeight / 2,
        width: tapRegionWidth,
        height: tapRegionHeight,
      }),
      rotation: 0,
      coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
    };
    await assertClickSendsRequest(pointInOverlay, expectedRect);

    // Should be hidden after region selection.
    assertEquals(
        getComputedStyle(
            selectionOverlayElement.$.regionSelectionLayer.$.keyboardSelection)
            .display,
        'none');

    callbackRouterRemote.clearRegionSelection();
    await microtasksFinished();

    // Should be displayed after region selection is cleared.
    assertNotEquals(
        getComputedStyle(
            selectionOverlayElement.$.regionSelectionLayer.$.keyboardSelection)
            .display,
        'none');
  });

  test('ClickShowsRegionWithCenterClampedToRegionWidthTopLeft', async () => {
    const imageBounds = getImageBoundingRect(selectionOverlayElement);
    const pointInOverlay = {
      x: imageBounds.left + (tapRegionWidth / 4),
      y: imageBounds.top + (tapRegionHeight / 4),
    };

    const expectedRect: CenterRotatedBox = {
      box: normalizedBox({
        x: tapRegionWidth / 2,
        y: tapRegionHeight / 2,
        width: tapRegionWidth,
        height: tapRegionHeight,
      }),
      rotation: 0,
      coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
    };
    await assertClickSendsRequest(pointInOverlay, expectedRect);
  });

  test('ClickShowsRegionWithCenterClampedToRegionWidthTopRight', async () => {
    const imageBounds = getImageBoundingRect(selectionOverlayElement);
    const pointInOverlay = {
      x: imageBounds.right - (tapRegionWidth / 4),
      y: imageBounds.top + (tapRegionHeight / 4),
    };

    const expectedRect: CenterRotatedBox = {
      box: normalizedBox({
        x: imageBounds.width - tapRegionWidth / 2,
        y: tapRegionHeight / 2,
        width: tapRegionWidth,
        height: tapRegionHeight,
      }),
      rotation: 0,
      coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
    };
    await assertClickSendsRequest(pointInOverlay, expectedRect);
  });

  test('ClickShowsRegionWithCenterClampedToRegionWidthBottomLeft', async () => {
    const imageBounds = getImageBoundingRect(selectionOverlayElement);
    const pointInOverlay = {
      x: imageBounds.left + (tapRegionWidth / 4),
      y: imageBounds.bottom - (tapRegionHeight / 4),
    };

    const expectedRect: CenterRotatedBox = {
      box: normalizedBox({
        x: tapRegionWidth / 2,
        y: imageBounds.height - tapRegionHeight / 2,
        width: tapRegionWidth,
        height: tapRegionHeight,
      }),
      rotation: 0,
      coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
    };
    await assertClickSendsRequest(pointInOverlay, expectedRect);
  });

  test(
      'ClickShowsRegionWithCenterClampedToRegionWidthBottomRight', async () => {
        const imageBounds = getImageBoundingRect(selectionOverlayElement);
        const pointInOverlay = {
          x: imageBounds.right - (tapRegionWidth / 4),
          y: imageBounds.bottom - (tapRegionHeight / 4),
        };

        const expectedRect: CenterRotatedBox = {
          box: normalizedBox({
            x: imageBounds.width - tapRegionWidth / 2,
            y: imageBounds.height - tapRegionHeight / 2,
            width: tapRegionWidth,
            height: tapRegionHeight,
          }),
          rotation: 0,
          coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
        };
        await assertClickSendsRequest(pointInOverlay, expectedRect);
      });

  test(
      `verify that completing a drag within the overlay bounds issues correct
      lens request via mojo`,
      async () => {
        const imageBounds = getImageBoundingRect(selectionOverlayElement);
        const startPointInsideOverlay = {
          x: imageBounds.left + 10,
          y: imageBounds.top + 10,
        };
        const endPointInsideOverlay = {
          x: imageBounds.left + 100,
          y: imageBounds.top + 100,
        };

        const expectedRect: CenterRotatedBox = {
          box: normalizedBox({x: 55, y: 55, width: 90, height: 90}),
          rotation: 0,
          coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
        };
        await assertDragGestureSendsRequest(
            startPointInsideOverlay, endPointInsideOverlay, expectedRect);
      });

  test(
      'verify that completing a drag above the selection overlay rounds y to 0',
      async () => {
        const imageBounds = getImageBoundingRect(selectionOverlayElement);
        const startPointInsideOverlay = {
          x: imageBounds.left + 10,
          y: imageBounds.top + 10,
        };
        const endPointAboveOverlay = {
          x: imageBounds.left + 100,
          y: imageBounds.top - 30,
        };

        const expectedRect: CenterRotatedBox = {
          box: normalizedBox({x: 55, y: 5, width: 90, height: 10}),
          rotation: 0,
          coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
        };
        await assertDragGestureSendsRequest(
            startPointInsideOverlay, endPointAboveOverlay, expectedRect);
      });

  test(
      `verify that completing a drag below the selection overlay rounds y to
      overlay height`,
      async () => {
        const imageBounds = getImageBoundingRect(selectionOverlayElement);
        const startPointInsideOverlay = {
          x: imageBounds.left + 10,
          y: imageBounds.bottom - 20,
        };
        const endPointBelowOverlay = {
          x: imageBounds.left + 100,
          y: imageBounds.bottom + 20,
        };

        const expectedRect: CenterRotatedBox = {
          box: normalizedBox(
              {x: 55, y: imageBounds.height - 10, width: 90, height: 20}),
          rotation: 0,
          coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
        };
        await assertDragGestureSendsRequest(
            startPointInsideOverlay, endPointBelowOverlay, expectedRect);
      });

  test(
      `verify that completing a drag to the left of the selection overlay rounds
       x to 0`,
      async () => {
        const imageBounds = getImageBoundingRect(selectionOverlayElement);
        const startPointInsideOverlay = {
          x: imageBounds.left + 20,
          y: imageBounds.top + 10,
        };
        const endPointLeftOfOverlay = {
          x: imageBounds.left - 10,
          y: imageBounds.top + 100,
        };

        const expectedRect: CenterRotatedBox = {
          box: normalizedBox({x: 10, y: 55, width: 20, height: 90}),
          rotation: 0,
          coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
        };
        await assertDragGestureSendsRequest(
            startPointInsideOverlay, endPointLeftOfOverlay, expectedRect);
      });

  test(
      `verify that completing a drag to the right of the selection overlay
      rounds x to overlay width`,
      async () => {
        const imageBounds = getImageBoundingRect(selectionOverlayElement);
        const startPointInsideOverlay = {
          x: imageBounds.right - 20,
          y: imageBounds.top + 10,
        };
        const endPointRightOfOverlay = {
          x: imageBounds.right + 10,
          y: imageBounds.top + 100,
        };

        const expectedRect: CenterRotatedBox = {
          box: normalizedBox(
              {x: imageBounds.width - 10, y: 55, width: 20, height: 90}),
          rotation: 0,
          coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
        };
        await assertDragGestureSendsRequest(
            startPointInsideOverlay, endPointRightOfOverlay, expectedRect);
      });

  test('verify canvas resizes', async () => {
    selectionOverlayElement.$.regionSelectionLayer.setCanvasSizeTo(50, 50);
    await waitAfterNextRender();
    assertEquals(
        50,
        selectionOverlayElement.$.regionSelectionLayer.$.regionSelectionCanvas
            .width);
    assertEquals(
        50,
        selectionOverlayElement.$.regionSelectionLayer.$.regionSelectionCanvas
            .height);

    selectionOverlayElement.$.regionSelectionLayer.setCanvasSizeTo(100, 100);
    await waitAfterNextRender();
    assertEquals(
        100,
        selectionOverlayElement.$.regionSelectionLayer.$.regionSelectionCanvas
            .width);
    assertEquals(
        100,
        selectionOverlayElement.$.regionSelectionLayer.$.regionSelectionCanvas
            .height);
  });
});
