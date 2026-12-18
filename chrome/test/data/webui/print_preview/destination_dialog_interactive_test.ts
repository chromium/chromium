// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {PrintPreviewDestinationDialogElement, PrintPreviewDestinationListItemElement} from 'chrome/browser/resources/print_preview/print_preview.js';
import {NativeLayerImpl, State} from 'chrome/browser/resources/print_preview/print_preview.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {keyDownOn} from 'chrome/test/data/webui/keyboard_mock_interactions.js';
import {NativeLayerStub} from 'chrome/test/data/webui/print_preview/native_layer_stub.js';
import {setupTestListenerElement} from 'chrome/test/data/webui/print_preview/test_listener.js';
import {eventToPromise, microtasksFinished} from 'chrome/test/data/webui/test_util.js';

suite('DestinationDialogInteractiveTest', function() {
  let dialog: PrintPreviewDestinationDialogElement;

  let nativeLayer: NativeLayerStub;

  suiteSetup(function() {
    setupTestListenerElement();
  });

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    // Create destinations.
    nativeLayer = new NativeLayerStub();
    NativeLayerImpl.setInstance(nativeLayer);

    const model = document.createElement('print-preview-model');
    document.body.appendChild(model);
  });

  async function createDialog(defaultId: string = 'FooDevice') {
    // Create destination settings, so  that the user manager is created.
    const destinationSettings =
        document.createElement('print-preview-destination-settings');
    destinationSettings.state = State.READY;
    destinationSettings.disabled = false;
    document.body.appendChild(destinationSettings);

    // Initialize
    destinationSettings.init(
        defaultId /* printerName */, false /* pdfPrinterDisabled */,
        '' /* serializedDefaultDestinationSelectionRulesStr */);
    await nativeLayer.whenCalled('getPrinterCapabilities');
    // Retrieve a reference to dialog
    dialog = destinationSettings.$.destinationDialog.get();
  }

  // Tests that the search input text field is automatically focused when the
  // dialog is shown.
  test('FocusSearchBox', async () => {
    await createDialog();
    const searchInput = dialog.$.searchBox.getSearchInput();
    assertTrue(!!searchInput);
    const whenFocusDone = eventToPromise('focus', searchInput);
    dialog.destinationStore!.startLoadAllDestinations();
    dialog.show();
    return whenFocusDone;
  });

  // Tests that pressing the escape key while the search box is focused
  // closes the dialog if and only if the query is empty.
  test('EscapeSearchBox', async () => {
    await createDialog();
    const searchBox = dialog.$.searchBox;
    const searchInput = searchBox.getSearchInput();
    assertTrue(!!searchInput);
    const whenFocusDone = eventToPromise('focus', searchInput);
    dialog.destinationStore!.startLoadAllDestinations();
    dialog.show();
    await whenFocusDone;
    assertTrue(dialog.$.dialog.open);

    // Put something in the search box.
    const whenSearchChanged = eventToPromise('search-changed', searchBox);
    searchBox.setValue('query');
    await whenSearchChanged;
    assertEquals('query', searchInput.value);

    // Simulate escape
    const whenKeyDown = eventToPromise('keydown', dialog);
    keyDownOn(searchInput, 19, [], 'Escape');
    await whenKeyDown;
    // Dialog should still be open.
    assertTrue(dialog.$.dialog.open);

    // Clear the search box.
    const whenSearchChanged2 = eventToPromise('search-changed', searchBox);
    searchBox.setValue('');
    await whenSearchChanged2;
    assertEquals('', searchInput.value);

    // Simulate escape
    const whenKeyDown2 = eventToPromise('keydown', dialog);
    keyDownOn(searchInput, 19, [], 'Escape');
    await whenKeyDown2;
    // Dialog is closed.
    assertFalse(dialog.$.dialog.open);
  });

  test('SearchDestinationsKorean', async () => {
    const koreanNameDestinations = [
      {
        deviceName: 'id1',
        printerName: '한국',
        printerDescription: '한국',
        printerOptions: {location: '대구'},
      },
      {
        deviceName: 'id2',
        printerName: '김밥',
        printerDescription: '한국',
        printerOptions: {location: '서울'},
      },
    ];
    nativeLayer.setLocalDestinations(koreanNameDestinations);
    await createDialog('id1');

    const searchBox = dialog.$.searchBox;
    const searchInput = searchBox.getSearchInput();
    assertTrue(!!searchInput);
    const whenFocusDone = eventToPromise('focus', searchInput);
    dialog.destinationStore!.startLoadAllDestinations();
    dialog.show();
    await whenFocusDone;
    assertTrue(dialog.$.dialog.open);

    async function queryPrinters(query: string):
        Promise<NodeListOf<PrintPreviewDestinationListItemElement>> {
      const whenSearchChanged = eventToPromise('search-changed', searchBox);
      searchBox.setValue(query);
      await whenSearchChanged;
      await microtasksFinished();
      return dialog.$.printList.shadowRoot.querySelectorAll(
          'print-preview-destination-list-item');
    }

    // Search for the name of the second printer.
    let listItems = await queryPrinters(koreanNameDestinations[1]!.printerName);
    assertEquals(1, listItems.length);
    assertEquals('id2', listItems[0]!.destination!.id);

    // Search for the location of the first printer.
    listItems =
        await queryPrinters(koreanNameDestinations[0]!.printerOptions.location);
    assertEquals(1, listItems.length);
    assertEquals('id1', listItems[0]!.destination!.id);

    // Search for the description, which is the same for both printers.
    listItems =
        await queryPrinters(koreanNameDestinations[0]!.printerDescription);
    assertEquals(2, listItems.length);
    assertEquals('id1', listItems[0]!.destination!.id);
    assertEquals('id2', listItems[1]!.destination!.id);

    // Search for something that doesn't match either printer.
    listItems = await queryPrinters('한강;');
    assertEquals(0, listItems.length);
  });
});
