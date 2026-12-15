// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/push_messaging/web_push_auth_key.h"

#include <stdint.h>

#include <optional>
#include <string_view>
#include <vector>

#include "base/check.h"
#include "base/containers/extend.h"
#include "base/containers/span.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "components/push_messaging/push_messaging_features.h"
#include "crypto/keypair.h"
#include "crypto/sign.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace push_messaging {

namespace {

// "chrome-webpush-auth-v1" and one 0x00 byte. This is `signing_prefix_hex`
// from the test vectors of the Web Push subscription service (go/wps-auth).
constexpr std::string_view kSigningPrefixHex =
    "6368726f6d652d776562707573682d617574682d763100";

// The "delete_ok" vector from the server test vectors. The server signed
// `kServerPayloadHex` with the private key of `kServerPublicKeyHex`.
constexpr std::string_view kServerPublicKeyHex =
    "e22ae0c2bba8e5803f8b737e835d6b88eb1543bf98062061ce5f8ffa8ca88669c7e9b20d"
    "1537ec731b5280cae215235f7bf42329b763a5bb0c6e85a0046d23aaf62328502fa1c3d5"
    "917d5bdad07c750160649b406a1b1c13d60d943248389c39faa2824ba0ad235021c9bbce"
    "f0ac7b6402e91de1f4da72a176b07b68b3e9d2cc1188adf43621d7240e227e19d5447c1d"
    "d0b8bec85dc786c255a52998fe5a33334623e051d099b3f3862ee4de8a7a0f74b3e46ede"
    "03984dc2841afd77d863a004e20b2a6a94d53ecc33eca874d2d5eeae98d5f8481e1db1a0"
    "4ee33360be84489204319de5640f04ea8069d3efb52766d4fe7817ff0cf3afe044f0577e"
    "38b37033e3e701eb7f90319bf77dd60c9cf50a1a105c2b22aaf5b78797a2bbf50742af31"
    "6c883419f5d42cf0c563beeb1089cd6e4d547ec708ec68196039e9cfa79e493b7c7d74df"
    "8b2918317af20517e58ab13f59d5fb9a9618d9849d87e234ea9449bbf2a4db38e1e83bd2"
    "7256aaa08c07ec393e1362c1ace6137f592e98e4c686e9b2c2614b1d203ca4ae3a8e1573"
    "e0cc311f00ed5789187431cb47bef18992e2f5a6a61ae48786386f9d9de9e856bf290695"
    "950fb88ef0f025aa92d58ffed9a08438d1bf9bbd9197562e77521726dc76dab2f77898f2"
    "c63de20ef6c83217d5608bf7cd4195a36faadba0772dc2f932bf3dea6673fa8d1151b4c6"
    "b78d6211d935131823d7cfd09db65984aee5a74ccbb9c1b0946b41758bb4fa2fb10c65c8"
    "1f875b15bc876714bc9b1148c0b0d416625d7ab0535f97b58b6d4475fe8a2b9c737ff894"
    "1b4f3e774a0a5fd17f4fa2f3c135bf073ea5b8fe174f285aceaf29e09f1e5e6c357e7d47"
    "1b498cbcc913e4c9eb4bdcf9aba8f33a5f268cd92dbe3d44958240a5cb8d8dd9bff23741"
    "7ab1803c517871945c51057059ce530596cb3e714a6e80a16060a2b771a0807009da5399"
    "860ecf70fceada2226c7227eeb2c16a9cb0b86b5aa7a2bc1964774803a0d65ddc7787de3"
    "2236ca6dc06fec583c8492095fb563b7effd6b9832331ebd16aa354cca1aacb26b6fbf16"
    "c6e7f185994cfa3a377a3aced62d8733e40af36db96820a5a64d08caa6dc7a275f8a296e"
    "d8e6a8db0012426ecc110da7c029ba947a1c1138ef787ec0a57f614a86d6c62f3e3446b7"
    "7b961db64719b70f7eb7625d105f985dd463cf685705b16b096e314ee26963d5c75315ec"
    "39ff4fc997479edb82a2cf6a9f7387697f45c655586f6db182516c410459833311cfe967"
    "aa94ad3859b062b3fae5f4518f4127b05ef54ea18e0b9de5ba30faf4d2dc230fcf5df6cf"
    "10cb2d96ba3f65d5eb8ac3588dc9214435cac296bdc151c9c85c77f38d81759f55a87095"
    "07f1df68400c30e1a9d0a739dfb723c73ecaa9246f6b025e6c05b836064b1ac0009e2ae9"
    "e6c500776a4d8f1b1cea5b0967e46155feaee52b6348514cce39e99ece81e187f140be1d"
    "01875eb9e2e9a60e9844287b39b0bbba760e0a4e71055f20703efac92d22aa831fd2796f"
    "d2e3e2a9d20eeec1f77bdb7d1a694912cdd5bb30005d07fce81b6b95a06438d0a5b038e9"
    "b6d8a86c66b5af074be473431f4be6cdab99d0421571ba19b7e4d59c79a1eff6aa2ff8c3"
    "de33318025db84933317f6f707efe1ea912886a120eddf10a89ca193cb9eee16d74c5cfb"
    "fb5ee0700b57a5e7ac45f39213801665e8446489e0cd36c2f63c254c7a3423d07a092237"
    "3d73b51ed8a06dc68add51450f759f868d0e38ab215df2630c56e2416a8130fd9b9e264f"
    "9a64f34d028d6bbaad9790aec9060ca0bcf80ecdc111bfe526cde862bc6b0ffa63cffca3"
    "a87e21c98b4ca07f7b0623a4a547764e";

// type: AUTH_OPERATION_TYPE_DELETE, expire_time: 1800000060,
// subscription_id: "2f1e8a5c-6b3d-4c7e-9a0f-1b2c3d4e5f60".
constexpr std::string_view kServerPayloadHex =
    "080110bca4a7da061a2432663165386135632d366233642d346337652d396130662d3162"
    "32633364346535663630";

// `signature_hex` of the "delete_ok" vector: the server's ML-DSA-44 signature
// of `kSigningPrefixHex` || `kServerPayloadHex`.
constexpr std::string_view kServerSignatureHex =
    "0990c38f12fd02851b10154c67b58660ae8c5774eca9c7351a6c04cda130a2b6d60576fa"
    "f1a353572c8bc111f9318535f672af91998696dd06bed8ee2e1d89da6151c281b5ed975d"
    "01f2804cca1f12187440ed1c1a4b3470e3bed45a5304fb19e552db1d3f013d2f003dce43"
    "806199004eec82ba896d4eebf209944afecf5fa102c2a95c93cdf0b53eb650ea898445b4"
    "90e5108c0c307f8e55ef0a2da7bc6426a724823c257fdff8fb31b7ce1b9c5077d34810ba"
    "dc6e3d9288ee3a43c737b461484a63af79e75d99e3478b05aaa3bba608b6be3cf191dd4b"
    "26d34329aaee1d42bd7236ecdc40a036fc02c0b6fbf50b443b173130538076998c2cc777"
    "ecded810bb1c48d2b0a843f6a9d42871404259d4d7430f0d42aa52394e796a12fa3d0c44"
    "ce4372e037bb3d0aa722fd0b00269afb0c36a7d9b3fd612890d06dc0c93400c016b75960"
    "99089e9d98c2cca4d468dd1ea1428fc8a0caa890cc5be97203cf1d21d28ddd3c92e295a0"
    "cc0a8a56a5ac2dadd17b89703d7ae0139b10f2887d1238227d7a1ef951b7a4fe8cb80434"
    "8a14df435e90c0e05761f1d3286661ee41e370d9c5624ee5dfce00a6adcceb7e8bc62fb2"
    "f6b425822577f142f3351470645e0fed9f2e6ff788baff6a169a82bfe50d0ef679ddbd40"
    "210086662a742d30c6726ebb00d225e3b94fec73a768d3acc2729690a6c7a6a11d69ba82"
    "26dc1ea72317a60693f2fcd15affa4bce6b6cb6962182e9ec6ff0414173a2535f195a362"
    "06f041b004ee5ae79cd3ec075e6076ff598920acdba994e33cd0693c2e7584f5532d340e"
    "617a144c6a05579fab3ecac2351ebf07fc3717d6111e1afbc578b0a213c7f463a53e855d"
    "fe1faf2b1cf08eabdb8831471ee84622231d315f12ec331a80b752a1cc739f82facc1d1a"
    "85956b5dfd0b56c06353b0a2dc493ced89baf058bdff89f3d2c106423fb09b6cef687558"
    "e9885ecfe92cccc71d6b19d64f3c965aced99dff1229f4929dc5b7b2d54d3afd886ec496"
    "0e1edddea1b65866cd8c873392e1051b15692ab49bb7786cb428d025201540b5a6e189e1"
    "d24017f507594c8d2c5ed4039ed8780e7262506012824f1b5e251ddde770ed9b8abb4388"
    "36a992ca331e132f0b71083deb24a76166d1d99c4c2ea9d74812c8c19e9fda8d92c00b12"
    "80980718545aaa70bf99014c8215ffa73d51ef44306ea656af50c8d0c0bff2acb19d858a"
    "3387ffb10b3aba2e182c8bad556153ace589be1b68bc3b7775b09feea0c619af99a6219f"
    "f805c5c40e2c40253babeebcefabc7f393d8277388e41612bd0023d193fc329b819167ea"
    "309f57b2ecc96636d952da9487d644b2f3149f58f7013b169d64ce50f12bd5af9023b2c2"
    "95a2272dacffa9dbb1e3be69fd9a64e1b519a0880b811689545c74e50d8f437454a44053"
    "834ca8eb2909b86971582230e48f74297f7a330f76a8862b92c5e26c3835a17e838a6411"
    "92f0d8df3332228e617f371bb86c7170436568c616a6a1a2eec49277746fb1d10e8c5906"
    "1768b4c088a623c3a555382a87d9ff01925471ba4bb74f34407f7031941e221cfb91cbd7"
    "2f5acc8fe025c5ed583c42b8e545808145c7af3ceea11ed604fcad1ef15ea5c6c39d0b11"
    "5b700395a4fa9c939f3415df309868ebf9fbc7f00d64a86592f68de03f33046cc368ad7c"
    "e0a6175a409fbc807d215fc688899288703fbfcd78b2c776d8091fca53755939d9b03ea5"
    "421568f57ffc264cfc921331d328f0b7cb230c1d702812ef1e71f66bc3cdb48d8c6b7c5d"
    "557d86c27147398546f80e31bf4bafa9098273c161fda105ee65012989db8150faf81a55"
    "05696c60c34efb9d492464a10cb513691ed4b84c5dda0b89a5ca337dbe74133991d528b3"
    "1bbc71013db8e6cb7b223f4a8aca35c5c5d4ab159a41f94c1aec13344e088116647ff279"
    "f0558936881834206560539fb3902913ccab94cd54d1fef96451f4f17f5f0e1cbc77bb9a"
    "10a41388cc65bc4726c043eb23764a160c5cb0db2dc22147fad2a327d1426804d44e70d9"
    "22d15a53c7aa7aa8ce69eb7d3736c75534cf36c7bf7c00d690f19311b137f5075efba310"
    "7fd238629f312bed1b7f97de5b635e50562eba17fa71d9742e9d167c27b4bc5ff08a58b8"
    "1f6ab63831fb448d3915db93babbbad634aadcf290b9deb36d02162b53440cedf0fad3a8"
    "9c750333faa0ba5def4e017e6e1b8846da0027226caa46fac952b4bbd4e0afd6ac019358"
    "95b35f8d33acb22304ed3ce422f6adc0808be6ac1fa1f90dd21e4da7c5dc5c136e9c99a9"
    "3940bf9051f36928f54fd8e606454f1031f570051df574d3f3713a99e3b114cb2ea67eea"
    "2c24a10135d33a204c7d2980c5a8499fd621661b2fedd65713edb51a0b61016b721e8bd3"
    "90b0960a706f84acf2ed112f040fd1f6014f92adef79d8366474116aeb3ae452de43c5de"
    "5ff4949b5efb5e95155e91b16ec683fd9430d736503b0c6e87d069de9d7aa4207bf11f22"
    "f45ffb54f3a8389ea62a6803bc7b1e8efa02e26f6c294d4028894023eef258529f790670"
    "7cdb3f7833fabd0899aeda04b2121f282a6f753239ecf2df51caca6d7d57c13efbe17058"
    "c6bddc5fcba7640a691d89d57ca12f6894c21064e27f5ca7a757e4ae9993d6271208bd28"
    "8a021f9c628009430d107eaf659071b3834a7aeb075562fc6f5dc362d39267bdcc8ef024"
    "53fdf38aef67778004ab105914fe02c5c6a0701c877f0870285fdae91eba48ec3bee7823"
    "3bd9c3e63062a0b2ddfb4b406e427f7d0b47a4029e101bc5f54caabfe5c502fd68fe9deb"
    "1e0cbac6050151dd2453cc4f9c68a5c2364d724623483fdd587e396ec41a015a284f52a0"
    "5da070eed95957a2c87594735432b0b09a9271c75902a6dc40c02085a19d72cb4e9d7c52"
    "cb1448c577f8579101167dc6c82a3406f90376f991afbc8086006d4479cc84a415810ff6"
    "6fa2c751364f0db86a3f6efda9c3f7da25c87f311762f0a75b88dceabe1be8e077329e08"
    "2d57d939f71f5cade41dae8deb5e25c511da16de714faa2964cc18fe966d4d2f43bc663e"
    "ab7c44ee89fa51a87136c16aea68cfae996c1c37077d6fea4eb4c13ebace262aeebb419a"
    "a7f4326e7a4da82e74f8df482e4929404395239c0b3e3a41b9a2fb56365bd59e3e9fc0a2"
    "3ac2dfc9cba72802c4c17e0224a3c8c4f1720d1aec7168550d3a9ff3e221199ed609e915"
    "a282cdcd86af264b87ae203bcdb7cbab7d34da6ded7b636b59e1c4e758051737a1811fe4"
    "9c94431d94b987be99f3708abbb448f76dc3ce0840d3026669951905fe9468f40f1b2426"
    "37424a535c6f949ea5bdf92126444b4d758e94989ea4a7aee9f1f6fa010a151d2b56758a"
    "97a8a9aebcc1d6dcedeff7fb00141c3b465261777a808ba5a7b2c5f3f900000000000000"
    "000000000f203445";

std::vector<uint8_t> FromHex(std::string_view hex) {
  std::vector<uint8_t> bytes;
  CHECK(base::HexStringToBytes(hex, &bytes));
  return bytes;
}

std::vector<uint8_t> WithSigningPrefix(base::span<const uint8_t> payload) {
  std::vector<uint8_t> signed_data = FromHex(kSigningPrefixHex);
  base::Extend(signed_data, payload);
  return signed_data;
}

crypto::keypair::PublicKey ToPublicKey(base::span<const uint8_t> raw) {
  std::optional<crypto::keypair::PublicKey> public_key =
      crypto::keypair::PublicKey::FromMldsa44PublicKey(raw);
  CHECK(public_key);
  return *public_key;
}

class WebPushAuthKeyTest : public testing::Test {
 private:
  base::test::ScopedFeatureList feature_list_{
      features::kPushMessagingWebPushPQC};
};

TEST_F(WebPushAuthKeyTest, SignatureVerifiesWithSigningPrefix) {
  WebPushAuthKey key = WebPushAuthKey::Generate();
  const std::vector<uint8_t> payload = FromHex(kServerPayloadHex);
  std::optional<std::vector<uint8_t>> signature = key.Sign(payload);
  ASSERT_TRUE(signature);

  EXPECT_TRUE(crypto::sign::Verify(crypto::sign::MLDSA_44,
                                   ToPublicKey(key.GetRawPublicKey()),
                                   WithSigningPrefix(payload), *signature));
}

TEST_F(WebPushAuthKeyTest, SeedRoundTrip) {
  WebPushAuthKey key = WebPushAuthKey::Generate();
  std::optional<WebPushAuthKey> restored =
      WebPushAuthKey::FromSeed(key.ToSeed());
  ASSERT_TRUE(restored);
  EXPECT_EQ(restored->ToSeed(), key.ToSeed());
  EXPECT_EQ(restored->GetRawPublicKey(), key.GetRawPublicKey());

  const std::vector<uint8_t> payload = FromHex(kServerPayloadHex);
  std::optional<std::vector<uint8_t>> signature = restored->Sign(payload);
  ASSERT_TRUE(signature);
  EXPECT_TRUE(crypto::sign::Verify(crypto::sign::MLDSA_44,
                                   ToPublicKey(key.GetRawPublicKey()),
                                   WithSigningPrefix(payload), *signature));
}

TEST_F(WebPushAuthKeyTest, FromSeedRejectsWrongSize) {
  EXPECT_FALSE(WebPushAuthKey::FromSeed({}));
  EXPECT_FALSE(WebPushAuthKey::FromSeed(std::vector<uint8_t>(31)));
  EXPECT_FALSE(WebPushAuthKey::FromSeed(std::vector<uint8_t>(33)));
  EXPECT_TRUE(WebPushAuthKey::FromSeed(std::vector<uint8_t>(32)));
}

TEST_F(WebPushAuthKeyTest, SignRejectsEmptyOrTooLargePayload) {
  WebPushAuthKey key = WebPushAuthKey::Generate();
  EXPECT_FALSE(key.Sign({}));
  EXPECT_FALSE(key.Sign(std::vector<uint8_t>(4097, 'a')));
  EXPECT_TRUE(key.Sign(std::vector<uint8_t>(4096, 'a')));
}

// The server signature verifies over `kSigningPrefixHex` || payload with pure
// ML-DSA-44 and an empty context. SignatureVerifiesWithSigningPrefix checks
// that `Sign()` uses the same prefix.
TEST_F(WebPushAuthKeyTest, ServerTestVectorVerifies) {
  const std::vector<uint8_t> raw_public_key = FromHex(kServerPublicKeyHex);
  ASSERT_EQ(raw_public_key.size(), WebPushAuthKey::kPublicKeySize);
  const std::vector<uint8_t> signature = FromHex(kServerSignatureHex);
  ASSERT_EQ(signature.size(), WebPushAuthKey::kSignatureSize);
  const std::vector<uint8_t> payload = FromHex(kServerPayloadHex);

  EXPECT_TRUE(crypto::sign::Verify(crypto::sign::MLDSA_44,
                                   ToPublicKey(raw_public_key),
                                   WithSigningPrefix(payload), signature));
}

}  // namespace

}  // namespace push_messaging
