// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Test-only ES module entry point loaded via EmbeddedTestServer for Blink
// ContentBrowserTest and iOS WKWebView unit test runs of the TypeScript
// Annotated Page Content extractor.

import {extractAnnotatedPageContent} from '//components/content_extraction/core/resources/annotated_page_content_extraction.js';
import {MAX_APC_NODE_DEPTH, MAX_APC_RESPONSE_DEPTH} from '//components/content_extraction/core/resources/page_content_constants.js';

interface ApcExtractorTestApi {
  extractAnnotatedPageContent: typeof extractAnnotatedPageContent;
  MAX_APC_NODE_DEPTH: number;
  MAX_APC_RESPONSE_DEPTH: number;
}

declare global {
  interface Window {
    __apcExtractorTest?: ApcExtractorTestApi;
  }
}

window.__apcExtractorTest = {
  extractAnnotatedPageContent,
  MAX_APC_NODE_DEPTH,
  MAX_APC_RESPONSE_DEPTH,
};
