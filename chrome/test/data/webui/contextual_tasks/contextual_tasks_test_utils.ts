// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.


import type {ContextualTasksAppElement} from 'chrome://contextual-tasks/app.js';
import type {PageRemote} from 'chrome://contextual-tasks/contextual_tasks.mojom-webui.js';
import {browserProxyFactory} from 'chrome://contextual-tasks/contextual_tasks.mojom-webui.js';
import {ToolbarBrowserProxyImpl} from 'chrome://contextual-tasks/contextual_tasks_toolbar_browser_proxy.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestContextualTasksPageHandler, TestToolbarBrowserProxy} from './test_contextual_tasks_browser_proxy.js';

// clang-format off
// <if expr="not is_android or enable_webui_contextual_tasks_composebox">
import type {ContextualTasksComposeboxElement} from 'chrome://contextual-tasks/composebox.js';
import type {ContextualTasksInnerComposeboxElement} from 'chrome://contextual-tasks/contextual_tasks_inner_composebox.js';
import type {PageHandlerRemote as SearchboxPageHandlerRemote} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {assertDeepEquals, assertFalse} from 'chrome://webui-test/chai_assert.js';
// </if>
// clang-format on

// Base64 encoding of a UI handshake request message [1, 2, 3].
// Generated from btoa(String.fromCharCode(...[1, 2, 3]))
export const HANDSHAKE_REQUEST_MESSAGE_BASE64 = 'AQID';



// Byte array of a typical handshake response from the webview.
// Equivalent to base64 decoding 'CgIIAA=='
export const HANDSHAKE_RESPONSE_BYTES = new Uint8Array([10, 2, 8, 0]);

export const FAKE_TOKEN_STRING = '00000000000000001234567890ABCDEF';
export const FAKE_TOKEN_STRING_2 = '00000000000000001234567890ABCDFF';

export const fixtureUrl = 'chrome://webui-test/contextual_tasks/test.html';

export function assertHTMLElement(element: Element|null|undefined):
    asserts element is HTMLElement {
  assertTrue(!!element);
  assertTrue(element instanceof HTMLElement);
}

export function assertStyle(
    element: Element|null, name: string, expected: string, error: string = '') {
  assertTrue(!!element, 'Element is null');
  const actual = window.getComputedStyle(element).getPropertyValue(name).trim();
  assertEquals(expected, actual, error);
}

export function disableAnimationsRecursively(element: Element) {
  const noAnimation = document.createElement('style');
  noAnimation.textContent = `
    :host, * {
    transition: none !important;
    animation: none !important;
    transition-duration: 0s !important;
    animation-duration: 0s !important;
    }
  `;

  if (element.shadowRoot) {
    element.shadowRoot.appendChild(noAnimation);

    const children = element.shadowRoot.querySelectorAll('*');
    children.forEach(child => disableAnimationsRecursively(child));
  }
}

type Constructor<T> = new (...args: any[]) => T;
type Installer<T> = (instance: T) => void;

export function installMock<T extends object>(
    clazz: Constructor<T>, installer?: Installer<T>): TestMock<T> {
  installer = installer ||
      (clazz as unknown as {setInstance: Installer<T>}).setInstance;
  const mock = TestMock.fromClass(clazz);
  installer(mock);
  return mock;
}


export function simulateUserInput(
    inputElement: HTMLInputElement|HTMLTextAreaElement|HTMLElement,
    value: string) {
  if ('value' in inputElement) {
    (inputElement as HTMLInputElement).value = value;
  } else {
    inputElement.innerText = value;
  }
  inputElement.dispatchEvent(
      new Event('input', {bubbles: true, composed: true}));
}

export function getInputValue(
    inputElement: HTMLInputElement|HTMLTextAreaElement|HTMLElement): string {
  if ('value' in inputElement) {
    return (inputElement as HTMLInputElement).value;
  }
  return inputElement.innerText;
}

/**
 * Simulates a 'loadcommit' event on a webview element.
 */
export function simulateLoadCommit(
    webview: HTMLElement, url: string = fixtureUrl) {
  const loadCommitEvent = new Event('loadcommit');
  Object.assign(loadCommitEvent, {isTopLevel: true, url: url});
  webview.dispatchEvent(loadCommitEvent);
}



export async function deleteLastFile(composebox: any) {
  const files = composebox.$.carousel.files;
  const deletedId = files[files.length - 1]!.uuid;
  composebox.$.carousel.dispatchEvent(new CustomEvent('delete-file', {
    detail: {
      uuid: deletedId,
    },
    bubbles: true,
    composed: true,
  }));
  await microtasksFinished();
}

export function getSubmitContainer(composebox: any): HTMLElement|null {
  const submitElement =
      composebox.shadowRoot.querySelector('cr-composebox-submit');
  return submitElement?.$.submitContainer || null;
}

export function getSubmitButton(composebox: any): HTMLButtonElement|null {
  const submitElement =
      composebox.shadowRoot.querySelector('cr-composebox-submit');
  return submitElement?.$.submitIcon || null;
}
export function setupTestHandler(url: string = fixtureUrl) {
  const handler = new TestContextualTasksPageHandler(url);
  const {instance, remote} = browserProxyFactory.createForTest(handler);
  browserProxyFactory.setInstance(instance);
  remote.onCookieSyncCompleted();
  return {handler, callbackRouterRemote: remote};
}

/**
 * Creates and appends a 'contextual-tasks-app' element to the document body.
 * @param url The URL to initialize the test handler with.
 * @param setupHandler Optional callback to configure the test handler before
 *     element creation.
 * @param waitForInitialLoadStart If true, waits for the app's initial load
 *     start to finish.
 * @returns A promise that resolves to an object containing the created app
 *     element, the test handler, and the callback router remote.
 */
export async function createContextualTasksAppElement(
    url: string = fixtureUrl,
    setupHandler?: (
        handler: TestContextualTasksPageHandler,
        callbackRouterRemote: PageRemote) => void,
    waitForInitialLoadStart: boolean = true) {
  const {handler, callbackRouterRemote} = setupTestHandler(url);
  const toolbarProxy = new TestToolbarBrowserProxy();
  ToolbarBrowserProxyImpl.setInstance(toolbarProxy);
  if (setupHandler) {
    setupHandler(handler, callbackRouterRemote);
  }
  const appElement = document.createElement('contextual-tasks-app');

  let promise: Promise<void>|undefined;
  if (waitForInitialLoadStart) {
    const {promise: p, resolve} = Promise.withResolvers<void>();
    promise = p;
    appElement.setOnLoadStartFinishedCallbackForTesting(resolve);
  }

  document.body.appendChild(appElement);

  if (promise) {
    await promise;
  }
  await microtasksFinished();

  return {appElement, handler, callbackRouterRemote, toolbarProxy};
}

// <if expr="not is_android or enable_webui_contextual_tasks_composebox">
export interface CtComposeboxAppParts {
  app: ContextualTasksAppElement;
  wrapper: ContextualTasksComposeboxElement;
  innerComposebox: ContextualTasksInnerComposeboxElement;
}

// Suppresses the initial `<webview>` guest navigation in composebox-only unit
// tests so each mount does not pay guest-process creation and navigation abort
// overhead. Call it before attaching `app` to the document.
export function suppressInitialGuestNavigation(app: ContextualTasksAppElement) {
  (app as unknown as {maybeLoadPendingUrl_: () => void}).maybeLoadPendingUrl_ =
      () => {};
}

/**
 * Mounts a fresh `<contextual-tasks-app>` and resolves the composebox chain.
 * Mock proxies must already be installed by the caller.
 */
export async function createCtComposeboxApp(): Promise<CtComposeboxAppParts> {
  const app = document.createElement('contextual-tasks-app');
  suppressInitialGuestNavigation(app);
  document.body.appendChild(app);
  await microtasksFinished();
  const wrapper = app.$.composebox;
  return {app, wrapper, innerComposebox: wrapper.$.composebox};
}

export const ADD_FILE_CONTEXT_FN = 'addFileContext';
export const ADD_TAB_CONTEXT_FN = 'addTabContext';

export async function uploadFileAndVerify(
    token: Object, file: File, composebox: any,
    mockSearchboxPageHandler: TestMock<SearchboxPageHandlerRemote>,
    expectedInitialFilesCount: number = 0) {
  // Assert initial file count if 0 -> carousel should not render.
  if (expectedInitialFilesCount === 0) {
    assertFalse(
        !!composebox.shadowRoot.querySelector('#carousel'),
        'Files should be empty and carousel should not render.');
  }

  mockSearchboxPageHandler.resetResolver(ADD_FILE_CONTEXT_FN);
  mockSearchboxPageHandler.setResultFor(
      ADD_FILE_CONTEXT_FN, Promise.resolve(token));
  const dataTransfer = new DataTransfer();
  dataTransfer.items.add(file);

  composebox.$.fileInputs.dispatchEvent(new CustomEvent('file-change', {
    detail: {files: dataTransfer.files},
    bubbles: true,
    composed: true,
  }));

  // Must call to upload. Await -> wait for it to be called once.
  await mockSearchboxPageHandler.whenCalled(ADD_FILE_CONTEXT_FN);

  // Must await for file carousel to re-render since are adding files.
  await composebox.updateComplete;
  await microtasksFinished();
  await verifyFileCarouselMatchesUploaded(
      file, composebox, mockSearchboxPageHandler, expectedInitialFilesCount);
}


export async function verifyFileCarouselMatchesUploaded(
    file: File, composebox: any,
    mockSearchboxPageHandler: TestMock<SearchboxPageHandlerRemote>,
    expectedInitialFilesCount: number) {
  // Assert one file.

  // Avoid using $.carousel since may be cached.
  const carousel = composebox.shadowRoot.querySelector('#carousel');

  assertTrue(!!carousel, 'Carousel should be in the DOM');
  const files = carousel.files;

  assertEquals(
      expectedInitialFilesCount + 1,
      files.length,
      `Number of carousel files should be ${expectedInitialFilesCount + 1}`,
  );
  const currentFile = files[files.length - 1];

  assertEquals(currentFile!.type, file.type);
  assertEquals(currentFile!.name, file.name);

  // Assert file is uploaded.
  assertEquals(
      1, mockSearchboxPageHandler.getCallCount(ADD_FILE_CONTEXT_FN),
      'Add file context should be called for this file once.');
  const fileBuffer = await file.arrayBuffer();
  const fileArray = Array.from(new Uint8Array(fileBuffer));

  // Verify identity of latest file with that of uploaded version.
  const allCalls = mockSearchboxPageHandler.getArgs(ADD_FILE_CONTEXT_FN);
  const [fileInfo, fileData] = allCalls[allCalls.length - 1];
  assertEquals(fileInfo.fileName, file.name);
  assertDeepEquals(fileData.bytes, fileArray);
}
// </if>
