// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://contextual-tasks/app.js';

import {isFullWebView} from 'chrome://contextual-tasks/web_view_type.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {fixtureUrl, setupTestHandler} from './contextual_tasks_test_utils.js';

// Registers the hooks shared by the suites below, which are separate so that
// each one can run as its own browser test.
function installWebviewTestHooks() {
  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues(
        {chrome_host: '', googleSearchHostOverride: ''});
  });

  teardown(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });
}

suite('ContextualTasksWebviewTest UrlParams', () => {
  installWebviewTestHooks();

  test('webview preserves gsc param if explicitly in url', async () => {
    setupTestHandler(fixtureUrl);

    const appElement = document.createElement('contextual-tasks-app');
    document.body.appendChild(appElement);
    await microtasksFinished();

    const threadFrame = appElement.$.threadFrame;

    if (!isFullWebView(threadFrame)) {
      return;
    }

    const completionPromise = new Promise<void>(resolve => {
      const listener = (details:
                            chrome.webRequest.OnBeforeSendHeadersDetails) => {
        threadFrame.request.onBeforeSendHeaders.removeListener(listener);
        const url = new URL(details.url);
        assertEquals(
            '3', url.searchParams.get('gsc'), 'gsc param should be preserved');
        resolve();
        return {};
      };

      threadFrame.request.onBeforeSendHeaders.addListener(
          listener, {urls: ['<all_urls>']}, ['requestHeaders']);
    });

    threadFrame.src = 'https://www.google.com/?gsc=3';
    await completionPromise;
  });

  test('webview adds gsc param when in side panel', async () => {
    setupTestHandler(fixtureUrl);

    const appElement = document.createElement('contextual-tasks-app');
    document.body.appendChild(appElement);
    await microtasksFinished();

    const threadFrame = appElement.$.threadFrame;

    if (!isFullWebView(threadFrame)) {
      return;
    }

    const completionPromise = new Promise<void>(resolve => {
      const listener =
          (details: chrome.webRequest.OnBeforeSendHeadersDetails) => {
            threadFrame.request.onBeforeSendHeaders.removeListener(listener);
            const url = new URL(details.url);
            assertEquals('2', url.searchParams.get('gsc'));
            resolve();
            return {};
          };

      threadFrame.request.onBeforeSendHeaders.addListener(
          listener, {urls: ['<all_urls>']}, ['requestHeaders']);
    });

    threadFrame.src = 'https://www.google.com/';
    await completionPromise;
  });
});

suite('ContextualTasksWebviewTest HeadersHostAndViewport', () => {
  installWebviewTestHooks();

  test('webview adds user agent to request headers', async () => {
    setupTestHandler(fixtureUrl);

    const appElement = document.createElement('contextual-tasks-app');
    document.body.appendChild(appElement);
    // Wait for app to finish initializing, which includes setting the initial
    // webview URL.
    await microtasksFinished();

    // Get the webview element.
    const threadFrame = appElement.$.threadFrame;

    if (!isFullWebView(threadFrame)) {
      return;
    }

    // Add a promise that will be resolved after the headers contain the OAuth
    // token.
    const headersPromise =
        new Promise<chrome.webRequest.HttpHeaders|undefined>(resolve => {
          const listener =
              (details: chrome.webRequest.OnSendHeadersDetails) => {
                // Remove listener to avoid capturing other requests.
                threadFrame.request.onSendHeaders.removeListener(listener);
                resolve(details.requestHeaders);
              };

          threadFrame.request.onSendHeaders.addListener(
              listener, {urls: ['<all_urls>']}, ['requestHeaders']);
        });

    // Switch the URL to trigger a request. Note, this needs to a real URL or
    // else the request will not actually trigger the listener. However, this
    // does not actually load a URL in the webview, because browsertests use a
    // mock server implementation.
    threadFrame.src = 'https://www.google.com';

    // Verify that the OAuth token was added to the request headers.
    const headers = await headersPromise;
    assertTrue(!!headers, 'Request headers not found');
    const userAgentHeader =
        headers.find(h => h.name.toLowerCase() === 'user-agent');
    assertTrue(!!userAgentHeader, 'User-Agent header not found');
    assertTrue(!!userAgentHeader.value, 'User-Agent header value is empty');
    assertTrue(
        userAgentHeader.value.includes('Cobrowsing/'),
        'User-Agent header does not contain our custom user agent');
  });

  test('webview replaces host when set', async () => {
    loadTimeData.overrideValues({chrome_host: 'corp.google.com'});

    setupTestHandler(fixtureUrl);

    const appElement = document.createElement('contextual-tasks-app');
    document.body.appendChild(appElement);
    await microtasksFinished();

    const threadFrame = appElement.$.threadFrame;

    if (!isFullWebView(threadFrame)) {
      return;
    }

    const completionPromise = new Promise<void>(resolve => {
      const listener =
          (details: chrome.webRequest.OnBeforeSendHeadersDetails) => {
            threadFrame.request.onBeforeSendHeaders.removeListener(listener);
            const url = new URL(details.url);
            assertEquals('corp.google.com', url.host);
            resolve();
            return {};
          };

      threadFrame.request.onBeforeSendHeaders.addListener(
          listener, {urls: ['<all_urls>']}, ['requestHeaders']);
    });

    threadFrame.src = 'https://www.google.com/';
    await completionPromise;
  });

  test(
      'webview rewrites www.google.com to googleSearchHostOverride',
      async () => {
        loadTimeData.overrideValues(
            {googleSearchHostOverride: 'alt.google.com'});

        setupTestHandler(fixtureUrl);

        const appElement = document.createElement('contextual-tasks-app');
        document.body.appendChild(appElement);
        await microtasksFinished();

        const threadFrame = appElement.$.threadFrame;

        if (!isFullWebView(threadFrame)) {
          return;
        }

        const completionPromise = new Promise<void>(resolve => {
          const listener =
              (details: chrome.webRequest.OnBeforeSendHeadersDetails) => {
                threadFrame.request.onBeforeSendHeaders.removeListener(
                    listener);
                const url = new URL(details.url);
                assertEquals('alt.google.com', url.host);
                assertEquals('/search', url.pathname);
                assertEquals('test', url.searchParams.get('q'));
                resolve();
                return {};
              };

          threadFrame.request.onBeforeSendHeaders.addListener(
              listener, {urls: ['<all_urls>']}, ['requestHeaders']);
        });

        threadFrame.src = 'https://www.google.com/search?q=test';
        await completionPromise;

        const otherHostPromise = new Promise<void>(resolve => {
          const listener =
              (details: chrome.webRequest.OnBeforeSendHeadersDetails) => {
                threadFrame.request.onBeforeSendHeaders.removeListener(
                    listener);
                const url = new URL(details.url);
                assertEquals('other.google.com', url.host);
                resolve();
                return {};
              };

          threadFrame.request.onBeforeSendHeaders.addListener(
              listener, {urls: ['<all_urls>']}, ['requestHeaders']);
        });

        threadFrame.src = 'https://other.google.com/search?q=test';
        await otherHostPromise;
      });

  test(
      'webview does not rewrite /sorry/ paths to googleSearchHostOverride',
      async () => {
        loadTimeData.overrideValues(
            {googleSearchHostOverride: 'alt.google.com'});

        setupTestHandler(fixtureUrl);

        const appElement = document.createElement('contextual-tasks-app');
        document.body.appendChild(appElement);
        await microtasksFinished();

        const threadFrame = appElement.$.threadFrame;

        if (!isFullWebView(threadFrame)) {
          return;
        }

        const completionPromise = new Promise<void>(resolve => {
          const listener =
              (details: chrome.webRequest.OnBeforeSendHeadersDetails) => {
                threadFrame.request.onBeforeSendHeaders.removeListener(
                    listener);
                const url = new URL(details.url);
                assertEquals('www.google.com', url.host);
                assertEquals('/sorry/index', url.pathname);
                resolve();
                return {};
              };

          threadFrame.request.onBeforeSendHeaders.addListener(
              listener, {urls: ['<all_urls>']}, ['requestHeaders']);
        });

        threadFrame.src = 'https://www.google.com/sorry/index';
        await completionPromise;
      });

  test(
      'webview prefers chrome_host over googleSearchHostOverride', async () => {
        loadTimeData.overrideValues({
          chrome_host: 'corp.google.com',
          googleSearchHostOverride: 'alt.google.com',
        });

        setupTestHandler(fixtureUrl);

        const appElement = document.createElement('contextual-tasks-app');
        document.body.appendChild(appElement);
        await microtasksFinished();

        const threadFrame = appElement.$.threadFrame;

        if (!isFullWebView(threadFrame)) {
          return;
        }

        const completionPromise = new Promise<void>(resolve => {
          const listener =
              (details: chrome.webRequest.OnBeforeSendHeadersDetails) => {
                threadFrame.request.onBeforeSendHeaders.removeListener(
                    listener);
                const url = new URL(details.url);
                assertEquals('corp.google.com', url.host);
                resolve();
                return {};
              };

          threadFrame.request.onBeforeSendHeaders.addListener(
              listener, {urls: ['<all_urls>']}, ['requestHeaders']);
        });

        threadFrame.src = 'https://www.google.com/';
        await completionPromise;
      });

  test('webview adds viewport size params', async () => {
    setupTestHandler(fixtureUrl);

    const appElement = document.createElement('contextual-tasks-app');
    // Set a size to ensure getBoundingClientRect returns non-zero values.
    appElement.style.display = 'block';
    appElement.style.width = '800px';
    appElement.style.height = '600px';
    document.body.appendChild(appElement);
    await microtasksFinished();

    const threadFrame = appElement.$.threadFrame;

    if (!isFullWebView(threadFrame)) {
      return;
    }

    const completionPromise = new Promise<void>(resolve => {
      const listener = (details:
                            chrome.webRequest.OnBeforeSendHeadersDetails) => {
        threadFrame.request.onBeforeSendHeaders.removeListener(listener);
        const url = new URL(details.url);
        assertTrue(url.searchParams.has('biw'), 'biw param should be set');
        assertTrue(url.searchParams.has('bih'), 'bih param should be set');
        assertTrue(
            parseInt(url.searchParams.get('biw')!) > 0,
            'biw should be greater than 0');
        assertTrue(
            parseInt(url.searchParams.get('bih')!) > 0,
            'bih should be greater than 0');
        resolve();
        return {};
      };

      threadFrame.request.onBeforeSendHeaders.addListener(
          listener, {urls: ['<all_urls>']}, ['requestHeaders']);
    });

    threadFrame.src = 'https://www.google.com/';
    await completionPromise;
  });
});

suite('ContextualTasksWebviewTest PermissionRequest', () => {
  installWebviewTestHooks();

  function dispatchPermissionRequest(
      threadFrame: HTMLElement, permission: string,
      url: string): {allowed: boolean, denied: boolean} {
    let allowed = false;
    let denied = false;
    const event = Object.assign(
        new CustomEvent('permissionrequest', {
          bubbles: true,
          cancelable: true,
        }),
        {
          permission,
          request: {
            url,
            allow: () => {
              allowed = true;
            },
            deny: () => {
              denied = true;
            },
          },
        });

    threadFrame.dispatchEvent(event);
    return {allowed, denied};
  }

  async function createThreadFrame() {
    setupTestHandler(fixtureUrl);

    const appElement = document.createElement('contextual-tasks-app');
    document.body.appendChild(appElement);
    await microtasksFinished();

    const threadFrame = appElement.$.threadFrame;
    assertTrue(!!threadFrame, 'Thread frame not found');
    return threadFrame;
  }

  test('geolocation allowed for exact google base origin', async () => {
    // Pin the origin so the test doesn't depend on the Google search host
    // override.
    const originalGoogleBaseOrigin = loadTimeData.getString('googleBaseOrigin');
    loadTimeData.overrideValues({googleBaseOrigin: 'https://www.google.com'});
    try {
      const threadFrame = await createThreadFrame();
      const result = dispatchPermissionRequest(
          threadFrame, 'geolocation', 'https://www.google.com/search?q=test');
      assertTrue(result.allowed);
      assertFalse(result.denied);
    } finally {
      loadTimeData.overrideValues({googleBaseOrigin: originalGoogleBaseOrigin});
    }
  });

  test('geolocation denied for non-matching origins and urls', async () => {
    const threadFrame = await createThreadFrame();
    const disallowedUrls = [
      'https://example.com/page',
      'https://sites.google.com/page',
      'https://evil.googleusercontent.com/page',
      'http://www.google.com/search?q=test',
      'https://www.google.com:8443/search?q=test',
      'about:blank',
      'not-a-valid-url',
      '',
    ];
    for (const url of disallowedUrls) {
      const result = dispatchPermissionRequest(threadFrame, 'geolocation', url);
      assertFalse(result.allowed, `Expected geolocation denied for ${url}`);
      assertTrue(result.denied, `Expected explicit deny for ${url}`);
    }
  });

  test('geolocation denied when googleBaseOrigin is empty', async () => {
    const originalGoogleBaseOrigin =
        loadTimeData.valueExists('googleBaseOrigin') ?
        loadTimeData.getString('googleBaseOrigin') :
        '';
    loadTimeData.overrideValues({googleBaseOrigin: ''});
    try {
      const threadFrame = await createThreadFrame();
      const result = dispatchPermissionRequest(
          threadFrame, 'geolocation', 'https://www.google.com/search?q=test');
      assertFalse(result.allowed);
      assertTrue(result.denied);
    } finally {
      loadTimeData.overrideValues({googleBaseOrigin: originalGoogleBaseOrigin});
    }
  });

  test('download permission allowed', async () => {
    const threadFrame = await createThreadFrame();
    const result = dispatchPermissionRequest(
        threadFrame, 'download', 'https://www.google.com/image.png');
    assertTrue(result.allowed);
    assertFalse(result.denied);
  });

  test('unhandled permission denied by default', async () => {
    const threadFrame = await createThreadFrame();
    const result = dispatchPermissionRequest(
        threadFrame, 'media', 'https://www.google.com/');
    assertFalse(result.allowed);
    assertTrue(result.denied);
  });
});
