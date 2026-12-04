// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(() => {
  const FONT_STYLESHEET_URLS = new Map<string, string>([
    [
      'google_sans',
      'https://fonts.googleapis.com/css2?family=Google+Sans:opsz,wght@17..18,400;17..18,500&display=swap',
    ],
    [
      'google_sans_flex',
      'https://fonts.googleapis.com/css2?family=Google+Sans+Flex:opsz,wght@6..144,400;6..144,500&display=swap',
    ],
  ]);

  const font = new URLSearchParams(window.location.search).get('font');
  const stylesheetUrl = font ? FONT_STYLESHEET_URLS.get(font) : undefined;
  const head = document.head;

  if (font && stylesheetUrl && head &&
      !head.querySelector('link[data-tab-picker-font]')) {
    const preconnectApi = document.createElement('link');
    preconnectApi.rel = 'preconnect';
    preconnectApi.href = 'https://fonts.googleapis.com';

    const preconnectStatic = document.createElement('link');
    preconnectStatic.rel = 'preconnect';
    preconnectStatic.href = 'https://fonts.gstatic.com';
    preconnectStatic.crossOrigin = '';

    const stylesheet = document.createElement('link');
    stylesheet.rel = 'stylesheet';
    stylesheet.href = stylesheetUrl;
    stylesheet.dataset['tabPickerFont'] = font;

    head.append(preconnectApi, preconnectStatic, stylesheet);
  }
})();
