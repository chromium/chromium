// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://iwa-dev/install_dialog.js';

import type {CrInputElement} from '//resources/cr_elements/cr_input/cr_input.js';
import {Code} from '//resources/mojo/mojo/public/mojom/base/error.mojom-webui.js';
import type {IwaDevComboboxElement} from 'chrome://iwa-dev/combobox.js';
import {PLACEHOLDER_URL as PROXY_PLACEHOLDER_URL} from 'chrome://iwa-dev/install_dev_proxy_tab.js';
import type {IwaDevInstallDialogElement} from 'chrome://iwa-dev/install_dialog.js';
import {TabIndex} from 'chrome://iwa-dev/install_dialog.js';
import {MIN_FETCH_DELAY_MS} from 'chrome://iwa-dev/install_update_manifest_tab.js';
import type {PageCallbackRouter, UpdateManifest} from 'chrome://iwa-dev/iwa_dev.mojom-webui.js';
import {browserProxyFactory, PageHandlerRemote} from 'chrome://iwa-dev/iwa_dev.mojom-webui.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('<iwa-dev-install-dialog>', () => {
  let dialog: IwaDevInstallDialogElement;
  let installButton: HTMLButtonElement;
  let cancelButton: HTMLButtonElement;
  let handler: TestMock<PageHandlerRemote>&PageHandlerRemote;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = TestMock.fromClass(PageHandlerRemote);
    browserProxyFactory.setInstance({
      handler: handler,
      callbackRouter: {} as unknown as PageCallbackRouter,
    });
    dialog = document.createElement('iwa-dev-install-dialog');
    document.body.appendChild(dialog);

    dialog.showDialog();
    await microtasksFinished();

    installButton =
        dialog.shadowRoot.querySelector<HTMLButtonElement>('.action-button')!;
    assertTrue(!!installButton);

    cancelButton =
        dialog.shadowRoot.querySelector<HTMLButtonElement>('.cancel-button')!;
    assertTrue(!!cancelButton);
  });

  test('displays error message on installation failure', async () => {
    const tabs = dialog.shadowRoot.querySelector('cr-tabs')!;
    tabs.selected = TabIndex.LOCAL_BUNDLE;
    tabs.dispatchEvent(new CustomEvent(
        'selected-changed', {detail: {value: TabIndex.LOCAL_BUNDLE}}));
    await microtasksFinished();

    dialog.startInstallation();
    await microtasksFinished();

    assertTrue(installButton.hasAttribute('disabled'));
    assertEquals('Installing...', installButton.textContent.trim());

    assertTrue(cancelButton.hasAttribute('disabled'));

    const errorMessage = 'Failed to fetch web bundle.';
    dialog.onInstallationFinished(errorMessage);
    await microtasksFinished();

    const crDialog = dialog.$.dialog;
    assertTrue(!!crDialog);
    assertTrue(crDialog.open);

    const errorDiv =
        dialog.shadowRoot.querySelector<HTMLElement>('.error-message');
    assertTrue(!!errorDiv);
    assertEquals(errorMessage, errorDiv.textContent?.trim());
  });

  test('closes dialog on installation success', async () => {
    dialog.startInstallation();
    await microtasksFinished();

    dialog.onInstallationFinished(/*error=*/ null);
    await microtasksFinished();

    const crDialog = dialog.$.dialog;
    assertTrue(!!crDialog);
    assertFalse(crDialog.open);
    assertFalse(!!dialog.shadowRoot.querySelector('.error-message'));
  });

  test('closes dialog on cancel click', async () => {
    const crDialog = dialog.$.dialog;
    assertTrue(!!crDialog);
    assertTrue(crDialog.open);

    cancelButton.click();
    await microtasksFinished();

    assertFalse(crDialog.open);
  });

  suite('Dev Proxy Tab', () => {
    let proxyTab: HTMLElement;
    let input: CrInputElement;

    setup(() => {
      proxyTab =
          dialog.shadowRoot.querySelector('iwa-dev-install-dev-proxy-tab')!;
      assertTrue(!!proxyTab);

      input = proxyTab.shadowRoot!.querySelector<CrInputElement>('cr-input')!;
      assertTrue(!!input);
    });

    test(
        'auto-completes placeholder url on Tab keydown when url input is empty',
        async () => {
          assertEquals('', input.value);
          assertTrue(installButton.disabled);

          const tabEvent =
              new KeyboardEvent('keydown', {key: 'Tab', cancelable: true});
          input.dispatchEvent(tabEvent);
          await microtasksFinished();
          assertTrue(tabEvent.defaultPrevented);
          assertEquals(PROXY_PLACEHOLDER_URL, input.value);
          assertFalse(installButton.disabled);
        });

    test(
        'does not auto-complete placeholder url on modifier+Tab keydown',
        async () => {
          assertEquals('', input.value);
          assertTrue(installButton.disabled);

          for (const modifier of ['shiftKey', 'ctrlKey', 'altKey', 'metaKey'] as
               const) {
            const modifierTabEvent = new KeyboardEvent(
                'keydown', {key: 'Tab', [modifier]: true, cancelable: true});
            input.dispatchEvent(modifierTabEvent);
            await microtasksFinished();
            assertFalse(modifierTabEvent.defaultPrevented);
            assertEquals('', input.value);
            assertTrue(installButton.disabled);
          }

          const tabEvent =
              new KeyboardEvent('keydown', {key: 'Tab', cancelable: true});
          input.dispatchEvent(tabEvent);
          await microtasksFinished();
          assertTrue(tabEvent.defaultPrevented);
          assertEquals(PROXY_PLACEHOLDER_URL, input.value);
          assertFalse(installButton.disabled);
        });

    test('validates proxy url on install click', async () => {
      const invalidUrl = 'invalid-url';
      input.value = invalidUrl;
      input.dispatchEvent(
          new CustomEvent('value-changed', {detail: {value: invalidUrl}}));
      await microtasksFinished();

      let eventFired = false;
      dialog.addEventListener('request-install-from-dev-proxy', () => {
        eventFired = true;
      });

      installButton.click();
      await microtasksFinished();

      // Dialog should show error and NOT emit the install event.
      assertTrue(input.invalid);
      assertEquals('Please enter a valid URL.', input.errorMessage);
      assertFalse(eventFired);
    });

    test('emits install event for valid proxy url', async () => {
      const eventPromise =
          eventToPromise('request-install-from-dev-proxy', dialog);

      const validUrl = 'http://localhost:8080';
      input.value = validUrl;
      input.dispatchEvent(
          new CustomEvent('value-changed', {detail: {value: validUrl}}));
      await microtasksFinished();

      installButton.click();

      const e = await eventPromise as CustomEvent<{url: string}>;

      assertFalse(input.invalid);
      assertEquals(validUrl, e.detail.url);
    });

    test(
        'emits install event on Enter keydown in proxy url input', async () => {
          const eventPromise =
              eventToPromise('request-install-from-dev-proxy', dialog);

          const validUrl = 'http://localhost:8080';
          input.value = validUrl;
          input.dispatchEvent(
              new CustomEvent('value-changed', {detail: {value: validUrl}}));
          await microtasksFinished();

          input.dispatchEvent(new KeyboardEvent('keydown', {key: 'Enter'}));

          const e = await eventPromise as CustomEvent<{url: string}>;
          assertEquals(validUrl, e.detail.url);
        });

    test('clears installation error when tab input changes', async () => {
      const errorMessage = 'Failed to fetch web bundle.';
      dialog.onInstallationFinished(errorMessage);
      await microtasksFinished();

      assertTrue(input.invalid);
      assertEquals(errorMessage, input.errorMessage);
      assertFalse(
          !!dialog.shadowRoot.querySelector<HTMLElement>('.error-message'));

      const newUrl = 'http://localhost:8080';
      input.value = newUrl;
      input.dispatchEvent(
          new CustomEvent('value-changed', {detail: {value: newUrl}}));
      await microtasksFinished();

      assertFalse(input.invalid);
      assertEquals('', input.errorMessage);
    });

    test(
        'resets url and error state when switching tabs or reopening dialog',
        async () => {
          const invalidUrl = 'invalid-url';
          input.value = invalidUrl;
          input.dispatchEvent(
              new CustomEvent('value-changed', {detail: {value: invalidUrl}}));
          await microtasksFinished();

          installButton.click();
          await microtasksFinished();

          assertTrue(input.invalid);
          assertEquals('Please enter a valid URL.', input.errorMessage);
          assertFalse(installButton.disabled);

          // Switch to another tab and verify the tab unmounts.
          const tabs = dialog.shadowRoot.querySelector('cr-tabs')!;
          tabs.selected = TabIndex.LOCAL_BUNDLE;
          tabs.dispatchEvent(new CustomEvent(
              'selected-changed', {detail: {value: TabIndex.LOCAL_BUNDLE}}));
          await microtasksFinished();

          assertFalse(!!dialog.shadowRoot.querySelector(
              'iwa-dev-install-dev-proxy-tab'));

          // Switch back to Dev Proxy tab and verify fresh state.
          tabs.selected = TabIndex.DEV_PROXY;
          tabs.dispatchEvent(new CustomEvent(
              'selected-changed', {detail: {value: TabIndex.DEV_PROXY}}));
          await microtasksFinished();

          proxyTab =
              dialog.shadowRoot.querySelector('iwa-dev-install-dev-proxy-tab')!;
          input =
              proxyTab.shadowRoot!.querySelector<CrInputElement>('cr-input')!;
          assertEquals('', input.value);
          assertFalse(input.invalid);
          assertTrue(installButton.disabled);

          // Populate again, then close and reopen the dialog.
          input.value = invalidUrl;
          input.dispatchEvent(
              new CustomEvent('value-changed', {detail: {value: invalidUrl}}));
          await microtasksFinished();
          installButton.click();
          await microtasksFinished();
          assertTrue(input.invalid);

          cancelButton.click();
          await microtasksFinished();
          assertFalse(!!dialog.shadowRoot.querySelector(
              'iwa-dev-install-dev-proxy-tab'));

          dialog.showDialog();
          await microtasksFinished();

          proxyTab =
              dialog.shadowRoot.querySelector('iwa-dev-install-dev-proxy-tab')!;
          input =
              proxyTab.shadowRoot!.querySelector<CrInputElement>('cr-input')!;
          assertEquals('', input.value);
          assertFalse(input.invalid);
          assertTrue(installButton.disabled);
        });
  });

  suite('Signed Bundle Tab', () => {
    let bundleTab: HTMLElement;

    setup(async () => {
      const tabs = dialog.shadowRoot.querySelector('cr-tabs');
      assertTrue(!!tabs);

      tabs.selected = TabIndex.LOCAL_BUNDLE;
      tabs.dispatchEvent(new CustomEvent(
          'selected-changed', {detail: {value: TabIndex.LOCAL_BUNDLE}}));
      await microtasksFinished();

      bundleTab =
          dialog.shadowRoot.querySelector('iwa-dev-install-local-bundle-tab')!;
      assertTrue(!!bundleTab);
    });

    test('dropzone exists and install button is disabled initially', () => {
      const dropzone =
          bundleTab.shadowRoot!.querySelector<HTMLElement>('.dropzone');
      assertTrue(!!dropzone);
      assertFalse(dropzone.hasAttribute('title'));
      assertTrue(installButton.hasAttribute('disabled'));
    });

    test(
        'selecting file via dropzone click enables install button and shows filename inside dropzone',
        async () => {
          handler.setResultFor(
              'selectLocalWebBundle', Promise.resolve('my_bundle.swbn'));

          const dropzone =
              bundleTab.shadowRoot!.querySelector<HTMLElement>('.dropzone')!;
          dropzone.click();
          await microtasksFinished();

          assertEquals(1, handler.getCallCount('selectLocalWebBundle'));

          assertTrue(dropzone.classList.contains('has-file'));
          assertEquals('my_bundle.swbn', dropzone.getAttribute('title'));
          const fileNameEl =
              bundleTab.shadowRoot!.querySelector('.dropzone-filename');
          assertEquals('my_bundle.swbn', fileNameEl?.textContent?.trim());

          assertFalse(installButton.hasAttribute('disabled'));

          // Test replacing the bundle by clicking the dropzone again.
          handler.setResultFor(
              'selectLocalWebBundle', Promise.resolve('updated_bundle.swbn'));
          dropzone.click();
          await microtasksFinished();

          assertEquals(2, handler.getCallCount('selectLocalWebBundle'));
          assertEquals('updated_bundle.swbn', fileNameEl?.textContent?.trim());
          assertFalse(installButton.hasAttribute('disabled'));
        });

    test(
        'canceling file selection keeps dropzone, keeps install button disabled, and shows no error',
        async () => {
          handler.setResultFor(
              'selectLocalWebBundle', Promise.reject({code: Code.kCancelled}));

          const dropzone =
              bundleTab.shadowRoot!.querySelector<HTMLElement>('.dropzone')!;
          dropzone.click();
          await microtasksFinished();

          assertEquals(1, handler.getCallCount('selectLocalWebBundle'));

          const dropzoneAfter =
              bundleTab.shadowRoot!.querySelector<HTMLElement>('.dropzone');
          assertTrue(!!dropzoneAfter);
          assertTrue(installButton.hasAttribute('disabled'));

          const errorDiv = bundleTab.shadowRoot!.querySelector<HTMLElement>(
              '.error-message');
          assertFalse(!!errorDiv);
        });

    test(
        'selecting invalid file shows error in tab and keeps install button disabled',
        async () => {
          const errorMessage =
              'Invalid file type. Please select a Signed Web Bundle (.swbn) file.';
          handler.setResultFor(
              'selectLocalWebBundle',
              Promise.reject(
                  {code: Code.kInvalidArgument, message: errorMessage}));

          const dropzone =
              bundleTab.shadowRoot!.querySelector<HTMLElement>('.dropzone')!;
          dropzone.click();
          await microtasksFinished();

          assertEquals(1, handler.getCallCount('selectLocalWebBundle'));
          assertTrue(installButton.hasAttribute('disabled'));

          const errorDiv = bundleTab.shadowRoot!.querySelector<HTMLElement>(
              '.error-message');
          assertTrue(!!errorDiv);
          assertEquals(errorMessage, errorDiv.textContent?.trim());
        });

    test(
        'dragover sets drag-over class and notifies browser once', async () => {
          handler.setResultFor('notifyDragBundleEnter', undefined);
          const dropzone =
              bundleTab.shadowRoot!.querySelector<HTMLElement>('.dropzone')!;

          dropzone.dispatchEvent(
              new DragEvent('dragover', {bubbles: true, cancelable: true}));
          await microtasksFinished();
          assertTrue(dropzone.classList.contains('drag-over'));
          assertEquals(1, handler.getCallCount('notifyDragBundleEnter'));

          // Subsequent dragover tick does not repeatedly call
          // notifyDragBundleEnter.
          dropzone.dispatchEvent(
              new DragEvent('dragover', {bubbles: true, cancelable: true}));
          await microtasksFinished();
          assertTrue(dropzone.classList.contains('drag-over'));
          assertEquals(1, handler.getCallCount('notifyDragBundleEnter'));
        });

    test(
        'dragleave with relatedTarget inside dropzone does NOT remove drag-over or notify leave',
        async () => {
          handler.setResultFor('notifyDragBundleEnter', undefined);
          handler.setResultFor('notifyDragBundleLeave', undefined);
          const dropzone =
              bundleTab.shadowRoot!.querySelector<HTMLElement>('.dropzone')!;

          dropzone.dispatchEvent(
              new DragEvent('dragover', {bubbles: true, cancelable: true}));
          await microtasksFinished();
          assertTrue(dropzone.classList.contains('drag-over'));
          assertEquals(1, handler.getCallCount('notifyDragBundleEnter'));

          // Moving mouse onto child element inside dropzone fires dragleave
          // with child as relatedTarget.
          const icon = dropzone.querySelector('cr-icon')!;
          assertTrue(!!icon);
          dropzone.dispatchEvent(new DragEvent('dragleave', {
            bubbles: true,
            cancelable: true,
            relatedTarget: icon,
          }));
          await microtasksFinished();

          // Must remain in drag-over state without notifying leave.
          assertTrue(dropzone.classList.contains('drag-over'));
          assertEquals(0, handler.getCallCount('notifyDragBundleLeave'));
        });

    test(
        'dragleave with relatedTarget outside dropzone removes drag-over and notifies leave',
        async () => {
          handler.setResultFor('notifyDragBundleEnter', undefined);
          handler.setResultFor('notifyDragBundleLeave', undefined);
          const dropzone =
              bundleTab.shadowRoot!.querySelector<HTMLElement>('.dropzone')!;

          dropzone.dispatchEvent(
              new DragEvent('dragover', {bubbles: true, cancelable: true}));
          await microtasksFinished();
          assertTrue(dropzone.classList.contains('drag-over'));

          dropzone.dispatchEvent(new DragEvent('dragleave', {
            bubbles: true,
            cancelable: true,
            relatedTarget: document.body,
          }));
          await microtasksFinished();

          assertFalse(dropzone.classList.contains('drag-over'));
          assertEquals(1, handler.getCallCount('notifyDragBundleLeave'));
        });

    test(
        'drop with valid bundle stages bundle, sets filename, and enables install button',
        async () => {
          handler.setResultFor(
              'stageDroppedLocalWebBundle',
              Promise.resolve('dropped_bundle.swbn'));
          const dropzone =
              bundleTab.shadowRoot!.querySelector<HTMLElement>('.dropzone')!;

          dropzone.dispatchEvent(
              new DragEvent('dragover', {bubbles: true, cancelable: true}));
          await microtasksFinished();
          assertTrue(dropzone.classList.contains('drag-over'));

          dropzone.dispatchEvent(
              new DragEvent('drop', {bubbles: true, cancelable: true}));
          await microtasksFinished();

          assertFalse(dropzone.classList.contains('drag-over'));
          assertEquals(1, handler.getCallCount('stageDroppedLocalWebBundle'));

          assertTrue(dropzone.classList.contains('has-file'));
          const fileNameEl =
              bundleTab.shadowRoot!.querySelector('.dropzone-filename');
          assertEquals('dropped_bundle.swbn', fileNameEl?.textContent?.trim());
          assertFalse(installButton.hasAttribute('disabled'));
        });

    test(
        'drop with invalid file shows error in tab, clears filename, and keeps install button disabled',
        async () => {
          const errorMessage =
              'Invalid file type. Please select a Signed Web Bundle (.swbn) file.';
          handler.setResultFor(
              'stageDroppedLocalWebBundle',
              Promise.reject({message: errorMessage}));
          const dropzone =
              bundleTab.shadowRoot!.querySelector<HTMLElement>('.dropzone')!;

          dropzone.dispatchEvent(
              new DragEvent('drop', {bubbles: true, cancelable: true}));
          await microtasksFinished();

          assertEquals(1, handler.getCallCount('stageDroppedLocalWebBundle'));
          assertFalse(dropzone.classList.contains('has-file'));
          assertTrue(installButton.hasAttribute('disabled'));

          const errorDiv = bundleTab.shadowRoot!.querySelector<HTMLElement>(
              '.error-message');
          assertTrue(!!errorDiv);
          assertEquals(errorMessage, errorDiv.textContent?.trim());
        });

    test(
        'clicking install button emits request-install-from-local-bundle',
        async () => {
          handler.setResultFor(
              'selectLocalWebBundle', Promise.resolve('my_bundle.swbn'));

          const dropzone =
              bundleTab.shadowRoot!.querySelector<HTMLElement>('.dropzone')!;
          dropzone.click();
          await microtasksFinished();

          assertFalse(installButton.hasAttribute('disabled'));

          const eventPromise =
              eventToPromise('request-install-from-local-bundle', dialog);
          installButton.click();
          await eventPromise;
        });

    test(
        'ignores overlapping clicks and repeated keydowns while selecting',
        async () => {
          let resolveSelect!: (name: string) => void;
          handler.setResultFor(
              'selectLocalWebBundle', new Promise<string>(resolve => {
                resolveSelect = resolve;
              }));

          const dropzone =
              bundleTab.shadowRoot!.querySelector<HTMLElement>('.dropzone')!;
          dropzone.click();
          dropzone.click();
          dropzone.dispatchEvent(new KeyboardEvent(
              'keydown', {key: 'Enter', repeat: true, cancelable: true}));
          await microtasksFinished();

          assertEquals(1, handler.getCallCount('selectLocalWebBundle'));

          resolveSelect('my_bundle.swbn');
          await microtasksFinished();
          assertEquals('my_bundle.swbn', dropzone.getAttribute('title'));
        });

    test(
        'prevents default on dragover and drop when disabled or outside dropzone',
        async () => {
          const dropzone =
              bundleTab.shadowRoot!.querySelector<HTMLElement>('.dropzone')!;

          // Outside dropzone on dialog itself: prevents default navigation.
          const dialogDragover =
              new DragEvent('dragover', {bubbles: true, cancelable: true});
          dialog.$.dialog.dispatchEvent(dialogDragover);
          assertTrue(dialogDragover.defaultPrevented);

          const dialogDrop =
              new DragEvent('drop', {bubbles: true, cancelable: true});
          dialog.$.dialog.dispatchEvent(dialogDrop);
          assertTrue(dialogDrop.defaultPrevented);

          // Inside dropzone while installation is in flight (disabled):
          dialog.startInstallation();
          await microtasksFinished();

          const disabledDragover =
              new DragEvent('dragover', {bubbles: true, cancelable: true});
          dropzone.dispatchEvent(disabledDragover);
          assertTrue(disabledDragover.defaultPrevented);
          assertFalse(dropzone.classList.contains('drag-over'));
          assertEquals(0, handler.getCallCount('notifyDragBundleEnter'));

          const disabledDrop =
              new DragEvent('drop', {bubbles: true, cancelable: true});
          dropzone.dispatchEvent(disabledDrop);
          await microtasksFinished();
          assertTrue(disabledDrop.defaultPrevented);
          assertEquals(0, handler.getCallCount('stageDroppedLocalWebBundle'));
        });

    test(
        'ignores non-file text drags without clearing staged bundle',
        async () => {
          handler.setResultFor(
              'selectLocalWebBundle', Promise.resolve('my_bundle.swbn'));
          const dropzone =
              bundleTab.shadowRoot!.querySelector<HTMLElement>('.dropzone')!;
          dropzone.click();
          await microtasksFinished();
          assertFalse(installButton.hasAttribute('disabled'));

          const textData = new DataTransfer();
          textData.setData('text/plain', 'some selected text');

          const dragoverEvent = new DragEvent('dragover', {
            bubbles: true,
            cancelable: true,
            dataTransfer: textData,
          });
          dropzone.dispatchEvent(dragoverEvent);
          await microtasksFinished();
          assertTrue(dragoverEvent.defaultPrevented);
          assertFalse(dropzone.classList.contains('drag-over'));
          assertEquals(0, handler.getCallCount('notifyDragBundleEnter'));

          const dropEvent = new DragEvent('drop', {
            bubbles: true,
            cancelable: true,
            dataTransfer: textData,
          });
          dropzone.dispatchEvent(dropEvent);
          await microtasksFinished();
          assertTrue(dropEvent.defaultPrevented);
          assertEquals(0, handler.getCallCount('stageDroppedLocalWebBundle'));
          assertEquals('my_bundle.swbn', dropzone.getAttribute('title'));
          assertFalse(installButton.hasAttribute('disabled'));
        });

    test(
        'native dialog cancel unmounts tab and calls clearStagedLocalWebBundle',
        async () => {
          handler.setResultFor('clearStagedLocalWebBundle', undefined);

          dialog.$.dialog.getNative().dispatchEvent(
              new Event('cancel', {cancelable: true}));
          await dialog.$.dialog.updateComplete;
          await microtasksFinished();

          assertFalse(!!dialog.shadowRoot.querySelector(
              'iwa-dev-install-local-bundle-tab'));
          assertEquals(1, handler.getCallCount('clearStagedLocalWebBundle'));
        });

    test('switching tabs calls clearStagedLocalWebBundle', async () => {
      handler.setResultFor('clearStagedLocalWebBundle', undefined);
      const tabs = dialog.shadowRoot.querySelector('cr-tabs')!;
      assertTrue(!!tabs);

      tabs.selected = TabIndex.DEV_PROXY;
      tabs.dispatchEvent(new CustomEvent(
          'selected-changed', {detail: {value: TabIndex.DEV_PROXY}}));
      await microtasksFinished();

      assertEquals(1, handler.getCallCount('clearStagedLocalWebBundle'));
    });

    test('canceling dialog calls clearStagedLocalWebBundle', async () => {
      handler.setResultFor('clearStagedLocalWebBundle', undefined);

      cancelButton.click();
      await microtasksFinished();

      assertEquals(1, handler.getCallCount('clearStagedLocalWebBundle'));
    });
  });

  suite('Update Manifest Tab', () => {
    let manifestTab: HTMLElement;
    let input: CrInputElement;
    let fetchButton: HTMLElement;

    setup(async () => {
      const tabs = dialog.shadowRoot.querySelector('cr-tabs');
      assertTrue(!!tabs);

      tabs.selected = TabIndex.UPDATE_MANIFEST;
      tabs.dispatchEvent(new CustomEvent(
          'selected-changed', {detail: {value: TabIndex.UPDATE_MANIFEST}}));
      await microtasksFinished();

      manifestTab = dialog.shadowRoot.querySelector(
          'iwa-dev-install-update-manifest-tab')!;
      assertTrue(!!manifestTab);
      input =
          manifestTab.shadowRoot!.querySelector<CrInputElement>('cr-input')!;
      assertTrue(!!input);

      fetchButton =
          manifestTab.shadowRoot!.querySelector<HTMLElement>('#fetchButton')!;
      assertTrue(!!fetchButton);
    });

    async function fetchUpdateManifest(
        validUrl: string, result: {success?: UpdateManifest, error?: string}) {
      const fetchEventPromise =
          eventToPromise('request-parse-update-manifest-from-url', dialog);

      input.value = validUrl;
      input.dispatchEvent(
          new CustomEvent('value-changed', {detail: {value: validUrl}}));
      await microtasksFinished();

      assertEquals('Fetch', fetchButton.textContent?.trim());
      fetchButton.click();
      const fetchEventResult =
          await fetchEventPromise as CustomEvent<{
            url: string,
            callback: (result: {success?: UpdateManifest, error?: string}) =>
                void,
          }>;

      fetchEventResult.detail.callback(result);
      await new Promise(
          resolve => setTimeout(resolve, MIN_FETCH_DELAY_MS + 10));
      await microtasksFinished();

      return fetchEventResult;
    }

    async function selectComboboxSuggestion(
        combobox: IwaDevComboboxElement, expectedCount: number, index: number) {
      const dropdownButton =
          combobox.shadowRoot.querySelector<HTMLElement>('#dropdownButton')!;
      dropdownButton.dispatchEvent(
          new PointerEvent('pointerdown', {bubbles: true}));
      await microtasksFinished();

      const items = combobox.shadowRoot.querySelectorAll<HTMLButtonElement>(
          '#suggestions .suggestion-item');
      assertEquals(expectedCount, items.length);
      items[index]!.dispatchEvent(
          new PointerEvent('pointerdown', {bubbles: true}));
      await microtasksFinished();
    }

    test('disables install button and hides details initially', () => {
      assertTrue(installButton.disabled);
      assertFalse(!!manifestTab.shadowRoot!.querySelector('#details'));
      assertFalse(
          !!manifestTab.shadowRoot!.querySelector('.placeholder-message'));
    });

    test(
        'shows error for invalid manifest url format on fetch click',
        async () => {
          const invalidUrl = 'invalid-manifest-url';
          input.value = invalidUrl;
          input.dispatchEvent(
              new CustomEvent('value-changed', {detail: {value: invalidUrl}}));
          await microtasksFinished();

          fetchButton.click();
          await microtasksFinished();

          assertTrue(input.invalid);
          assertEquals('Please enter a valid URL.', input.errorMessage);
        });

    test('emits parse request event for valid manifest url', async () => {
      const eventPromise =
          eventToPromise('request-parse-update-manifest-from-url', dialog);

      const validUrl = 'http://localhost:8080/manifest.json';
      input.value = validUrl;
      input.dispatchEvent(
          new CustomEvent('value-changed', {detail: {value: validUrl}}));
      await microtasksFinished();

      fetchButton.click();
      const e =
          await eventPromise as CustomEvent<{
            url: string,
            callback: (result: {success?: UpdateManifest, error?: string}) =>
                void,
          }>;

      assertFalse(input.invalid);
      assertEquals(validUrl, e.detail.url);
      assertTrue(typeof e.detail.callback === 'function');
    });

    test(
        'emits parse request event on Enter keydown in url input', async () => {
          const eventPromise =
              eventToPromise('request-parse-update-manifest-from-url', dialog);

          const validUrl = 'http://localhost:8080/manifest.json';
          input.value = validUrl;
          input.dispatchEvent(
              new CustomEvent('value-changed', {detail: {value: validUrl}}));
          await microtasksFinished();

          input.dispatchEvent(new KeyboardEvent('keydown', {key: 'Enter'}));

          const e =
              await eventPromise as CustomEvent<{
                url: string,
                callback: (
                    result: {success?: UpdateManifest, error?: string}) => void,
              }>;

          assertFalse(input.invalid);
          assertEquals(validUrl, e.detail.url);
        });

    test('updates UI upon successful manifest fetch', async () => {
      await fetchUpdateManifest('http://localhost:8080/manifest.json', {
        success: {
          versions: [{
            version: '1.0.0',
            src: 'http://localhost/app.swbn',
            channels: ['stable'],
          }],
          channels: [{channel: 'stable', displayName: 'Stable'}],
        },
      });

      const successMsg = manifestTab.shadowRoot!.querySelector<HTMLElement>(
          '#fetchSuccessMessage');
      assertTrue(!!successMsg);
      assertEquals(
          'Manifest loaded successfully: 1 version available.',
          successMsg.textContent?.trim());

      const versionSelect =
          manifestTab.shadowRoot!.querySelector<IwaDevComboboxElement>(
              '#versionSelect');
      assertTrue(!!versionSelect);
      assertEquals('1.0.0', versionSelect.value);

      const channelSelect =
          manifestTab.shadowRoot!.querySelector<IwaDevComboboxElement>(
              '#channelSelect');
      assertTrue(!!channelSelect);
      assertEquals('stable', channelSelect.value);

      assertFalse(installButton.disabled);
    });

    test(
        'displays error and disables install when manifest has empty channels',
        async () => {
          await fetchUpdateManifest('http://localhost:8080/manifest.json', {
            success: {
              versions: [{
                version: '1.0.0',
                src: 'http://localhost/app.swbn',
                channels: [],
              }],
              channels: [],
            },
          });

          assertTrue(input.invalid);
          assertEquals(
              'Update manifest does not define any channels.',
              input.errorMessage);
          assertFalse(!!manifestTab.shadowRoot!.querySelector('#details'));
          assertFalse(
              !!manifestTab.shadowRoot!.querySelector('#fetchSuccessMessage'));
          assertTrue(installButton.disabled);
        });

    test(
        'prefers default channel, orders channel above version, and filters ' +
            'versions by channel',
        async () => {
          await fetchUpdateManifest('http://localhost:8080/manifest.json', {
            success: {
              versions: [
                {
                  version: '2.0.0',
                  src: 'http://localhost/app2.swbn',
                  channels: ['canary'],
                },
                {
                  version: '1.0.0',
                  src: 'http://localhost/app1.swbn',
                  channels: ['default', 'beta'],
                },
              ],
              channels: [
                {channel: 'canary', displayName: 'Canary'},
                {channel: 'beta', displayName: 'Beta'},
                {channel: 'default', displayName: 'Default'},
              ],
            },
          });

          const comboboxes =
              manifestTab.shadowRoot!.querySelectorAll<IwaDevComboboxElement>(
                  '#details iwa-dev-combobox');
          assertEquals(2, comboboxes.length);
          assertEquals('channelSelect', comboboxes[0]!.id);
          assertEquals('versionSelect', comboboxes[1]!.id);

          const channelSelect = comboboxes[0]!;
          const versionSelect = comboboxes[1]!;
          const channelRect = channelSelect.getBoundingClientRect();
          const versionRect = versionSelect.getBoundingClientRect();
          assertTrue(channelRect.height > 0);
          assertTrue(versionRect.height > 0);
          assertTrue(channelRect.bottom <= versionRect.top);

          assertEquals(3, channelSelect.options.length);
          assertEquals('default', channelSelect.options[0]!.value);
          assertEquals('beta', channelSelect.options[1]!.value);
          assertEquals('canary', channelSelect.options[2]!.value);
          assertEquals('default', channelSelect.value);

          assertEquals(1, versionSelect.options.length);
          assertEquals('1.0.0', versionSelect.options[0]!.value);
          assertEquals('1.0.0 (Latest)', versionSelect.options[0]!.label);
          assertEquals('1.0.0', versionSelect.value);
          assertFalse(installButton.disabled);

          // Switch to canary channel via combobox dropdown.
          await selectComboboxSuggestion(channelSelect, 3, 2);

          assertEquals('canary', channelSelect.value);
          assertEquals(1, versionSelect.options.length);
          assertEquals('2.0.0', versionSelect.options[0]!.value);
          assertEquals('2.0.0 (Latest)', versionSelect.options[0]!.label);
          assertEquals('2.0.0', versionSelect.value);
          assertFalse(installButton.disabled);

          const installEventPromise =
              eventToPromise('request-install-from-update-manifest', dialog);
          installButton.click();

          const installEvent =
              await installEventPromise as CustomEvent<{
                webBundleUrl: string,
                updateInfo: {updateManifestUrl: string, updateChannel: string},
              }>;
          assertEquals(
              'http://localhost/app2.swbn', installEvent.detail.webBundleUrl);
          assertEquals('canary', installEvent.detail.updateInfo.updateChannel);
        });

    test(
        'falls back to first sorted channel when default channel is absent',
        async () => {
          await fetchUpdateManifest('http://localhost:8080/manifest.json', {
            success: {
              versions: [
                {
                  version: '2.0.0',
                  src: 'http://localhost/app2.swbn',
                  channels: ['stable'],
                },
                {
                  version: '1.0.0',
                  src: 'http://localhost/app1.swbn',
                  channels: ['beta'],
                },
              ],
              channels: [
                {channel: 'stable', displayName: 'Stable'},
                {channel: 'beta', displayName: 'Beta'},
              ],
            },
          });

          const channelSelect =
              manifestTab.shadowRoot!.querySelector<IwaDevComboboxElement>(
                  '#channelSelect')!;
          const versionSelect =
              manifestTab.shadowRoot!.querySelector<IwaDevComboboxElement>(
                  '#versionSelect')!;

          assertEquals(2, channelSelect.options.length);
          assertEquals('beta', channelSelect.options[0]!.value);
          assertEquals('stable', channelSelect.options[1]!.value);
          assertEquals('beta', channelSelect.value);

          assertEquals(1, versionSelect.options.length);
          assertEquals('1.0.0', versionSelect.options[0]!.value);
          assertEquals('1.0.0 (Latest)', versionSelect.options[0]!.label);
          assertEquals('1.0.0', versionSelect.value);
        });

    test(
        'clears version selection and disables install when selected channel ' +
            'has no versions',
        async () => {
          await fetchUpdateManifest('http://localhost:8080/manifest.json', {
            success: {
              versions: [{
                version: '1.0.0',
                src: 'http://localhost/app1.swbn',
                channels: ['default'],
              }],
              channels: [
                {channel: 'default', displayName: 'Default'},
                {channel: 'empty', displayName: 'Empty'},
              ],
            },
          });

          const channelSelect =
              manifestTab.shadowRoot!.querySelector<IwaDevComboboxElement>(
                  '#channelSelect')!;
          const versionSelect =
              manifestTab.shadowRoot!.querySelector<IwaDevComboboxElement>(
                  '#versionSelect')!;

          assertFalse(installButton.disabled);
          assertFalse(versionSelect.disabled);

          channelSelect.dispatchEvent(
              new CustomEvent('value-changed', {detail: {value: 'empty'}}));
          await microtasksFinished();

          assertEquals('empty', channelSelect.value);
          assertEquals(0, versionSelect.options.length);
          assertEquals('', versionSelect.value);
          assertTrue(versionSelect.disabled);
          assertTrue(installButton.disabled);

          let installFired = false;
          dialog.addEventListener(
              'request-install-from-update-manifest', () => {
                installFired = true;
              });
          channelSelect.dispatchEvent(
              new KeyboardEvent('keydown', {key: 'Enter'}));
          await microtasksFinished();
          assertFalse(installFired);

          // Switching back to a channel with versions restores validity.
          channelSelect.dispatchEvent(
              new CustomEvent('value-changed', {detail: {value: 'default'}}));
          await microtasksFinished();

          assertEquals('1.0.0', versionSelect.value);
          assertFalse(versionSelect.disabled);
          assertFalse(installButton.disabled);
        });

    test(
        'sorts versions from latest on top and adds (Latest) postfix',
        async () => {
          await fetchUpdateManifest('http://localhost:8080/manifest.json', {
            success: {
              versions: [
                {
                  version: '1.0.0',
                  src: 'http://localhost/app1.swbn',
                  channels: ['default'],
                },
                {
                  version: '2.1.0',
                  src: 'http://localhost/app3.swbn',
                  channels: ['default'],
                },
                {
                  version: '1.5.0',
                  src: 'http://localhost/app2.swbn',
                  channels: ['default'],
                },
              ],
              channels: [{channel: 'default', displayName: 'Default'}],
            },
          });

          const versionSelect =
              manifestTab.shadowRoot!.querySelector<IwaDevComboboxElement>(
                  '#versionSelect');
          assertTrue(!!versionSelect);

          const options = versionSelect.options;
          assertEquals(3, options.length);

          assertEquals('2.1.0', options[0]!.value);
          assertEquals('2.1.0 (Latest)', options[0]!.label?.trim());

          assertEquals('1.5.0', options[1]!.value);
          assertEquals('1.5.0', options[1]!.label?.trim());

          assertEquals('1.0.0', options[2]!.value);
          assertEquals('1.0.0', options[2]!.label?.trim());

          assertEquals('2.1.0', versionSelect.value);
        });

    test(
        'resets manifest fetched state when url changes after successful fetch',
        async () => {
          await fetchUpdateManifest('http://localhost:8080/manifest.json', {
            success: {
              versions: [{
                version: '1.0.0',
                src: 'http://localhost/app.swbn',
                channels: ['stable'],
              }],
              channels: [{channel: 'stable', displayName: 'Stable'}],
            },
          });

          assertFalse(installButton!.disabled);

          // User modifies URL after successful fetch
          const newUrl = 'http://localhost:8080/new-manifest.json';
          input.value = newUrl;
          input.dispatchEvent(
              new CustomEvent('value-changed', {detail: {value: newUrl}}));
          await microtasksFinished();

          // Install button should now be disabled and details hidden
          assertTrue(installButton!.disabled);
          const versionSelect =
              manifestTab.shadowRoot!.querySelector('#versionSelect');
          assertFalse(!!versionSelect);
        });

    test('emits install event for update manifest on submit', async () => {
      const validUrl = 'http://localhost:8080/manifest.json';
      await fetchUpdateManifest(validUrl, {
        success: {
          versions: [{
            version: '1.0.0',
            src: 'http://localhost/app.swbn',
            channels: ['stable'],
          }],
          channels: [{channel: 'stable', displayName: 'Stable'}],
        },
      });

      const installButton =
          dialog.shadowRoot.querySelector<HTMLButtonElement>('.action-button');
      assertTrue(!!installButton);
      assertFalse(installButton.disabled);

      const installEventPromise =
          eventToPromise('request-install-from-update-manifest', dialog);

      installButton.click();

      const installEvent =
          await installEventPromise as CustomEvent<{
            webBundleUrl: string,
            updateInfo: {updateManifestUrl: string, updateChannel: string},
          }>;

      assertEquals(
          'http://localhost/app.swbn', installEvent.detail.webBundleUrl);
      assertEquals(validUrl, installEvent.detail.updateInfo.updateManifestUrl);
      assertEquals('stable', installEvent.detail.updateInfo.updateChannel);
    });

    test(
        'emits install event on Enter keydown in version select dropdown',
        async () => {
          await fetchUpdateManifest('http://localhost:8080/manifest.json', {
            success: {
              versions: [{
                version: '1.0.0',
                src: 'http://localhost/app.swbn',
                channels: ['stable'],
              }],
              channels: [{channel: 'stable', displayName: 'Stable'}],
            },
          });

          const versionSelect =
              manifestTab.shadowRoot!.querySelector<IwaDevComboboxElement>(
                  '#versionSelect');
          assertTrue(!!versionSelect);

          const installEventPromise =
              eventToPromise('request-install-from-update-manifest', dialog);

          versionSelect.dispatchEvent(
              new KeyboardEvent('keydown', {key: 'Enter'}));

          const installEvent =
              await installEventPromise as CustomEvent<{
                webBundleUrl: string,
                updateInfo: {updateManifestUrl: string, updateChannel: string},
              }>;

          assertEquals(
              'http://localhost/app.swbn', installEvent.detail.webBundleUrl);
        });

    test(
        'emits install event on Enter keydown in channel select dropdown',
        async () => {
          await fetchUpdateManifest('http://localhost:8080/manifest.json', {
            success: {
              versions: [{
                version: '1.0.0',
                src: 'http://localhost/app.swbn',
                channels: ['stable'],
              }],
              channels: [{channel: 'stable', displayName: 'Stable'}],
            },
          });

          const channelSelect =
              manifestTab.shadowRoot!.querySelector<IwaDevComboboxElement>(
                  '#channelSelect');
          assertTrue(!!channelSelect);

          const installEventPromise =
              eventToPromise('request-install-from-update-manifest', dialog);

          channelSelect.dispatchEvent(
              new KeyboardEvent('keydown', {key: 'Enter'}));

          const installEvent =
              await installEventPromise as CustomEvent<{
                webBundleUrl: string,
                updateInfo: {updateManifestUrl: string, updateChannel: string},
              }>;

          assertEquals(
              'http://localhost/app.swbn', installEvent.detail.webBundleUrl);
        });

    test(
        'displays error message when update manifest fetch fails', async () => {
          const errorMessage = 'Manifest fetch failed: 404 Not Found';
          await fetchUpdateManifest(
              'http://localhost:8080/manifest.json', {error: errorMessage});

          assertTrue(input.invalid);
          assertEquals(errorMessage, input.errorMessage);

          const installButton =
              dialog.shadowRoot.querySelector<HTMLButtonElement>(
                  '.action-button');
          assertTrue(!!installButton);
          assertTrue(installButton.disabled);
        });

    test(
        'displays error message when update manifest has empty versions',
        async () => {
          await fetchUpdateManifest(
              'http://localhost:8080/manifest.json',
              {success: {versions: [], channels: []}});

          assertTrue(input.invalid);
          assertEquals(
              'No valid version entries found in update manifest.',
              input.errorMessage);

          const installButton =
              dialog.shadowRoot.querySelector<HTMLButtonElement>(
                  '.action-button');
          assertTrue(!!installButton);
          assertTrue(installButton.disabled);
        });

    test(
        'selects version and channel using combobox suggestions dropdown',
        async () => {
          const validUrl = 'http://localhost:8080/manifest.json';
          await fetchUpdateManifest(validUrl, {
            success: {
              versions: [
                {
                  version: '1.0.0',
                  src: 'http://localhost/app1.swbn',
                  channels: ['stable', 'beta'],
                },
                {
                  version: '2.0.0',
                  src: 'http://localhost/app2.swbn',
                  channels: ['stable', 'beta'],
                },
              ],
              channels: [
                {channel: 'stable', displayName: 'Stable'},
                {channel: 'beta', displayName: 'Beta Channel'},
              ],
            },
          });

          const versionSelect =
              manifestTab.shadowRoot!.querySelector<IwaDevComboboxElement>(
                  '#versionSelect')!;
          assertTrue(!!versionSelect);

          const channelSelect =
              manifestTab.shadowRoot!.querySelector<IwaDevComboboxElement>(
                  '#channelSelect')!;
          assertTrue(!!channelSelect);

          // Open channel suggestions and select stable (index 1 after sorting).
          await selectComboboxSuggestion(channelSelect, 2, 1);

          assertEquals('stable', channelSelect.value);

          // Open version suggestions and select 1.0.0 (index 1).
          await selectComboboxSuggestion(versionSelect, 2, 1);

          assertEquals('1.0.0', versionSelect.value);

          // Submit install.
          const installButton =
              dialog.shadowRoot.querySelector<HTMLButtonElement>(
                  '.action-button')!;
          const installEventPromise =
              eventToPromise('request-install-from-update-manifest', dialog);

          installButton.click();

          const installEvent =
              await installEventPromise as CustomEvent<{
                webBundleUrl: string,
                updateInfo: {updateManifestUrl: string, updateChannel: string},
              }>;

          assertEquals(
              'http://localhost/app1.swbn', installEvent.detail.webBundleUrl);
          assertEquals('stable', installEvent.detail.updateInfo.updateChannel);
        });

    test(
        'resets fetched state and url when switching tabs or closing dialog',
        async () => {
          await fetchUpdateManifest('http://localhost:8080/manifest.json', {
            success: {
              versions: [{
                version: '1.0.0',
                src: 'http://localhost/app.swbn',
                channels: ['stable'],
              }],
              channels: [{channel: 'stable', displayName: 'Stable'}],
            },
          });

          assertTrue(!!manifestTab.shadowRoot!.querySelector('#details'));
          assertFalse(installButton.disabled);

          // Closing the dialog unmounts the active tab.
          cancelButton.click();
          await microtasksFinished();

          assertFalse(!!dialog.shadowRoot.querySelector(
              'iwa-dev-install-update-manifest-tab'));

          // Reopen dialog, navigate to Update Manifest tab, and verify fresh
          // state.
          dialog.showDialog();
          await microtasksFinished();

          const tabs = dialog.shadowRoot.querySelector('cr-tabs')!;
          tabs.selected = TabIndex.UPDATE_MANIFEST;
          tabs.dispatchEvent(new CustomEvent(
              'selected-changed', {detail: {value: TabIndex.UPDATE_MANIFEST}}));
          await microtasksFinished();

          manifestTab = dialog.shadowRoot.querySelector(
              'iwa-dev-install-update-manifest-tab')!;
          input = manifestTab.shadowRoot!.querySelector<CrInputElement>(
              'cr-input')!;
          fetchButton = manifestTab.shadowRoot!.querySelector<HTMLElement>(
              '#fetchButton')!;

          assertEquals('', input.value);
          assertFalse(input.invalid);
          assertFalse(!!manifestTab.shadowRoot!.querySelector('#details'));
          assertFalse(
              !!manifestTab.shadowRoot!.querySelector('#fetchSuccessMessage'));
          assertTrue(installButton.disabled);

          await fetchUpdateManifest('http://localhost:8080/manifest.json', {
            success: {
              versions: [{
                version: '1.0.0',
                src: 'http://localhost/app.swbn',
                channels: ['stable'],
              }],
              channels: [{channel: 'stable', displayName: 'Stable'}],
            },
          });

          assertTrue(!!manifestTab.shadowRoot!.querySelector('#details'));
          assertFalse(installButton.disabled);

          tabs.selected = TabIndex.DEV_PROXY;
          tabs.dispatchEvent(new CustomEvent(
              'selected-changed', {detail: {value: TabIndex.DEV_PROXY}}));
          await microtasksFinished();

          assertFalse(!!dialog.shadowRoot.querySelector(
              'iwa-dev-install-update-manifest-tab'));
          assertTrue(installButton.disabled);

          tabs.selected = TabIndex.UPDATE_MANIFEST;
          tabs.dispatchEvent(new CustomEvent(
              'selected-changed', {detail: {value: TabIndex.UPDATE_MANIFEST}}));
          await microtasksFinished();

          manifestTab = dialog.shadowRoot.querySelector(
              'iwa-dev-install-update-manifest-tab')!;
          input = manifestTab.shadowRoot!.querySelector<CrInputElement>(
              'cr-input')!;
          assertEquals('', input.value);
          assertFalse(!!manifestTab.shadowRoot!.querySelector('#details'));
          assertTrue(installButton.disabled);
        });

    test(
        'ignores in-flight manifest fetch result if unmounted while fetching',
        async () => {
          const fetchEventPromise =
              eventToPromise('request-parse-update-manifest-from-url', dialog);

          const validUrl = 'http://localhost:8080/manifest.json';
          input.value = validUrl;
          input.dispatchEvent(
              new CustomEvent('value-changed', {detail: {value: validUrl}}));
          await microtasksFinished();

          fetchButton.click();
          const fetchEventResult =
              await fetchEventPromise as CustomEvent<{
                url: string,
                callback: (
                    result: {success?: UpdateManifest, error?: string}) => void,
              }>;
          await microtasksFinished();

          assertTrue(input.disabled);

          // Close the dialog while the fetch is still in flight.
          cancelButton.click();
          await microtasksFinished();

          assertFalse(manifestTab.isConnected);

          // Now resolve the stale fetch callback and wait for
          // MIN_FETCH_DELAY_MS.
          fetchEventResult.detail.callback({
            success: {
              versions: [{
                version: '1.0.0',
                src: 'http://localhost/app.swbn',
                channels: ['stable'],
              }],
              channels: [{channel: 'stable', displayName: 'Stable'}],
            },
          });
          await new Promise(
              resolve => setTimeout(resolve, MIN_FETCH_DELAY_MS + 10));
          await microtasksFinished();

          // Stale result must not populate details or enable install button.
          assertFalse(!!manifestTab.shadowRoot!.querySelector('#details'));
          assertFalse(
              !!manifestTab.shadowRoot!.querySelector('#fetchSuccessMessage'));
          assertTrue(installButton.disabled);
        });

    test(
        'displays dialog error on post-fetch bundle install failure and ' +
            'clears on selection change',
        async () => {
          await fetchUpdateManifest('http://localhost:8080/manifest.json', {
            success: {
              versions: [
                {
                  version: '1.0.0',
                  src: 'http://localhost/app1.swbn',
                  channels: ['stable'],
                },
                {
                  version: '2.0.0',
                  src: 'http://localhost/app2.swbn',
                  channels: ['stable'],
                },
              ],
              channels: [{channel: 'stable', displayName: 'Stable'}],
            },
          });

          dialog.startInstallation();
          await microtasksFinished();

          assertTrue(input.disabled);
          assertTrue(fetchButton.hasAttribute('disabled'));

          const errorMessage = 'Failed to download web bundle.';
          dialog.onInstallationFinished(errorMessage);
          await microtasksFinished();

          assertFalse(input.disabled);
          assertFalse(input.invalid);
          const errorDiv =
              dialog.shadowRoot.querySelector<HTMLElement>('.error-message');
          assertTrue(!!errorDiv);
          assertEquals(errorMessage, errorDiv.textContent?.trim());

          // Changing selected version clears the installation error.
          const versionSelect =
              manifestTab.shadowRoot!.querySelector<IwaDevComboboxElement>(
                  '#versionSelect')!;
          versionSelect.dispatchEvent(
              new CustomEvent('value-changed', {detail: {value: '1.0.0'}}));
          await microtasksFinished();

          assertFalse(
              !!dialog.shadowRoot.querySelector<HTMLElement>('.error-message'));
        });
  });
});
