// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_LOADER_RESOURCE_LINK_PREFETCH_RESOURCE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_LOADER_RESOURCE_LINK_PREFETCH_RESOURCE_H_

#include "third_party/blink/renderer/platform/loader/fetch/resource.h"

namespace blink {

class FetchParameters;
class ResourceFetcher;

// This is the implementation of Resource for <link rel='prefetch'>.
class LinkPrefetchResource final : public Resource {
 public:
  static Resource* Fetch(FetchParameters&, ResourceFetcher*);

  LinkPrefetchResource(const ResourceRequest&, const ResourceLoaderOptions&);
  ~LinkPrefetchResource() override;

  // Per the HTML specification, <link rel="prefetch"> fires `load` for HTTP
  // error responses (only network errors fire `error`):
  // https://html.spec.whatwg.org/multipage/links.html#link-type-prefetch
  bool ShouldIgnoreHTTPStatusCodeErrors() const override;

 private:
  class Factory final : public NonTextResourceFactory {
   public:
    Factory();

    Resource* Create(const ResourceRequest& request,
                     const ResourceLoaderOptions& options) const override;
  };
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_LOADER_RESOURCE_LINK_PREFETCH_RESOURCE_H_
