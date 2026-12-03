// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/coordinator/composebox_drag_and_drop_helper.h"

#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/shared/model/utils/mime_type_util.h"

std::string ComposeboxMimeTypeForContentType(UTType* content_type,
                                             bool is_pdf) {
  if (is_pdf) {
    return kAdobePortableDocumentFormatMimeType;
  }
  if (content_type.preferredMIMEType.length > 0) {
    return base::SysNSStringToUTF8(content_type.preferredMIMEType);
  }
  return kBinaryDataMimeType;
}
