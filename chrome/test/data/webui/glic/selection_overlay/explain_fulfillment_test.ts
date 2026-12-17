// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {loadTimeData} from '//resources/js/load_time_data.js';
import {createExplainFulfillment, ExplainFulfillment} from 'chrome-untrusted://glic/selection_overlay.js';
import type {ExplainFulfillmentElement, ExplainFulfillmentInterface} from 'chrome-untrusted://glic/selection_overlay.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import {whenAttributeIs} from 'chrome-untrusted://webui-test/test_util.js';

class FakeExplainFulfillment implements ExplainFulfillmentInterface {
  consent = true;
  explanationText = 'An explanation of [Paris](https://a.test).';
  askGeminiCount = 0;
  searchQueries: string[] = [];
  shownMetrics:
      Array<{charCount: number, wordCount: number, linkCount: number}> = [];
  explanation: Promise<{explanation: string}>|null = null;

  requestConsent() {
    return Promise.resolve({accepted: this.consent});
  }

  getExplanation() {
    return this.explanation ??
        Promise.resolve({explanation: this.explanationText});
  }

  onExplanationShown(charCount: number, wordCount: number, linkCount: number) {
    this.shownMetrics.push({charCount, wordCount, linkCount});
  }

  openTabForSearch(query: string) {
    this.searchQueries.push(query);
  }

  askGemini() {
    this.askGeminiCount++;
  }
}

suite('ExplainFulfillment', () => {
  let card: ExplainFulfillmentElement;
  let fulfillment: FakeExplainFulfillment;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.resetForTesting({
      askGeminiMore: 'Ask Gemini more about this',
      close: 'Close',
      errorNotice: 'Something went wrong',
      sharingDisclaimer:
          'This page and highlighted text are shared with Google',
    });
    fulfillment = new FakeExplainFulfillment();
    card = document.createElement('glic-explain-fulfillment');
    card.fulfillment = fulfillment;
    document.body.appendChild(card);
    // Let the explanation arrive.
    await new Promise(resolve => setTimeout(resolve));
  });

  test('CreateReturnsCardAndRemote', () => {
    const {element, interfaceName, remote} = createExplainFulfillment();
    assertEquals(ExplainFulfillment.$interfaceName, interfaceName);
    assertEquals('glic-explain-fulfillment', element.localName);
    assertEquals(remote, element.fulfillment);
  });

  test('ConsentAsksTheBrowser', async () => {
    const {element, consent} = createExplainFulfillment();
    element.fulfillment = fulfillment;
    assertTrue(await consent());
    fulfillment.consent = false;
    assertFalse(await consent());
  });

  test('ShowsExplanationWhenAdded', () => {
    const explanation = card.querySelector<HTMLElement>('.explanation')!;
    assertEquals('An explanation of Paris.', explanation.textContent);
    assertEquals('false', explanation.ariaBusy);
    assertEquals('polite', explanation.ariaLive);
    assertDeepEquals(
        [{charCount: 24, wordCount: 4, linkCount: 1}],
        fulfillment.shownMetrics);
  });

  test('ReportsMarkdownMetrics', async () => {
    const markdownFulfillment = new FakeExplainFulfillment();
    markdownFulfillment.explanationText =
        '**Quantum** uses *two* [qubits](https://a.test)\n' +
        '- Item [one](https://b.test)\n' +
        '1. Done [1]';
    const connectedCard = document.createElement('glic-explain-fulfillment');
    connectedCard.fulfillment = markdownFulfillment;
    document.body.appendChild(connectedCard);

    await new Promise(resolve => setTimeout(resolve));
    assertDeepEquals(
        [{charCount: 39, wordCount: 8, linkCount: 2}],
        markdownFulfillment.shownMetrics);
  });

  test('HandlesEmptyAndDetachedExplanations', async () => {
    const emptyFulfillment = new FakeExplainFulfillment();
    emptyFulfillment.explanationText = '';
    const emptyCard = document.createElement('glic-explain-fulfillment');
    emptyCard.fulfillment = emptyFulfillment;
    document.body.appendChild(emptyCard);

    const emptyLinkFulfillment = new FakeExplainFulfillment();
    emptyLinkFulfillment.explanationText = '[](https://a.test)';
    const emptyLinkCard = document.createElement('glic-explain-fulfillment');
    emptyLinkCard.fulfillment = emptyLinkFulfillment;
    document.body.appendChild(emptyLinkCard);

    const detachedFulfillment = new FakeExplainFulfillment();
    const detachedCard = document.createElement('glic-explain-fulfillment');
    detachedCard.fulfillment = detachedFulfillment;
    document.body.appendChild(detachedCard);
    detachedCard.remove();

    await new Promise(resolve => setTimeout(resolve));
    assertDeepEquals(
        [{charCount: 0, wordCount: 0, linkCount: 0}],
        emptyFulfillment.shownMetrics);
    assertDeepEquals(
        [{charCount: 0, wordCount: 0, linkCount: 1}],
        emptyLinkFulfillment.shownMetrics);
    assertDeepEquals([], detachedFulfillment.shownMetrics);
  });

  test('BusyUntilExplanationArrives', async () => {
    let reply!: (response: {explanation: string}) => void;
    const explanation = new Promise<{explanation: string}>(resolve => {
      reply = resolve;
    });
    fulfillment.explanation = explanation;
    const newCard = document.createElement('glic-explain-fulfillment');
    newCard.fulfillment = fulfillment;
    document.body.appendChild(newCard);
    const explanationDiv = newCard.querySelector<HTMLElement>('.explanation')!;
    assertEquals('true', explanationDiv.ariaBusy);
    assertEquals('', explanationDiv.textContent);
    // Screen readers skip the loading bars.
    const ghostLoader =
        explanationDiv.querySelector<HTMLElement>('.ghost-loader');
    assertTrue(!!ghostLoader);
    assertEquals('true', ghostLoader.ariaHidden);

    reply({explanation: 'Late'});
    await whenAttributeIs(explanationDiv, 'aria-busy', 'false');
    assertEquals('Late', explanationDiv.textContent);
    assertEquals('false', explanationDiv.ariaBusy);
    assertEquals(null, explanationDiv.querySelector('.ghost-loader'));
  });

  test('ShowsErrorWhenExplanationFails', async () => {
    const explanation = Promise.reject(new Error('disconnected'));
    fulfillment.explanation = explanation;
    const newCard = document.createElement('glic-explain-fulfillment');
    newCard.fulfillment = fulfillment;
    document.body.appendChild(newCard);
    const explanationDiv = newCard.querySelector<HTMLElement>('.explanation')!;
    await whenAttributeIs(explanationDiv, 'aria-busy', 'false');
    assertEquals('Something went wrong', explanationDiv.textContent);
    assertEquals('false', explanationDiv.ariaBusy);
    assertEquals(null, newCard.querySelector('.ask-gemini'));
  });

  test('LinkSearchesForItsText', () => {
    card.querySelector<HTMLElement>('.explanation a')!.click();
    assertDeepEquals(['Paris'], fulfillment.searchQueries);
  });

  test('AskGeminiButtonAsksGemini', () => {
    const askGemini = card.querySelector<HTMLElement>('.ask-gemini')!;
    assertEquals('Ask Gemini more about this', askGemini.textContent);
    assertTrue(!!askGemini.querySelector('.ask-gemini-icon'));
    askGemini.click();
    assertEquals(1, fulfillment.askGeminiCount);
  });

  test('CloseButtonFiresCloseClick', () => {
    const closeButton = card.querySelector<HTMLElement>('.close-button')!;
    assertEquals('Close', closeButton.ariaLabel);
    assertEquals('Close', closeButton.title);

    let closeClicks = 0;
    // The event bubbles, so the overlay can listen on the card's host.
    document.body.addEventListener(
        'close-click', () => closeClicks++, {once: true});
    closeButton.click();
    assertEquals(1, closeClicks);
  });

  test('ShowsSharingDisclaimer', () => {
    const disclaimer = card.querySelector<HTMLElement>('.disclaimer')!;
    assertEquals(
        'This page and highlighted text are shared with Google',
        disclaimer.textContent);
    // It's plain text, so it's neither focusable nor clickable.
    assertEquals(-1, disclaimer.tabIndex);
    assertEquals(null, disclaimer.querySelector('a, button'));
  });
});
