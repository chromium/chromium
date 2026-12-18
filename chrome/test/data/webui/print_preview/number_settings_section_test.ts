// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/print_preview/print_preview.js';

import type {PrintPreviewNumberSettingsSectionElement} from 'chrome/browser/resources/print_preview/print_preview.js';
import {getTrustedHTML} from 'chrome/browser/resources/print_preview/print_preview.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {keyEventOn} from 'chrome/test/data/webui/keyboard_mock_interactions.js';
import {triggerInputEvent} from 'chrome/test/data/webui/print_preview/print_preview_test_utils.js';
import {eventToPromise} from 'chrome/test/data/webui/test_util.js';

suite('NumberSettingsSectionTest', function() {
  let numberSettings: PrintPreviewNumberSettingsSectionElement;
  let parentElement: HTMLElement;

  setup(function() {
    document.body.innerHTML = getTrustedHTML`
        <div>
          <print-preview-number-settings-section
              min-value="1" max-value="100" default-value="50"
              hint-message="incorrect value entered" input-valid>
          </print-preview-number-settings-section>
        </div>`;
    parentElement = document.querySelector('div')!;
    numberSettings =
        document.querySelector('print-preview-number-settings-section')!;
  });

  // Test that key events that would result in invalid values are blocked.
  test('BlocksInvalidKeys', async function() {
    const input = numberSettings.$.userValue;
    /**
     * @param key Key name for the keyboard event that will be fired.
     * @return Promise that resolves when 'keydown' is received by
     *     |parentElement|.
     */
    function sendKeyDownAndReturnPromise(key: string): Promise<KeyboardEvent> {
      const whenKeyDown = eventToPromise('keydown', parentElement);
      keyEventOn(input.inputElement, 'keydown', 0, undefined, key);
      return whenKeyDown;
    }

    let e = await sendKeyDownAndReturnPromise('e');
    assertTrue(e.defaultPrevented);
    e = await sendKeyDownAndReturnPromise('.');
    assertTrue(e.defaultPrevented);
    e = await sendKeyDownAndReturnPromise('-');
    assertTrue(e.defaultPrevented);
    e = await sendKeyDownAndReturnPromise('E');
    assertTrue(e.defaultPrevented);
    e = await sendKeyDownAndReturnPromise('+');
    assertTrue(e.defaultPrevented);
    // Try a valid key.
    e = await sendKeyDownAndReturnPromise('1');
    assertFalse(e.defaultPrevented);
  });

  test('UpdatesErrorMessage', async function() {
    const input = numberSettings.$.userValue;

    // The error message should be empty initially, since the input is
    // valid.
    assertTrue(numberSettings.inputValid);
    assertEquals('', input.errorMessage);

    // Enter an out of range value, and confirm that the error message is
    // updated correctly.
    await triggerInputEvent(input, '300', numberSettings);
    assertFalse(numberSettings.inputValid);
    assertEquals('incorrect value entered', input.errorMessage);
  });
});
