// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import {getNewIndex, hasNoModifiers, isActivationKey, isArrow, isBackwardArrow, isForwardArrow, isHorizontalArrow, isLineFocusShortcut, isPlayPauseShortcut, isVerticalArrow} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';

suite('Keyboard utils', () => {
  setup(() => {
    document.documentElement.dir = 'ltr';
  });

  test('isArrow', () => {
    assertTrue(isArrow('ArrowRight'));
    assertTrue(isArrow('ArrowUp'));
    assertTrue(isArrow('ArrowLeft'));
    assertTrue(isArrow('ArrowDown'));
    assertFalse(isArrow('not a key'));
    assertFalse(isArrow('w'));
    assertFalse(isArrow('Tab'));
    assertFalse(isArrow('Space'));
  });

  test('isForwardArrow ltr', () => {
    assertTrue(isForwardArrow('ArrowRight'));
    assertTrue(isForwardArrow('ArrowDown'));
    assertFalse(isForwardArrow('ArrowUp'));
    assertFalse(isForwardArrow('ArrowLeft'));
    assertFalse(isForwardArrow('not a key'));
    assertFalse(isForwardArrow('w'));
    assertFalse(isForwardArrow('Tab'));
    assertFalse(isForwardArrow('Space'));
  });

  test('isForwardArrow rtl', () => {
    document.documentElement.dir = 'rtl';

    assertFalse(isForwardArrow('ArrowRight'));
    assertTrue(isForwardArrow('ArrowDown'));
    assertFalse(isForwardArrow('ArrowUp'));
    assertTrue(isForwardArrow('ArrowLeft'));
    assertFalse(isForwardArrow('not a key'));
    assertFalse(isForwardArrow('w'));
    assertFalse(isForwardArrow('Tab'));
    assertFalse(isForwardArrow('Space'));
  });

  test('isBackwardArrow ltr', () => {
    assertTrue(isBackwardArrow('ArrowLeft'));
    assertTrue(isBackwardArrow('ArrowUp'));
    assertFalse(isBackwardArrow('ArrowRight'));
    assertFalse(isBackwardArrow('ArrowDown'));
    assertFalse(isBackwardArrow('Space'));
    assertFalse(isBackwardArrow('not a key'));
    assertFalse(isBackwardArrow('w'));
    assertFalse(isBackwardArrow('Tab'));
  });

  test('isBackwardArrow rtl', () => {
    document.documentElement.dir = 'rtl';

    assertTrue(isBackwardArrow('ArrowRight'));
    assertFalse(isBackwardArrow('ArrowDown'));
    assertFalse(isBackwardArrow('ArrowLeft'));
    assertTrue(isBackwardArrow('ArrowUp'));
    assertFalse(isBackwardArrow('Space'));
    assertFalse(isBackwardArrow('not a key'));
    assertFalse(isBackwardArrow('w'));
    assertFalse(isBackwardArrow('Tab'));
  });

  test('isHorizontalArrow', () => {
    assertTrue(isHorizontalArrow('ArrowRight'));
    assertTrue(isHorizontalArrow('ArrowLeft'));
    assertFalse(isHorizontalArrow('ArrowUp'));
    assertFalse(isHorizontalArrow('ArrowDown'));
    assertFalse(isHorizontalArrow('not a key'));
    assertFalse(isHorizontalArrow('w'));
    assertFalse(isHorizontalArrow('Tab'));
    assertFalse(isHorizontalArrow('Space'));
  });

  test('isVerticalArrow', () => {
    assertFalse(isVerticalArrow('ArrowRight'));
    assertFalse(isVerticalArrow('ArrowLeft'));
    assertTrue(isVerticalArrow('ArrowUp'));
    assertTrue(isVerticalArrow('ArrowDown'));
    assertFalse(isVerticalArrow('not a key'));
    assertFalse(isVerticalArrow('w'));
    assertFalse(isVerticalArrow('Tab'));
    assertFalse(isVerticalArrow('Space'));
  });

  test('isActivationKey', () => {
    assertFalse(isActivationKey('ArrowRight'));
    assertFalse(isActivationKey('ArrowLeft'));
    assertFalse(isActivationKey('ArrowUp'));
    assertFalse(isActivationKey('ArrowDown'));
    assertFalse(isActivationKey('not a key'));
    assertFalse(isActivationKey('w'));
    assertTrue(isActivationKey('Enter'));
    assertTrue(isActivationKey(' '));
  });

  test('hasNoModifiers', () => {
    assertTrue(
        hasNoModifiers(new KeyboardEvent('keydown', {key: 'ArrowDown'})));
    assertTrue(hasNoModifiers(
        new KeyboardEvent('keydown', {key: 'ArrowDown', repeat: true})));

    assertFalse(hasNoModifiers(
        new KeyboardEvent('keydown', {key: 'ArrowDown', ctrlKey: true})));
    assertFalse(hasNoModifiers(
        new KeyboardEvent('keydown', {key: 'ArrowDown', altKey: true})));
    assertFalse(hasNoModifiers(
        new KeyboardEvent('keydown', {key: 'ArrowDown', metaKey: true})));
    assertFalse(hasNoModifiers(
        new KeyboardEvent('keydown', {key: 'ArrowDown', shiftKey: true})));
    assertFalse(hasNoModifiers(new KeyboardEvent(
        'keydown', {key: 'ArrowDown', shiftKey: true, repeat: true})));
  });

  test('isLineFocusShortcut', () => {
    // Alt+'l' or Alt+'L'
    assertTrue(isLineFocusShortcut(
        new KeyboardEvent('keydown', {key: 'l', altKey: true})));
    assertTrue(isLineFocusShortcut(
        new KeyboardEvent('keydown', {key: 'L', altKey: true})));
    assertTrue(isLineFocusShortcut(
        new KeyboardEvent('keydown', {code: 'KeyL', altKey: true})));

    // Without Alt should fail
    assertFalse(isLineFocusShortcut(new KeyboardEvent('keydown', {key: 'l'})));

    // Other modifiers without Alt should fail
    assertFalse(isLineFocusShortcut(
        new KeyboardEvent('keydown', {key: 'l', ctrlKey: true})));
    assertFalse(isLineFocusShortcut(
        new KeyboardEvent('keydown', {key: 'l', metaKey: true})));
    assertFalse(isLineFocusShortcut(
        new KeyboardEvent('keydown', {key: 'l', shiftKey: true})));

    // Key repeat should fail
    assertFalse(isLineFocusShortcut(
        new KeyboardEvent('keydown', {key: 'l', altKey: true, repeat: true})));

    // Alt combined with Ctrl, Meta, or Shift should fail
    assertFalse(isLineFocusShortcut(
        new KeyboardEvent('keydown', {key: 'l', altKey: true, ctrlKey: true})));
    assertFalse(isLineFocusShortcut(
        new KeyboardEvent('keydown', {key: 'l', altKey: true, metaKey: true})));
    assertFalse(isLineFocusShortcut(new KeyboardEvent(
        'keydown', {key: 'l', altKey: true, shiftKey: true})));

    // AltGr (reported as Ctrl+Alt) should fail, e.g. Polish ł
    assertFalse(isLineFocusShortcut(new KeyboardEvent(
        'keydown', {key: 'ł', code: 'KeyL', altKey: true, ctrlKey: true})));

    // Other keys should fail even with Alt
    assertFalse(isLineFocusShortcut(
        new KeyboardEvent('keydown', {key: 'k', altKey: true})));
    assertFalse(isLineFocusShortcut(
        new KeyboardEvent('keydown', {key: 'a', altKey: true})));
  });

  test('isPlayPauseShortcut', () => {
    // Standard 'k'
    assertTrue(isPlayPauseShortcut(new KeyboardEvent('keydown', {key: 'k'})));
    // Uppercase 'K' (Caps Lock or Shift+K)
    assertTrue(isPlayPauseShortcut(new KeyboardEvent('keydown', {key: 'K'})));

    // Modifiers should fail
    assertFalse(isPlayPauseShortcut(
        new KeyboardEvent('keydown', {key: 'k', ctrlKey: true})));
    assertFalse(isPlayPauseShortcut(
        new KeyboardEvent('keydown', {key: 'k', altKey: true})));
    assertFalse(isPlayPauseShortcut(
        new KeyboardEvent('keydown', {key: 'k', metaKey: true})));
    assertFalse(isPlayPauseShortcut(
        new KeyboardEvent('keydown', {key: 'k', shiftKey: true})));

    // Key repeat should fail
    assertFalse(isPlayPauseShortcut(
        new KeyboardEvent('keydown', {key: 'k', repeat: true})));
    assertFalse(isPlayPauseShortcut(
        new KeyboardEvent('keydown', {key: 'K', repeat: true})));

    // Other keys should fail
    assertFalse(isPlayPauseShortcut(new KeyboardEvent('keydown', {key: 'l'})));
    assertFalse(isPlayPauseShortcut(new KeyboardEvent('keydown', {key: 'a'})));
  });

  suite('getNewIndex', () => {
    let focusableElements: HTMLElement[];

    setup(() => {
      focusableElements = [
        document.createElement('p'),
        document.createElement('button'),
        document.createElement('div'),
        document.createElement('span'),
        document.createElement('button'),
        document.createElement('link'),
      ];
    });

    test('non-arrow key returns current index', () => {
      const expectedIndex = 2;
      const target = focusableElements[expectedIndex];

      assertTrue(!!target);
      assertEquals(expectedIndex, getNewIndex('s', target, focusableElements));
      assertEquals(
          expectedIndex, getNewIndex('fake key', target, focusableElements));
      assertEquals(
          expectedIndex, getNewIndex('Shift', target, focusableElements));
    });

    test('with ltr returns next element', () => {
      document.documentElement.dir = 'ltr';
      const index = 2;
      const target = focusableElements[index];

      assertTrue(!!target);
      assertEquals(
          index + 1, getNewIndex('ArrowRight', target, focusableElements));
      assertEquals(
          index + 1, getNewIndex('ArrowDown', target, focusableElements));
      assertEquals(
          index - 1, getNewIndex('ArrowLeft', target, focusableElements));
      assertEquals(
          index - 1, getNewIndex('ArrowUp', target, focusableElements));
    });

    test('with ltr wraps around', () => {
      document.documentElement.dir = 'ltr';

      let index = 0;
      let target = focusableElements[index];
      assertTrue(!!target);
      assertEquals(
          focusableElements.length - 1,
          getNewIndex('ArrowLeft', target, focusableElements));
      assertEquals(
          focusableElements.length - 1,
          getNewIndex('ArrowUp', target, focusableElements));

      index = focusableElements.length - 1;
      target = focusableElements[index];
      assertTrue(!!target);
      assertEquals(0, getNewIndex('ArrowRight', target, focusableElements));
      assertEquals(0, getNewIndex('ArrowDown', target, focusableElements));
    });

    test('with ltr and element is not in the list', () => {
      document.documentElement.dir = 'ltr';
      const target = document.createElement('a');

      assertTrue(!!target);
      assertEquals(0, getNewIndex('ArrowRight', target, focusableElements));
      assertEquals(0, getNewIndex('ArrowDown', target, focusableElements));
      assertEquals(
          focusableElements.length - 1,
          getNewIndex('ArrowLeft', target, focusableElements));
      assertEquals(
          focusableElements.length - 1,
          getNewIndex('ArrowUp', target, focusableElements));
    });

    test('with rtl returns next element', () => {
      document.documentElement.dir = 'rtl';
      const index = 2;
      const target = focusableElements[index];

      assertTrue(!!target);
      assertEquals(
          index - 1, getNewIndex('ArrowRight', target, focusableElements));
      assertEquals(
          index + 1, getNewIndex('ArrowDown', target, focusableElements));
      assertEquals(
          index + 1, getNewIndex('ArrowLeft', target, focusableElements));
      assertEquals(
          index - 1, getNewIndex('ArrowUp', target, focusableElements));
    });

    test('with rtl wraps around', () => {
      document.documentElement.dir = 'rtl';

      let index = 0;
      let target = focusableElements[index];
      assertTrue(!!target);
      assertEquals(
          focusableElements.length - 1,
          getNewIndex('ArrowRight', target, focusableElements));
      assertEquals(
          focusableElements.length - 1,
          getNewIndex('ArrowUp', target, focusableElements));

      index = focusableElements.length - 1;
      target = focusableElements[index];
      assertTrue(!!target);
      assertEquals(0, getNewIndex('ArrowLeft', target, focusableElements));
      assertEquals(0, getNewIndex('ArrowDown', target, focusableElements));
    });

    test('with rtl and element is not in the list', () => {
      document.documentElement.dir = 'rtl';
      const target = document.createElement('a');

      assertTrue(!!target);
      assertEquals(
          focusableElements.length - 1,
          getNewIndex('ArrowRight', target, focusableElements));
      assertEquals(0, getNewIndex('ArrowDown', target, focusableElements));
      assertEquals(0, getNewIndex('ArrowLeft', target, focusableElements));
      assertEquals(
          focusableElements.length - 1,
          getNewIndex('ArrowUp', target, focusableElements));
    });
  });
});
