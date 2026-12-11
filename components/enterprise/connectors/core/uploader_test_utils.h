// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_CONNECTORS_CORE_UPLOADER_TEST_UTILS_H_
#define COMPONENTS_ENTERPRISE_CONNECTORS_CORE_UPLOADER_TEST_UTILS_H_

#include <string>

#include "base/containers/span.h"
#include "base/test/scoped_feature_list.h"

namespace network {
class ResourceRequestBody;
}  // namespace network

namespace enterprise_connectors {

class ConnectorDataPipeGetter;

std::string GetBodyFromFileOrPageRequest(
    ConnectorDataPipeGetter* data_pipe_getter);

std::string GetBodyFromResourceRequestBody(
    const network::ResourceRequestBody& request_body);

// Initializes `scoped_feature_list` with a `base::FeatureList` that registers
// `kUnmapUploadFileBeforeCompletionCallback` for runtime mutability, optionally
// applying `enabled_features` / `disabled_features` overrides.
void InitUploaderFeatureList(
    base::test::ScopedFeatureList& scoped_feature_list,
    base::span<const base::test::FeatureRef> enabled_features = {},
    base::span<const base::test::FeatureRef> disabled_features = {});

}  // namespace enterprise_connectors

#endif  // COMPONENTS_ENTERPRISE_CONNECTORS_CORE_UPLOADER_TEST_UTILS_H_
