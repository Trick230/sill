// Sill on Linux: one X11 window, and the engine in it.
#include <clocale>
#include <cstring>
#include <string>
#include <utility>

#include "app/linux/browser.h"
#include "core/utf.h"
#include "engine/cef/environment.h"
#include "platform/file.h"
#include "platform/ui_thread.h"

namespace {

bool IsEngineChild(int argc, char** argv) {
  for (int i = 1; i < argc; ++i) {
    if (std::strncmp(argv[i], "--type=", 7) == 0 && argv[i][7] != '\0') return true;
  }
  return false;
}

}  // namespace

int main(int argc, char** argv) {
  // The engine's own processes need their whole command line. The browser process gets none of
  // ours: what the user types here is for Sill alone.
  const int code = sill::RunEngineProcess(IsEngineChild(argc, argv) ? argc : 1, argv);
  if (code >= 0) return code;
  // For the input method; never LC_ALL, which would change how the engine formats numbers.
  std::setlocale(LC_CTYPE, "");

  sill::BrowserOptions options;
  for (int i = 1; i < argc; ++i) {
    const std::string argument = argv[i];
    if (argument.starts_with("--data-dir=")) {
      options.data_dir = sill::FromUtf8(argument.substr(std::strlen("--data-dir=")));
    } else if (argument.starts_with("-")) {
      continue;  // not an option of ours
    } else if (options.address.empty()) {
      options.address = sill::FromUtf8(argument);
    }
  }
  if (options.data_dir.empty()) options.data_dir = sill::DefaultDataDir();

  sill::UiThread ui;
  if (!ui.Create()) return 1;
  sill::Browser browser(ui, std::move(options));
  if (!browser.Start()) return 1;
  ui.Run();
  return 0;
}
