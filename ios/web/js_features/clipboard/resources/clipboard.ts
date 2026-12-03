// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Overrides the navigator.clipboard API methods to intercept
 * them and send them to the native code for approval.
 *
 * This script ensures that calls to the clipboard API are handled sequentially,
 * as specified by https://w3c.github.io/clipboard-apis/#clipboard-task-source.
 * If method call A happens before method call B, it is guaranteed that the
 * promise for method call A will be settled (fulfilled or rejected) before the
 * promise for method call B is. If the browser sends a response for method
 * call B before it has responded to method call A, then the promise for A will
 * be rejected, and only then will the promise for B be settled.
 */

import {sendDidFinishClipboardReadMessage} from '//ios/web/js_features/clipboard/resources/clipboard_util.js';
import {CrWebApi, gCrWeb} from '//ios/web/public/js_messaging/resources/gcrweb.js';
import {sendWebKitMessage} from '//ios/web/public/js_messaging/resources/utils.js';

/**
 * The maximum number of clipboard requests that can be queued before the
 * oldest one is automatically rejected.
 */
const MAX_PENDING_REQUESTS = 100;

/**
 * Represents a call to a method in the clipboard API that is waiting for
 * settlement (fulfillment or rejection) from the browser.
 */
interface PendingRequest {
  /**
   * The unique ID for this request.
   */
  requestId: number;
  /**
   * The function to call to fulfill the promise. This will call the original
   * native clipboard function.
   */
  fulfill: () => void;
  /**
   * The function to call to reject the promise. This is used when the browser
   * denies the request or when the request is superseded by a newer one.
   */
  reject: (reason?: Error) => void;
}

// A list of all pending clipboard requests, in the order they were made.
const pendingClipboardRequests: PendingRequest[] = [];

// The ID to be assigned to the next clipboard request.
let nextRequestId = 0;

// Capture built-ins at document start so page overrides of
// `Function.prototype.apply` or `navigator.userActivation` cannot bypass or
// break interception.
const reflectApply = Reflect.apply;
const navigatorRef = navigator;
let getUserActivation: (() => UserActivation)|undefined;
if (typeof Navigator !== 'undefined' && Navigator.prototype) {
  getUserActivation =
      Object.getOwnPropertyDescriptor(Navigator.prototype, 'userActivation')
          ?.get;
}

let getUserActivationIsActive: (() => boolean)|undefined;
if (typeof UserActivation !== 'undefined' && UserActivation.prototype) {
  getUserActivationIsActive =
      Object.getOwnPropertyDescriptor(UserActivation.prototype, 'isActive')
          ?.get;
}

/**
 * Returns whether the window currently has transient user activation, using
 * getters captured at document start to resist page-world shadowing.
 */
function hasActiveUserActivation(): boolean {
  if (getUserActivation && getUserActivationIsActive) {
    const activation = reflectApply(getUserActivation, navigatorRef, []);
    return !!activation &&
        reflectApply(getUserActivationIsActive, activation, []) === true;
  }
  return navigatorRef.userActivation?.isActive === true;
}

/**
 * Creates a function that overrides a `Clipboard.prototype` method.
 * The returned function intercepts the call, sends a message to the browser
 * for approval, and only calls the original function after approval is granted.
 * @template T The return type of the original function's promise.
 * @template A The arguments array type of the original function.
 * @param originalFunction The original clipboard method to be called after
 *     approval.
 * @param command The command to send to the native message handler ('write' or
 *     'read').
 * @returns A new function that can be used to override the original method.
 */
function createClipboardOverride<T, A extends unknown[]>(
    originalFunction: (this: Clipboard, ...args: A) => Promise<T>,
    command: string): (this: Clipboard, ...args: A) => Promise<T> {
  // Create a new function that will replace the original clipboard method.
  return function(this: Clipboard, ...args: A): Promise<T> {
    // Use the original clipboard function directly and let WebKit deny the
    // clipboard action if there is no user activation.
    if (!hasActiveUserActivation()) {
      return reflectApply(originalFunction, this, args);
    }

    // If there are too many pending requests, evict the oldest one.
    if (pendingClipboardRequests.length >= MAX_PENDING_REQUESTS) {
      const oldestRequest = pendingClipboardRequests.shift();
      if (oldestRequest) {
        oldestRequest.reject(new Error('Too many pending clipboard requests.'));
      }
    }

    const requestId = nextRequestId++;
    // Create a new promise that will be returned to the caller. This promise
    // will not be settled until the browser responds with approval.
    const promise = new Promise<T>((resolve, reject) => {
      pendingClipboardRequests.push({
        requestId: requestId,
        // When the browser approves, the original function will be called.
        // The new promise will be settled with the result of the original
        // function's promise.
        fulfill: () => {
          reflectApply(originalFunction, this, args)
              .then(resolve, reject)
              .finally(() => {
                if (command === 'read') {
                  sendDidFinishClipboardReadMessage();
                }
              });
        },
        reject: reject,
      });
    });

    sendWebKitMessage('ClipboardHandler', {
      'frameId': gCrWeb.getFrameId(),
      'command': command,
      'requestId': requestId,
    });

    return promise;
  };
}

type ClipboardMethodName = 'writeText'|'write'|'readText'|'read';

/**
 * Installs overrides on `Clipboard.prototype`. This is a no-op if the
 * Clipboard interface is not available (e.g., in an insecure context).
 */
function installClipboardOverrides() {
  // TODO(crbug.com/439544714): Override document.execCommand to intercept
  // 'copy', 'paste', and 'cut' commands for a more comprehensive clipboard
  // interception.
  // The Clipboard API is only available in secure contexts (HTTPS).
  if (typeof Clipboard === 'undefined' || !Clipboard.prototype) {
    return;
  }

  const methods: Array<{
    name: ClipboardMethodName,
    command: 'write' | 'read',
  }> =
      [
        {name: 'writeText', command: 'write'},
        {name: 'write', command: 'write'},
        {name: 'readText', command: 'read'},
        {name: 'read', command: 'read'},
      ];

  for (const {name, command} of methods) {
    const descriptor =
        Object.getOwnPropertyDescriptor(Clipboard.prototype, name);
    if (!descriptor || typeof descriptor.value !== 'function') {
      continue;
    }
    const originalMethod =
        descriptor.value as (this: Clipboard, ...args: unknown[]) =>
            Promise<unknown>;
    // Keep WebIDL-compliant writable/configurable attributes so strict-mode
    // pages that wrap `navigator.clipboard.*` by assignment do not throw.
    Object.defineProperty(Clipboard.prototype, name, {
      value: createClipboardOverride(originalMethod, command),
      writable: true,
      enumerable: descriptor.enumerable ?? true,
      configurable: true,
    });
  }
}

/**
 * Processes the browser's response to a clipboard request.
 * @param resolvedRequestId The ID of the request that has been processed.
 * @param isAllowed Whether the browser approved the request.
 */
function resolveRequest(resolvedRequestId: number, isAllowed: boolean): void {
  let requestResolved = false;

  // Reject all pending requests before `resolvedRequestId` and settle the
  // target request.
  while (pendingClipboardRequests.length > 0) {
    const pendingRequest = pendingClipboardRequests.shift();
    if (pendingRequest) {
      if (pendingRequest.requestId === resolvedRequestId) {
        requestResolved = true;
        // Settle the clipboard request.
        if (isAllowed) {
          pendingRequest.fulfill();
        } else {
          pendingRequest.reject(new Error('Clipboard access denied.'));
        }
        // Newer requests should be left pending.
        break;
      } else {
        // Reject any pending requests happening before `resolvedRequestId`.
        pendingRequest.reject(
            new Error('Clipboard request was superseded by a newer one.'));
      }
    }
  }

  if (!requestResolved) {
    throw new Error(
        'Attempted to resolve clipboard request that was not pending. ' +
        'Request id: ' + resolvedRequestId);
  }
}

const clipboardApi = new CrWebApi('clipboard');
clipboardApi.addFunction('resolveRequest', resolveRequest);
gCrWeb.registerApi(clipboardApi);

installClipboardOverrides();
