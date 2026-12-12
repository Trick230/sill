#include <glib.h>
#include <stdlib.h>

#include <chrono>
#include <functional>
#include <string>

#include "platform/linux/consent_seam.h"
#include "platform/ui_thread.h"
#include "test.h"

using namespace sill;

namespace {

Consent Of(GVariant* reply) {
  g_variant_ref_sink(reply);
  const Consent answer = ConsentOf(reply);
  g_variant_unref(reply);
  return answer;
}

GVariant* Reply(bool authorized, bool challenge, bool dismissed) {
  GVariantBuilder details;
  g_variant_builder_init(&details, G_VARIANT_TYPE("a{ss}"));
  if (dismissed) g_variant_builder_add(&details, "{ss}", "polkit.dismissed", "true");
  return g_variant_new("((bba{ss}))", authorized, challenge, &details);
}

}  // namespace

TEST(ConsentAuthorisedIsGiven) { CHECK(Of(Reply(true, false, false)) == Consent::kGiven); }

TEST(ConsentNotAuthorisedIsRefused) { CHECK(Of(Reply(false, false, false)) == Consent::kRefused); }

TEST(ConsentChallengeWithoutAuthorisationIsRefused) {
  CHECK(Of(Reply(false, true, false)) == Consent::kRefused);
}

TEST(ConsentDismissedIsRefused) { CHECK(Of(Reply(false, false, true)) == Consent::kRefused); }

TEST(ConsentWrongTypeIsRefused) {
  CHECK(Of(g_variant_new("(b)", TRUE)) == Consent::kRefused);
  CHECK(Of(g_variant_new_boolean(TRUE)) == Consent::kRefused);
}

TEST(ConsentNullIsRefused) { CHECK(ConsentOf(nullptr) == Consent::kRefused); }

TEST(ConsentWithoutBusIsRefusedOnceAndLater) {
  const char* before = getenv("DBUS_SYSTEM_BUS_ADDRESS");
  const std::string saved = before ? before : "";
  setenv("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=/nonexistent/sill-test-bus", 1);
  UiThread ui;
  CHECK(ui.Create());
  int calls = 0;
  bool inside = false;
  bool inside_call = true;
  Consent answer = Consent::kGiven;
  inside = true;
  AskConsent(ui, 0, L"", [&](Consent consent) {
    ++calls;
    inside_call = inside;
    answer = consent;
  });
  inside = false;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  std::function<void()> poll = [&] {
    if (calls > 0 || std::chrono::steady_clock::now() >= deadline) {
      ui.Quit();
    } else {
      ui.PostDelayed(1, poll);
    }
  };
  ui.Post(poll);
  ui.Run();
  // Room for a second call, which must not come.
  bool waited = false;
  ui.PostDelayed(50, [&] {
    waited = true;
    ui.Quit();
  });
  ui.Run();
  if (before) {
    setenv("DBUS_SYSTEM_BUS_ADDRESS", saved.c_str(), 1);
  } else {
    unsetenv("DBUS_SYSTEM_BUS_ADDRESS");
  }
  CHECK(waited);
  CHECK(calls == 1);
  CHECK(!inside_call);
  CHECK(answer == Consent::kRefused);
}
