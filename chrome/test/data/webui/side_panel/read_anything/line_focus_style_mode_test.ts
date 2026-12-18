// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import {LineFocusLineStyleMode, LineFocusModel, LineFocusNoneStyleMode, LineFocusStyle, LineFocusWindowStyleMode} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertEquals, assertFalse, assertGT, assertLT, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';

suite('LineFocusStyleMode', () => {
  let model: LineFocusModel;

  setup(() => {
    model = new LineFocusModel();
  });

  suite('line mode', () => {
    let mode: LineFocusLineStyleMode;
    const style = LineFocusStyle.UNDERLINE;

    setup(() => {
      mode = new LineFocusLineStyleMode(style, model);
    });

    test('getStyle returns style', () => {
      assertEquals(style, mode.getStyle());
    });

    test('getCenterY does not offset by toolbar', () => {
      model.setMinY(20);
      model.setMaxY(100);

      assertEquals(50, mode.getCenterY());
    });

    test('updateFocusBounds sets top with no height', () => {
      const y = 100;
      model.setFocalPoint(y);

      mode.updateFocusBounds();

      assertEquals(y, model.getTop());
      assertEquals(0, model.getWindowHeight());
    });

    test('getFocalPointForRect returns bottom', () => {
      const rect = new DOMRect(0, 10, 100, 20);
      assertEquals(30, mode.getFocalPointForRect(rect));
    });

    test('clampLineIndex clamps index to text bounds', () => {
      // Empty bounds.
      assertEquals(0, mode.clampLineIndex(5));

      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      model.setTextBounds([rect1, rect2]);
      assertEquals(0, mode.clampLineIndex(-1));
      assertEquals(1, mode.clampLineIndex(1));
      assertEquals(1, mode.clampLineIndex(5));
    });

    test('getOffScreenDiff returns diff if line is below screen', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);
      model.setMaxY(60);

      assertLT(0, mode.getOffScreenDiff(2));
    });

    test('getOffScreenDiff returns diff if line is above screen', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);
      model.setMinY(20);
      model.setMaxY(100);

      assertGT(0, mode.getOffScreenDiff(0));
    });

    test('getOffScreenDiff returns 0 if line is on screen', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);
      model.setMinY(0);
      model.setMaxY(100);

      assertEquals(0, mode.getOffScreenDiff(1));
    });

    test('getCenterDiff returns diff if line is above screen', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);
      model.setMinY(20);
      model.setMaxY(100);

      assertGT(0, mode.getCenterDiff(0));
    });

    test('getCenterDiff returns diff if line is on screen', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);
      model.setMinY(0);
      model.setMaxY(120);

      assertGT(0, mode.getCenterDiff(1));
    });

    test('getDesiredCenter returns bottomRect.bottom', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      model.setTextBounds([rect1, rect2]);

      assertEquals(50, mode.getDesiredCenter(1));
    });

    test('shouldAdaptToTextBounds returns false', () => {
      assertFalse(mode.shouldAdaptToTextBounds());
    });
  });

  suite('window mode', () => {
    let largeMode: LineFocusWindowStyleMode;
    let smallMode: LineFocusWindowStyleMode;
    const largeStyle = LineFocusStyle.MEDIUM_WINDOW;
    const smallStyle = LineFocusStyle.SMALL_WINDOW;

    setup(() => {
      largeMode = new LineFocusWindowStyleMode(largeStyle, model);
      smallMode = new LineFocusWindowStyleMode(smallStyle, model);
      model.setAdaptMultiLineWindow(true);
    });

    test('getCenterY offsets by toolbar', () => {
      model.setMinY(20);
      model.setMaxY(100);

      assertEquals(60, largeMode.getCenterY());
    });

    test('updateFocusBounds with empty bounds does nothing', () => {
      model.setTextBounds([]);

      largeMode.updateFocusBounds();

      assertEquals(0, model.getTop());
      assertEquals(0, model.getWindowHeight());
    });

    test('updateFocusBounds sets top and height when adapting', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);  // bottom 30
      const rect2 = new DOMRect(0, 30, 100, 20);  // bottom 50
      const rect3 = new DOMRect(0, 50, 100, 20);  // bottom 70
      model.setTextBounds([rect1, rect2, rect3]);
      model.setAdaptMultiLineWindow(true);
      model.setCurrentLineIndex(1);

      largeMode.updateFocusBounds();

      // With 3 lines, top index is 1 - (3-1)/2 = 0.
      // Top should be rect1.top = 10.
      assertEquals(10, model.getTop());
      // Height should be rect3.bottom - top = 70 - 10 = 60.
      assertEquals(60, model.getWindowHeight());
    });

    test('updateFocusBounds uses most common pitch when not adapting', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 40, 100, 20);
      const rect3 = new DOMRect(0, 70, 100, 20);
      const rect4 = new DOMRect(0, 100, 100, 20);
      const rect5 = new DOMRect(0, 130, 100, 20);
      model.setTextBounds([rect1, rect2, rect3, rect4, rect5]);
      model.setAdaptMultiLineWindow(false);
      model.setMaxY(200);

      largeMode.updateFocusBounds();

      // Most common pitch is 30. With 3 lines, the total height should be
      // 30 * 3 = 90. Since the middle of the viewport is at 100, the top of the
      // focus area should be at 100 - (90 / 2) = 55.
      assertEquals(55, model.getTop());
      assertEquals(90, model.getWindowHeight());
    });

    test('updateFocusBounds clamps top index at boundaries', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);

      // Try to focus on line 0. Top index would be 0 - 1 = -1, clamped to 0.
      model.setCurrentLineIndex(0);
      largeMode.updateFocusBounds();
      assertEquals(10, model.getTop());

      // Try to focus on line 2. Top index would be 2 - 1 = 1.
      // bottom index is 1 + 2 = 3 (out of bounds, clamped to 2).
      model.setCurrentLineIndex(2);
      largeMode.updateFocusBounds();
      // validTopIndex should be 0 because maxTopIndex = 3 - 3 = 0.
      assertEquals(10, model.getTop());
    });

    test(
        'updateFocusBounds with window larger than available lines clamps to last line',
        () => {
          const rect1 = new DOMRect(0, 10, 100, 20);  // bottom 30
          model.setTextBounds([rect1]);
          model.setCurrentLineIndex(0);

          largeMode.updateFocusBounds();

          assertEquals(10, model.getTop());
          assertEquals(20, model.getWindowHeight());
        });

    test('updateFocusBounds small window sets top and height', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);  // bottom 30
      const rect2 = new DOMRect(0, 30, 100, 20);  // bottom 50
      model.setTextBounds([rect1, rect2]);
      model.setCurrentLineIndex(1);

      smallMode.updateFocusBounds();

      assertEquals(30, model.getTop());
      assertEquals(20, model.getWindowHeight());
    });

    test('updateFocusBounds clamps to top visible rect', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      model.setTextBounds([rect1, rect2]);
      model.setCurrentLineIndex(0);
      // Set minY so first line is not visible.
      model.setMinY(20);

      largeMode.updateFocusBounds();

      // The findIndex should find rect2 (top 30 >= 20).
      assertEquals(30, model.getTop());
    });

    test('getFocalPointForRect returns center', () => {
      const rect = new DOMRect(0, 10, 100, 20);
      assertEquals(20, largeMode.getFocalPointForRect(rect));
    });

    test('getBottomIndex returns focalIndex when not adapting', () => {
      model.setAdaptMultiLineWindow(false);
      assertEquals(5, largeMode.getBottomIndex(5));
    });

    test('getBottomIndex returns calculated index when adapting', () => {
      model.setAdaptMultiLineWindow(true);
      assertEquals(6, largeMode.getBottomIndex(5));
    });

    test('clampLineIndex clamps index such that window stays centered', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);

      // The center of the window should be index 1.
      assertEquals(1, largeMode.clampLineIndex(0));
      assertEquals(1, largeMode.clampLineIndex(1));
      assertEquals(1, largeMode.clampLineIndex(2));
    });

    test('clampLineIndex small window returns same index', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);

      assertEquals(0, smallMode.clampLineIndex(0));
      assertEquals(1, smallMode.clampLineIndex(1));
      assertEquals(2, smallMode.clampLineIndex(2));
    });

    test(
        'clampLineIndex when not adapting clamps to bounds without offset',
        () => {
          model.setAdaptMultiLineWindow(false);
          model.setTextBounds([
            new DOMRect(0, 10, 100, 20),
            new DOMRect(0, 30, 100, 20),
            new DOMRect(0, 50, 100, 20),
          ]);

          assertEquals(0, largeMode.clampLineIndex(-1));
          assertEquals(0, largeMode.clampLineIndex(0));
          assertEquals(2, largeMode.clampLineIndex(2));
          assertEquals(2, largeMode.clampLineIndex(5));
        });

    test('getOffScreenDiff returns diff if bottom line is offscreen', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);
      model.setMaxY(60);

      assertLT(0, largeMode.getOffScreenDiff(2));
    });

    test('getOffScreenDiff returns diff if top line is offscreen', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);
      model.setMinY(20);
      model.setMaxY(100);

      assertGT(0, largeMode.getOffScreenDiff(0));
    });

    test('getOffScreenDiff returns 0 if window is fully on screen', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);
      model.setMinY(0);
      model.setMaxY(100);

      assertEquals(0, largeMode.getOffScreenDiff(1));
    });

    test('getCenterDiff returns diff if bottom line is offscreen', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);
      model.setMaxY(60);

      assertLT(0, largeMode.getCenterDiff(2));
    });

    test('getCenterDiff returns diff if top line is offscreen', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);
      model.setMinY(20);
      model.setMaxY(100);

      assertGT(0, largeMode.getCenterDiff(0));
    });

    test('getCenterDiff returns diff if window is fully on screen', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);
      model.setMinY(0);
      model.setMaxY(100);

      assertGT(0, largeMode.getCenterDiff(1));
    });

    test('getDesiredCenter returns center of window', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);

      assertEquals(
          (rect2.top + rect2.bottom) / 2, largeMode.getDesiredCenter(1));
    });

    test('getDesiredCenter small window returns center of window', () => {
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);

      assertEquals(
          (rect2.top + rect2.bottom) / 2, smallMode.getDesiredCenter(1));
    });

    test('shouldAdaptToTextBounds returns true for small window', () => {
      model.setAdaptMultiLineWindow(true);
      assertTrue(smallMode.shouldAdaptToTextBounds());
      model.setAdaptMultiLineWindow(false);
      assertTrue(smallMode.shouldAdaptToTextBounds());
    });

    test(
        'shouldAdaptToTextBounds returns true for large window only if adapt multi-line is true',
        () => {
          model.setAdaptMultiLineWindow(true);
          assertTrue(largeMode.shouldAdaptToTextBounds());
          model.setAdaptMultiLineWindow(false);
          assertFalse(largeMode.shouldAdaptToTextBounds());
        });
  });

  suite('off mode', () => {
    let mode: LineFocusNoneStyleMode;
    const style = LineFocusStyle.defaultValue();

    setup(() => {
      mode = new LineFocusNoneStyleMode(style, model);
    });

    test('updateFocusBounds does nothing', () => {
      mode.updateFocusBounds();
      assertEquals(0, model.getTop());
      assertEquals(0, model.getWindowHeight());
    });

    test('getFocalPointForRect returns 0', () => {
      const rect = new DOMRect(0, 10, 100, 20);
      assertEquals(0, mode.getFocalPointForRect(rect));
    });

    test('clampLineIndex returns 0', () => {
      assertEquals(0, mode.clampLineIndex(5));
    });

    test('getOffScreenDiff returns 0', () => {
      assertEquals(0, mode.getOffScreenDiff(0));
      assertEquals(0, mode.getOffScreenDiff(5));
    });

    test('getCenterDiff returns 0', () => {
      assertEquals(0, mode.getCenterDiff(0));
      assertEquals(0, mode.getCenterDiff(5));
    });

    test('getDesiredCenter returns 0', () => {
      model.setTextBounds([new DOMRect(0, 10, 100, 20)]);
      assertEquals(0, mode.getDesiredCenter(0));
    });

    test('shouldAdaptToTextBounds returns false', () => {
      assertFalse(mode.shouldAdaptToTextBounds());
    });
  });
});
