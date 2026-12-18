// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/print_preview/print_preview.js';

import type {PrintPreviewModelElement, PrintPreviewScalingSettingsElement} from 'chrome/browser/resources/print_preview/print_preview.js';
import {ScalingType} from 'chrome/browser/resources/print_preview/print_preview.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {selectOption} from 'chrome/test/data/webui/print_preview/print_preview_test_utils.js';
import {eventToPromise} from 'chrome/test/data/webui/test_util.js';
import {getDeepActiveElement} from 'ui/webui/resources/js/util.js';

suite('ScalingSettingsInteractiveTest', function() {
  let scalingSection: PrintPreviewScalingSettingsElement;

  let model: PrintPreviewModelElement;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    model = document.createElement('print-preview-model');
    document.body.appendChild(model);
    model.setSettingAvailableForTesting('scalingTypePdf', false);

    scalingSection = document.createElement('print-preview-scaling-settings');
    scalingSection.disabled = false;
    scalingSection.isPdf = false;
    document.body.appendChild(scalingSection);
  });

  test('auto focus input', async () => {
    const scalingInput =
        scalingSection.shadowRoot
            .querySelector('print-preview-number-settings-section')!.$.userValue
            .inputElement;
    const collapse = scalingSection.shadowRoot.querySelector('cr-collapse')!;

    assertFalse(collapse.opened);
    assertEquals(
        ScalingType.DEFAULT, scalingSection.getSettingValue('scalingType'));

    // Select custom with the dropdown. This should autofocus the input.
    await Promise.all([
      selectOption(scalingSection, ScalingType.CUSTOM.toString()),
      eventToPromise('transitionend', collapse),
    ]);
    assertTrue(collapse.opened);
    assertEquals(scalingInput, getDeepActiveElement());

    // Blur and select default.
    scalingInput.blur();
    await Promise.all([
      selectOption(scalingSection, ScalingType.DEFAULT.toString()),
      eventToPromise('transitionend', collapse),
    ]);
    assertEquals(
        ScalingType.DEFAULT, scalingSection.getSettingValue('scalingType'));
    assertFalse(collapse.opened);

    // Set custom in JS, which happens when we set the sticky settings. This
    // should not autofocus the input.
    scalingSection.setSetting('scalingType', ScalingType.CUSTOM);
    await eventToPromise('transitionend', collapse);
    assertTrue(collapse.opened);
    assertNotEquals(scalingInput, getDeepActiveElement());
  });
});
