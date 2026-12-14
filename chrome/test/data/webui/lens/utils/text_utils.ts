// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {RectF} from '//resources/mojo/ui/gfx/geometry/mojom/geometry.mojom-webui.js';
import {CenterRotatedBox_CoordinateType} from 'chrome-untrusted://lens-overlay/geometry.mojom-webui.js';
import type {LensPageRemote} from 'chrome-untrusted://lens-overlay/lens.mojom-webui.js';
import type {Line, Paragraph, Text, Word} from 'chrome-untrusted://lens-overlay/text.mojom-webui.js';
import {WritingDirection} from 'chrome-untrusted://lens-overlay/text.mojom-webui.js';
import {microtasksFinished} from 'chrome-untrusted://webui-test/test_util.js';

import {normalizeBoxInElement} from './selection_utils.js';

const GENERIC_NORMALIZED_TEXT: Text = createText([
  createParagraph([
    createLine([
      createWord('hello', {x: 0.1, y: 0.1, width: 0.1, height: 0.1}),
      createWord('there', {x: 0.11, y: 0.11, width: 0.1, height: 0.1}),
    ]),
  ]),
  createParagraph([
    createLine([createWord('test', {x: 0.3, y: 0.3, width: 0.1, height: 0.1})]),
  ]),
]);


function createGenericText(element: Element): Text {
  return createText([
    createParagraph([
      createLine([
        createWord(
            'hello',
            normalizeBoxInElement(
                {x: 20, y: 20, width: 30, height: 10}, element)),
        createWord(
            'there',
            normalizeBoxInElement(
                {x: 50, y: 20, width: 50, height: 10}, element)),
      ]),
    ]),
    createParagraph([
      createLine([
        createWord(
            'test',
            normalizeBoxInElement(
                {x: 80, y: 20, width: 30, height: 10}, element)),
      ]),
    ]),
  ]);
}

/**
 * Adds empty full screenshot text to the `callbackRouterRemote` provided.
 */
export async function addEmptyTextToPage(callbackRouterRemote: LensPageRemote) {
  await addTextToPage(callbackRouterRemote, createText([]));
}

/**
 * Adds empty region text to the `callbackRouterRemote` provided.
 */
export async function addEmptyRegionTextToPage(
    callbackRouterRemote: LensPageRemote, isInjectedImage = false) {
  await addRegionTextToPage(
      callbackRouterRemote, createText([]), isInjectedImage);
}


/**
 * Adds generic text to the `callbackRouterRemote` provided.
 */
export async function addGenericWordsToPage(
    callbackRouterRemote: LensPageRemote, element: Element) {
  await addTextToPage(callbackRouterRemote, createGenericText(element));
}

/**
 * Adds generic region text to the `callbackRouterRemote` provided.
 */
export async function addGenericRegionWordsToPage(
    callbackRouterRemote: LensPageRemote, element: Element,
    isInjectedImage = false) {
  await addRegionTextToPage(
      callbackRouterRemote, createGenericText(element), isInjectedImage);
}

/**
 * Adds generic text to the `callbackRouterRemote` provided. Text is already
 * normalized without the need for a rendered element.
 */
export async function addGenericWordsToPageNormalized(
    callbackRouterRemote: LensPageRemote) {
  await addTextToPage(callbackRouterRemote, GENERIC_NORMALIZED_TEXT);
}

/**
 * Adds generic region text to the `callbackRouterRemote` provided. Text is
 * already normalized without the need for a rendered element.
 */
export async function addGenericRegionWordsToPageNormalized(
    callbackRouterRemote: LensPageRemote, isInjectedImage = false) {
  await addRegionTextToPage(
      callbackRouterRemote, GENERIC_NORMALIZED_TEXT, isInjectedImage);
}

/**
 * Adds `text` provided in function to the overlay via the
 * `callbackRouterRemote`.
 */
export async function addTextToPage(
    callbackRouterRemote: LensPageRemote, text: Text) {
  callbackRouterRemote.textReceived(text);
  await microtasksFinished();
}

/**
 * Adds `text` provided in function to the overlay via the
 * `callbackRouterRemote`. It is sent as region text and also with a boolean to
 * indicate if the text was received from an injected image.
 */
export async function addRegionTextToPage(
    callbackRouterRemote: LensPageRemote, text: Text, isInjectedImage = false) {
  callbackRouterRemote.regionTextReceived(text, isInjectedImage);
  await microtasksFinished();
}

export function getHighlightedNodesForTesting(textLayerElement: Element):
    NodeListOf<Element> {
  return textLayerElement.shadowRoot!.querySelectorAll('.highlighted-line');
}

export function getWordNodesForTesting(textLayerElement: Element):
    NodeListOf<Element> {
  return textLayerElement.shadowRoot!.querySelectorAll('.word');
}

export function createText(paragraphs: Paragraph[]): Text {
  return {
    textLayout: {
      paragraphs: paragraphs,
    },
    contentLanguage: null,
  };
}

export function createParagraph(
    lines: Line[],
    writingDirection = WritingDirection.kLeftToRight): Paragraph {
  return {
    lines,
    translation: null,
    writingDirection,
    geometry: null,
    contentLanguage: null,
  };
}

export function createLine(words: Word[]): Line {
  return {words, geometry: null};
}

export function createWord(
    plainText: string, wordBoundingBox?: RectF, rotation: number = 0,
    writingDirection = WritingDirection.kLeftToRight,
    textSeparator: string = ' '): Word {
  const geometry = wordBoundingBox ? {
    boundingBox: {
      box: wordBoundingBox,
      rotation,
      coordinateType: CenterRotatedBox_CoordinateType.kNormalized,
    },
    segmentationPolygon: [],
  } :
                                     null;
  return {
    plainText,
    textSeparator,
    writingDirection,
    geometry,
    formulaMetadata: null,
  };
}
