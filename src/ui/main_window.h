// The frameless window: column on the left, page on the right.
#pragma once

#include <windows.h>

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>

#include "core/internal_pages.h"
#include "core/motion.h"
#include "core/tab_model.h"
#include "engine/page_notice.h"
#include "engine/tab_host.h"
#include "ui/address_field.h"
#include "ui/dialog.h"
#include "ui/extension_popup.h"
#include "ui/find_bar.h"
#include "ui/icon_cache.h"
#include "ui/menu.h"
#include "ui/notices.h"
#include "ui/painter.h"
#include "ui/panel.h"
#include "ui/popover.h"
#include "ui/problem_view.h"
#include "ui/sidebar.h"
#include "ui/suggestion_list.h"
#include "ui/suggestion_window.h"
#include "ui/theme.h"
#include "ui/tip.h"
#include "ui/value_picker.h"
#include "ui/wallpaper.h"

namespace sill {

inline constexpr wchar_t kMainWindowClass[] = L"SillWindow";

enum class Command {
  kNewTab,
  kCloseTab,
  kReopenTab,
  kNextTab,
  kPreviousTab,
  kFocusField,
  kReload,
  kSelectLastTab,
  kToggleBlocking,
  kBack,
  kForward,
  kHistory,
  kDownloads,
  kSettings,
  kBookmarks,
  kToggleBookmark,
  kShowHistory,  // in a card beside its button
  kShowDownloads,
  kShowBookmarks,
  kFind,
  kFindNext,
  kFindPrevious,
  kDevTools,
  kZoomReset,
  kIgnoreProblem,
  kShowExtensions,
  kAddExtension,  // that the page in front is about
  kPrivate,
  kSelectSpace1,  // and on, up to 8
  kSelectSpaceLast = kSelectSpace1 + 8,
  kSelectTab1,  // kSelectTab1 + n selects the tab at index n, up to 7
};

class MainWindow : public TabModelObserver, public TabHostDelegate {
 public:
  struct Callbacks {
    std::function<void(Command)> on_command;
    std::function<void(std::wstring)> on_input;  // text submitted in the field
    ExtensionPopup::Callbacks extension;
    // A key that Sill does not use itself. True when an extension does.
    std::function<bool(UINT key, bool repeated)> on_extension_key;
    std::function<void(std::wstring)> on_remote_url;  // another Sill process asked to open this
    std::function<void()> on_closing;
    std::function<void()> on_activated;   // the window is in front again
    std::function<void()> on_ending;      // of Windows, which does not wait
    std::function<void()> on_tabs_shown;  // the address in front may be another
    std::function<void()> on_page_shown;  // another tab or address is in front
    Panel::Callbacks panel;
    std::function<std::vector<Suggestion>(const std::wstring& text)> on_suggest;
    std::function<const Bookmarks&()> bookmarks;
    std::function<void(const std::wstring& url, bool background)> on_bookmark;
    std::function<void(const std::wstring& url)> on_bookmark_edit;
    // Into a folder, or out of its own with "".
    std::function<void(const std::wstring& url, const std::wstring& folder)> on_bookmark_filed;
    std::function<void(const std::wstring& url)> on_bookmark_new_folder;
    std::function<void(const std::wstring& folder)> on_folder;  // its tile was clicked
    // To the place of another one.
    std::function<void(const std::wstring& from, const std::wstring& to)> on_folder_moved;
    std::function<void()> on_site_card;  // the button of the site, in the address
    std::function<void(const std::wstring& folder)> on_folder_open_all;
    std::function<void(const std::wstring& folder)> on_folder_rename;
    std::function<void(const std::wstring& folder)> on_folder_removed;
    std::function<void(size_t index)> on_space;
    // At a point of the window.
    std::function<void(size_t index, POINT point)> on_space_menu;
    std::function<void(POINT point)> on_profile_menu;
    std::function<void(TabId id)> on_show_tab;                      // in whatever space
    std::function<void(size_t from, size_t to)> on_bookmark_moved;  // indexes into items()
    std::function<void(const std::wstring& url)> on_bookmark_removed;
    std::function<void(Popover::Part part, size_t index)> on_popover;
    std::function<void(size_t from, size_t to)> on_popover_moved;
    std::function<void(size_t index, POINT point)> on_popover_menu;  // a point of the screen
    // The names of the sign-ins that are kept for a page, and which was chosen: the last is a new
    // password, when one may be made.
    std::function<std::vector<std::wstring>(const std::wstring& origin, bool fresh)> logins;
    std::function<void(size_t index)> on_login_chosen;
    // The addresses or cards that are kept, and the one that was chosen.
    std::function<std::vector<std::wstring>(bool card)> forms;
    std::function<void(size_t index)> on_form_chosen;
    std::function<void()> on_field_closed;
    std::function<void(const std::wstring& uri)> on_outside;
    std::function<void()> on_permissions;  // the list of the host changed
    // Extra messages, used by the end-to-end tests. True when handled.
    std::function<bool(UINT, WPARAM, LPARAM, LRESULT*)> on_message;
  };

  MainWindow(TabModel& model, TabHost& host, std::wstring icon_dir)
      : model_(model), host_(host), icons_(std::move(icon_dir)), sidebar_(model, icons_) {}
  ~MainWindow();
  MainWindow(const MainWindow&) = delete;
  MainWindow& operator=(const MainWindow&) = delete;

  bool Create(HINSTANCE instance, Callbacks callbacks);
  void Show(int show_command);
  HWND hwnd() const { return hwnd_; }

  // While a message is handled. What another process sends meanwhile may come in the middle of a
  // call of the engine, which does not expect its page to be closed there.
  void SetDispatching(bool dispatching) { dispatching_ = dispatching; }

  // It is about to be hidden, and never shows again: from now on it asks nothing.
  void End();
  // Once it is hidden: lets go of what it draws with.
  void Release() {
    painter_.Release();
    wallpaper_.Clear();
    icons_.Clear();
  }

  // Runs a shortcut later. True when the key is one.
  bool HandleKey(UINT virtual_key, bool repeated);
  void ShowField();
  void HideField();
  void SetAppearance(const Appearance& look);
  void ShowPanel(PanelPage page, bool fresh);
  void HidePanel() { panel_.Clear(); }
  void ShowFind();
  void HideFind();
  void StepFind(bool forward);
  int found() const { return found_; }
  void OnBookmarksChanged();
  void SetSpaces(SpaceStrip spaces, Color wash);
  void ShowExtension(const std::wstring& url);
  // The side panel of an extension, at the right of the pages; again to close it.
  void ShowSidePanel(const std::wstring& url);
  bool side_panel_visible() const { return side_.visible(); }
  bool CreateSidePanel(HINSTANCE instance);
  // The popup and the side panel: of the profile in front, and gone with it.
  void HideExtensionViews();
  void SetExtensionIcon(const std::wstring& key, const std::string& png) { icons_.Put(key, png); }
  bool extension_visible() const { return extension_.visible(); }
  // A button over the page, or none.
  void SetPageButton(std::wstring text);
  bool page_button_visible() const { return page_button_.visible(); }
  void ShowMenu(std::vector<MenuItem> items, POINT point, Menu::Done done);
  std::vector<AccessibleItem> AccessibleItems() const;
  void InvokeAccessible(const AccessibleItem& item);
  std::optional<AccessibleItem> AccessibleFocus() const;
  void ShowPopover(InternalPage page, PopoverPage content, bool brief);
  void ShowSiteCard(PopoverPage content);  // under the button of the site
  void ShowFolderCard(const std::wstring& folder, PopoverPage content);  // under its tile
  void UpdatePopover(PopoverPage content) { popover_.Update(std::move(content)); }
  void HideMenu() { menu_.Hide(); }
  void HideDialog() { dialog_.Hide(); }
  void HidePopover() { popover_.Hide(); }
  void ShowBookmarkMenu(const std::wstring& url, POINT point);  // at a point of the screen
  bool dark() const { return theme_.dark; }
  bool menu_visible() const { return menu_.visible(); }
  bool popover_visible() const { return popover_.visible(); }
  bool popover_brief() const { return popover_.brief(); }
  bool popover_just_hidden() const { return popover_.JustHidden(); }
  void SetDownloading(float progress);  // from 0 to 1, negative for nothing under way
  bool field_visible() const { return field_.visible(); }
  // Of the window, over whatever its page asks.
  void Ask(Question question, QuestionDone done);
  bool asking() const { return asking_; }
  bool values_visible() const { return values_.visible(); }
  bool dialog_visible() const { return dialog_.visible(); }
  bool link_visible() const { return link_.visible(); }
  bool zoom_visible() const { return zoom_.visible(); }
  size_t notice_count() const { return notices_.count(); }
  void ClearNotices() { notices_.Clear(); }
  // Out of the history of the clipboard, and of other PCs.
  void CopySecret(const std::wstring& text);
  void ForgetSecret(const std::wstring& text);  // when it is still there
  void SetNoticesAlways(bool always) { notices_.SetAlways(always); }

  // TabModelObserver
  void OnTabsChanged() override;
  void OnActiveTabChanged(TabId previous, TabId current) override;
  void OnTabClosing(TabId id) override;

  // TabHostDelegate
  bool OnHostKey(uint32_t virtual_key, bool repeated) override {
    return HandleKey(virtual_key, repeated);
  }
  void OnHostMenu(std::vector<MenuItem> items, Point point, Menu::Done done) override;
  void OnHostFound(int index, int count) override;
  void OnHostPick(const PickRequest& request, const Rect& place) override;
  void OnHostPickClosed() override;
  void OnHostHeldKey(const std::wstring& key) override;
  void OnHostQuestion() override;
  void OnHostStatus(const std::wstring& text) override;
  void OnHostZoom(double factor) override;
  void OnHostNotice(TabId id, std::shared_ptr<PageNotice> notice,
                    const std::wstring& origin) override;
  void OnHostOutside(const std::wstring& uri) override;
  void OnHostPermissions() override;
  void OnHostFullscreen(bool on) override;
  void OnHostPageChanged() override;
  void OnHostLoading(TabId id, bool loading) override;
  void OnHostPageFocused() override;
  void OnHostIcon(const std::wstring& url, const std::string& png, bool keep) override;

 private:
  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT OnMessage(UINT message, WPARAM wparam, LPARAM lparam);
  bool OnFrameMessage(UINT message, WPARAM wparam, LPARAM lparam, LRESULT* result);
  LRESULT OnCalcSize(WPARAM wparam, LPARAM lparam);
  LRESULT OnHitTest(LPARAM lparam);
  void OnMouseMove(POINT point);
  void OnClick(POINT point, bool middle);
  void DragTo(POINT point);
  void EndTilePress(bool released);
  void OnTileMenu(size_t tile, POINT point);
  void OnTabMenu(TabId id, POINT point);
  void OnFieldMenu(POINT point);
  void ShowMoreMenu();  // of a bar: what does not stand in it
  void EndDrag();
  void OnFocus();
  bool OnCopyData(const COPYDATASTRUCT& data);
  void OnThemeChanged();
  void OnSize(WPARAM kind);
  void Paint();
  void PaintPageArea(Painter& painter, const RECT& page);
  bool panel_visible() const { return host_.ActiveStatus() == PageStatus::kInternal; }
  void ExtendBackdrop();
  void Layout();
  RECT PageRect() const;
  bool HasMotion() const;
  bool IsCard() const { return look_.card && !fullscreen_; }
  // Of the panel, and nothing else.
  void AnimatePanel();
  RECT FieldArea() const;
  void SetHover(SidebarHit hit);
  // Something in the column changed: animates towards it and repaints.
  void Animate();
  void OnMotionTimer();
  void InvalidateSidebar();
  void PlacePageButton();
  Popover::Place CardPlace(InternalPage page) const;
  Popover::Place PlaceUnder(const RECT& button) const;
  RECT PageBesideTools() const;
  RECT PageOnScreen() const;  // the same, of the screen
  void ShowQuestion();
  void ClickProblem(ProblemView::Button button);
  POINT FindCorner() const;
  std::wstring FindPage() const;  // the address, without what is after '#'
  void FollowFind();
  void LayoutSuggestions();
  bool SuggestsOverPage() const;
  void InvalidateSuggestions();

  TabModel& model_;
  TabHost& host_;
  Callbacks callbacks_;
  HWND hwnd_ = nullptr;
  UINT dpi_ = 96;
  Appearance look_;
  Theme theme_;
  bool ended_ = false;
  Painter painter_;
  IconCache icons_;
  Sidebar sidebar_;
  AddressField field_;
  Panel panel_{painter_, icons_};
  std::unique_ptr<Accessible> accessible_;  // after the window, before it goes
  SuggestionList suggestions_{icons_};
  SuggestionWindow suggestion_window_{painter_};
  Wallpaper wallpaper_;  // behind the glass, when Windows draws none
  Popover popover_{painter_, icons_};
  FindBar find_{painter_};
  Menu menu_{painter_};
  Dialog dialog_{painter_};
  uint32_t question_ = 0;   // that the dialog shows
  Color wash_{0, 0, 0, 0};  // over the column, of the space
  struct Asked {
    Question question;
    QuestionDone done;
  };
  std::deque<Asked> asks_;  // of the window, after the one that is shown
  void NextAsk();
  bool asking_ = false;  // it is of the window itself
  Tip link_{painter_};
  Tip zoom_{painter_};
  Tip page_button_{painter_};
  std::wstring page_button_text_;
  ExtensionPopup extension_;
  ExtensionPopup side_;
  ValuePicker values_{painter_};
  Notices notices_{painter_, icons_};
  ProblemView problem_;
  // What was looked for in each tab, and in which page.
  struct FindText {
    std::wstring page;
    std::wstring text;
  };
  std::map<TabId, FindText> find_texts_;
  int found_ = 0;  // how many times the text is in the page
  bool login_held_ = false;
  bool login_list_ = false;  // the menu is of sign-ins: the page keeps the keys until it is used
  bool fullscreen_ = false;
  bool sizing_tools_ = false;
  bool dispatching_ = false;
  bool tracking_mouse_ = false;
  bool on_suggestion_ = false;  // the last press was, and the list is gone
  bool in_motion_ = false;
  // Moved at the last frame, so the next one has to be drawn even if it is the end.
  bool column_moved_ = false;
  bool field_moved_ = false;
  bool panel_moved_ = false;
  bool rows_moved_ = false;  // the suggestions
  bool problem_moved_ = false;
  LONGLONG last_frame_ = 0;
  // The tab under the pressed button.
  struct Press {
    TabId tab = kNoTab;
    int start = 0;  // along the tabs
    int grab = 0;   // from the start of the row to the pointer
    bool dragging = false;
  };
  Press press_;
  // The bookmark under the pressed button.
  struct TilePress {
    bool on = false;
    size_t from = 0;
    size_t to = 0;
    size_t into = Sidebar::kNoBookmark;  // the folder that a bookmark is over
    POINT start{};
    bool dragging = false;
  };
  TilePress tile_press_;
  WINDOWPLACEMENT placement_{};  // before fullscreen
};

}  // namespace sill
