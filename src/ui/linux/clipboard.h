// The owner of the CLIPBOARD selection for the address field, on a thread and an X11 connection of
// its own. Why a thread: Chromium is expected to read a selection by blocking its UI thread, which
// is also ours, so a paste in the page of what was copied in the field would wait for ourselves.
#pragma once

#include <memory>
#include <string>

namespace sill {

class ClipboardOwner {
 public:
  ClipboardOwner();
  ~ClipboardOwner();
  ClipboardOwner(const ClipboardOwner&) = delete;
  ClipboardOwner& operator=(const ClipboardOwner&) = delete;

  // Takes the selection with this text, ending the thread of an earlier one. Empty text changes
  // nothing. Returns once the selection is taken, so a paste right after finds the new text, or
  // after a short limit with a slow server. The thread ends by itself when another program takes
  // the selection.
  void SetText(std::string utf8);

 private:
  struct Run;

  std::unique_ptr<Run> run_;
};

}  // namespace sill
