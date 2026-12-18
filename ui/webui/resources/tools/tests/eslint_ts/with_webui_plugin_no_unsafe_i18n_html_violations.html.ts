// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

// Invalid: $i18n{} in helper function outside getHtml() without template
// markers.
export function renderHelper() {
  return html`<div title=$i18n{helperUnquotedAttr}></div>`;
}

// Invalid: nested html template with $i18n{} without outer template markers.
export function renderNestedWithoutMarkers() {
  return html`
    <div>${true ? html`<span>$i18n{nestedNoMarkers}</span>` : ''}</div>
  `;
}

// Invalid: $i18nRaw{} without template markers.
export function renderI18nRawWithoutMarkers() {
  return html`<div>$i18nRaw{rawWithoutMarkers}</div>`;
}

export function getHtml() {
  return html`<!--_html_template_start_-->
    <!-- Invalid: misplaced $i18n{} tokens (attribute names and tag names) -->
    <div $i18n{unquotedAttrName}></div>
    <div $i18n{unquotedAttrNameWithValue}="bar"></div>
    <$i18n{tagNameOpen}></$i18n{tagNameClose}>
    <h$i18n{partialOpenTag}></h$i18n{partialCloseTag}>

    <!-- Invalid: unquoted or single-quoted $i18n{} attribute values -->
    <div title=$i18n{unquotedAttr}></div>
    <div title='$i18n{singleQuotedAttr}'></div>

    <!-- Invalid: $i18n{} in raw-text elements or <script> src -->
    <script>$i18n{inScriptElem}</script>
    <script .src="$i18n{scriptDotSrcProp}"></script>
    <script src="$i18n{scriptSrcAttr}"></script>
    <style>$i18n{inStyleElem}</style>

    <!-- Invalid: $i18n{} in dangerous attributes or Lit property bindings -->
    <iframe srcdoc="$i18n{srcdocAttr}"></iframe>
    <div onclick="$i18n{onclickAttr}"></div>
    <div style="$i18n{styleAttr}"></div>
    <div style="${'color:'} $i18n{styleAfterExpr}"></div>
    <div .innerHTML="$i18n{dotInnerHtmlProp}"></div>

    <!-- Valid cases (should not produce errors) -->
    <div title="$i18n{quotedAttr}">$i18n{textContent}</div>
    <div title="${'prefix'} $i18n{quotedAfterExpr}"></div>
    <!-- <div title=$i18n{commentedAttr}></div> -->
    <img src="$i18n{imgSrcAttr}">
    <div title="<$i18n{quotedLt}>"></div>
    <style-foo>$i18n{inStyleFoo}</style-foo>
    ${true ? html`<div>$i18n{nestedInMarkedTemplate}</div>` : ''}
    <div>$i18nRaw{rawInMarkedTemplate}</div>
  <!--_html_template_end_-->`;
}
