// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_PROTO_WRAPPERS_FRAME_GRAFTER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_PROTO_WRAPPERS_FRAME_GRAFTER_H_

#import <CoreGraphics/CoreGraphics.h>

#import <map>
#import <string>
#import <vector>

#import "base/functional/callback_forward.h"
#import "base/memory/raw_ptr.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"

// Entry for a form control bounding box and its redaction decision.
struct RedactionBoxEntry {
  CGRect visible_box;
  optimization_guide::proto::RedactionDecision decision;
};

// TODO(crbug.com/458081684): Move away from all autofill dependencies once
// the migration in ios/web is done for frame registration.

// Grafter that receives placeholders for frame content and frame content to
// construct the frame tree.
//
// The algorithm works by matching "placeholders" (locations in the frame tree
// where a child frame should go) with the actual "content" of those frames.
// - When a parent frame is processed, it registers a placeholder for its child
//   frames using their `RemoteFrameToken` via `RegisterPlaceholder`.
// - When a child frame is processed, it adds its content associated with its
//   `LocalFrameToken` via `AddContent`.
// - Call ResolveUnregisteredContent() when it is determined that (1)
//   all the frames were processed, (2) their content extracted, and (3) frame
//   registration was completed (where RemoteFrameTokens are mapped to their
//   corresponding LocalFrameToken).
//
// See "Keeping the iframes’ tree hierarchy" in http://shortn/_YOb7kQCI0i.
class FrameGrafter {
 public:
  struct FrameContent {
    optimization_guide::proto::ContentNode content;
    optimization_guide::proto::FrameData frame_data;
  };

  FrameGrafter();
  ~FrameGrafter();

  // Registers a placeholder for a frame's content using its
  // `RemoteFrameToken`. There can't be more than 1 placeholder per `token`, so
  // double registrations are ignored. Make sure that the `placeholder` remains
  // valid until calling ResolveUnregisteredContent().
  void RegisterPlaceholder(autofill::RemoteFrameToken token,
                           optimization_guide::proto::ContentNode* placeholder);

  // Declares content for a frame identified by `token`. The grafter creates and
  // owns the content. Returns a pointer to the created content node if `token`
  // is declared for the first time, and nullptr otherwise because content can't
  // be declared nor handled more than once. The returned pointer is owned by
  // the FrameGrafter and remains valid until ResolveUnregisteredContent() is
  // called.
  FrameContent* DeclareContent(autofill::LocalFrameToken token);

  // Returns the remote frame tokens for all registered placeholders.
  std::vector<autofill::RemoteFrameToken> GetRemoteFrames() const;

  // Records metadata (bounding box, URL, and security origin) for an un-grafted
  // cross-site iframe placeholder before it is redacted in the APC tree.
  void RecordCrossSiteIframePlaceholder(
      const optimization_guide::proto::ContentNode& placeholder);

  // Populates `gemini_in_chrome_page_metadata.screenshot_info` on `apc` with
  // the screenshot size and `iframe_info` entries. If `all_frames` is true,
  // adds one entry per visible iframe node: redacted placeholders take
  // url/origin from their record; other iframes take them from their
  // `frame_data`, or leave them unset (fail closed). In both cases, the url is
  // kept only if it is same-origin with the entry's origin. If `all_frames` is
  // false, lists only the recorded cross-site iframe placeholders. Writes
  // `screenshot_info` only if it has at least one entry. Expects `apc` to
  // already be in main frame coordinates (see
  // `TranslateIframeNodeGeometries()`) and copies iframe boxes verbatim.
  // Passing `nullptr` for `apc` skips the listing and only clears the records.
  // Always clears the records, so it must run before the nodes they point to
  // are destroyed.
  void PopulateScreenshotInfo(
      optimization_guide::proto::AnnotatedPageContent* apc,
      bool all_frames);

  // Traverses the fully assembled ContentNode tree and populates
  // `universal_bounding_boxes_for_redaction_` with the visible boxes of form
  // controls that need redaction. Expects a tree already in main frame
  // coordinates (see `TranslateIframeNodeGeometries()`) and copies the boxes
  // verbatim.
  void CollectFormControlRedactionBoxesFromTree(
      const optimization_guide::proto::ContentNode& root_node);

  // Returns the flat registry of redaction boxes across the page, translated to
  // top-level document coordinates.
  const std::vector<RedactionBoxEntry>& universal_bounding_boxes_for_redaction()
      const {
    return universal_bounding_boxes_for_redaction_;
  }

  // Returns a mutable reference to the universal list of redaction boxes across
  // the page in top-level document coordinates.
  std::vector<RedactionBoxEntry>&
  mutable_universal_bounding_boxes_for_redaction() {
    return universal_bounding_boxes_for_redaction_;
  }

  // Whether any form control across the page requires redaction.
  bool has_sensitive_fields_to_redact() const {
    return has_sensitive_fields_to_redact_;
  }
  void set_has_sensitive_fields_to_redact(bool val) {
    has_sensitive_fields_to_redact_ = val;
  }

  // Resolves all unregistered content by using `mapping_lookup` to map
  // placeholders to their content (RemoteFrameToken => LocalFrameToken
  // mapping). The `placer` is used to complete grafting of content that doesn't
  // match a placeholder. The `unresolved_placeholder_handler` is called for
  // each placeholder that could not be mapped to any frame content. Call this
  // function when it is determined that (1) all the frames were processed, (2)
  // their content extracted, and (3) frame registration was completed.
  void ResolveUnregisteredContent(
      base::RepeatingCallback<std::optional<autofill::LocalFrameToken>(
          autofill::RemoteFrameToken)> mapping_lookup,
      base::RepeatingCallback<void(FrameContent unregistered)> placer,
      base::RepeatingCallback<
          void(const autofill::RemoteFrameToken& remote_token,
               optimization_guide::proto::ContentNode* unresolved)>
          unresolved_placeholder_handler);

 private:
  // Internal record of a cross-site iframe placeholder awaiting tree assembly.
  // `node` is only used for pointer-identity lookup during tree traversal and
  // must not be dereferenced once tree resolution completes.
  struct CrossSiteIframeRecord {
    raw_ptr<const optimization_guide::proto::ContentNode> node = nullptr;
    std::string url;
    optimization_guide::proto::SecurityOrigin security_origin;
    bool has_security_origin = false;
  };

  // Recursively traverses the grafted tree starting from `node`, which is
  // already in main frame coordinates, and adds an `iframe_info` entry to
  // `screenshot_info` for each visible iframe that has a record in
  // `records_by_node`, or for each visible iframe if `all_frames` is true.
  static void TraverseAndCollectIframeInfo(
      const optimization_guide::proto::ContentNode& node,
      const std::map<const optimization_guide::proto::ContentNode*,
                     const CrossSiteIframeRecord*>& records_by_node,
      bool all_frames,
      optimization_guide::proto::ScreenshotInfo* screenshot_info);

  // Removes the placeholders and cross-site iframe records that point into
  // `subtree`, so they don't dangle once `subtree` is destroyed.
  void DropPointersInto(const optimization_guide::proto::ContentNode& subtree);

  // Frame content that wasn't claimed yet (unregistered).
  std::map<autofill::LocalFrameToken, FrameContent> unregistered_content_;
  // Placeholders waiting for content.
  std::map<autofill::RemoteFrameToken,
           raw_ptr<optimization_guide::proto::ContentNode>>
      placeholders_;
  // Flat registry of all redaction boxes translated to top-level coordinates.
  std::vector<RedactionBoxEntry> universal_bounding_boxes_for_redaction_;
  // Recorded metadata for cross-site iframes.
  std::vector<CrossSiteIframeRecord> cross_site_iframe_records_;
  // True if any form control on the page requires redaction.
  bool has_sensitive_fields_to_redact_ = false;
};

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_PROTO_WRAPPERS_FRAME_GRAFTER_H_
