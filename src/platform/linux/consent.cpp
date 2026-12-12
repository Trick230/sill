// Asks polkit whether the one at the keyboard is the user, without blocking: the system bus is
// asked on the default main context of the UI thread, and the answer is posted back to it.
#include "platform/consent.h"

#include <gio/gio.h>
#include <glib.h>

#include <functional>
#include <memory>
#include <utility>

#include "platform/linux/consent_seam.h"

namespace sill {

Consent ConsentOf(GVariant* reply) {
  if (!reply || !g_variant_is_of_type(reply, G_VARIANT_TYPE("((bba{ss}))"))) {
    return Consent::kRefused;
  }
  gboolean authorized = FALSE;
  gboolean challenge = FALSE;
  GVariant* details = nullptr;
  g_variant_get(reply, "((bb@a{ss}))", &authorized, &challenge, &details);
  g_variant_unref(details);
  return authorized ? Consent::kGiven : Consent::kRefused;
}

namespace {

struct Asking {
  std::function<void(std::function<void()>)> post;
  std::function<void(Consent)> done;
};

// Once, on the UI thread, and never inside AskConsent: always posted. A task that never runs, as
// the thread is gone, still frees what `done` holds.
void Finish(std::unique_ptr<Asking> asking, Consent answer) {
  const std::shared_ptr<Asking> owned = std::move(asking);
  owned->post([owned, answer] { owned->done(answer); });
}

void OnAsked(GObject* source, GAsyncResult* result, gpointer data) {
  std::unique_ptr<Asking> asking(static_cast<Asking*>(data));
  GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr);
  const Consent answer = ConsentOf(reply);
  if (reply) g_variant_unref(reply);
  Finish(std::move(asking), answer);
}

void OnBus(GObject*, GAsyncResult* result, gpointer data) {
  std::unique_ptr<Asking> asking(static_cast<Asking*>(data));
  GDBusConnection* bus = g_bus_get_finish(result, nullptr);
  if (!bus) {
    Finish(std::move(asking), Consent::kRefused);
    return;
  }
  // The system bus is shared: polkit being gone must not end the browser.
  g_dbus_connection_set_exit_on_close(bus, FALSE);
  const gchar* name = g_dbus_connection_get_unique_name(bus);
  if (!name) {
    g_object_unref(bus);
    Finish(std::move(asking), Consent::kRefused);
    return;
  }
  GVariantBuilder subject;
  g_variant_builder_init(&subject, G_VARIANT_TYPE("a{sv}"));
  g_variant_builder_add(&subject, "{sv}", "name", g_variant_new_string(name));
  GVariantBuilder details;
  g_variant_builder_init(&details, G_VARIANT_TYPE("a{ss}"));
  // Flags 1: the user may be asked.
  GVariant* arguments = g_variant_new("((sa{sv})sa{ss}us)", "system-bus-name", &subject,
                                      "io.github.trick230.sill.confirm", &details, 1u, "");
  g_dbus_connection_call(bus, "org.freedesktop.PolicyKit1", "/org/freedesktop/PolicyKit1/Authority",
                         "org.freedesktop.PolicyKit1.Authority", "CheckAuthorization", arguments,
                         G_VARIANT_TYPE("((bba{ss}))"), G_DBUS_CALL_FLAGS_NONE, G_MAXINT, nullptr,
                         OnAsked, asking.release());
  g_object_unref(bus);
}

}  // namespace

void AskConsent(UiThread& ui_thread, NativeWindow, const std::wstring&,
                std::function<void(Consent)> done) {
  auto* asking = new Asking{ui_thread.Poster(), std::move(done)};
  g_bus_get(G_BUS_TYPE_SYSTEM, nullptr, OnBus, asking);
}

}  // namespace sill
