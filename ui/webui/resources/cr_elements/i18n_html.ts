// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Drop-in replacement for Lit's `html` tagged template literal
 * that resolves static `$i18n{key}` placeholders directly in the template's
 * static string segments via `loadTimeData`, once per template call site.
 *
 * Compared to `${this.i18n('key')}`, resolving `$i18n{key}` inside the cached
 * `TemplateStringsArray` avoids creating Lit `Part` objects and DOM marker
 * comment nodes for static strings, keeping re-render cost and DOM node count
 * identical to C++ `$i18n{}` replacement while eliminating browser-process JS
 * rewriting and enabling static bundles / V8 code caching.
 *
 * Security: Only HTML-escaped `$i18n{key}` is supported. `$i18nRaw{key}` is
 * intentionally disallowed to preserve Trusted Types / `parseHtmlSubset()`
 * sanitization; for strings containing markup, use
 * `.innerHTML="${this.i18nAdvanced('key')}"`.
 */

import {assert, assertNotReached} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {htmlEscape} from '//resources/js/util.js';
import {html as litHtml} from '//resources/lit/v3_0/lit.rollup.js';
import type {TemplateResult} from '//resources/lit/v3_0/lit.rollup.js';

const PLACEHOLDER_PREFIX = '$i18n';
const HTML_TEMPLATE_START_MARKER = '<!--_html_template_start_-->';
const CHAR_OPEN_BRACE = 123;  // '{'

let templateCache = new WeakMap<TemplateStringsArray, TemplateStringsArray>();

/**
 * Clears the resolved template cache for this module instance. Intended for
 * unit tests of `i18n_html.ts` itself; `optimize_webui = true` bundles inline
 * their own copy of this module, so bundled WebUIs that need to clear their
 * cache in tests must re-export this helper from their entry point.
 */
export function resetI18nHtmlCacheForTesting() {
  templateCache = new WeakMap();
}

/**
 * Validates that |strings| has the shape of a JS tagged template literal array
 * with an own `raw` property (matching Lit's `hasOwnProperty('raw')` guard;
 * prevents laundering plain arrays such as `html([str])` past Lit's Trusted
 * Types check).
 */
function isValidTemplateStringsArray(strings: TemplateStringsArray): boolean {
  return Array.isArray(strings) && strings.length > 0 &&
      Object.hasOwn(strings, 'raw') && Array.isArray(strings.raw);
}

/**
 * Replaces all `$i18n{key}` placeholders within a single static template
 * segment with HTML-escaped localized strings from `loadTimeData`.
 */
function resolveSegment(segment: string, firstIdx: number): string {
  let out = '';
  let last = 0;
  let idx = firstIdx;

  while (idx !== -1) {
    out += segment.slice(last, idx);
    const afterPrefix = idx + PLACEHOLDER_PREFIX.length;

    if (segment.charCodeAt(afterPrefix) !== CHAR_OPEN_BRACE) {
      if (segment.startsWith('Raw{', afterPrefix)) {
        assertNotReached(
            `$i18nRaw{} is not supported in i18n_html.js (near: ${
                segment.slice(idx, idx + 30)}). Use ` +
            '.innerHTML="${this.i18nAdvanced(...)}" instead.');
      }
      assertNotReached(
          `Malformed $i18n placeholder near: ${segment.slice(idx, idx + 20)}`);
    }

    const keyStart = afterPrefix + 1;
    const end = segment.indexOf('}', keyStart);
    assert(end !== -1, 'Unclosed $i18n placeholder.');

    const key = segment.slice(keyStart, end);
    assert(key.length > 0, 'Empty $i18n key.');

    // Lit only escapes dynamic `${...}` bindings (via DOM APIs); static
    // `TemplateStringsArray` segments are parsed directly via
    // `<template>.innerHTML`, so localized strings must be HTML-escaped here.
    out += htmlEscape(loadTimeData.getString(key));
    last = end + 1;
    idx = segment.indexOf(PLACEHOLDER_PREFIX, last);
  }

  return out + segment.slice(last);
}

/**
 * Returns a cached `TemplateStringsArray` with all `$i18n{key}` placeholders
 * resolved. Reusing the exact same array identity on subsequent renders allows
 * Lit's internal template cache to reuse the compiled `<template>` with zero
 * additional `Part` allocations or comment marker nodes.
 */
function resolveI18nTemplateStrings(strings: TemplateStringsArray):
    TemplateStringsArray {
  const cached = templateCache.get(strings);
  if (cached !== undefined) {
    return cached;
  }

  assert(
      isValidTemplateStringsArray(strings), 'Invalid template strings array.');

  const len = strings.length;
  let resolved: string[]|null = null;

  for (let i = 0; i < len; i++) {
    const segment = strings[i];
    assert(typeof segment === 'string', 'Invalid template strings array.');
    if (i === 0) {
      assert(
          !segment.includes(HTML_TEMPLATE_START_MARKER),
          'Remove <!--_html_template_start_--> when using i18n_html.js to ' +
              'avoid double i18n replacement by C++.');
    }
    const firstIdx = segment.indexOf(PLACEHOLDER_PREFIX);
    if (firstIdx === -1) {
      if (resolved !== null) {
        resolved[i] = segment;
      }
      continue;
    }

    if (resolved === null) {
      resolved = new Array<string>(len);
      for (let j = 0; j < i; j++) {
        resolved[j] = strings[j]!;
      }
    }
    resolved[i] = resolveSegment(segment, firstIdx);
  }

  if (resolved === null) {
    templateCache.set(strings, strings);
    return strings;
  }

  // Match the `TemplateStringsArray` shape expected by Lit
  // (`hasOwnProperty('raw')`).
  Object.defineProperty(resolved, 'raw', {value: resolved});
  const result = resolved as unknown as TemplateStringsArray;
  templateCache.set(strings, result);
  return result;
}

/**
 * Tagged template literal wrapping Lit's `html` with lazy, once-per-template
 * `$i18n{key}` substitution.
 */
export function html(
    strings: TemplateStringsArray, ...values: unknown[]): TemplateResult {
  return litHtml(resolveI18nTemplateStrings(strings), ...values);
}
