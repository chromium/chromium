// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://customize-chrome-side-panel.top-chrome/button_label.js';

import type {ButtonLabelElement} from 'chrome://customize-chrome-side-panel.top-chrome/button_label.js';
import {assertEquals} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {assertNotStyle, assertStyle} from './test_support.js';

suite('ButtonLabelTest', () => {
  let buttonLabelElement: ButtonLabelElement;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    buttonLabelElement =
        document.createElement('customize-chrome-button-label');
    document.body.appendChild(buttonLabelElement);
  });

  test(
      'setting `label` gives the button label element text content',
      async () => {
        // Act.
        buttonLabelElement.label = 'foo';
        await microtasksFinished();

        // Assert.
        assertEquals('foo', buttonLabelElement.$.label.textContent);
        assertStyle(buttonLabelElement.$.labelDescription, 'display', 'none');
      });

  test(
      'setting `labelDescription` makes the label description show',
      async () => {
        // Act.
        buttonLabelElement.label = 'foo';
        buttonLabelElement.labelDescription = 'bar';
        await microtasksFinished();

        // Assert.
        assertNotStyle(
            buttonLabelElement.$.labelDescription, 'display', 'none');
        assertEquals('foo', buttonLabelElement.$.label.textContent);
        assertEquals(
            'bar', buttonLabelElement.$.labelDescription.textContent.trim());
      });

  test(
      'label description inherits the host typography and has a 4px margin',
      async () => {
        // Act.
        buttonLabelElement.style.fontSize = '13px';
        buttonLabelElement.style.lineHeight = '17px';
        buttonLabelElement.labelDescription = 'bar';
        await microtasksFinished();

        // Assert.
        assertStyle(buttonLabelElement.$.labelDescription, 'font-size', '13px');
        assertStyle(
            buttonLabelElement.$.labelDescription, 'line-height', '17px');
        assertStyle(buttonLabelElement.$.labelDescription, 'margin-top', '4px');
      });

  test('host can override the label description typography', async () => {
    // Act.
    buttonLabelElement.style.fontSize = '13px';
    buttonLabelElement.style.lineHeight = '17px';
    buttonLabelElement.style.setProperty(
        '--customize-chrome-button-label-description-font-size', '14px');
    buttonLabelElement.style.setProperty(
        '--customize-chrome-button-label-description-line-height', '20px');
    buttonLabelElement.style.setProperty(
        '--customize-chrome-button-label-description-margin-block-start', '0');
    buttonLabelElement.labelDescription = 'bar';
    await microtasksFinished();

    // Assert.
    assertStyle(buttonLabelElement.$.labelDescription, 'font-size', '14px');
    assertStyle(buttonLabelElement.$.labelDescription, 'line-height', '20px');
    assertStyle(buttonLabelElement.$.labelDescription, 'margin-top', '0px');
    assertStyle(buttonLabelElement.$.label, 'font-size', '13px');
    assertStyle(buttonLabelElement.$.label, 'line-height', '17px');
  });
});
