// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';

import {loadTimeData} from '//resources/js/load_time_data.js';

import {ExplainFulfillment, ExplainFulfillmentRemote} from './explain_fulfillment.mojom-webui.js';
import type {ExplainFulfillmentInterface} from './explain_fulfillment.mojom-webui.js';
import {renderMarkdown} from './markdown.js';

// The card for the C++'s `ExplainSuggestion`. Shows the explanation, and has
// the browser open Gemini.
export class ExplainFulfillmentElement extends HTMLElement {
  static get is() {
    return 'glic-explain-fulfillment';
  }

  // Set by create(). Tests may replace it.
  fulfillment: ExplainFulfillmentInterface|null = null;

  connectedCallback() {
    const explanation = document.createElement('div');
    explanation.className = 'explanation';
    // The CSS eases the text in once `aria-busy` is false.
    explanation.ariaBusy = 'true';
    explanation.ariaLive = 'polite';
    // Shimmering grey bars until the explanation replaces them.
    const ghostLoader = document.createElement('div');
    ghostLoader.className = 'ghost-loader';
    ghostLoader.ariaHidden = 'true';
    for (let i = 0; i < 4; i++) {
      ghostLoader.append(document.createElement('div'));
    }
    explanation.append(ghostLoader);
    // Links search for their text.
    explanation.addEventListener('click', e => {
      const link = (e.target as Element).closest('a');
      if (link) {
        e.preventDefault();
        this.fulfillment?.openTabForSearch(link.textContent);
      }
    });
    const closeButton = document.createElement('cr-icon-button');
    closeButton.className = 'close-button';
    const closeLabel = loadTimeData.getString('close');
    closeButton.ariaLabel = closeLabel;
    closeButton.title = closeLabel;
    closeButton.addEventListener('click', () => {
      this.dispatchEvent(new CustomEvent('close-click', {bubbles: true}));
    });
    const disclaimer = document.createElement('div');
    disclaimer.className = 'disclaimer';
    disclaimer.textContent = loadTimeData.getString('sharingDisclaimer');
    const content = document.createElement('div');
    content.className = 'content';
    content.append(explanation, closeButton, disclaimer);
    const askGemini = document.createElement('cr-button');
    askGemini.className = 'ask-gemini';
    const askGeminiIcon = document.createElement('div');
    askGeminiIcon.className = 'ask-gemini-icon';
    askGeminiIcon.slot = 'prefix-icon';
    askGemini.append(askGeminiIcon, loadTimeData.getString('askGeminiMore'));
    askGemini.addEventListener('click', () => this.fulfillment?.askGemini());
    this.replaceChildren(content, askGemini);
    this.fulfillment?.getExplanation()
        .then(
            response => {
              if (!explanation.isConnected) {
                return;
              }
              explanation.replaceChildren(renderMarkdown(response.explanation));
              let charCount = 0;
              let wordCount = 0;
              for (const block of explanation.querySelectorAll('p, li')) {
                const text = block.textContent;
                charCount += text.length;
                const trimmed = text.trim();
                if (trimmed) {
                  wordCount += trimmed.split(/\s+/).length;
                }
              }
              this.fulfillment?.onExplanationShown(
                  charCount, wordCount,
                  explanation.querySelectorAll('a').length);
            },
            // E.g. the browser dropped the channel without replying.
            () => {
              if (!explanation.isConnected) {
                return;
              }
              explanation.textContent = loadTimeData.getString('errorNotice');
              askGemini.remove();
            })
        .finally(() => {
          explanation.ariaBusy = 'false';
        });
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'glic-explain-fulfillment': ExplainFulfillmentElement;
  }
}

customElements.define(ExplainFulfillmentElement.is, ExplainFulfillmentElement);

export function create() {
  const remote = new ExplainFulfillmentRemote();
  const element = document.createElement('glic-explain-fulfillment');
  element.fulfillment = remote;
  // The browser shows the Quick Answers FRE if the user hasn't accepted it.
  const consent = () =>
      element.fulfillment!.requestConsent().then(result => result.accepted);
  return {
    element,
    interfaceName: ExplainFulfillment.$interfaceName,
    remote,
    consent,
  };
}
