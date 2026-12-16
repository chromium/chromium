// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/proto_wrappers/frame_grafter.h"

#import <algorithm>
#import <string>
#import <utility>
#import <vector>

#import "base/check.h"
#import "base/functional/callback.h"
#import "base/not_fatal_until.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/optimization_guide/core/page_content_proto_serializer.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "url/gurl.h"
#import "url/origin.h"

// TODO(crbug.com/458081684): Move to using the ios/web frame id system.

namespace {

// Returns whether `target` is inside the `root` subtree.
bool SubtreeContainsNode(const optimization_guide::proto::ContentNode& root,
                         const optimization_guide::proto::ContentNode* target) {
  if (&root == target) {
    return true;
  }
  return std::ranges::any_of(root.children_nodes(), [&](const auto& child) {
    return SubtreeContainsNode(child, target);
  });
}

// Merges the content from `content` into the `placeholder`.
//
// Uses `std::move` to transfer ownership of the content tree. This is critical
// because `content.content` may contain nested placeholders (pointers to
// specific nodes within the tree) that are registered in `FrameGrafter`.
// Using `CopyFrom` would create new objects at new addresses, invalidating
// those pointers and causing use-after-free crashes when resolving nested
// frames.
void MergeContent(optimization_guide::proto::ContentNode* placeholder,
                  FrameGrafter::FrameContent&& frame_content,
                  autofill::RemoteFrameToken document_id,
                  FrameGrafter* grafter = nullptr) {
  if (placeholder->content_attributes().attribute_type() ==
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
    if (frame_content.content.content_attributes()
            .iframe_data()
            .has_redacted_frame_metadata()) {
      if (grafter) {
        grafter->RecordCrossSiteIframePlaceholder(*placeholder);
      }
      placeholder->mutable_content_attributes()
          ->mutable_iframe_data()
          ->mutable_redacted_frame_metadata()
          ->CopyFrom(frame_content.content.content_attributes()
                         .iframe_data()
                         .redacted_frame_metadata());
    } else {
      // Rich Extraction: The placeholder is already assigned as an
      // iframe, this means that the data in the `placeholder` is already
      // partially set so do a partial merge in this case. The iframe content
      // tree needs to be added as a child of the attributed iframe ContentNode.
      // Content starts from the page root (like for the main frame).
      optimization_guide::proto::FrameData* frame_data =
          placeholder->mutable_content_attributes()
              ->mutable_iframe_data()
              ->mutable_frame_data();
      frame_data->Swap(&frame_content.frame_data);
      // Set the document identifier here because it is not available in the
      // frame data extracted for the entire page which is the case for
      // cross-origin frames that require grafting.
      frame_data->mutable_document_identifier()->set_serialized_token(
          document_id.ToString());
      *placeholder->add_children_nodes() = std::move(frame_content.content);
    }

  } else {
    // Light Extraction: The placeholder doesn't hold any partial data,
    // it means that the whole ContentNode for the iframe is provided from the
    // content stored in `unregistered_content_`.
    *placeholder = std::move(frame_content.content);
  }
}
}  // namespace

FrameGrafter::FrameGrafter() = default;
FrameGrafter::~FrameGrafter() = default;

void FrameGrafter::RegisterPlaceholder(
    autofill::RemoteFrameToken token,
    optimization_guide::proto::ContentNode* placeholder) {
  if (placeholders_.contains(token)) {
    // TODO(crbug.com/473793284): Add a metric for this.
    // Can't register a placeholder for the `token` more than once.
    return;
  }
  placeholders_[token] = placeholder;
}

FrameGrafter::FrameContent* FrameGrafter::DeclareContent(
    autofill::LocalFrameToken token) {
  if (unregistered_content_.contains(token)) {
    // TODO(crbug.com/473793284): Add a metric for this.
    // Can't add content for the `token` more than once.
    return nullptr;
  }
  // Cache the frame content to be fulfilled later when a placeholder is
  // registered. Is the responsibility of the caller to populate the content.
  return &unregistered_content_[token];
}

std::vector<autofill::RemoteFrameToken> FrameGrafter::GetRemoteFrames() const {
  std::vector<autofill::RemoteFrameToken> tokens;
  tokens.reserve(placeholders_.size());
  for (const auto& [token, _] : placeholders_) {
    tokens.push_back(token);
  }
  return tokens;
}

void FrameGrafter::ResolveUnregisteredContent(
    base::RepeatingCallback<std::optional<autofill::LocalFrameToken>(
        autofill::RemoteFrameToken)> mapping_lookup,
    base::RepeatingCallback<void(FrameContent unregistered)> placer,
    base::RepeatingCallback<
        void(const autofill::RemoteFrameToken& remote_token,
             optimization_guide::proto::ContentNode* unresolved)>
        unresolved_placeholder_handler) {
  // Try to fulfill placeholders by resolving remote tokens to local tokens.
  for (auto it = placeholders_.begin(); it != placeholders_.end();) {
    autofill::RemoteFrameToken remote_token = it->first;
    std::optional<autofill::LocalFrameToken> local_token =
        mapping_lookup.Run(remote_token);

    if (local_token) {
      if (auto content_it = unregistered_content_.find(*local_token);
          content_it != unregistered_content_.end()) {
        if (SubtreeContainsNode(content_it->second.content, it->second)) {
          // Skip self-grafting (or closing a multi-frame cycle) to avoid
          // detaching a self-owning heap cycle.
          it = placeholders_.erase(it);
          continue;
        }
        // Fulfill the placeholder.
        MergeContent(it->second, std::move(content_it->second), remote_token,
                     this);
        placeholders_.erase(it);
        // Drop pointers into whatever `MergeContent()` left in the entry (the
        // moved-from root, the unmoved subtree of redacted content, or the
        // placeholder's old children swapped in by a light-extraction merge)
        // before erasing it.
        DropPointersInto(content_it->second.content);
        unregistered_content_.erase(content_it);
        // Advance past `remote_token` via lookup since `DropPointersInto()` may
        // have erased later entries in `placeholders_`.
        it = placeholders_.upper_bound(remote_token);
        continue;
      }
    }
    ++it;
  }

  for (auto& [remote_token, placeholder] : placeholders_) {
    unresolved_placeholder_handler.Run(remote_token, placeholder);
  }

  // Nested placeholders inside un-grafted frames point into
  // `unregistered_content_`; clear `placeholders_` before `placer` destroys
  // that content to avoid dangling pointers.
  placeholders_.clear();

  // TODO(crbug.com/473796618): Add a metric for when content has to be placed.
  // Place the remaining unregistered content using the `placer`, which
  // destroys `frame_content`.
  for (auto& [_, frame_content] : unregistered_content_) {
    DropPointersInto(frame_content.content);
    placer.Run(std::move(frame_content));
  }
  unregistered_content_.clear();
}

void FrameGrafter::DropPointersInto(
    const optimization_guide::proto::ContentNode& subtree) {
  std::erase_if(placeholders_, [&](const auto& entry) {
    return SubtreeContainsNode(subtree, entry.second);
  });
  std::erase_if(cross_site_iframe_records_,
                [&](const CrossSiteIframeRecord& record) {
                  return SubtreeContainsNode(subtree, record.node.get());
                });
}

namespace {

void TraverseAndCollectFormControlRedactionBoxes(
    const optimization_guide::proto::ContentNode& node,
    std::vector<RedactionBoxEntry>& redaction_boxes) {
  const auto& attributes = node.content_attributes();
  const auto& geometry = attributes.geometry();

  if (attributes.has_form_control_data()) {
    const auto& form_control = attributes.form_control_data();
    if (form_control.redaction_decision() !=
            optimization_guide::proto::
                REDACTION_DECISION_NO_REDACTION_NECESSARY &&
        geometry.has_visible_bounding_box()) {
      const auto& box = geometry.visible_bounding_box();
      redaction_boxes.push_back({
          .visible_box =
              CGRectMake(box.x(), box.y(), box.width(), box.height()),
          .decision = form_control.redaction_decision(),
      });
    }
  }

  for (const auto& child_node : node.children_nodes()) {
    TraverseAndCollectFormControlRedactionBoxes(child_node, redaction_boxes);
  }
}

// Returns whether `url` is a valid URL that is same-origin with
// `security_origin`. `about:blank`, `about:srcdoc` and `data:` URLs have no
// tuple origin, so they never match and lose their url (fail safe).
bool IsUrlSameOriginWith(
    const std::string& url,
    const optimization_guide::proto::SecurityOrigin& security_origin) {
  const GURL gurl(url);
  if (!gurl.is_valid() || security_origin.opaque()) {
    return false;
  }
  // `security_origin` was written by `SecurityOriginSerializer`, so serialize
  // the url's origin the same way and compare.
  optimization_guide::proto::SecurityOrigin url_origin;
  optimization_guide::SecurityOriginSerializer::Serialize(
      url::Origin::Create(gurl), &url_origin);
  return !url_origin.opaque() && url_origin.value() == security_origin.value();
}

}  // namespace

void FrameGrafter::TraverseAndCollectIframeInfo(
    const optimization_guide::proto::ContentNode& node,
    const std::map<const optimization_guide::proto::ContentNode*,
                   const CrossSiteIframeRecord*>& records_by_node,
    bool all_frames,
    optimization_guide::proto::ScreenshotInfo* screenshot_info) {
  const auto& attributes = node.content_attributes();
  const auto& geometry = attributes.geometry();

  if (attributes.attribute_type() ==
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
    if (!geometry.has_visible_bounding_box()) {
      return;
    }

    auto it = records_by_node.find(&node);
    const CrossSiteIframeRecord* record =
        it != records_by_node.end() ? it->second : nullptr;
    if (record || all_frames) {
      optimization_guide::proto::IframeInfo* iframe_info =
          screenshot_info->add_iframe_info();
      const optimization_guide::proto::BoundingRect& iframe_box =
          geometry.visible_bounding_box();
      optimization_guide::proto::BoundingRect* box =
          iframe_info->mutable_bounding_box();
      box->set_x(iframe_box.x());
      box->set_y(iframe_box.y());
      box->set_width(iframe_box.width());
      box->set_height(iframe_box.height());
      box->set_is_screenshot_relative(true);

      const std::string* url = nullptr;
      const optimization_guide::proto::SecurityOrigin* security_origin =
          nullptr;
      if (record) {
        // A redacted placeholder lost its `frame_data` to
        // `redacted_frame_metadata`, so only the record has its url/origin.
        if (!record->url.empty()) {
          url = &record->url;
        }
        if (record->has_security_origin) {
          security_origin = &record->security_origin;
        }
      } else if (attributes.iframe_data().has_frame_data()) {
        // Placeholders never keep a DOM-derived url/origin (see
        // `PopulateAPCNodeFromContentTree()`). A grafted node carries the
        // child frame's own `frame_data`, an unresolved placeholder carries
        // its committed `WebFrame` url/origin, and an inline same-origin
        // iframe carries its parent's origin. Anything else leaves url/origin
        // unset, and the server treats the frame as cross-site (fail closed).
        const auto& frame_data = attributes.iframe_data().frame_data();
        if (frame_data.has_url()) {
          url = &frame_data.url();
        }
        if (frame_data.has_security_origin()) {
          security_origin = &frame_data.security_origin();
        }
      }

      if (security_origin) {
        *iframe_info->mutable_security_origin() = *security_origin;
        // `security_origin` is the committed origin, but a grafted frame's
        // url is its renderer-reported `document.URL`. Keep the url only if
        // it matches the origin, so a frame cannot claim another site's url.
        if (url && IsUrlSameOriginWith(*url, *security_origin)) {
          iframe_info->set_url(*url);
        }
      }
    }
  }

  for (const auto& child_node : node.children_nodes()) {
    TraverseAndCollectIframeInfo(child_node, records_by_node, all_frames,
                                 screenshot_info);
  }
}

void FrameGrafter::RecordCrossSiteIframePlaceholder(
    const optimization_guide::proto::ContentNode& placeholder) {
  const auto& content_attributes = placeholder.content_attributes();
  if (!content_attributes.has_geometry() ||
      !content_attributes.geometry().has_visible_bounding_box()) {
    return;
  }

  CrossSiteIframeRecord record;
  record.node = &placeholder;
  if (content_attributes.has_iframe_data() &&
      content_attributes.iframe_data().has_frame_data()) {
    const auto& frame_data = content_attributes.iframe_data().frame_data();
    if (frame_data.has_url()) {
      record.url = frame_data.url();
    }
    if (frame_data.has_security_origin()) {
      record.security_origin = frame_data.security_origin();
      record.has_security_origin = true;
    }
  }
  cross_site_iframe_records_.push_back(std::move(record));
}

void FrameGrafter::PopulateScreenshotInfo(
    optimization_guide::proto::AnnotatedPageContent* apc,
    bool all_frames) {
  if (!apc || (cross_site_iframe_records_.empty() && !all_frames)) {
    cross_site_iframe_records_.clear();
    return;
  }

  std::map<const optimization_guide::proto::ContentNode*,
           const CrossSiteIframeRecord*>
      records_by_node;
  for (const auto& record : cross_site_iframe_records_) {
    if (record.node) {
      records_by_node[record.node] = &record;
    }
  }

  optimization_guide::proto::ScreenshotInfo collected;
  if (apc->has_root_node()) {
    TraverseAndCollectIframeInfo(apc->root_node(), records_by_node, all_frames,
                                 &collected);
  }
  // Clear records to release raw pointers to placeholder nodes.
  cross_site_iframe_records_.clear();

  // Translation can clip away the visible box of every recorded iframe. Like
  // desktop, omit `screenshot_info` when no iframe is listed.
  if (collected.iframe_info().empty()) {
    return;
  }
  auto* screenshot_info =
      apc->mutable_gemini_in_chrome_page_metadata()->mutable_screenshot_info();
  *screenshot_info->mutable_iframe_info() =
      std::move(*collected.mutable_iframe_info());
  if (apc->has_viewport_geometry() && apc->viewport_geometry().width() > 0 &&
      apc->viewport_geometry().height() > 0) {
    screenshot_info->mutable_screenshot_size()->set_width(
        apc->viewport_geometry().width());
    screenshot_info->mutable_screenshot_size()->set_height(
        apc->viewport_geometry().height());
  }
}

void FrameGrafter::CollectFormControlRedactionBoxesFromTree(
    const optimization_guide::proto::ContentNode& root_node) {
  universal_bounding_boxes_for_redaction_.clear();
  if (!has_sensitive_fields_to_redact_) {
    return;
  }
  TraverseAndCollectFormControlRedactionBoxes(
      root_node, universal_bounding_boxes_for_redaction_);
}
