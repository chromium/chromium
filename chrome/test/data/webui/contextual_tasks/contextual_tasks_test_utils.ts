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
import type {ComposeboxFileCarouselElement} from 'chrome://resources/cr_components/composebox/file_carousel.js';
import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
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
export async function deleteLastFile(
    composebox: ContextualTasksInnerComposeboxElement) {
  const carousel =
      composebox.shadowRoot.querySelector<ComposeboxFileCarouselElement>(
          '#carousel');
  assertTrue(!!carousel);
  const files = carousel.files;
  const deletedId = files[files.length - 1]!.uuid;
  carousel.fire('delete-file', {
    uuid: deletedId,
  });
  await microtasksFinished();
}

export function getSubmitContainer(
    composebox: ContextualTasksInnerComposeboxElement): HTMLElement|null {
  const submitElement =
      composebox.shadowRoot.querySelector('cr-composebox-submit');
  return submitElement?.$.submitContainer || null;
}

export function getSubmitButton(
    composebox: ContextualTasksInnerComposeboxElement): CrIconButtonElement|
    null {
  const submitElement =
      composebox.shadowRoot.querySelector('cr-composebox-submit');
  return submitElement?.$.submitIcon || null;
}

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
// </if>
