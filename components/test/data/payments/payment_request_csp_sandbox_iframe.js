// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * Appends an iframe to the document body and resolves once it has loaded.
 * @param {string} url - URL to load in the iframe.
 * @param {string} sandboxAttr - Sandbox attribute value, or empty to omit the
 *     sandbox attribute.
 * @param {string} allowAttr - Permissions policy allow attribute value.
 * @return {Promise<void>}
 */
function appendIframe(url, sandboxAttr, allowAttr) {
  return new Promise((resolve) => {
    const iframe = document.createElement('iframe');
    if (sandboxAttr) {
      iframe.sandbox = sandboxAttr;
    }
    iframe.allow = allowAttr;
    iframe.onload = () => resolve();
    iframe.src = url;
    document.body.appendChild(iframe);
  });
}
