// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/print_preview/print_preview.js';

import type {DestinationStore, PrintPreviewDestinationDialogElement} from 'chrome/browser/resources/print_preview/print_preview.js';
import {Destination, DestinationOrigin, DestinationStoreEventType, NativeLayerImpl} from 'chrome/browser/resources/print_preview/print_preview.js';
import {assertEquals, assertNotEquals, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {NativeLayerStub} from 'chrome/test/data/webui/print_preview/native_layer_stub.js';
import {createDestinationStore, getCddTemplate} from 'chrome/test/data/webui/print_preview/print_preview_test_utils.js';
import {setupTestListenerElement} from 'chrome/test/data/webui/print_preview/test_listener.js';
import {eventToPromise} from 'chrome/test/data/webui/test_util.js';

suite('DestinationSearchTest', function() {
  let dialog: PrintPreviewDestinationDialogElement;

  let destinationStore: DestinationStore;

  let nativeLayer: NativeLayerStub;

  suiteSetup(function() {
    setupTestListenerElement();
  });

  setup(async () => {
    // Create data classes
    nativeLayer = new NativeLayerStub();
    NativeLayerImpl.setInstance(nativeLayer);
    destinationStore = createDestinationStore();
    nativeLayer.setLocalDestinationCapabilities(
        getCddTemplate('FooDevice', 'FooName'));
    destinationStore.init(
        false /* pdfPrinterDisabled */, 'FooDevice' /* printerName */,
        '' /* serializedDefaultDestinationSelectionRulesStr */,
        [] /* recentDestinations */);

    dialog = document.createElement('print-preview-destination-dialog');
    dialog.destinationStore = destinationStore;
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.body.appendChild(dialog);
    await nativeLayer.whenCalled('getPrinterCapabilities');
    dialog.show();
    nativeLayer.reset();
  });

  function simulateDestinationSelect(destId: string) {
    const destination =
        new Destination(destId, DestinationOrigin.LOCAL, 'displayName');

    // Get print list and fire event.
    const list =
        dialog.shadowRoot.querySelector('print-preview-destination-list');
    assertTrue(!!list);
    list.fire('destination-selected', destination);
  }

  // Tests that a destination is selected if the user clicks on it and
  // capabilities fetch succeeds.
  test('GetCapabilitiesSucceeds', async function() {
    const destId = '00112233DEADBEEF';
    nativeLayer.setLocalDestinationCapabilities(getCddTemplate(destId));

    const waiter = eventToPromise(
        DestinationStoreEventType.DESTINATION_SELECT, destinationStore);
    simulateDestinationSelect(destId);
    const results = await Promise.all(
        [nativeLayer.whenCalled('getPrinterCapabilities'), waiter]);
    const actualId = results[0].destinationId;
    assertEquals(destId, actualId);
    // After setup or capabilities fetch succeeds, the destination
    // should be selected.
    assertNotEquals(null, destinationStore.selectedDestination);
    assertEquals(destId, destinationStore.selectedDestination!.id);
  });

  // Tests what happens when capabilities cannot be retrieved for the chosen
  // destination. The destination will still be selected in this case.
  test('GetCapabilitiesFails', async function() {
    const destId = '001122DEADBEEF';
    nativeLayer.setLocalDestinationCapabilities(getCddTemplate(destId), true);
    simulateDestinationSelect(destId);
    const args = await nativeLayer.whenCalled('getPrinterCapabilities');
    assertEquals(destId, args.destinationId);
    // The destination is selected even though capabilities cannot be
    // retrieved.
    assertEquals(destId, destinationStore.selectedDestination!.id);
  });
});
