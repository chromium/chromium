// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_components/theme_color_picker/theme_color.js';

import type {ThemeColorElement} from 'chrome://resources/cr_components/theme_color_picker/theme_color.js';
import {FocusOutlineManager} from 'chrome://resources/js/focus_outline_manager.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {hasStyle, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';


suite('CrComponentsThemeColorTest', () => {
  let colorElement: ThemeColorElement;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    colorElement = document.createElement('cr-theme-color');
    document.body.appendChild(colorElement);
  });

  test('renders colors', async () => {
    colorElement.backgroundColor = {value: 0xffff0000};
    colorElement.foregroundColor = {value: 0xff00ff00};
    await microtasksFinished();

    assertTrue(hasStyle(colorElement.$.background, 'fill', 'rgb(255, 0, 0)'));
    assertTrue(hasStyle(colorElement.$.foreground, 'fill', 'rgb(0, 255, 0)'));
  });

  test('color can be checked', async () => {
    colorElement.checked = true;
    colorElement.style.width = '66px';
    colorElement.style.height = '66px';
    await microtasksFinished();

    const wrapper = colorElement.shadowRoot.querySelector(
        'cr-theme-color-check-mark-wrapper')!;
    assertTrue(wrapper.checked);
  });

  test('color can be unchecked', async () => {
    colorElement.checked = false;
    colorElement.style.width = '66px';
    colorElement.style.height = '66px';
    await microtasksFinished();

    const wrapper = colorElement.shadowRoot.querySelector(
        'cr-theme-color-check-mark-wrapper')!;
    assertFalse(wrapper.checked);
  });

  test('background color can be hidden', async () => {
    colorElement.backgroundColorHidden = true;
    await microtasksFinished();

    assertFalse(isVisible(colorElement.$.background));
  });

  test('background color can be shown', async () => {
    colorElement.backgroundColorHidden = false;
    await microtasksFinished();

    assertTrue(isVisible(colorElement.$.background));
  });
});

// :focus only matches in a focused window, so this suite runs in
// interactive_ui_tests.
suite('CrComponentsThemeColorFocusTest', () => {
  test('focus ring moves to the swatch when requested by host', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const picker = document.createElement('div');
    document.body.appendChild(picker);
    const colorElement = document.createElement('cr-theme-color');
    colorElement.tabIndex = 0;
    const otherColor = document.createElement('cr-theme-color');
    picker.append(colorElement, otherColor);
    document.documentElement.style.setProperty(
        '--cr-focus-outline-color', 'rgb(4, 5, 6)');
    const focusOutlineManager = FocusOutlineManager.forDocument(document);
    const hadFocusOutline = focusOutlineManager.visible;

    try {
      await microtasksFinished();
      focusOutlineManager.visible = true;
      colorElement.focus();
      assertTrue(colorElement.matches(':focus'));

      const getSwatchStyle = (el: ThemeColorElement) =>
          getComputedStyle(el.shadowRoot.querySelector('svg')!);

      assertEquals(
          'rgb(4, 5, 6) 0px 0px 0px 2px',
          getComputedStyle(colorElement).boxShadow);
      assertEquals('none', getSwatchStyle(colorElement).outlineStyle);

      picker.style.setProperty(
          '--cr-theme-color-swatch-focus-outline', '2px solid rgb(1, 2, 3)');
      assertEquals('none', getComputedStyle(colorElement).boxShadow);
      const swatchStyle = getSwatchStyle(colorElement);
      assertEquals('solid', swatchStyle.outlineStyle);
      assertEquals('2px', swatchStyle.outlineWidth);
      assertEquals('rgb(1, 2, 3)', swatchStyle.outlineColor);
      assertEquals('2px', swatchStyle.outlineOffset);
      assertEquals('none', getComputedStyle(otherColor).boxShadow);
      assertEquals('none', getSwatchStyle(otherColor).outlineStyle);

      focusOutlineManager.visible = false;
      assertEquals('none', getComputedStyle(colorElement).boxShadow);
      assertEquals('none', getSwatchStyle(colorElement).outlineStyle);

      focusOutlineManager.visible = true;
      picker.style.setProperty('--cr-theme-color-swatch-focus-outline', 'none');
      assertEquals(
          'rgb(4, 5, 6) 0px 0px 0px 2px',
          getComputedStyle(colorElement).boxShadow);
      assertEquals('none', getSwatchStyle(colorElement).outlineStyle);
    } finally {
      focusOutlineManager.visible = hadFocusOutline;
      document.documentElement.style.removeProperty('--cr-focus-outline-color');
    }
  });
});
