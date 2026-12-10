// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/process_map.h"

#include "base/memory/ref_counted.h"
#include "base/values.h"
#include "components/guest_view/buildflags/buildflags.h"
#include "content/public/common/child_process_id.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_browser_context.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/features/feature.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(ENABLE_GUEST_VIEW)
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "extensions/browser/guest_view/web_view/web_view_renderer_state.h"
#include "extensions/common/extension_id.h"
#endif  // BUILDFLAG(ENABLE_GUEST_VIEW)

namespace extensions {
namespace {

enum class TypeToCreate { kExtension, kHostedApp, kPlatformApp };

scoped_refptr<const Extension> CreateExtensionWithFlags(TypeToCreate type,
                                                        const std::string& id) {
  auto manifest_builder = base::DictValue()
                              .Set("name", "Test extension")
                              .Set("version", "1.0")
                              .Set("manifest_version", 2);

  switch (type) {
    case TypeToCreate::kExtension:
      manifest_builder.Set(
          "background",
          base::DictValue().Set("scripts",
                                base::ListValue().Append("background.js")));
      break;
    case TypeToCreate::kHostedApp:
      manifest_builder.Set(
          "app", base::DictValue().Set(
                     "launch",
                     base::DictValue().Set("web_url", "https://www.foo.bar")));
      break;
    case TypeToCreate::kPlatformApp:
      manifest_builder.Set(
          "app", base::DictValue().Set(
                     "background",
                     base::DictValue().Set("scripts", base::ListValue().Append(
                                                          "background.js"))));
      break;
  }

  return ExtensionBuilder()
      .SetID(id)
      .SetManifest(std::move(manifest_builder))
      .Build();
}

}  // namespace
}  // namespace extensions

using extensions::ProcessMap;

TEST(ExtensionProcessMapTest, Test) {
  ProcessMap map(/*browser_context=*/nullptr);

  // Test behavior when empty.
  EXPECT_FALSE(map.Contains("a", content::ChildProcessId(1)));
  EXPECT_FALSE(map.Contains(content::ChildProcessId(1)));
  EXPECT_FALSE(map.Remove(content::ChildProcessId(1)));
  EXPECT_FALSE(map.ExtensionHasProcess("a"));
  EXPECT_EQ(0u, map.size());

  // Test insertion and behavior with one item.
  EXPECT_TRUE(map.Insert("a", content::ChildProcessId(1)));
  EXPECT_TRUE(map.Contains("a", content::ChildProcessId(1)));
  EXPECT_TRUE(map.Contains(content::ChildProcessId(1)));
  EXPECT_FALSE(map.Contains("a", content::ChildProcessId(2)));
  EXPECT_FALSE(map.Contains(content::ChildProcessId(2)));
  EXPECT_FALSE(map.Contains("b", content::ChildProcessId(1)));
  EXPECT_TRUE(map.ExtensionHasProcess("a"));
  EXPECT_FALSE(map.ExtensionHasProcess("b"));
  EXPECT_EQ(1u, map.size());

  // Test inserting a duplicate item.
  EXPECT_FALSE(map.Insert("a", content::ChildProcessId(1)));
  EXPECT_TRUE(map.Contains("a", content::ChildProcessId(1)));
  EXPECT_EQ(1u, map.size());

  // Insert some more items.
  EXPECT_TRUE(map.Insert("a", content::ChildProcessId(2)));
  EXPECT_TRUE(map.Insert("b", content::ChildProcessId(3)));
  EXPECT_TRUE(map.Insert("b", content::ChildProcessId(4)));
  EXPECT_EQ(4u, map.size());

  EXPECT_TRUE(map.Contains("a", content::ChildProcessId(1)));
  EXPECT_TRUE(map.Contains("a", content::ChildProcessId(2)));
  EXPECT_TRUE(map.Contains("b", content::ChildProcessId(3)));
  EXPECT_TRUE(map.Contains("b", content::ChildProcessId(4)));

  EXPECT_FALSE(map.Contains("a", content::ChildProcessId(3)));
  EXPECT_FALSE(map.Contains("b", content::ChildProcessId(2)));
  EXPECT_FALSE(map.Contains("a", content::ChildProcessId(5)));
  EXPECT_FALSE(map.Contains("c", content::ChildProcessId(3)));

  EXPECT_TRUE(map.ExtensionHasProcess("a"));
  EXPECT_TRUE(map.ExtensionHasProcess("b"));

  // At this point we have {a,1}, {a,2}, {b,3}, and {b,4} in the map. Test
  // removal of these processes.
  EXPECT_EQ(1, map.Remove(content::ChildProcessId(1)));
  EXPECT_EQ(3u, map.size());
  EXPECT_FALSE(map.Contains("a", content::ChildProcessId(1)));
  EXPECT_TRUE(map.Contains("a", content::ChildProcessId(2)));

  EXPECT_EQ(1, map.Remove(content::ChildProcessId(2)));
  EXPECT_EQ(2u, map.size());
  EXPECT_EQ(0, map.Remove(content::ChildProcessId(2)));
  EXPECT_EQ(2u, map.size());
  EXPECT_EQ(1, map.Remove(content::ChildProcessId(3)));
  EXPECT_EQ(1u, map.size());
  EXPECT_EQ(0, map.Remove(content::ChildProcessId(3)));
  EXPECT_EQ(1u, map.size());
  EXPECT_EQ(1, map.Remove(content::ChildProcessId(4)));
  EXPECT_EQ(0u, map.size());
  EXPECT_EQ(0, map.Remove(content::ChildProcessId(4)));
  EXPECT_EQ(0u, map.size());
}

TEST(ExtensionProcessMapTest, GetMostLikelyContextType) {
  ProcessMap map(/*browser_context=*/nullptr);
  const GURL web_url("https://foo.example");
  const GURL extension_url("chrome-extension://foobar");
  const GURL untrusted_webui_url("chrome-untrusted://foo/index.html");

  EXPECT_EQ(extensions::mojom::ContextType::kWebPage,
            map.GetMostLikelyContextType(nullptr, content::ChildProcessId(1),
                                         &web_url));

  scoped_refptr<const extensions::Extension> extension =
      CreateExtensionWithFlags(extensions::TypeToCreate::kExtension, "a");

  EXPECT_EQ(extensions::mojom::ContextType::kContentScript,
            map.GetMostLikelyContextType(
                extension.get(), content::ChildProcessId(2), &extension_url));

  EXPECT_EQ(extensions::mojom::ContextType::kContentScript,
            map.GetMostLikelyContextType(extension.get(),
                                         content::ChildProcessId(2), &web_url));

  EXPECT_EQ(
      extensions::mojom::ContextType::kContentScript,
      map.GetMostLikelyContextType(extension.get(), content::ChildProcessId(2),
                                   &untrusted_webui_url));

  map.Insert("b", content::ChildProcessId(3));
  extension =
      CreateExtensionWithFlags(extensions::TypeToCreate::kExtension, "b");
  EXPECT_EQ(extensions::mojom::ContextType::kPrivilegedExtension,
            map.GetMostLikelyContextType(
                extension.get(), content::ChildProcessId(3), &extension_url));

  map.Insert("c", content::ChildProcessId(4));
  extension =
      CreateExtensionWithFlags(extensions::TypeToCreate::kPlatformApp, "c");
  EXPECT_EQ(extensions::mojom::ContextType::kPrivilegedExtension,
            map.GetMostLikelyContextType(
                extension.get(), content::ChildProcessId(4), &extension_url));

  map.Insert("d", content::ChildProcessId(5));
  extension =
      CreateExtensionWithFlags(extensions::TypeToCreate::kHostedApp, "d");
  EXPECT_EQ(extensions::mojom::ContextType::kPrivilegedWebPage,
            map.GetMostLikelyContextType(extension.get(),
                                         content::ChildProcessId(5), &web_url));

  map.Insert("e", content::ChildProcessId(6));
  EXPECT_EQ(extensions::mojom::ContextType::kUntrustedWebUi,
            map.GetMostLikelyContextType(/*extension=*/nullptr,
                                         content::ChildProcessId(6),
                                         &untrusted_webui_url));

  map.Insert("f", content::ChildProcessId(7));
  EXPECT_EQ(extensions::mojom::ContextType::kWebPage,
            map.GetMostLikelyContextType(/*extension=*/nullptr,
                                         content::ChildProcessId(7), &web_url));
}

TEST(ExtensionProcessMapTest, PdfProcessRejected) {
  content::BrowserTaskEnvironment task_environment;
  content::TestBrowserContext browser_context;
  ProcessMap map(&browser_context);

  content::MockRenderProcessHost rph(&browser_context);
  const GURL web_url("https://foo.example");

  EXPECT_TRUE(map.CanProcessHostContextType(
      /*extension=*/nullptr, rph, extensions::mojom::ContextType::kWebPage));
  EXPECT_EQ(extensions::mojom::ContextType::kWebPage,
            map.GetMostLikelyContextType(/*extension=*/nullptr, rph.GetID(),
                                         &web_url));

  rph.SetIsPdf(true);
  EXPECT_FALSE(map.CanProcessHostContextType(
      /*extension=*/nullptr, rph, extensions::mojom::ContextType::kWebPage));
  EXPECT_EQ(extensions::mojom::ContextType::kUnspecified,
            map.GetMostLikelyContextType(/*extension=*/nullptr, rph.GetID(),
                                         &web_url));

#if BUILDFLAG(ENABLE_GUEST_VIEW)
  const extensions::ExtensionId kExtId(32, 'a');
  extensions::WebViewRendererState::WebViewInfo info;
  info.embedder_process_id = content::ChildProcessId(99);
  info.instance_id = 1;
  info.rules_registry_id = 0;
  info.partition_id = "p";
  info.owner_host = kExtId;
  constexpr int kGuestRoutingId = 1;
  extensions::WebViewRendererState::GetInstance()->AddGuestForTesting(
      rph.GetDeprecatedID(), kGuestRoutingId, info);
  base::ScopedClosureRunner cleanup_guest(base::BindOnce(
      [](int process_id, int routing_id) {
        extensions::WebViewRendererState::GetInstance()->RemoveGuestForTesting(
            process_id, routing_id);
      },
      rph.GetDeprecatedID(), kGuestRoutingId));

  rph.SetIsPdf(false);
  EXPECT_TRUE(map.IsWebViewProcessForExtension(kExtId, rph.GetID()));

  rph.SetIsPdf(true);
  EXPECT_FALSE(map.IsWebViewProcessForExtension(kExtId, rph.GetID()));
#endif  // BUILDFLAG(ENABLE_GUEST_VIEW)
}
