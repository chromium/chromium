// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Experimental API to handle data collection in the browser process for
// AI features.
// The text surrounding the current selection and the selection offsets within
// that text.
dictionary TextSurroundingSelection {
  // The text surrounding the current selection.
  required DOMString content;

  // The start offset of the selection within |content|.
  required long startOffset;

  // The end offset of the selection within |content|.
  required long endOffset;
};

[implemented_in="chrome/browser/extensions/api/experimental_ai_data/experimental_ai_data_api.h"]
interface ExperimentalAiData {
  // |PromiseValue|: data
  static Promise<ArrayBuffer> getAiData(long domNodeId,
                                       DOMString frameId,
                                       DOMString userInput,
                                       long tabId);
  // |PromiseValue|: data
  static Promise<ArrayBuffer> getAiDataWithSpecifier(
      long tabId,
      ArrayBuffer aiDataSpecifier);

  // Fetches the text surrounding the current selection in the target tab up to
  // |maxLength| characters, along with the selection's start and end offsets.
  // |PromiseValue|: result: fetched text result
  static Promise<TextSurroundingSelection> getTextSurroundingSelection(
      long tabId,
      long maxLength);
};

partial interface Browser {
  static attribute ExperimentalAiData experimentalAiData;
};
