// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-test/strings.m.js';
import 'chrome://resources/cr_components/composebox/composebox_match.js';

import {PageHandlerRemote} from 'chrome://resources/cr_components/composebox/composebox.mojom-webui.js';
import {BaseLayout} from 'chrome://resources/cr_components/composebox/composebox_match.js';
import type {ComposeboxMatchElement} from 'chrome://resources/cr_components/composebox/composebox_match.js';
import {ComposeboxProxyImpl} from 'chrome://resources/cr_components/composebox/composebox_proxy.js';
import {createAutocompleteMatch, createFormattedString} from 'chrome://resources/cr_components/search/autocomplete_match_utils.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PageCallbackRouter as SearchboxPageCallbackRouter, PageHandlerRemote as SearchboxPageHandlerRemote} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {ActionIconType, BadgeType, ColorType, SecondaryTextPlacement, SuggestStyle} from 'chrome://resources/mojo/components/omnibox/browser/suggest_template_info.mojom-webui.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {createFormattedStringFragment, createSuggestTemplateInfo} from 'chrome://webui-test/cr_components/searchbox/searchbox_test_utils.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {assertStyle, installMock} from './composebox_test_utils.js';

function getTextContent(
    element: ComposeboxMatchElement, selector: string): string {
  const child = element.shadowRoot.querySelector(selector);
  assertTrue(!!child);
  return child.textContent.trim();
}

function assertInlineSecondaryText(
    element: ComposeboxMatchElement, primary: string, secondary: string) {
  assertEquals(
      'in-front-of-primary-text',
      element.getAttribute('secondary-text-placement'));
  const separator = loadTimeData.getString('searchboxSeparator');
  assertNotEquals('', separator);
  const separatorEl = element.shadowRoot.querySelector('#separator');
  assertTrue(!!separatorEl);
  assertEquals(separator, separatorEl.textContent);
  assertEquals(
      primary + separator + secondary,
      element.$.textContainer.textContent.trim());
  const container = element.shadowRoot.querySelector<HTMLElement>('.container');
  assertTrue(!!container);
  assertEquals(44, container.offsetHeight);
}

suite('ComposeboxMatch', () => {
  let matchElement: ComposeboxMatchElement;
  let searchboxHandler: TestMock<SearchboxPageHandlerRemote>;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    searchboxHandler = TestMock.fromClass(SearchboxPageHandlerRemote);
    installMock(
        PageHandlerRemote,
        mock => ComposeboxProxyImpl.setInstance(new ComposeboxProxyImpl(
            mock as unknown as PageHandlerRemote,
            searchboxHandler as unknown as SearchboxPageHandlerRemote,
            new SearchboxPageCallbackRouter())));

    matchElement = document.createElement('cr-composebox-match');
    document.body.appendChild(matchElement);
    await microtasksFinished();
  });

  test('renders match contents', async () => {
    // Single-row matches don't show their description.
    matchElement.match = createAutocompleteMatch({
      suggestTemplate: createSuggestTemplateInfo({
        primaryText: 'test contents',
        secondaryText: 'test description',
      }),
    });
    await microtasksFinished();

    const contents = matchElement.$.textContainer;
    assertEquals('test contents', contents.textContent.trim());

    // Text without fragments gets one span without a class attribute.
    const span = matchElement.shadowRoot.querySelector('#primaryText span');
    assertTrue(!!span);
    assertFalse(span.hasAttribute('class'));
  });

  test('renders the secondary text below the primary text', async () => {
    matchElement.match = createAutocompleteMatch({
      suggestTemplate: createSuggestTemplateInfo({
        primaryText: 'test contents',
        secondaryText: 'test description',
        secondaryTextPlacement: SecondaryTextPlacement.kBelowPrimaryText,
      }),
    });
    await microtasksFinished();

    assertEquals(
        'below-primary-text',
        matchElement.getAttribute('secondary-text-placement'));
    assertEquals('test contents', getTextContent(matchElement, '#primaryText'));
    assertEquals(
        'test description', getTextContent(matchElement, '#secondaryText'));

    // The two-row height is not fixed; it falls out of the 24px primary line
    // and 20px secondary line inside the 10px of block padding.
    const container =
        matchElement.shadowRoot.querySelector<HTMLElement>('.container');
    assertTrue(!!container);
    assertEquals(64, container.offsetHeight);

    // When selected, the focus indicator should align with the top of the
    // container rather than being offset by the 10px top block padding.
    matchElement.toggleAttribute('selected', true);
    await microtasksFinished();
    const focusIndicator =
        matchElement.shadowRoot.querySelector<HTMLElement>('#focusIndicator');
    assertTrue(!!focusIndicator);
    assertEquals(0, focusIndicator.offsetTop);
    assertEquals(container.offsetHeight, focusIndicator.offsetHeight);
  });

  test('renders no secondary text when the match has none', async () => {
    for (const secondaryTextPlacement
             of [SecondaryTextPlacement.kBelowPrimaryText,
                 SecondaryTextPlacement.kInFrontOfPrimaryText,
    ]) {
      matchElement.match = createAutocompleteMatch({
        suggestTemplate: createSuggestTemplateInfo({
          primaryText: 'test contents',
          secondaryText: null,
          secondaryTextPlacement,
        }),
      });
      await microtasksFinished();

      assertEquals(
          'test contents', matchElement.$.textContainer.textContent.trim());
      const separator = matchElement.shadowRoot.querySelector('#separator');
      assertTrue(!!separator);
      assertEquals('', separator.textContent);
      const secondaryText =
          matchElement.shadowRoot.querySelector('#secondaryText');
      assertTrue(!!secondaryText);
      assertEquals('', secondaryText.textContent);
      // The empty spans don't add a line.
      const container =
          matchElement.shadowRoot.querySelector<HTMLElement>('.container');
      assertTrue(!!container);
      assertEquals(44, container.offsetHeight);
    }
  });

  test(
      'renders inline secondary text for in-front-of-primary-text placement',
      async () => {
        matchElement.style.setProperty(
            '--color-searchbox-results-foreground-dimmed', 'rgb(0, 128, 0)');
        matchElement.style.setProperty(
            '--color-searchbox-results-dim-selected', 'rgb(0, 64, 0)');
        matchElement.match = createAutocompleteMatch({
          suggestTemplate: createSuggestTemplateInfo({
            primaryText: 'test contents',
            secondaryText: 'test description',
            secondaryTextPlacement:
                SecondaryTextPlacement.kInFrontOfPrimaryText,
          }),
        });
        await microtasksFinished();

        assertInlineSecondaryText(
            matchElement, 'test contents', 'test description');

        const secondaryText =
            matchElement.shadowRoot.querySelector('#secondaryText');
        assertTrue(!!secondaryText);
        assertStyle(secondaryText, 'color', 'rgb(0, 128, 0)');
        matchElement.toggleAttribute('selected', true);
        await microtasksFinished();
        assertStyle(secondaryText, 'color', 'rgb(0, 64, 0)');
      });

  test('forces single-line inline secondary text in top chrome', async () => {
    loadTimeData.overrideValues({isTopChromeSearchbox: true});
    const topChromeMatch = document.createElement('cr-composebox-match');
    document.body.appendChild(topChromeMatch);
    try {
      // The server sends below-primary-text placement to the omnibox too, and
      // the top-chrome omnibox popup renders it inline on one line.
      topChromeMatch.match = createAutocompleteMatch({
        suggestTemplate: createSuggestTemplateInfo({
          primaryText: 'test contents',
          secondaryText: 'test description',
          secondaryTextPlacement: SecondaryTextPlacement.kBelowPrimaryText,
        }),
      });
      await microtasksFinished();

      assertInlineSecondaryText(
          topChromeMatch, 'test contents', 'test description');
    } finally {
      topChromeMatch.remove();
      loadTimeData.overrideValues({isTopChromeSearchbox: false});
    }
  });

  test('styles the match text from its fragments', async () => {
    matchElement.match = createAutocompleteMatch({
      suggestTemplate: createSuggestTemplateInfo({
        primaryText: createFormattedString(
            'hello world',
            [
              createFormattedStringFragment({isBolded: true}),
              createFormattedStringFragment(
                  {startIndex: 5, color: ColorType.kSuggestActionHigh}),
            ]),
        secondaryText: createFormattedString(
            'subtitle',
            [
              createFormattedStringFragment(
                  {color: ColorType.kSuggestHintText}),
            ]),
        secondaryTextPlacement: SecondaryTextPlacement.kBelowPrimaryText,
      }),
    });
    await microtasksFinished();

    // Each fragment becomes a span with the classes for its color and weight.
    const primarySpans =
        matchElement.shadowRoot.querySelectorAll('#primaryText span');
    assertEquals(2, primarySpans.length);
    assertEquals('hello', primarySpans[0]!.textContent);
    assertEquals('bolded', primarySpans[0]!.className);
    assertStyle(primarySpans[0]!, 'font-weight', '600');
    assertEquals(' world', primarySpans[1]!.textContent);
    assertEquals('suggest-action-high', primarySpans[1]!.className);
    // No whitespace is rendered between the fragments.
    const primaryText = matchElement.shadowRoot.querySelector('#primaryText');
    assertTrue(!!primaryText);
    assertEquals('hello world', primaryText.textContent);

    const secondarySpans =
        matchElement.shadowRoot.querySelectorAll('#secondaryText span');
    assertEquals(1, secondarySpans.length);
    assertEquals('subtitle', secondarySpans[0]!.textContent);
    assertEquals('suggest-hint-text', secondarySpans[0]!.className);
  });

  test('colors hint and action high text', async () => {
    matchElement.style.setProperty(
        '--color-searchbox-results-foreground-dimmed', 'rgb(0, 128, 0)');
    matchElement.style.setProperty(
        '--color-searchbox-results-dim-selected', 'rgb(0, 64, 0)');
    matchElement.style.setProperty(
        '--color-searchbox-results-url', 'rgb(0, 0, 255)');
    matchElement.style.setProperty(
        '--color-searchbox-results-url-selected', 'rgb(0, 0, 128)');
    // Check hint text in the primary text, since the secondary text is dimmed
    // even without it.
    matchElement.match = createAutocompleteMatch({
      suggestTemplate: createSuggestTemplateInfo({
        primaryText: createFormattedString(
            'hint action',
            [
              createFormattedStringFragment(
                  {color: ColorType.kSuggestHintText}),
              createFormattedStringFragment(
                  {startIndex: 5, color: ColorType.kSuggestActionHigh}),
            ]),
      }),
    });
    await microtasksFinished();

    const spans = matchElement.shadowRoot.querySelectorAll('#primaryText span');
    assertEquals(2, spans.length);
    assertStyle(spans[0]!, 'color', 'rgb(0, 128, 0)');
    assertStyle(spans[1]!, 'color', 'rgb(0, 0, 255)');

    matchElement.toggleAttribute('selected', true);
    await microtasksFinished();
    assertStyle(spans[0]!, 'color', 'rgb(0, 64, 0)');
    assertStyle(spans[1]!, 'color', 'rgb(0, 0, 128)');
  });

  test('does not apply two-row styling to rich image matches', async () => {
    // SearchboxHandler places the secondary text below the primary text for
    // every match that has an image, which is also what makes a match
    // eligible for the rich image style, so rich image matches carry the
    // attribute too. The two-row rules are qualified with the suggest style so
    // that they do not pick it up.
    matchElement.richImageSuggestionsEnabled = true;
    matchElement.match = createAutocompleteMatch({
      suggestTemplate: createSuggestTemplateInfo({
        primaryText: 'test contents',
        secondaryTextPlacement: SecondaryTextPlacement.kBelowPrimaryText,
        image: {url: 'https://example.com/image.png', dominantColor: ''},
        style: SuggestStyle.kRichImage,
      }),
    });
    await microtasksFinished();

    assertTrue(matchElement.isRichImage);
    assertEquals(
        'below-primary-text',
        matchElement.getAttribute('secondary-text-placement'));
    const container = matchElement.shadowRoot.querySelector('.container');
    assertTrue(!!container);
    assertStyle(container, 'padding-block-start', '0px');
    assertStyle(container, 'padding-block-end', '0px');
    const secondaryText =
        matchElement.shadowRoot.querySelector('#secondaryText');
    assertTrue(!!secondaryText);
    assertStyle(secondaryText, 'display', 'none');
  });

  test('does not apply fragment styles to rich image matches', async () => {
    matchElement.style.setProperty(
        '--cr-composebox-image-card-text-color', 'rgb(1, 2, 3)');
    // Colors that the fragments would give the text in a text row.
    matchElement.style.setProperty(
        '--color-searchbox-results-foreground-dimmed', 'rgb(0, 128, 0)');
    matchElement.style.setProperty(
        '--color-searchbox-results-url', 'rgb(0, 0, 255)');
    matchElement.richImageSuggestionsEnabled = true;
    matchElement.match = createAutocompleteMatch({
      suggestTemplate: createSuggestTemplateInfo({
        primaryText: createFormattedString(
            'bold hint action',
            [
              createFormattedStringFragment({isBolded: true}),
              createFormattedStringFragment(
                  {startIndex: 5, color: ColorType.kSuggestHintText}),
              createFormattedStringFragment(
                  {startIndex: 10, color: ColorType.kSuggestActionHigh}),
            ]),
        image: {url: 'https://example.com/image.png', dominantColor: ''},
        style: SuggestStyle.kRichImage,
      }),
    });
    await microtasksFinished();
    assertEquals('image', matchElement.getAttribute('base-layout'));

    // The text keeps the weight and color of the image card, also when
    // selected.
    const spans = matchElement.shadowRoot.querySelectorAll('#primaryText span');
    assertEquals(3, spans.length);
    for (const selected of [false, true]) {
      matchElement.toggleAttribute('selected', selected);
      await microtasksFinished();
      for (const span of spans) {
        assertStyle(span, 'font-weight', '400');
        assertStyle(span, 'color', 'rgb(1, 2, 3)');
      }
    }
  });

  test('clamps the primary text of two-row matches', async () => {
    // #textContainer holds both rows for two-row matches, so a line clamp on it
    // would cut the secondary text and has to be applied to #primaryText
    // instead. `overrideClampLineNum` is read in connectedCallback, so it has
    // to be set before the element is attached.
    const el: ComposeboxMatchElement =
        document.createElement('cr-composebox-match');
    el.overrideClampLineNum = 3;
    document.body.appendChild(el);
    el.match = createAutocompleteMatch({
      suggestTemplate: createSuggestTemplateInfo({
        primaryText: 'Very long text '.repeat(20),
        secondaryText: 'test description',
        secondaryTextPlacement: SecondaryTextPlacement.kBelowPrimaryText,
      }),
    });
    await microtasksFinished();

    const primaryText = el.shadowRoot.querySelector('#primaryText');
    const secondaryText = el.shadowRoot.querySelector('#secondaryText');
    assertTrue(!!primaryText);
    assertTrue(!!secondaryText);
    assertStyle(el.$.textContainer, '-webkit-line-clamp', 'none');
    assertStyle(primaryText, '-webkit-line-clamp', '3');
    // The secondary text always stays on a single line.
    assertStyle(secondaryText, '-webkit-line-clamp', 'none');
    assertStyle(secondaryText, 'white-space', 'nowrap');

    // Clean up.
    el.remove();
  });

  test(
      'renders background image when SuggestStyle.kRichImage is set',
      async () => {
        matchElement.richImageSuggestionsEnabled = true;
        matchElement.match = createAutocompleteMatch({
          suggestTemplate: createSuggestTemplateInfo({
            image: {url: 'https://example.com/image.png', dominantColor: ''},
            style: SuggestStyle.kRichImage,
          }),
        });
        await microtasksFinished();

        assertTrue(matchElement.isRichImage);
        assertEquals('rich-image', matchElement.getAttribute('suggest-style'));
        assertEquals('image', matchElement.getAttribute('base-layout'));
        assertEquals(BaseLayout.IMAGE, matchElement.baseLayout);
        assertTrue(
            matchElement.$.image.style.backgroundImage.includes('image.png'));

        // Updating to a kRichImage match without an imageUrl transitions back
        // to the default text base-layout.
        matchElement.match = createAutocompleteMatch({
          suggestTemplate:
              createSuggestTemplateInfo({style: SuggestStyle.kRichImage}),
        });
        await microtasksFinished();

        assertFalse(matchElement.isRichImage);
        assertEquals('default', matchElement.getAttribute('suggest-style'));
        assertEquals('text', matchElement.getAttribute('base-layout'));
        assertEquals(BaseLayout.TEXT, matchElement.baseLayout);
        assertEquals('', matchElement.$.image.style.backgroundImage);
      });

  test(
      'does not render background image when suggestStyle is not kRichImage',
      async () => {
        matchElement.richImageSuggestionsEnabled = true;
        matchElement.match = createAutocompleteMatch({
          suggestTemplate: createSuggestTemplateInfo({
            image: {url: 'https://example.com/image.png', dominantColor: ''},
            style: SuggestStyle.kDefault,
          }),
        });
        await microtasksFinished();

        assertFalse(matchElement.isRichImage);
        assertEquals('default', matchElement.getAttribute('suggest-style'));
        assertEquals('text', matchElement.getAttribute('base-layout'));
        assertEquals(BaseLayout.TEXT, matchElement.baseLayout);
        assertEquals('', matchElement.$.image.style.backgroundImage);
      });

  test('does not render background image when flag is disabled', async () => {
    matchElement.richImageSuggestionsEnabled = false;
    matchElement.match = createAutocompleteMatch({
      suggestTemplate: createSuggestTemplateInfo({
        image: {url: 'https://example.com/image.png', dominantColor: ''},
        style: SuggestStyle.kRichImage,
      }),
    });
    await microtasksFinished();

    assertFalse(matchElement.isRichImage);
    assertEquals('default', matchElement.getAttribute('suggest-style'));
    assertEquals('text', matchElement.getAttribute('base-layout'));
    assertEquals(BaseLayout.TEXT, matchElement.baseLayout);
    assertEquals('', matchElement.$.image.style.backgroundImage);
  });

  test('click triggers openAutocompleteMatch', async () => {
    const match = createAutocompleteMatch({
      destinationUrl: 'https://google.com/',
    });
    matchElement.match = match;
    matchElement.matchIndex = 1;
    await microtasksFinished();

    matchElement.click();

    const [resultSequenceId, index, url] =
        await searchboxHandler.whenCalled('openAutocompleteMatch');
    assertEquals(0, resultSequenceId);
    assertEquals(1, index);
    assertEquals(match.destinationUrl, url);
  });

  test('clicking remove button triggers deleteAutocompleteMatch', async () => {
    const match = createAutocompleteMatch({
      destinationUrl: 'https://google.com/',
      supportsDeletion: true,
    });
    matchElement.match = match;
    matchElement.matchIndex = 1;
    await microtasksFinished();

    matchElement.$.remove.click();

    const [index, url] =
        await searchboxHandler.whenCalled('deleteAutocompleteMatch');
    assertEquals(1, index);
    assertEquals(match.destinationUrl, url);
  });

  test('default event is prevented when clicking remove button', async () => {
    const match = createAutocompleteMatch({
      supportsDeletion: true,
    });
    matchElement.match = match;
    await microtasksFinished();

    const event = new MouseEvent('mousedown', {cancelable: true});
    matchElement.$.remove.dispatchEvent(event);

    assertTrue(event.defaultPrevented);
  });

  test('remove button takes the place of the action icon', async () => {
    // Recreate the element with pointer-events disabled before attaching it so
    // an OS cursor sitting over the window in parallel browser tests cannot
    // trigger `.container:hover` and hide `#actionIcon`.
    matchElement.remove();
    matchElement = document.createElement('cr-composebox-match');
    matchElement.style.pointerEvents = 'none';
    document.body.appendChild(matchElement);

    matchElement.match = createAutocompleteMatch({supportsDeletion: true});
    await microtasksFinished();
    assertFalse(!!matchElement.shadowRoot.querySelector('#actionIcon'));

    matchElement.match = createAutocompleteMatch({
      supportsDeletion: true,
      suggestTemplate:
          createSuggestTemplateInfo({actionIcon: ActionIconType.kDot}),
    });
    await microtasksFinished();
    let dot = matchElement.shadowRoot.querySelector('#actionIcon.dot');
    assertTrue(!!dot);
    assertStyle(dot, 'display', 'block');
    const dotRect = dot.getBoundingClientRect();

    // When the match is selected, the remove button shows up exactly where
    // the dot was.
    matchElement.toggleAttribute('selected', true);
    await microtasksFinished();
    assertStyle(dot, 'display', 'none');
    const removeRect = matchElement.$.remove.getBoundingClientRect();
    assertEquals(dotRect.left, removeRect.left);
    assertEquals(dotRect.top, removeRect.top);
    assertEquals(dotRect.width, removeRect.width);
    assertEquals(dotRect.height, removeRect.height);

    // Matches that can't be removed keep the dot.
    matchElement.match = createAutocompleteMatch({
      suggestTemplate:
          createSuggestTemplateInfo({actionIcon: ActionIconType.kDot}),
    });
    await microtasksFinished();
    dot = matchElement.shadowRoot.querySelector('#actionIcon.dot');
    assertTrue(!!dot);
    assertStyle(dot, 'display', 'block');
  });

  test('focusing a match fires `match-focusin` event', async () => {
    matchElement.matchIndex = 2;
    const whenMatchFocusin = eventToPromise<CustomEvent<{index: number}>>(
        'match-focusin', matchElement);

    matchElement.dispatchEvent(new FocusEvent('focusin'));

    const event = await whenMatchFocusin;
    assertEquals(2, event.detail.index);
  });

  test(
      'clamps lines according to `overrideClampLineNum` property', async () => {
        const el: ComposeboxMatchElement =
            document.createElement('cr-composebox-match');
        el.overrideClampLineNum = 3;
        document.body.appendChild(el);
        await microtasksFinished();

        assertEquals('3', el.style.getPropertyValue('--clamp-line-num'));
        const primaryText = el.shadowRoot.querySelector('#primaryText');
        assertTrue(!!primaryText);
        assertStyle(primaryText, '-webkit-line-clamp', '3');

        // Clean up.
        el.remove();
      });

  test('iconContainer does not shrink with long text', async () => {
    matchElement.match = createAutocompleteMatch({
      suggestTemplate: createSuggestTemplateInfo({
        primaryText: 'Very long text '.repeat(20),
      }),
    });
    await microtasksFinished();

    assertStyle(matchElement.$.iconContainer, 'flex-shrink', '0');
  });

  test('shows a dot badge on the corner of the icon', async () => {
    matchElement.match = createAutocompleteMatch();
    await microtasksFinished();
    assertFalse(!!matchElement.shadowRoot.querySelector('#badge'));

    matchElement.match = createAutocompleteMatch({
      suggestTemplate:
          createSuggestTemplateInfo({typeIconBadge: BadgeType.kDot}),
    });
    await microtasksFinished();
    const badge = matchElement.shadowRoot.querySelector('#badge.dot');
    const icon = matchElement.shadowRoot.querySelector('#icon');
    assertTrue(!!badge);
    assertTrue(!!icon);

    // The badge stays anchored outside the top-right corner of the icon
    // when an embedder changes container width or icon size.
    const dotSizePx = 6;
    const defaultOutsetPx = 1;
    const customIconSize = '16px';
    const customOutsetPx = 2;
    const wideContainerWidth = '32px';
    const subpixelTolerancePx = 0.5;
    matchElement.$.iconContainer.style.width = wideContainerWidth;
    for (const [iconSize, outset] of [
             [null, defaultOutsetPx],
             [customIconSize, customOutsetPx],
    ] as const) {
      if (iconSize) {
        matchElement.style.setProperty(
            '--cr-composebox-match-icon-size', iconSize);
      }
      const badgeRect = badge.getBoundingClientRect();
      const iconRect = icon.getBoundingClientRect();
      // Allow sub-pixel rounding under fractional device scale factors.
      assertTrue(
          Math.abs(badgeRect.width - dotSizePx) < subpixelTolerancePx,
          `width: ${badgeRect.width}`);
      assertTrue(
          Math.abs(badgeRect.height - dotSizePx) < subpixelTolerancePx,
          `height: ${badgeRect.height}`);
      assertTrue(
          Math.abs(badgeRect.top - (iconRect.top - outset)) <
              subpixelTolerancePx,
          `top: ${badgeRect.top} vs ${iconRect.top - outset}`);
      assertTrue(
          Math.abs(badgeRect.right - (iconRect.right + outset)) <
              subpixelTolerancePx,
          `right: ${badgeRect.right} vs ${iconRect.right + outset}`);
    }
  });

  test(
      'willTabExitMatch accounts for supportsDeletion and remove button focus',
      async () => {
        // When supportsDeletion is false, both Tab and Shift-Tab exit the
        // match.
        matchElement.match = createAutocompleteMatch({
          supportsDeletion: false,
        });
        await microtasksFinished();
        assertTrue(matchElement.willTabExitMatch(/*shiftKey=*/ false));
        assertTrue(matchElement.willTabExitMatch(/*shiftKey=*/ true));

        // When supportsDeletion is true and focus is on the match row (not the
        // remove button), Shift-Tab exits the match while forward Tab moves to
        // the remove button.
        matchElement.match = createAutocompleteMatch({
          supportsDeletion: true,
        });
        matchElement.toggleAttribute('selected', true);
        await microtasksFinished();

        assertFalse(matchElement.isRemoveButtonFocused());
        assertFalse(matchElement.willTabExitMatch(/*shiftKey=*/ false));
        assertTrue(matchElement.willTabExitMatch(/*shiftKey=*/ true));

        // When focus is on the remove button, forward Tab exits the match
        // while Shift-Tab moves back to the match row.
        matchElement.$.remove.style.display = 'inline-flex';
        matchElement.$.remove.focus();
        await microtasksFinished();

        assertTrue(matchElement.isRemoveButtonFocused());
        assertTrue(matchElement.willTabExitMatch(/*shiftKey=*/ false));
        assertFalse(matchElement.willTabExitMatch(/*shiftKey=*/ true));
      });

  test('loading state suppresses image/text and ignores clicks', async () => {
    matchElement.richImageSuggestionsEnabled = true;
    matchElement.matchIndex = 1;
    matchElement.match = createAutocompleteMatch({
      suggestTemplate: createSuggestTemplateInfo({
        primaryText: 'test contents',
        image: {url: 'https://example.com/image.png', dominantColor: ''},
        style: SuggestStyle.kRichImage,
      }),
    });
    matchElement.loading = true;
    await microtasksFinished();

    assertTrue(matchElement.hasAttribute('loading'));
    const imageEl = matchElement.$.image;
    assertEquals('', imageEl.style.backgroundImage);

    // Clicks and focusin while loading should be ignored.
    let focusinFired = false;
    matchElement.addEventListener('match-focusin', () => {
      focusinFired = true;
    });
    matchElement.dispatchEvent(new FocusEvent('focusin'));
    matchElement.click();
    await microtasksFinished();
    assertFalse(focusinFired);
    assertEquals(0, searchboxHandler.getCallCount('openAutocompleteMatch'));

    // Once loading finishes, background image is applied and events work.
    matchElement.loading = false;
    await microtasksFinished();
    assertFalse(matchElement.hasAttribute('loading'));
    assertTrue(imageEl.style.backgroundImage.includes('example.com'));

    matchElement.dispatchEvent(new FocusEvent('focusin'));
    matchElement.click();
    await microtasksFinished();
    assertTrue(focusinFired);
    assertEquals(1, searchboxHandler.getCallCount('openAutocompleteMatch'));
  });
});
