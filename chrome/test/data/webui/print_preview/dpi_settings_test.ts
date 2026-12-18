// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/print_preview/print_preview.js';

import type {LabelledDpiCapability, PrintPreviewDpiSettingsElement} from 'chrome/browser/resources/print_preview/print_preview.js';
import {assertDeepEquals, assertEquals, assertFalse} from 'chrome/test/data/webui/chai_assert.js';
import {getCddTemplate} from 'chrome/test/data/webui/print_preview/print_preview_test_utils.js';
import {microtasksFinished} from 'chrome/test/data/webui/test_util.js';
import {assert} from 'ui/webui/resources/js/assert.js';

suite('DpiSettingsTest', function() {
  let dpiSection: PrintPreviewDpiSettingsElement;

  const dpi = getCddTemplate('FooPrinter').capabilities!.printer.dpi;
  assert(dpi);

  const dpiCapability: LabelledDpiCapability = dpi as LabelledDpiCapability;

  const expectedCapabilityWithLabels: LabelledDpiCapability = dpiCapability;

  expectedCapabilityWithLabels.option.forEach(option => {
    option.name = option.horizontal_dpi.toString() + ' dpi';
  });

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const model = document.createElement('print-preview-model');
    document.body.appendChild(model);

    dpiSection = document.createElement('print-preview-dpi-settings');
    dpiSection.capability = dpiCapability;
    dpiSection.disabled = false;
    model.setSettingAvailableForTesting('dpi', true);
    document.body.appendChild(dpiSection);
  });

  test('settings select', function() {
    const settingsSelect =
        dpiSection.shadowRoot.querySelector('print-preview-settings-select')!;
    assertFalse(settingsSelect.disabled);

    assertDeepEquals(expectedCapabilityWithLabels, settingsSelect.capability);
    assertEquals('dpi', settingsSelect.settingName);
  });

  test('update from setting', async function() {
    const highQualityOption = dpiCapability.option[0]!;
    const lowQualityOption = dpiCapability.option[1]!;
    const highQualityWithLabel = expectedCapabilityWithLabels.option[0];
    const lowQualityWithLabel = expectedCapabilityWithLabels.option[1];

    // Set the setting to the printer default.
    dpiSection.setSetting('dpi', highQualityOption);
    await microtasksFinished();

    // Default is 200 dpi.
    const settingsSelect =
        dpiSection.shadowRoot.querySelector('print-preview-settings-select')!;
    assertDeepEquals(
        highQualityWithLabel, JSON.parse(settingsSelect.selectedValue));
    assertDeepEquals(highQualityOption, dpiSection.getSettingValue('dpi'));

    // Change to 100
    dpiSection.setSetting('dpi', lowQualityOption);
    await microtasksFinished();
    assertDeepEquals(
        lowQualityWithLabel, JSON.parse(settingsSelect.selectedValue));

    // Set the setting to an option that is not supported by the
    // printer. This can occur if sticky settings are for a different
    // printer at startup.
    const unavailableOption = {
      horizontal_dpi: 400,
      vertical_dpi: 400,
    };
    dpiSection.setSetting('dpi', unavailableOption);
    await microtasksFinished();

    // The section should reset the setting to the printer's default
    // value with label, since the printer does not support 400 DPI.
    assertDeepEquals(highQualityWithLabel, dpiSection.getSettingValue('dpi'));
    assertDeepEquals(
        highQualityWithLabel, JSON.parse(settingsSelect.selectedValue));
  });
});
