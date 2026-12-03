// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_DRAG_AND_DROP_HELPER_H_
#define IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_DRAG_AND_DROP_HELPER_H_

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <string>

// Returns the MIME type for a file attachment based on `is_pdf` and its
// resolved `content_type`.
std::string ComposeboxMimeTypeForContentType(UTType* content_type, bool is_pdf);

#endif  // IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_DRAG_AND_DROP_HELPER_H_
