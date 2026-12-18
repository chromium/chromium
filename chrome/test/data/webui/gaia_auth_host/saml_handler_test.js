// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {SamlHandler} from 'chrome://chrome-signin/gaia_auth_host/saml_handler.js';
import {assertDeepEquals, assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';

const SAML_HEADER = 'google-accounts-saml';
const VERIFIED_ACCESS_CHALLENGE_HEADER = 'x-verified-access-challenge';
const VERIFIED_ACCESS_RESPONSE_HEADER = 'x-verified-access-challenge-response';

class FakeWebRequestEvent {
  constructor() {
    this.listeners = [];
  }

  addListener(listener, filter, extraInfoSpec) {
    this.listeners.push({listener, filter, extraInfoSpec});
  }

  removeListener(listener) {
    this.listeners =
        this.listeners.filter(entry => entry.listener !== listener);
  }
}

class FakeWebview extends EventTarget {
  constructor() {
    super();
    this.src = '';
    this.request = {
      onBeforeRequest: new FakeWebRequestEvent(),
      onBeforeSendHeaders: new FakeWebRequestEvent(),
      onHeadersReceived: new FakeWebRequestEvent(),
    };
  }

  addContentScripts() {}
  removeContentScripts() {}
}

function getAttestationListeners(webview) {
  const findEntry = (event, url) => {
    const match = event.listeners.find(entry => {
      return entry.filter && entry.filter.urls &&
          entry.filter.urls.length === 1 && entry.filter.urls[0] === url;
    });
    assertTrue(!!match);
    return match;
  };
  const onBeforeRequestEntry =
      findEntry(webview.request.onBeforeRequest, '<all_urls>');
  const onBeforeSendHeadersEntry =
      findEntry(webview.request.onBeforeSendHeaders, '<all_urls>');
  const onHeadersReceivedEntry =
      findEntry(webview.request.onHeadersReceived, '<all_urls>');
  const onMainFrameHttpsRequestEntry =
      findEntry(webview.request.onBeforeRequest, 'https://*/*');
  return {
    onBeforeRequest: onBeforeRequestEntry.listener,
    onBeforeRequestFilter: onBeforeRequestEntry.filter,
    onBeforeSendHeaders: onBeforeSendHeadersEntry.listener,
    onBeforeSendHeadersFilter: onBeforeSendHeadersEntry.filter,
    onHeadersReceived: onHeadersReceivedEntry.listener,
    onHeadersReceivedFilter: onHeadersReceivedEntry.filter,
    onMainFrameHttpsRequest: onMainFrameHttpsRequestEntry.listener,
  };
}

suite('SamlHandlerSuite', function() {
  let webview;
  let samlHandler;
  let listeners;
  let challengeEvents;

  setup(() => {
    webview = new FakeWebview();
    samlHandler = new SamlHandler(webview, /*startsOnSamlPage=*/ false);
    listeners = getAttestationListeners(webview);
    challengeEvents = [];
    samlHandler.addEventListener('challengeMachineKeyRequired', (e) => {
      challengeEvents.push(e.detail);
    });
  });

  teardown(() => {
    samlHandler.unbindFromWebview();
  });

  function startChallenge(sourceUrl, destinationUrl, challenge) {
    listeners.onHeadersReceived({
      url: sourceUrl,
      type: 'main_frame',
      statusCode: 302,
      responseHeaders: [
        {name: VERIFIED_ACCESS_CHALLENGE_HEADER, value: challenge},
      ],
    });
    return listeners.onBeforeRequest({
      url: destinationUrl,
      type: 'main_frame',
    });
  }

  test('VerifiedAccessAttachesResponseToTargetMainFrame', () => {
    const targetUrl = 'https://idp.example/check-device';
    const beforeReq =
        startChallenge('https://idp.example/attest', targetUrl, 'challenge-1');
    assertDeepEquals({redirectUrl: 'javascript:void(0)'}, beforeReq);
    assertEquals(1, challengeEvents.length);

    challengeEvents[0].callback({success: true, response: 'signed-response-1'});
    assertEquals(targetUrl, webview.src);

    const requestHeaders = [];
    const sendResult = listeners.onBeforeSendHeaders({
      url: targetUrl,
      type: 'main_frame',
      requestHeaders,
    });
    assertDeepEquals(
        [{name: VERIFIED_ACCESS_RESPONSE_HEADER, value: 'signed-response-1'}],
        sendResult.requestHeaders);

    // Subsequent requests must not receive the consumed response.
    const followUpHeaders = [];
    assertDeepEquals({}, listeners.onBeforeSendHeaders({
      url: targetUrl,
      type: 'main_frame',
      requestHeaders: followUpHeaders,
    }));
    assertEquals(0, followUpHeaders.length);
  });

  test('VerifiedAccessClearsResponseOnRejectedChallenge', () => {
    const idpTarget = 'https://idp.example/check-device';
    startChallenge('https://idp.example/attest', idpTarget, 'idp-challenge');
    assertEquals(1, challengeEvents.length);

    // First challenge succeeds, storing the response for `idpTarget`.
    challengeEvents[0].callback({success: true, response: 'idp-signed-proof'});
    assertEquals(idpTarget, webview.src);

    // A second challenge arrives before `idpTarget` sends headers and is
    // rejected by the backend.
    const otherTarget = 'https://other.example/collect';
    startChallenge(
        'https://other.example/attest', otherTarget, 'other-challenge');
    assertEquals(2, challengeEvents.length);
    challengeEvents[1].callback({success: false, response: ''});
    assertEquals(otherTarget, webview.src);

    // The rejected navigation must not receive the previous response header.
    const headers = [];
    assertDeepEquals({}, listeners.onBeforeSendHeaders({
      url: otherTarget,
      type: 'main_frame',
      requestHeaders: headers,
    }));
    assertEquals(0, headers.length);
  });

  test('VerifiedAccessIgnoresUnrelatedRequestsBeforeTarget', () => {
    const idpTarget = 'https://idp.example/check-device';
    startChallenge('https://idp.example/attest', idpTarget, 'idp-challenge');
    challengeEvents[0].callback({success: true, response: 'idp-signed-proof'});

    // Non-main-frame requests to the target URL and main-frame requests to
    // other URLs must not receive the response header.
    const xhrHeaders = [];
    assertDeepEquals({}, listeners.onBeforeSendHeaders({
      url: idpTarget,
      type: 'xmlhttprequest',
      requestHeaders: xhrHeaders,
    }));
    assertEquals(0, xhrHeaders.length);

    const wrongUrlHeaders = [];
    assertDeepEquals({}, listeners.onBeforeSendHeaders({
      url: 'https://other.example/page',
      type: 'main_frame',
      requestHeaders: wrongUrlHeaders,
    }));
    assertEquals(0, wrongUrlHeaders.length);

    // The intended main-frame target still receives the response header.
    const targetHeaders = [];
    const sendResult = listeners.onBeforeSendHeaders({
      url: idpTarget,
      type: 'main_frame',
      requestHeaders: targetHeaders,
    });
    assertDeepEquals(
        [{name: VERIFIED_ACCESS_RESPONSE_HEADER, value: 'idp-signed-proof'}],
        sendResult.requestHeaders);
  });

  test('VerifiedAccessPreservesResponseOnSubframeLoadCommit', () => {
    const idpTarget = 'https://idp.example/check-device';
    startChallenge('https://idp.example/attest', idpTarget, 'idp-challenge');
    challengeEvents[0].callback({success: true, response: 'idp-signed-proof'});

    // Subframe commits must not clear the pending top-level response.
    const commitEvent = new Event('loadcommit');
    commitEvent.isTopLevel = false;
    commitEvent.url = 'https://idp.example/subframe';
    webview.dispatchEvent(commitEvent);

    const headers = [];
    const sendResult = listeners.onBeforeSendHeaders({
      url: idpTarget,
      type: 'main_frame',
      requestHeaders: headers,
    });
    assertDeepEquals(
        [{name: VERIFIED_ACCESS_RESPONSE_HEADER, value: 'idp-signed-proof'}],
        sendResult.requestHeaders);
  });

  test('VerifiedAccessClearsResponseOnLoadCommit', () => {
    const idpTarget = 'https://idp.example/check-device';
    startChallenge('https://idp.example/attest', idpTarget, 'idp-challenge');
    challengeEvents[0].callback({success: true, response: 'idp-signed-proof'});

    // A top-level commit clears any pending response before a later request.
    const commitEvent = new Event('loadcommit');
    commitEvent.isTopLevel = true;
    commitEvent.url = 'https://other.example/committed';
    webview.dispatchEvent(commitEvent);

    const headers = [];
    assertDeepEquals({}, listeners.onBeforeSendHeaders({
      url: idpTarget,
      type: 'main_frame',
      requestHeaders: headers,
    }));
    assertEquals(0, headers.length);
  });

  test('VerifiedAccessPreservesResponseWithUsernameAutofill', () => {
    samlHandler.urlParameterToAutofillSAMLUsername = 'login_hint';
    samlHandler.email = 'user@example.com';

    // Enter SAML flow so `onMainFrameHttpsWebRequest_` is active.
    listeners.onHeadersReceived({
      url: 'https://accounts.google.com/lookup',
      type: 'xmlhttprequest',
      statusCode: 200,
      responseHeaders: [{name: SAML_HEADER, value: 'start'}],
    });

    const targetUrl = 'https://idp.example/check-device';
    const autofilledUrl =
        'https://idp.example/check-device?login_hint=user%40example.com';

    listeners.onHeadersReceived({
      url: 'https://idp.example/attest',
      type: 'main_frame',
      statusCode: 302,
      responseHeaders: [
        {name: VERIFIED_ACCESS_CHALLENGE_HEADER, value: 'challenge-1'},
      ],
    });

    // On the initial redirect, autofill defers so `onBeforeRequest_` can cancel
    // the request with `javascript:void(0)`.
    assertDeepEquals({}, listeners.onMainFrameHttpsRequest({
      url: targetUrl,
      type: 'main_frame',
    }));
    assertDeepEquals(
        {redirectUrl: 'javascript:void(0)'}, listeners.onBeforeRequest({
          url: targetUrl,
          type: 'main_frame',
        }));
    assertEquals(1, challengeEvents.length);

    challengeEvents[0].callback({success: true, response: 'signed-response-1'});
    assertEquals(targetUrl, webview.src);

    // An unrelated main-frame autofill redirect must not hijack the target URL.
    const unrelatedAutofilledUrl =
        'https://other.example/page?login_hint=user%40example.com';
    assertDeepEquals(
        {redirectUrl: unrelatedAutofilledUrl},
        listeners.onMainFrameHttpsRequest({
          url: 'https://other.example/page',
          type: 'main_frame',
        }));

    // Rewriting the delayed redirect URL updates the bound target URL so the
    // redirected request still receives the attestation response.
    assertDeepEquals(
        {redirectUrl: autofilledUrl}, listeners.onMainFrameHttpsRequest({
          url: targetUrl,
          type: 'main_frame',
        }));
    assertDeepEquals({}, listeners.onBeforeRequest({
      url: autofilledUrl,
      type: 'main_frame',
    }));

    const unrelatedHeaders = [];
    assertDeepEquals({}, listeners.onBeforeSendHeaders({
      url: unrelatedAutofilledUrl,
      type: 'main_frame',
      requestHeaders: unrelatedHeaders,
    }));
    assertEquals(0, unrelatedHeaders.length);

    const targetHeaders = [];
    const sendResult = listeners.onBeforeSendHeaders({
      url: autofilledUrl,
      type: 'main_frame',
      requestHeaders: targetHeaders,
    });
    assertDeepEquals(
        [{name: VERIFIED_ACCESS_RESPONSE_HEADER, value: 'signed-response-1'}],
        sendResult.requestHeaders);
  });

  test('VerifiedAccessIgnoresXhrChallengeAndRequests', () => {
    assertDeepEquals(['main_frame'], listeners.onBeforeRequestFilter.types);
    assertDeepEquals(['main_frame'], listeners.onBeforeSendHeadersFilter.types);
    assertDeepEquals(
        ['main_frame', 'xmlhttprequest'],
        listeners.onHeadersReceivedFilter.types);

    const idpTarget = 'https://idp.example/check-device';
    startChallenge('https://idp.example/attest', idpTarget, 'idp-challenge');

    // Background XHRs while the challenge response is pending must not reset
    // attestation state.
    assertDeepEquals({}, listeners.onBeforeRequest({
      url: 'https://other.example/xhr-pending',
      type: 'xmlhttprequest',
    }));
    assertDeepEquals({}, listeners.onBeforeSendHeaders({
      url: 'https://other.example/xhr-pending',
      type: 'xmlhttprequest',
      requestHeaders: [],
    }));

    challengeEvents[0].callback({success: true, response: 'idp-signed-proof'});

    // A background XHR returning a 3xx challenge must not clobber the pending
    // main-frame attestation response or start a new challenge.
    listeners.onHeadersReceived({
      url: 'https://other.example/xhr',
      type: 'xmlhttprequest',
      statusCode: 302,
      responseHeaders: [
        {name: VERIFIED_ACCESS_CHALLENGE_HEADER, value: 'xhr-challenge'},
      ],
    });
    assertDeepEquals({}, listeners.onBeforeRequest({
      url: 'https://other.example/xhr-next',
      type: 'xmlhttprequest',
    }));
    assertEquals(1, challengeEvents.length);

    // The pending main-frame redirect still receives its response header.
    const headers = [];
    const sendResult = listeners.onBeforeSendHeaders({
      url: idpTarget,
      type: 'main_frame',
      requestHeaders: headers,
    });
    assertDeepEquals(
        [{name: VERIFIED_ACCESS_RESPONSE_HEADER, value: 'idp-signed-proof'}],
        sendResult.requestHeaders);
  });
});
