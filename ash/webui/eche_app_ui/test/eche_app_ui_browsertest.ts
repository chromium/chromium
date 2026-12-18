// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Test suite for chrome://eche-app.
 */

import {assertEquals} from 'chrome://webui-test/chai_assert.js';

const HOST_ORIGIN = 'chrome://eche-app';
const GUEST_ORIGIN = 'chrome-untrusted://eche-app';

function loadScript(src: string, isModule = false): Promise<void> {
  return new Promise<void>((resolve, reject) => {
    const script = document.createElement('script');
    if (isModule) {
      script.type = 'module';
    }
    script.src = src;
    script.onload = () => resolve();
    script.onerror = () => reject(new Error(`Failed to load ${src}`));
    document.body.appendChild(script);
  });
}

async function ensureBrowserProxyLoaded(): Promise<void> {
  const hasBrowserProxy =
      Array.from(document.scripts)
          .some(script => script.src.endsWith('/browser_proxy.js'));
  if (hasBrowserProxy) {
    return;
  }
  const guest = document.querySelector('iframe')!;
  guest.removeAttribute('src');
  await loadScript('eche_app.mojom-lite.js');
  await loadScript('message_pipe.js');
  await loadScript('message_types.js');
  await loadScript('browser_proxy.js', /*isModule=*/ true);
}

suite('EcheAppUIBrowserTest', () => {
  // Tests that chrome://eche-app goes somewhere instead of 404ing or crashing.
  test('HasChromeSchemeURL', () => {
    assertEquals(document.title, 'Eche');
    assertEquals(document.location.origin, HOST_ORIGIN);
  });

  // Tests that chrome://eche-app is allowed to frame
  // chrome-untrusted://eche-app.
  test('GuestCanLoad', () => {
    const guest = document.querySelector('iframe')!;
    assertEquals(document.location.origin, HOST_ORIGIN);
    assertEquals(guest.src, GUEST_ORIGIN + '/untrusted_index.html');
  });

  // Tests that browser_proxy.js only forwards allowlisted URL parameters to
  // the untrusted guest iframe.
  test('FiltersGuestIframeUrlParams', async () => {
    await ensureBrowserProxyLoaded();
    const guest = document.querySelector('iframe')!;
    const guestUrl = new URL(guest.src);
    assertEquals(guestUrl.origin, GUEST_ORIGIN);
    assertEquals(guestUrl.pathname, '/untrusted_index.html');
    assertEquals(guestUrl.searchParams.get('package_name'), 'com.fake');
    assertEquals(guestUrl.searchParams.get('visible_app_name'), 'AT&T');
    assertEquals(guestUrl.searchParams.get('timestamp'), '12345');
    assertEquals(guestUrl.searchParams.get('notification_id'), '7');
    assertEquals(guestUrl.searchParams.get('user_id'), '1');
    assertEquals(guestUrl.searchParams.get('disallowed'), null);
    assertEquals(guestUrl.searchParams.get('extra'), null);
    assertEquals(guestUrl.searchParams.get('unknown'), null);
  });

  // Tests that allowed query-string parameters (including empty values) are
  // forwarded while disallowed parameters are dropped.
  test('FiltersSearchParamsForGuestFrame', async () => {
    await ensureBrowserProxyLoaded();
    const guest = document.querySelector('iframe')!;
    const guestUrl = new URL(guest.src);
    assertEquals(guestUrl.origin, GUEST_ORIGIN);
    assertEquals(guestUrl.pathname, '/untrusted_index.html');
    assertEquals(guestUrl.searchParams.get('package_name'), 'com.fake.search');
    assertEquals(guestUrl.searchParams.get('notification_id'), '');
    assertEquals(guestUrl.searchParams.get('disallowed'), null);
    assertEquals(guestUrl.searchParams.get('extra'), null);
  });

  // Tests that when only disallowed parameters are present, no query string
  // is appended to the guest iframe URL.
  test('DropsAllDisallowedUrlParams', async () => {
    await ensureBrowserProxyLoaded();
    const guest = document.querySelector('iframe')!;
    assertEquals(guest.src, GUEST_ORIGIN + '/untrusted_index.html');
  });
});
