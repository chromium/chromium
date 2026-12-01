// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_iconset.js';

import {getTrustedHTML} from 'chrome://resources/js/static_types.js';

const div = document.createElement('div');
div.innerHTML = getTrustedHTML`
<cr-iconset name="ntp-preset-chip">
  <svg>
    <defs>
      <g id="grid-view" viewBox="0 0 14 14">
        <path d="M0 6V0H6V6H0ZM0 14V8H6V14H0ZM8 6V0H14V6H8ZM8 14V8H14V14H8ZM1.5 4.5H4.5V1.5H1.5V4.5ZM9.5 4.5H12.5V1.5H9.5V4.5ZM9.5 12.5H12.5V9.5H9.5V12.5ZM1.5 12.5H4.5V9.5H1.5V12.5Z"/>
      </g>
    </defs>
  </svg>
</cr-iconset>`;

const iconsets = div.querySelectorAll('cr-iconset');
for (const iconset of iconsets) {
  document.head.appendChild(iconset);
}
