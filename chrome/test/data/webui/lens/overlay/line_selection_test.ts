// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://lens-overlay/post_selection_renderer.js';
import 'chrome-untrusted://lens-overlay/region_selection.js';

import type {BitmapMappedFromTrustedProcess} from '//resources/mojo/skia/public/mojom/bitmap.mojom-webui.js';
import type {PointF, RectF} from '//resources/mojo/ui/gfx/geometry/mojom/geometry.mojom-webui.js';
import type {PostSelectionRendererElement} from 'chrome-untrusted://lens-overlay/post_selection_renderer.js';
import type {RegionSelectionElement} from 'chrome-untrusted://lens-overlay/region_selection.js';
import {RegionSource, SelectionOverlayBaseHandler} from 'chrome-untrusted://lens-overlay/selection_overlay_base_handler.js';
import type {SelectedRegion} from 'chrome-untrusted://lens-overlay/selection_overlay_base_handler.js';
import {GestureState} from 'chrome-untrusted://lens-overlay/selection_utils.js';
import {loadTimeData} from 'chrome-untrusted://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome-untrusted://webui-test/test_util.js';

import {flushTasks, waitAfterNextRender} from '../utils/polymer_test_util.js';

const TEST_WIDTH = 800;
const TEST_HEIGHT = 500;

class FakeSelectionOverlayBaseHandler extends SelectionOverlayBaseHandler {
  multiRegionCallbacks: Array<(regions: SelectedRegion[]) => void> = [];
  clearAllCallbacks: Array<() => void> = [];
  clearRegionCallbacks: Array<() => void> = [];
  setPostRegionCallbacks: Array<(region: RectF) => void> = [];

  deletedRegions: Array<{id: string, source: RegionSource}> = [];
  adjustedRegions: Array<{rect: RectF, source: RegionSource, id?: string}> = [];
  adjustedPolylines:
      Array<{points: PointF[], source: RegionSource, id?: string}> = [];

  addMultiRegionSelectionListener(
      callback: (regions: SelectedRegion[]) => void): number {
    this.multiRegionCallbacks.push(callback);
    return this.multiRegionCallbacks.length - 1;
  }

  removeListener(_id: number): boolean {
    return true;
  }

  addBackgroundBlur(): void {}
  addOnOverlayReshownListener(
      _callback: (screenshotData: BitmapMappedFromTrustedProcess) => void):
      number {
    return -1;
  }
  addNotifyOverlayClosingListener(_callback: () => void): number {
    return -1;
  }
  addScreenshotDataReceivedListener(
      _callback:
          (screenshotData: BitmapMappedFromTrustedProcess,
           isSidePanelOpen: boolean) => void,
      ): number {
    return -1;
  }
  addClearRegionSelectionListener(callback: () => void): number {
    this.clearRegionCallbacks.push(callback);
    return this.clearRegionCallbacks.length - 1;
  }
  addClearAllSelectionsListener(callback: () => void): number {
    this.clearAllCallbacks.push(callback);
    return this.clearAllCallbacks.length - 1;
  }
  addNotifyResultsPanelOpenedListener(_callback: () => void): number {
    return -1;
  }
  addSetPostRegionSelectionListener(callback: (region: RectF) => void): number {
    this.setPostRegionCallbacks.push(callback);
    return this.setPostRegionCallbacks.length - 1;
  }
  adjustRegionSelected(rect: RectF, source: RegionSource, id?: string): void {
    this.adjustedRegions.push({rect, source, id});
  }
  adjustPolylineSelected(points: PointF[], source: RegionSource, id?: string):
      void {
    this.adjustedPolylines.push({points, source, id});
  }
  deleteRegion(id: string, source: RegionSource): void {
    this.deletedRegions.push({id, source});
  }
  closePreselectionBubble(): void {}
  notifyOverlayInitialized(): void {}
  setLiveBlur(_enabled: boolean): void {}

  triggerMultiRegionSelectionUpdated(regions: SelectedRegion[]) {
    for (const cb of this.multiRegionCallbacks) {
      cb(regions);
    }
  }
}

suite('LineSelection', () => {
  let postSelectionRenderer: PostSelectionRendererElement;
  let regionSelection: RegionSelectionElement;
  let fakeSelectionHandler: FakeSelectionOverlayBaseHandler;

  async function createRegionSelection(
      {lineSelection = true, lineSelectionForTouchEnabled = false} = {}):
      Promise<RegionSelectionElement> {
    loadTimeData.overrideValues({lineSelection});
    const el = document.createElement('region-selection');
    el.setSelectionOverlayRectForTesting(
        new DOMRect(0, 0, TEST_WIDTH, TEST_HEIGHT));
    el.style.display = 'block';
    el.style.width = `${TEST_WIDTH}px`;
    el.style.height = `${TEST_HEIGHT}px`;
    document.body.appendChild(el);
    // Set after connecting to mirror Lit property binding timing.
    el.lineSelectionForTouchEnabled = lineSelectionForTouchEnabled;
    await waitAfterNextRender(el);
    return el;
  }

  function runDrag(el: RegionSelectionElement, pointerType?: string) {
    const start = {
      state: GestureState.STARTING,
      startX: 100,
      startY: 100,
      clientX: 100,
      clientY: 100,
      ...(pointerType !== undefined ? {pointerType} : {}),
    };
    el.handleGestureStart(start);
    el.handleGestureDrag({
      ...start,
      state: GestureState.DRAGGING,
      clientX: 120,
      clientY: 130,
    });
    el.handleGestureDrag({
      ...start,
      state: GestureState.DRAGGING,
      clientX: 140,
      clientY: 150,
    });
    el.handleGestureDrag({
      ...start,
      state: GestureState.DRAGGING,
      clientX: 160,
      clientY: 180,
    });
    el.handleGestureEnd({
      ...start,
      state: GestureState.FINISHED,
      clientX: 160,
      clientY: 180,
    });
  }

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    loadTimeData.overrideValues({
      enableMultiRegionSelection: true,
      lineSelection: true,
      lineSelectionStrokeWidth: 4,
      colorLineSelectionGradient1: 0xffffffff,
      colorLineSelectionGradient2: 0xffffffff,
      colorLineSelectionGradient3: 0xffffffff,
      enableGradientRegionStroke: false,
      enableWhiteRegionStroke: false,
      enableKeyboardSelection: false,
      tapRegionHeight: 10,
      tapRegionWidth: 10,
    });

    fakeSelectionHandler = new FakeSelectionOverlayBaseHandler();
    SelectionOverlayBaseHandler.setInstance(fakeSelectionHandler);

    regionSelection = await createRegionSelection({lineSelection: true});

    // Create and append post selection renderer
    postSelectionRenderer = document.createElement('post-selection-renderer');
    postSelectionRenderer.setSelectionOverlayRectForTesting(
        new DOMRect(0, 0, TEST_WIDTH, TEST_HEIGHT));
    postSelectionRenderer.style.display = 'block';
    postSelectionRenderer.style.width = `${TEST_WIDTH}px`;
    postSelectionRenderer.style.height = `${TEST_HEIGHT}px`;
    document.body.appendChild(postSelectionRenderer);
    await waitAfterNextRender(postSelectionRenderer);
  });

  test('LineSelectionEnabled_TriggersPolylineSelection', () => {
    // 1. Simulate a multi-point drag gesture on the regionSelection layer
    runDrag(regionSelection);

    // Verify adjustPolylineSelected was called on the handler with correct
    // normalized points
    assertEquals(1, fakeSelectionHandler.adjustedPolylines.length);
    const adjustEvent = fakeSelectionHandler.adjustedPolylines[0]!;
    assertEquals(RegionSource.SELECTION, adjustEvent.source);

    // Points should be normalized to (800, 500) and include the start point.
    const points = adjustEvent.points;
    assertEquals(4, points.length);
    assertEquals(100 / TEST_WIDTH, points[0]!.x);
    assertEquals(100 / TEST_HEIGHT, points[0]!.y);
    assertEquals(120 / TEST_WIDTH, points[1]!.x);
    assertEquals(130 / TEST_HEIGHT, points[1]!.y);
  });

  test('PolylineSelection_ConsumesCoalescedPointsAndDeduplicates', () => {
    const start = {
      state: GestureState.STARTING,
      startX: 100,
      startY: 100,
      clientX: 100,
      clientY: 100,
      pointerType: 'touch',
    };
    regionSelection.handleGestureStart(start);
    regionSelection.handleGestureDrag({
      ...start,
      state: GestureState.DRAGGING,
      clientX: 160,
      clientY: 150,
      coalescedPoints: [
        {x: 100, y: 100},
        {x: 130, y: 120},
        {x: 130, y: 120},
        {x: 160, y: 150},
      ],
    });
    regionSelection.handleGestureEnd({
      ...start,
      state: GestureState.FINISHED,
      clientX: 160,
      clientY: 150,
    });

    assertEquals(1, fakeSelectionHandler.adjustedPolylines.length);
    const points = fakeSelectionHandler.adjustedPolylines[0]!.points;
    assertEquals(3, points.length);
    assertEquals(100 / TEST_WIDTH, points[0]!.x);
    assertEquals(100 / TEST_HEIGHT, points[0]!.y);
    assertEquals(130 / TEST_WIDTH, points[1]!.x);
    assertEquals(120 / TEST_HEIGHT, points[1]!.y);
    assertEquals(160 / TEST_WIDTH, points[2]!.x);
    assertEquals(150 / TEST_HEIGHT, points[2]!.y);
  });

  test('PolylineSelection_EmptyCoalescedPointsDoesNotReinsertClient', () => {
    const start = {
      state: GestureState.STARTING,
      startX: 100,
      startY: 100,
      clientX: 100,
      clientY: 100,
      pointerType: 'touch',
    };
    regionSelection.handleGestureStart(start);
    regionSelection.handleGestureDrag({
      ...start,
      state: GestureState.DRAGGING,
      clientX: 106,
      clientY: 100,
      coalescedPoints: [{x: 106, y: 100}],
    });
    // An explicitly empty `coalescedPoints` array means all samples in this
    // frame were decimated; `clientX`/`clientY` must not be re-inserted.
    regionSelection.handleGestureDrag({
      ...start,
      state: GestureState.DRAGGING,
      clientX: 106.5,
      clientY: 100,
      coalescedPoints: [],
    });
    regionSelection.handleGestureEnd({
      ...start,
      state: GestureState.FINISHED,
      clientX: 106.5,
      clientY: 100,
    });

    assertEquals(0, fakeSelectionHandler.adjustedPolylines.length);
  });

  test('PostSelectionRenderer_RendersStaticPolylineRegion', async () => {
    const polyPoints: PointF[] = [
      {x: 0.5, y: 0.5},
      {x: 0.6, y: 0.6},
      {x: 0.5, y: 0.7},
    ];

    const regions: SelectedRegion[] = [
      {
        id: 'region-a',
        region: {x: 0.2, y: 0.3, width: 0.1, height: 0.1},
      },
      {
        id: 'region-poly-static',
        region: {x: 0.55, y: 0.6, width: 0.1, height: 0.2},
        polyline: polyPoints,
      },
    ];

    fakeSelectionHandler.triggerMultiRegionSelectionUpdated(regions);
    postSelectionRenderer.set('activeRegionId', 'region-a');
    await flushTasks();
    await waitAfterNextRender(postSelectionRenderer);

    // Verify static region cutout for poly-static is rendered with has-polyline
    // attribute set
    const staticPolylineRegion =
        postSelectionRenderer.shadowRoot!.querySelector<HTMLElement>(
            '.static-region[data-id="region-poly-static"]');
    assertTrue(!!staticPolylineRegion);
    assertTrue(staticPolylineRegion.hasAttribute('has-polyline'));
  });

  test(
      'LineSelectionForTouch_UsesPolylineForTouchAndPenAndRectForMouse',
      async () => {
        document.body.removeChild(regionSelection);
        regionSelection = await createRegionSelection(
            {lineSelection: false, lineSelectionForTouchEnabled: true});

        // Touch gesture selects a polyline.
        runDrag(regionSelection, 'touch');
        assertEquals(1, fakeSelectionHandler.adjustedPolylines.length);
        assertEquals(0, fakeSelectionHandler.adjustedRegions.length);

        // Pen gesture selects a polyline.
        runDrag(regionSelection, 'pen');
        assertEquals(2, fakeSelectionHandler.adjustedPolylines.length);
        assertEquals(0, fakeSelectionHandler.adjustedRegions.length);

        // Mouse gesture on the same element still selects a rectangle.
        runDrag(regionSelection, 'mouse');
        assertEquals(2, fakeSelectionHandler.adjustedPolylines.length);
        assertEquals(1, fakeSelectionHandler.adjustedRegions.length);

        // Touch tap cancels instead of creating a rectangular tap region.
        regionSelection.handleGestureEnd({
          state: GestureState.STARTING,
          startX: 200,
          startY: 200,
          clientX: 200,
          clientY: 200,
          pointerType: 'touch',
        });
        assertEquals(2, fakeSelectionHandler.adjustedPolylines.length);
        assertEquals(1, fakeSelectionHandler.adjustedRegions.length);
      });

  test('CancelGesture_PreservesHasSelectedForLineAndIdleStates', async () => {
    // With lineSelection enabled, cancelling without an active region drag
    // (e.g. pointercancel during post-selection resize) preserves has-selected.
    runDrag(regionSelection, 'mouse');
    await microtasksFinished();
    assertTrue(regionSelection.hasAttribute('has-selected'));
    regionSelection.cancelGesture();
    await microtasksFinished();
    assertTrue(regionSelection.hasAttribute('has-selected'));

    // With only lineSelectionForTouchEnabled:
    document.body.removeChild(regionSelection);
    regionSelection = await createRegionSelection(
        {lineSelection: false, lineSelectionForTouchEnabled: true});
    runDrag(regionSelection, 'touch');
    await microtasksFinished();
    assertTrue(regionSelection.hasAttribute('has-selected'));

    // Idle cancel preserves has-selected.
    regionSelection.cancelGesture();
    await microtasksFinished();
    assertTrue(regionSelection.hasAttribute('has-selected'));

    // Cancelling an in-flight touch polyline drag preserves has-selected.
    regionSelection.handleGestureStart({
      state: GestureState.STARTING,
      startX: 100,
      startY: 100,
      clientX: 100,
      clientY: 100,
      pointerType: 'touch',
    });
    await microtasksFinished();
    assertTrue(regionSelection.hasAttribute('has-selected'));
    regionSelection.cancelGesture();
    await microtasksFinished();
    assertTrue(regionSelection.hasAttribute('has-selected'));

    // Starting and cancelling a rectangular mouse drag clears has-selected.
    regionSelection.handleGestureStart({
      state: GestureState.STARTING,
      startX: 100,
      startY: 100,
      clientX: 100,
      clientY: 100,
      pointerType: 'mouse',
    });
    await microtasksFinished();
    assertFalse(regionSelection.hasAttribute('has-selected'));
    regionSelection.cancelGesture();
    await microtasksFinished();
    assertFalse(regionSelection.hasAttribute('has-selected'));
  });

  test('ZShortcutDoesNotToggleTouchOrFlipInFlightGesture', async () => {
    // When lineSelection is false and lineSelectionForTouchEnabled is true,
    // pressing 'z' does not toggle mouse into polyline mode.
    document.body.removeChild(regionSelection);
    regionSelection = await createRegionSelection(
        {lineSelection: false, lineSelectionForTouchEnabled: true});
    document.dispatchEvent(new KeyboardEvent('keydown', {key: 'z'}));
    runDrag(regionSelection, 'mouse');
    assertEquals(0, fakeSelectionHandler.adjustedPolylines.length);
    assertEquals(1, fakeSelectionHandler.adjustedRegions.length);
    runDrag(regionSelection, 'touch');
    assertEquals(1, fakeSelectionHandler.adjustedPolylines.length);

    // When both lineSelection and lineSelectionForTouchEnabled are true,
    // toggling 'z' mid-drag does not flip the in-flight gesture, and touch
    // remains polyline after 'z' disables default lineSelection.
    document.body.removeChild(regionSelection);
    regionSelection = await createRegionSelection(
        {lineSelection: true, lineSelectionForTouchEnabled: true});
    const start = {
      state: GestureState.STARTING,
      startX: 100,
      startY: 100,
      clientX: 100,
      clientY: 100,
      pointerType: 'mouse',
    };
    regionSelection.handleGestureStart(start);
    regionSelection.handleGestureDrag(
        {...start, state: GestureState.DRAGGING, clientX: 120, clientY: 130});
    regionSelection.handleGestureDrag(
        {...start, state: GestureState.DRAGGING, clientX: 140, clientY: 150});
    document.dispatchEvent(new KeyboardEvent('keydown', {key: 'z'}));
    assertFalse(regionSelection.lineSelectionEnabled);
    regionSelection.handleGestureDrag(
        {...start, state: GestureState.DRAGGING, clientX: 160, clientY: 180});
    regionSelection.handleGestureEnd(
        {...start, state: GestureState.FINISHED, clientX: 160, clientY: 180});
    assertEquals(2, fakeSelectionHandler.adjustedPolylines.length);
    assertEquals(1, fakeSelectionHandler.adjustedRegions.length);

    // After 'z', mouse uses rect while touch still uses polyline.
    runDrag(regionSelection, 'mouse');
    assertEquals(2, fakeSelectionHandler.adjustedPolylines.length);
    assertEquals(2, fakeSelectionHandler.adjustedRegions.length);
    runDrag(regionSelection, 'touch');
    assertEquals(3, fakeSelectionHandler.adjustedPolylines.length);
    assertEquals(2, fakeSelectionHandler.adjustedRegions.length);
  });
});
