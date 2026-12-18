// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/print_preview/print_preview.js';

import type {PrintPreviewDestinationSelectElement} from 'chrome/browser/resources/print_preview/print_preview.js';
import {Destination, DestinationOrigin, getSelectDropdownBackground, IconsetMap} from 'chrome/browser/resources/print_preview/print_preview.js';
import {assertEquals, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {selectOption} from 'chrome/test/data/webui/print_preview/print_preview_test_utils.js';
import {microtasksFinished} from 'chrome/test/data/webui/test_util.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';

suite('DestinationSelectTest', function() {
  let destinationSelect: PrintPreviewDestinationSelectElement;

  const recentDestinationList: Destination[] = [
    new Destination('ID1', DestinationOrigin.LOCAL, 'One'),
    new Destination(
        'ID4', DestinationOrigin.LOCAL, 'Four', {isEnterprisePrinter: true}),
  ];

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    destinationSelect =
        document.createElement('print-preview-destination-select');
    destinationSelect.disabled = false;
    destinationSelect.loaded = false;
    destinationSelect.noDestinations = false;
    destinationSelect.recentDestinationList = recentDestinationList;

    document.body.appendChild(destinationSelect);
  });

  function compareIcon(selectEl: HTMLSelectElement, expectedIcon: string) {
    const icon =
        selectEl.style.getPropertyValue('background-image').replace(/ /gi, '');
    const expected = getSelectDropdownBackground(
        IconsetMap.getInstance().get('print-preview')!, expectedIcon,
        destinationSelect);
    assertEquals(expected, icon);
  }

  test('change icon', async function() {
    destinationSelect.recentDestinationList = recentDestinationList;

    const destination = recentDestinationList[0]!;
    destinationSelect.destination = destination;
    destinationSelect.updateDestination();
    destinationSelect.loaded = true;
    await microtasksFinished();
    const selectEl =
        destinationSelect.shadowRoot.querySelector<HTMLSelectElement>(
            '.md-select')!;
    const printIcon = loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'print-filled' :
        'print-old';
    compareIcon(selectEl, printIcon);

    // Select a destination with the enterprise printer icon.
    await selectOption(destinationSelect, 'ID4/local/');
    const enterpriseIcon = loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'domain' :
        'business-old';
    compareIcon(selectEl, enterpriseIcon);

    // Update destination.
    destinationSelect.destination = recentDestinationList[1]!;
    await microtasksFinished();
    compareIcon(selectEl, enterpriseIcon);
  });

  test('ShowsSelectedDestination', async function() {
    const select = destinationSelect.shadowRoot.querySelector('select');
    assertTrue(!!select);

    const destination = recentDestinationList[0]!;
    destinationSelect.loaded = true;
    destinationSelect.destination = destination;
    destinationSelect.updateDestination();
    await microtasksFinished();

    assertEquals(destination.key, select.value);
    assertEquals(destination.key, destinationSelect.selectedValue);

    const newDestination =
        new Destination('ID2', DestinationOrigin.LOCAL, 'Two');
    destinationSelect.recentDestinationList = [newDestination];
    destinationSelect.destination = newDestination;
    destinationSelect.updateDestination();
    await microtasksFinished();

    assertEquals(newDestination.key, select.value);
    assertEquals(newDestination.key, destinationSelect.selectedValue);
  });

  test('UpdateDestinationSelectValue', async function() {
    destinationSelect.loaded = true;
    destinationSelect.destination = recentDestinationList[1]!;
    destinationSelect.updateDestination();
    await microtasksFinished();

    const select = destinationSelect.$.select;
    assertEquals(recentDestinationList[1]!.key, select.value);

    // Select the first and second destinations from the dropdown.
    await selectOption(destinationSelect, recentDestinationList[0]!.key);
    assertEquals(recentDestinationList[0]!.key, select.value);
    await selectOption(destinationSelect, recentDestinationList[1]!.key);
    assertEquals(recentDestinationList[1]!.key, select.value);

    // Pick a destination that is not in `recentDestinationList` and update
    // `recentDestinationList` to reflect the new destination.
    const newDestination =
        new Destination('ID2', DestinationOrigin.LOCAL, 'Two');
    destinationSelect.destination = newDestination;
    destinationSelect.recentDestinationList = [
      newDestination,
      ...recentDestinationList,
    ];
    destinationSelect.updateDestination();
    await microtasksFinished();
    assertEquals(newDestination.key, select.value);
  });
});
