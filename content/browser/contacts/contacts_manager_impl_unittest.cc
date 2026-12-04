// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/contacts/contacts_manager_impl.h"

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/mock_callback.h"
#include "base/test/test_future.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/test/test_render_frame_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/contacts/contacts_manager.mojom.h"

namespace content {

namespace {

class MockContactsProvider : public ContactsProvider {
 public:
  MockContactsProvider() = default;
  ~MockContactsProvider() override = default;

  MOCK_METHOD(void,
              Select,
              (bool multiple,
               bool include_names,
               bool include_emails,
               bool include_tel,
               bool include_addresses,
               bool include_icons,
               ContactsProvider::ContactsSelectedCallback callback),
              (override));
};

class FullscreenDelegate : public WebContentsDelegate {
 public:
  explicit FullscreenDelegate(
      base::OnceCallback<void(WebContents*)> on_exit = {})
      : on_exit_(std::move(on_exit)) {}

  bool IsFullscreenForTabOrPending(const WebContents* web_contents) override {
    return is_fullscreen_;
  }
  void ExitFullscreenModeForTab(WebContents* web_contents) override {
    is_fullscreen_ = false;
    exit_called_ = true;
    if (on_exit_) {
      std::move(on_exit_).Run(web_contents);
    }
  }

  bool is_fullscreen_ = true;
  bool exit_called_ = false;

 private:
  base::OnceCallback<void(WebContents*)> on_exit_;
};

}  // namespace

class ContactsManagerImplTest : public RenderViewHostImplTestHarness {
 public:
  ContactsManagerImplTest() = default;
  ~ContactsManagerImplTest() override = default;

  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();
    RenderFrameHostTester::For(main_rfh())->InitializeRenderFrameIfNeeded();
    NavigateAndCommit(GURL("https://example.com"));
  }

  void TearDown() override {
    contacts_manager_impl_ = nullptr;
    RenderViewHostImplTestHarness::TearDown();
  }

  void DestroyContents() {
    contacts_manager_impl_ = nullptr;
    DeleteContents();
  }

  void InitService(std::unique_ptr<ContactsProvider> provider) {
    contacts_manager_impl_ = ContactsManagerImpl::CreateForTesting(
        main_rfh(), contacts_manager_remote_.BindNewPipeAndPassReceiver(),
        std::move(provider));
  }

  mojo::Remote<blink::mojom::ContactsManager>& remote() {
    return contacts_manager_remote_;
  }

 private:
  mojo::Remote<blink::mojom::ContactsManager> contacts_manager_remote_;
  raw_ptr<ContactsManagerImpl> contacts_manager_impl_ = nullptr;
};

TEST_F(ContactsManagerImplTest, SelectActivePrimaryMainFrame) {
  static_cast<TestRenderFrameHost*>(main_rfh())->SimulateUserActivation();

  auto mock_provider = std::make_unique<MockContactsProvider>();
  MockContactsProvider* mock_provider_ptr = mock_provider.get();

  // Set up expectation on mock provider.
  std::vector<blink::mojom::ContactInfoPtr> expected_contacts;
  auto contact = blink::mojom::ContactInfo::New();
  contact->name = std::vector<std::string>{"John Doe"};
  expected_contacts.push_back(std::move(contact));

  EXPECT_CALL(*mock_provider_ptr, Select)
      .WillOnce(base::test::RunOnceCallback<6>(std::move(expected_contacts),
                                               /*percentage_shared=*/100,
                                               ContactsPickerProperties()));

  InitService(std::move(mock_provider));

  base::test::TestFuture<
      std::optional<std::vector<blink::mojom::ContactInfoPtr>>>
      future;
  remote()->Select(/*multiple=*/false, /*include_names=*/true,
                   /*include_emails=*/false, /*include_tel=*/false,
                   /*include_addresses=*/false, /*include_icons=*/false,
                   future.GetCallback());

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get()->size(), 1u);
  EXPECT_EQ(future.Get()->at(0)->name->at(0), "John Doe");
}

TEST_F(ContactsManagerImplTest, SelectWithoutUserActivation) {
  auto mock_provider = std::make_unique<MockContactsProvider>();
  MockContactsProvider* mock_provider_ptr = mock_provider.get();

  EXPECT_CALL(*mock_provider_ptr, Select).Times(0);

  InitService(std::move(mock_provider));

  base::test::TestFuture<
      std::optional<std::vector<blink::mojom::ContactInfoPtr>>>
      future;
  remote()->Select(/*multiple=*/false, /*include_names=*/true,
                   /*include_emails=*/false, /*include_tel=*/false,
                   /*include_addresses=*/false, /*include_icons=*/false,
                   future.GetCallback());

  EXPECT_EQ(future.Get(), std::nullopt);
}

TEST_F(ContactsManagerImplTest, SelectConsumesUserActivation) {
  static_cast<TestRenderFrameHost*>(main_rfh())->SimulateUserActivation();

  auto mock_provider = std::make_unique<MockContactsProvider>();
  MockContactsProvider* mock_provider_ptr = mock_provider.get();

  std::vector<blink::mojom::ContactInfoPtr> expected_contacts;
  auto contact = blink::mojom::ContactInfo::New();
  contact->name = std::vector<std::string>{"John Doe"};
  expected_contacts.push_back(std::move(contact));

  EXPECT_CALL(*mock_provider_ptr, Select)
      .WillOnce(base::test::RunOnceCallback<6>(std::move(expected_contacts),
                                               /*percentage_shared=*/100,
                                               ContactsPickerProperties()));

  InitService(std::move(mock_provider));

  base::test::TestFuture<
      std::optional<std::vector<blink::mojom::ContactInfoPtr>>>
      future1;
  remote()->Select(/*multiple=*/false, /*include_names=*/true,
                   /*include_emails=*/false, /*include_tel=*/false,
                   /*include_addresses=*/false, /*include_icons=*/false,
                   future1.GetCallback());

  ASSERT_TRUE(future1.Get().has_value());
  EXPECT_EQ(future1.Get()->size(), 1u);
  EXPECT_EQ(future1.Get()->at(0)->name->at(0), "John Doe");

  // A second call without renewed user activation should be rejected because
  // the previous call consumed transient user activation.
  base::test::TestFuture<
      std::optional<std::vector<blink::mojom::ContactInfoPtr>>>
      future2;
  remote()->Select(/*multiple=*/false, /*include_names=*/true,
                   /*include_emails=*/false, /*include_tel=*/false,
                   /*include_addresses=*/false, /*include_icons=*/false,
                   future2.GetCallback());

  EXPECT_EQ(future2.Get(), std::nullopt);

  // Renewing user activation should allow subsequent selections to succeed.
  static_cast<TestRenderFrameHost*>(main_rfh())->SimulateUserActivation();
  std::vector<blink::mojom::ContactInfoPtr> expected_contacts2;
  auto contact2 = blink::mojom::ContactInfo::New();
  contact2->name = std::vector<std::string>{"Jane Doe"};
  expected_contacts2.push_back(std::move(contact2));

  EXPECT_CALL(*mock_provider_ptr, Select)
      .WillOnce(base::test::RunOnceCallback<6>(std::move(expected_contacts2),
                                               /*percentage_shared=*/100,
                                               ContactsPickerProperties()));

  base::test::TestFuture<
      std::optional<std::vector<blink::mojom::ContactInfoPtr>>>
      future3;
  remote()->Select(/*multiple=*/false, /*include_names=*/true,
                   /*include_emails=*/false, /*include_tel=*/false,
                   /*include_addresses=*/false, /*include_icons=*/false,
                   future3.GetCallback());

  ASSERT_TRUE(future3.Get().has_value());
  EXPECT_EQ(future3.Get()->size(), 1u);
  EXPECT_EQ(future3.Get()->at(0)->name->at(0), "Jane Doe");
}

TEST_F(ContactsManagerImplTest, SelectNullProviderConsumesUserActivation) {
  static_cast<TestRenderFrameHost*>(main_rfh())->SimulateUserActivation();

  InitService(/*provider=*/nullptr);

  base::test::TestFuture<
      std::optional<std::vector<blink::mojom::ContactInfoPtr>>>
      future;
  remote()->Select(/*multiple=*/false, /*include_names=*/true,
                   /*include_emails=*/false, /*include_tel=*/false,
                   /*include_addresses=*/false, /*include_icons=*/false,
                   future.GetCallback());

  EXPECT_EQ(future.Get(), std::nullopt);
  EXPECT_FALSE(main_rfh()->HasTransientUserActivation());
}

TEST_F(ContactsManagerImplTest, SelectBFCachedFrame) {
  auto mock_provider = std::make_unique<MockContactsProvider>();
  MockContactsProvider* mock_provider_ptr = mock_provider.get();

  EXPECT_CALL(*mock_provider_ptr, Select).Times(0);

  InitService(std::move(mock_provider));

  static_cast<TestRenderFrameHost*>(main_rfh())->SimulateUserActivation();

  // Put the frame into BFCache.
  static_cast<TestRenderFrameHost*>(main_rfh())->DidEnterBackForwardCache();
  EXPECT_TRUE(main_rfh()->IsInLifecycleState(
      RenderFrameHost::LifecycleState::kInBackForwardCache));

  base::test::TestFuture<
      std::optional<std::vector<blink::mojom::ContactInfoPtr>>>
      future;
  // Call Select. It should return nullopt safely.
  remote()->Select(/*multiple=*/false, /*include_names=*/true,
                   /*include_emails=*/false, /*include_tel=*/false,
                   /*include_addresses=*/false, /*include_icons=*/false,
                   future.GetCallback());

  EXPECT_EQ(future.Get(), std::nullopt);
}

TEST_F(ContactsManagerImplTest, SelectHiddenWebContents) {
  static_cast<TestRenderFrameHost*>(main_rfh())->SimulateUserActivation();
  web_contents()->WasHidden();
  ASSERT_EQ(web_contents()->GetVisibility(), Visibility::HIDDEN);

  auto mock_provider = std::make_unique<MockContactsProvider>();
  MockContactsProvider* mock_provider_ptr = mock_provider.get();
  EXPECT_CALL(*mock_provider_ptr, Select).Times(0);

  InitService(std::move(mock_provider));

  base::test::TestFuture<
      std::optional<std::vector<blink::mojom::ContactInfoPtr>>>
      future;
  remote()->Select(/*multiple=*/false, /*include_names=*/true,
                   /*include_emails=*/false, /*include_tel=*/false,
                   /*include_addresses=*/false, /*include_icons=*/false,
                   future.GetCallback());

  EXPECT_EQ(future.Get(), std::nullopt);
  EXPECT_TRUE(main_rfh()->HasTransientUserActivation());
}

TEST_F(ContactsManagerImplTest, SelectWithPendingCrossDocumentNavigation) {
  static_cast<TestRenderFrameHost*>(main_rfh())->SimulateUserActivation();

  auto mock_provider = std::make_unique<MockContactsProvider>();
  MockContactsProvider* mock_provider_ptr = mock_provider.get();
  EXPECT_CALL(*mock_provider_ptr, Select).Times(0);

  InitService(std::move(mock_provider));

  // Start a cross-document navigation without committing it yet.
  auto navigation = NavigationSimulator::CreateRendererInitiated(
      GURL("https://other.example"), main_rfh());
  navigation->Start();

  base::test::TestFuture<
      std::optional<std::vector<blink::mojom::ContactInfoPtr>>>
      future;
  remote()->Select(/*multiple=*/false, /*include_names=*/true,
                   /*include_emails=*/false, /*include_tel=*/false,
                   /*include_addresses=*/false, /*include_icons=*/false,
                   future.GetCallback());

  EXPECT_EQ(future.Get(), std::nullopt);
  EXPECT_TRUE(main_rfh()->HasTransientUserActivation());
}

TEST_F(ContactsManagerImplTest, SelectDropsAndBlocksFullscreenWhilePending) {
  FullscreenDelegate delegate;
  web_contents()->SetDelegate(&delegate);
  static_cast<TestRenderFrameHost*>(main_rfh())->SimulateUserActivation();

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  auto* main_rfh_impl = static_cast<RenderFrameHostImpl*>(main_rfh());
  ASSERT_TRUE(web_contents_impl->CanEnterFullscreenMode(main_rfh_impl));

  ContactsProvider::ContactsSelectedCallback pending_callback;
  auto mock_provider = std::make_unique<MockContactsProvider>();
  MockContactsProvider* mock_provider_ptr = mock_provider.get();
  EXPECT_CALL(*mock_provider_ptr, Select)
      .WillOnce([&](bool, bool, bool, bool, bool, bool,
                    ContactsProvider::ContactsSelectedCallback callback) {
        pending_callback = std::move(callback);
      });

  InitService(std::move(mock_provider));

  base::test::TestFuture<
      std::optional<std::vector<blink::mojom::ContactInfoPtr>>>
      future;
  remote()->Select(/*multiple=*/false, /*include_names=*/true,
                   /*include_emails=*/false, /*include_tel=*/false,
                   /*include_addresses=*/false, /*include_icons=*/false,
                   future.GetCallback());
  remote().FlushForTesting();

  EXPECT_TRUE(delegate.exit_called_);
  EXPECT_FALSE(delegate.is_fullscreen_);
  ASSERT_TRUE(pending_callback);
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(web_contents_impl->CanEnterFullscreenMode(main_rfh_impl));

  std::move(pending_callback)
      .Run(std::vector<blink::mojom::ContactInfoPtr>{},
           /*percentage_shared=*/0, ContactsPickerProperties());

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_TRUE(web_contents_impl->CanEnterFullscreenMode(main_rfh_impl));
  web_contents()->SetDelegate(nullptr);
}

TEST_F(ContactsManagerImplTest, SelectAbortedIfHiddenWhileDroppingFullscreen) {
  FullscreenDelegate delegate(
      base::BindOnce([](WebContents* contents) { contents->WasHidden(); }));
  web_contents()->SetDelegate(&delegate);
  static_cast<TestRenderFrameHost*>(main_rfh())->SimulateUserActivation();

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  auto* main_rfh_impl = static_cast<RenderFrameHostImpl*>(main_rfh());

  auto mock_provider = std::make_unique<MockContactsProvider>();
  MockContactsProvider* mock_provider_ptr = mock_provider.get();
  EXPECT_CALL(*mock_provider_ptr, Select).Times(0);

  InitService(std::move(mock_provider));

  base::test::TestFuture<
      std::optional<std::vector<blink::mojom::ContactInfoPtr>>>
      future;
  remote()->Select(/*multiple=*/false, /*include_names=*/true,
                   /*include_emails=*/false, /*include_tel=*/false,
                   /*include_addresses=*/false, /*include_icons=*/false,
                   future.GetCallback());

  EXPECT_EQ(future.Get(), std::nullopt);
  EXPECT_TRUE(delegate.exit_called_);
  EXPECT_TRUE(web_contents_impl->CanEnterFullscreenMode(main_rfh_impl));
  web_contents()->SetDelegate(nullptr);
}

TEST_F(ContactsManagerImplTest,
       SelectAbortedIfDestroyedWhileDroppingFullscreen) {
  FullscreenDelegate delegate(
      base::BindOnce([](ContactsManagerImplTest* test,
                        WebContents*) { test->DestroyContents(); },
                     base::Unretained(this)));
  web_contents()->SetDelegate(&delegate);
  static_cast<TestRenderFrameHost*>(main_rfh())->SimulateUserActivation();

  auto mock_provider = std::make_unique<MockContactsProvider>();
  MockContactsProvider* mock_provider_ptr = mock_provider.get();
  EXPECT_CALL(*mock_provider_ptr, Select).Times(0);

  InitService(std::move(mock_provider));

  base::test::TestFuture<void> disconnect_future;
  remote().set_disconnect_handler(disconnect_future.GetCallback());

  base::test::TestFuture<
      std::optional<std::vector<blink::mojom::ContactInfoPtr>>>
      future;
  remote()->Select(/*multiple=*/false, /*include_names=*/true,
                   /*include_emails=*/false, /*include_tel=*/false,
                   /*include_addresses=*/false, /*include_icons=*/false,
                   future.GetCallback());

  EXPECT_TRUE(disconnect_future.Wait());
  EXPECT_TRUE(delegate.exit_called_);
  EXPECT_FALSE(future.IsReady());
}

TEST_F(ContactsManagerImplTest, SelectSubframe) {
  // Create a subframe.
  RenderFrameHost* subframe =
      RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  ASSERT_TRUE(subframe);
  RenderFrameHostTester::For(subframe)->InitializeRenderFrameIfNeeded();

  // Navigate the subframe.
  auto navigation = NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.com/subframe"), subframe);
  navigation->Commit();
  subframe = navigation->GetFinalRenderFrameHost();

  static_cast<TestRenderFrameHost*>(subframe)->SimulateUserActivation();

  mojo::Remote<blink::mojom::ContactsManager> subframe_remote;
  auto subframe_mock_provider = std::make_unique<MockContactsProvider>();
  MockContactsProvider* subframe_mock_provider_ptr =
      subframe_mock_provider.get();

  EXPECT_CALL(*subframe_mock_provider_ptr, Select).Times(0);

  ContactsManagerImpl::CreateForTesting(
      subframe, subframe_remote.BindNewPipeAndPassReceiver(),
      std::move(subframe_mock_provider));

  base::test::TestFuture<
      std::optional<std::vector<blink::mojom::ContactInfoPtr>>>
      future;
  // Call Select on subframe. It should return nullopt safely because it is not
  // a main frame.
  subframe_remote->Select(/*multiple=*/false, /*include_names=*/true,
                          /*include_emails=*/false, /*include_tel=*/false,
                          /*include_addresses=*/false, /*include_icons=*/false,
                          future.GetCallback());

  EXPECT_EQ(future.Get(), std::nullopt);
}

}  // namespace content
