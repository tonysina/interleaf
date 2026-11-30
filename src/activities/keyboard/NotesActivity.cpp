#include "NotesActivity.h"

#include <Arduino.h>
#include <DateFormatting.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <OwnedFileSwap.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "CrossPointSettings.h"
#include "I18nKeys.h"
#include "KeyboardBridge.h"
#include "MappedInputManager.h"
#include "Memory.h"
#include "NoteEditorActivity.h"
#include "SilentRestart.h"
#include "activities/home/FileBrowserActionActivity.h"
#include "activities/util/ConfirmationActivity.h"
#include "components/CompactHeader.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "components/UIThemeTokens.h"
#include "components/UiAppHelpers.h"
#include "components/icons/listIcons.h"
#include "fontIds.h"

namespace fui = freeink::ui;

namespace {
constexpr uint32_t kReconnectGiveUpMs = 20000;
}  // namespace

void NotesActivity::onEnter() {
  UiListActivity::onEnter();
  LOG_INF("BLE", "[MEM] keyboard mode entry: free=%u maxAlloc=%u", static_cast<uint32_t>(ESP.getFreeHeap()),
          static_cast<uint32_t>(ESP.getMaxAllocHeap()));
  radio = keyboardradio::createRadio();
  if (!radio) {
    LOG_ERR("BLE", "No radio implementation available");
    startFailed = true;
    requestUpdate();
    return;
  }
  radio->setActive(true);
  keyboardbridge::attach(radio.get());
  if (!radio->start()) {
    startFailed = true;
    requestUpdate();
    return;
  }
  loadNotes();
  requestUpdate();
}

void NotesActivity::onExit() {
  keyboardbridge::detach();
  if (radio) {
    radio->setActive(false);
    radio->stop();  // device: tears down the NimBLE stack and returns its RAM
    radio.reset();
  }
  editor.reset();
  UiListActivity::onExit();
}

void NotesActivity::leaveMode() {
  // Leaving the mode is a silent restart back to home (like File Transfer).
  silentRestart();
}

// A save cut off by power loss between its two renames leaves only <note>.bak.
// Rename each such orphan back before the list is read (one per directory scan,
// because renaming while the directory is iterated is not safe on FAT).
void NotesActivity::recoverOrphanBackups() {
  for (int pass = 0; pass < kMaxNotes; ++pass) {
    char path[160] = {0};
    HalFile dir = Storage.open("/notes", O_RDONLY);
    if (!dir || !dir.isDirectory()) {
      if (dir) dir.close();
      return;
    }
    dir.rewindDirectory();
    for (HalFile f = dir.openNextFile(); f; f = dir.openNextFile()) {
      char name[128] = {0};
      char target[128] = {0};
      f.getName(name, sizeof(name));
      f.close();
      if (!note::backupTarget(name, target, sizeof(target))) continue;
      std::snprintf(path, sizeof(path), "/notes/%s", target);
      if (!Storage.exists(path)) break;
      path[0] = '\0';
    }
    dir.close();
    if (path[0] == '\0') return;
    if (!OwnedFileSwap::recover(path)) {
      LOG_ERR("NOTES", "Could not recover %s from its .bak", path);
      return;
    }
    LOG_INF("NOTES", "Recovered %s from its .bak", path);
  }
}

void NotesActivity::loadNotes() {
  noteCount = 0;
  statusMsg[0] = '\0';
  if (!Storage.ensureDirectoryExists("/notes")) {
    LOG_ERR("NOTES", "Could not create /notes");
    return;
  }
  recoverOrphanBackups();
  HalFile dir = Storage.open("/notes", O_RDONLY);
  if (!dir || !dir.isDirectory()) {
    if (dir) dir.close();
    return;
  }
  dir.rewindDirectory();
  // Every entry is scanned; the newest kMaxNotes are kept, newest first.
  int total = 0;
  for (HalFile f = dir.openNextFile(); f; f = dir.openNextFile()) {
    char name[128] = {0};
    f.getName(name, sizeof(name));
    if (note::filenameVisible(name)) {
      ++total;
      if (!note::addNewest(notes, noteCount, kMaxNotes, name, f.modificationTime())) {
        LOG_ERR("NOTES", "Skipping %s: name longer than %d bytes", name, note::kMaxFileNameLen - 1);
      }
    }
    f.close();
  }
  dir.close();
  LOG_INF("NOTES", "Notes list: %d of %d files", noteCount, total);
  if (focus > 0) setFocus(std::min(focus, selectableCount()));  // re-sync the list selection with the new rows
}

void NotesActivity::handleStartState() {
  if (radioReady || startFailed || !radio) return;
  if (radio->isRunning()) {
    radioReady = true;
    // Any paired keyboard reconnects on its own; scanning happens only on the Keyboard tab.
    if (!noReconnect && radio->armBondedReconnect()) reconnectArmedMs = millis();
    requestUpdate();
  } else if (radio->startFailed()) {
    startFailed = true;
    requestUpdate();
  }
}

void NotesActivity::openNewNote() {
  if (editor) return;  // an editor is already open (should not happen; it blocks the list)
  editor = makeUniqueNoThrow<NoteEditor>();
  if (!editor || !editor->ready()) {
    LOG_ERR("NOTES", "Cannot open the editor (out of memory)");
    editor.reset();
    std::snprintf(statusMsg, sizeof(statusMsg), "Not enough memory");
    requestUpdate();
    return;
  }
  editor->clear();
  auto activity = makeUniqueNoThrow<NoteEditorActivity>(renderer, mappedInput, radio.get(), *editor, "");
  if (!activity) {
    editor.reset();
    return;
  }
  startActivityForResult(std::move(activity), [this](const ActivityResult&) {
    editor.reset();  // frees the 16 KB buffer
    loadNotes();     // the note now exists (or not, if it failed to save)
  });
}

void NotesActivity::openNoteFile(int index) {
  if (editor) return;
  editor = makeUniqueNoThrow<NoteEditor>();
  if (!editor || !editor->ready()) {
    editor.reset();
    LOG_ERR("NOTES", "Cannot open the editor (out of memory)");
    return;
  }
  char path[160];
  std::snprintf(path, sizeof(path), "/notes/%s", notes[index].filename);
  HalFile file = Storage.open(path, O_RDONLY);
  if (!file) {
    LOG_ERR("NOTES", "Could not open %s", path);
    editor.reset();
    std::snprintf(statusMsg, sizeof(statusMsg), "Could not open the note");
    requestUpdate();
    return;
  }
  if (file.size() >= NoteEditor::kBufferSize) {
    // Opening it would truncate it, and the next save would write the cut copy back.
    LOG_INF("NOTES", "Refusing %s: %u bytes (max %u)", path, static_cast<unsigned>(file.size()),
            static_cast<unsigned>(NoteEditor::kBufferSize - 1));
    file.close();
    editor.reset();
    std::snprintf(statusMsg, sizeof(statusMsg), "%s", tr(STR_NOTE_TOO_LARGE));
    requestUpdate();
    return;
  }
  // The accessor is const but the buffer is writable. A short or failed read
  // must not open: the next autosave would write the cut copy back.
  const size_t len = file.size();
  const bool complete =
      note::readWhole([](void* f, char* buf, size_t n) { return static_cast<HalFile*>(f)->read(buf, n); }, &file, len,
                      const_cast<char*>(editor->buffer()), NoteEditor::kBufferSize);
  file.close();
  if (!complete) {
    LOG_ERR("NOTES", "Read of %s failed or stopped short of %u bytes", path, static_cast<unsigned>(len));
    editor.reset();
    std::snprintf(statusMsg, sizeof(statusMsg), "%s", tr(STR_NOTE_READ_FAILED));
    requestUpdate();
    return;
  }
  editor->openNote(editor->buffer(), len);
  auto activity =
      makeUniqueNoThrow<NoteEditorActivity>(renderer, mappedInput, radio.get(), *editor, notes[index].filename);
  if (!activity) {
    editor.reset();
    return;
  }
  startActivityForResult(std::move(activity), [this](const ActivityResult&) {
    editor.reset();
    loadNotes();
  });
}

bool NotesActivity::isBonded(const char* addr) const {
  for (int i = 0; i < pairedRows(); ++i) {
    if (std::strcmp(radio->bonded(static_cast<uint8_t>(i)).addr, addr) == 0) return true;
  }
  return false;
}

int NotesActivity::foundRows() const {
  if (!radio) return 0;
  int n = 0;
  for (int i = 0; i < radio->deviceCount(); ++i) {
    char addr[18];  // device() and bonded() share one buffer: copy before the next call
    std::snprintf(addr, sizeof(addr), "%s", radio->device(static_cast<uint8_t>(i)).addr);
    if (!isBonded(addr)) ++n;
  }
  return n;
}

int NotesActivity::foundDeviceIndex(const int k) const {
  // Scan results that are not paired yet: keyboards (HID) first, then the rest, each in scan order.
  int seen = 0;
  for (int pass = 0; pass < 2; ++pass) {
    for (int i = 0; i < radio->deviceCount(); ++i) {
      const auto d = radio->device(static_cast<uint8_t>(i));  // copy: bonded() reuses the buffer
      if (d.hid != (pass == 0) || isBonded(d.addr)) continue;
      if (seen++ == k) return i;
    }
  }
  return 0;
}

bool NotesActivity::pairingBusy() const {
  return tab == Tab::Keyboard && radio && (radio->isConnecting() || passkeyPending);
}

// Selectable rows (what the focus ring walks); the "All Notes" header is a list item but not a row.
int NotesActivity::selectableCount() const {
  if (!radio || startFailed) return 0;
  return tab == Tab::Keyboard ? pairedRows() + foundRows() + 1 : 1 + noteCount;
}

bool NotesActivity::hasHeader() const { return tab == Tab::Notes && noteCount > 0 && radio && !startFailed; }

// List items: the rows plus the header (right after "New note") when it is shown.
int NotesActivity::listCount() const { return selectableCount() + (hasHeader() ? 1 : 0); }

// List index of a selectable row.
int NotesActivity::listIndexFor(const int row) const { return hasHeader() && row >= 1 ? row + 1 : row; }

void NotesActivity::onRowAction(const fui::ActionEvent& event) {
  if (event.longPress || event.value < 0 || event.value >= selectableCount()) return;
  setFocus(event.value + 1);  // actionValue is the row, not the list index
  activateIndex(event.value);
}

const char* NotesActivity::headerTitle() const { return tr(STR_NOTES); }

// Focus ring like Settings: 0 is the tab band, 1..selectableCount() are the rows.
void NotesActivity::setFocus(const int f) {
  focus = f;
  auto& n = activeNav();
  if (f == 0) {
    n.reset();
    n.selected.store(-1);
  } else {
    n.requestSelection(listIndexFor(f - 1));
  }
  requestUpdate();
}

void NotesActivity::setTab(const Tab t) {
  if (t == tab) return;
  tab = t;
  connectFailed = false;
  activeNav().reset();
  if (t == Tab::Notes && radio) {
    radio->scan(0);  // scanning runs only on the Keyboard tab
    if (!noReconnect && !radio->isConnected() && radio->armBondedReconnect()) reconnectArmedMs = millis();
  }
  setFocus(0);
}

void NotesActivity::onBackButton() {
  if (!radio || startFailed) {
    leaveMode();
  } else if (pairingBusy()) {
    radio->disconnect();  // cancel the attempt, stay on the Keyboard tab
    passkeyPending = false;
    wasConnecting = false;  // a cancel is not a failure: no "Could not connect"
    requestUpdate();
  } else {
    leaveMode();
  }
}

bool NotesActivity::handleButtons() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    onBackButton();
    return true;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (!radioReady || startFailed || pairingBusy()) return true;
    if (focus == 0) {
      setTab(tab == Tab::Notes ? Tab::Keyboard : Tab::Notes);
    } else if (focus <= selectableCount()) {
      activateIndex(focus - 1);
    }
    return true;
  }
  return false;
}

// Same button scheme as Settings: Up/Down walk the tab band plus the rows; Left/Right (or a hold in the
// classic scheme) change tab.
void NotesActivity::navigateButtons() {
  if (!radioReady || startFailed || pairingBusy()) return;
  const int ring = selectableCount() + 1;
  const auto go = [this, ring](const bool forward) {
    setFocus(forward ? ButtonNavigator::nextIndex(focus, ring) : ButtonNavigator::previousIndex(focus, ring));
  };
  const auto flip = [this] { setTab(tab == Tab::Notes ? Tab::Keyboard : Tab::Notes); };
  const auto up = mappedInput.menuButton(MappedInputManager::Button::Up);
  const auto down = mappedInput.menuButton(MappedInputManager::Button::Down);
  const bool classic = SETTINGS.menuNavigation == CrossPointSettings::MENU_NAV_CLASSIC;
  const auto previousButtons = classic ? ButtonNavigator::getPreviousButtons() : std::array{up, up};
  const auto nextButtons = classic ? ButtonNavigator::getNextButtons() : std::array{down, down};
  buttonNavigator.onRelease(nextButtons, [&] { go(true); });
  buttonNavigator.onRelease(previousButtons, [&] { go(false); });
  if (classic) {
    buttonNavigator.onNextContinuous(flip);
    buttonNavigator.onPreviousContinuous(flip);
  } else {
    buttonNavigator.onContinuous(nextButtons, [&] { go(true); });
    buttonNavigator.onContinuous(previousButtons, [&] { go(false); });
    const auto left = mappedInput.menuButton(MappedInputManager::Button::Left);
    const auto right = mappedInput.menuButton(MappedInputManager::Button::Right);
    buttonNavigator.onRelease({right, right}, flip);
    buttonNavigator.onRelease({left, left}, flip);
  }
}

void NotesActivity::activateIndex(const int index) {
  if (!radioReady || startFailed) return;
  if (tab == Tab::Keyboard) {
    activatePairingRow(index);
  } else if (index == 0) {
    openNewNote();
  } else if (index <= noteCount) {
    openNoteFile(index - 1);
  }
}

void NotesActivity::activatePairingRow(const int index) {
  if (pairingBusy()) return;
  const int paired = pairedRows();
  const int found = foundRows();
  if (index < paired) {
    showKeyboardMenu(index);
    return;
  }
  if (index == paired + found) {
    connectFailed = false;
    radio->scan(0);
    radio->scan(kScanMs);
    requestUpdate();
    return;
  }
  char addr[18] = {0};
  std::snprintf(addr, sizeof(addr), "%s", radio->device(static_cast<uint8_t>(foundDeviceIndex(index - paired))).addr);
  connectTo(addr);
}

void NotesActivity::connectTo(const char* addr) {
  connectFailed = false;
  noReconnect = false;  // an explicit Connect lifts the Disconnect hold
  radio->scan(0);
  radio->connect(addr);
  requestUpdate();
}

// Options for a paired keyboard: Connect or Disconnect, Forget (after a confirmation), Cancel.
void NotesActivity::showKeyboardMenu(const int index) {
  const auto b = radio->bonded(static_cast<uint8_t>(index));  // copy: the radio reuses its buffer
  const bool isConnected = radio->isConnected() && std::strcmp(b.name, connName) == 0;
  std::vector<FileBrowserActionActivity::MenuItem> items;
  items.push_back({isConnected ? FileBrowserAction::KeyboardDisconnect : FileBrowserAction::KeyboardConnect,
                   isConnected ? StrId::STR_BT_DISCONNECT : StrId::STR_CONNECT});
  items.push_back({FileBrowserAction::KeyboardForget, StrId::STR_FORGET_BUTTON});
  items.push_back({FileBrowserAction::KeyboardCancel, StrId::STR_CANCEL});
  startActivityForResult(
      std::make_unique<FileBrowserActionActivity>(renderer, mappedInput, b.name, std::move(items)),
      [this, addr = std::string(b.addr), name = std::string(b.name)](const ActivityResult& res) {
        if (res.isCancelled || !radio) return;
        switch (static_cast<FileBrowserAction>(std::get<FileBrowserActionResult>(res.data).action)) {
          case FileBrowserAction::KeyboardConnect:
            connectTo(addr.c_str());
            break;
          case FileBrowserAction::KeyboardDisconnect:
            radio->disconnect();  // the SDK also drops its reconnect plan; noReconnect keeps us from re-arming it
            noReconnect = true;
            requestUpdate();
            break;
          case FileBrowserAction::KeyboardForget:
            confirmForget(addr, name);
            break;
          default:
            break;
        }
      });
}

void NotesActivity::confirmForget(const std::string& addr, const std::string& name) {
  char heading[96] = {0};
  std::snprintf(heading, sizeof(heading), tr(STR_BT_FORGET_QUESTION), name.c_str());
  auto confirm = std::make_unique<ConfirmationActivity>(renderer, mappedInput, heading, "");
  confirm->setOptionLabels(StrId::STR_CANCEL, StrId::STR_FORGET_BUTTON);
  startActivityForResult(std::move(confirm), [this, addr](const ActivityResult& res) {
    if (res.isCancelled || !radio) return;
    radio->forget(addr.c_str());
    setFocus(0);
  });
}

void NotesActivity::loop() {
  if (radio && !startFailed) {
    radio->poll();
    handleStartState();

    uint32_t key = 0;
    if (radio->takePairingPasskey(key) && !passkeyPending) {
      passkey = key;
      passkeyPending = true;
      LOG_INF("BLE", "Pairing passkey: %u", static_cast<unsigned>(key));
    }
    const bool connecting = radio->isConnecting();
    if (!connecting) passkeyPending = false;

    if (radioReady && tab == Tab::Keyboard && !radio->isConnected()) {
      if (wasConnecting && !connecting) connectFailed = true;
      // Keep looking for keyboards while nothing is connecting.
      if (!connecting && !radio->isScanning()) radio->scan(kScanMs);
    }
    wasConnecting = connecting;

    const bool reconnecting = reconnectArmedMs != 0 && millis() - reconnectArmedMs < kReconnectGiveUpMs;
    const uint32_t sig = static_cast<uint32_t>(tab) | static_cast<uint32_t>(radio->deviceCount()) << 1 |
                         static_cast<uint32_t>(radio->bondedCount()) << 6 | radio->isScanning() << 10 |
                         connecting << 11 | radio->isConnected() << 12 | passkeyPending << 13 | connectFailed << 14 |
                         radioReady << 15 | reconnecting << 16;
    if (sig != lastSignature) {
      lastSignature = sig;
      requestUpdate();
    }
    // Cache the connected name on the main task; render reads it on the render task.
    if (radio->isConnected()) {
      std::snprintf(connName, sizeof(connName), "%s", radio->connectedName());
    } else {
      connName[0] = '\0';
    }
  }
  const int count = selectableCount();
  if (focus > count) setFocus(count);
  UiListActivity::loop();
}

namespace {
// An empty hint slot is nullptr: "" would draw the small outline marker of an inactive button.
const char* hint(const char* s) { return s != nullptr && s[0] != '\0' ? s : nullptr; }
}  // namespace

void NotesActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const fui::Rect safe = screen.frame().safeRect();
  // Same layout as Settings: compact header, tab band directly below, then the rows.
  const Rect header = TouchHeaderBackButton::compactHeaderRect(renderer);
  const int tabTop = std::max<int>(safe.y, header.y + header.height - 1);
  setUiContentMargin(
      screen, renderer,
      fui::Insets{static_cast<int16_t>(tabTop), 0, static_cast<int16_t>(UITheme::getButtonHintsReserve(renderer)), 0});
  if (!radio || startFailed) return;  // drawFooter paints the message

  fui::TabItem tabs[2];
  tabs[0].label = tr(STR_NOTES);
  tabs[1].label = tr(STR_BT_TAB_KEYBOARD);
  for (int i = 0; i < 2; ++i) {
    tabs[i].value = static_cast<int16_t>(i);
    tabs[i].selected = static_cast<int>(tab) == i;
  }
  fui::TabBarProps tabProps;
  tabProps.tabs = tabs;
  tabProps.count = 2;
  tabProps.text = screen.theme().smallText;
  tabProps.tabInset = fui::Insets{2, 2, 4, 2};
  tabProps.contentInset = fui::Insets{2, 4, 2, 4};
  const int16_t tabLineHeight = screen.target().lineHeight(screen.theme().smallText.font);
  const int16_t preferredTabHeight = static_cast<int16_t>(metrics.tabBarHeight);
  const int16_t tabBand = preferredTabHeight > tabLineHeight + 10 ? preferredTabHeight : tabLineHeight + 10;
  // Settings' two-state treatment: band gray and solid pill while the tab band has focus.
  const bool tabsFocused = focus == 0;
  const bool borderedTabs = metrics.tabBarAppearance == ThemeTabBarAppearance::BorderedText;
  const bool roundedRaffTabs = SETTINGS.uiTheme == CrossPointSettings::UI_THEME::ROUNDEDRAFF;
  tabProps.divider = true;
  fui::StyleSet tabStyles;
  if (roundedRaffTabs) {
    tabStyles.explicitlySet = true;
    tabStyles.normal.foreground = fui::Paint::solid(fui::Color::Black);
    tabStyles.selected.background = fui::Paint::solid(tabsFocused ? fui::Color::Black : fui::Color::DarkGray);
    tabStyles.selected.foreground = fui::Paint::solid(fui::Color::White);
    tabStyles.selected.radius = 18;
    tabStyles.focused = tabStyles.selected;
    tabStyles.active = tabStyles.selected;
    tabProps.tabStyles = tabStyles;
  } else if (!borderedTabs) {
    tabStyles.explicitlySet = true;
    tabStyles.normal.foreground = fui::Paint::solid(fui::Color::Black);
    if (tabsFocused) {
      tabStyles.selected.background = fui::Paint::solid(fui::Color::Black);
      tabStyles.selected.foreground = fui::Paint::solid(fui::Color::White);
      tabStyles.selected.radius = screen.theme().listRowRadius;
    } else {
      tabStyles.selected.background = fui::Paint::dither(fui::Color::LightGray);
      tabStyles.selected.foreground = fui::Paint::solid(fui::Color::Black);
      tabProps.tabInset.bottom = 0;
      tabProps.selectedUnderline = 2;
    }
    tabStyles.focused = tabStyles.selected;
    tabStyles.active = tabStyles.selected;
    tabProps.tabStyles = tabStyles;
  }
  {
    const fui::Rect tabRect = screen.takeTop(tabBand);
    if (!roundedRaffTabs && !borderedTabs && tabsFocused) {
      screen.target().fill(tabRect, fui::Paint::dither(fui::Color::LightGray));
    }
    drawUiTabBar(screen, tabProps, tabRect, metrics.tabBarAppearance);
    screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
  }
  if (pairingBusy()) return;  // drawFooter paints the progress panel

  const int count = selectableCount();
  std::vector<std::string> labels(count);
  std::vector<std::string> values(count);
  std::vector<fui::ListItem> items;
  items.reserve(count + 1);
  std::string headerLabel;
  char buf[64];
  if (tab == Tab::Keyboard) {
    const int paired = pairedRows();
    const int found = foundRows();
    for (int i = 0; i < count; ++i) {
      if (i < paired) {
        const auto& b = radio->bonded(static_cast<uint8_t>(i));
        labels[i] = b.name;
        values[i] =
            radio->isConnected() && std::strcmp(b.name, connName) == 0 ? tr(STR_BT_CONNECTED) : tr(STR_BT_PAIRED);
      } else if (i < paired + found) {
        labels[i] = radio->device(static_cast<uint8_t>(foundDeviceIndex(i - paired))).name;
      } else {
        labels[i] = tr(STR_BT_RESCAN);
      }
    }
  } else {
    for (int i = 0; i < count; ++i) {
      if (i == 0) {
        labels[i] = tr(STR_NEW_NOTE);
        continue;
      }
      note::filenameToTitle(notes[i - 1].filename, buf, sizeof(buf));
      labels[i] = buf;
      const uint16_t date = static_cast<uint16_t>(notes[i - 1].modTime >> 16);
      if (date == 0) continue;
      const char sep = SETTINGS.dateSeparator == CrossPointSettings::DATE_SEPARATOR_PERIOD   ? '.'
                       : SETTINGS.dateSeparator == CrossPointSettings::DATE_SEPARATOR_HYPHEN ? '-'
                                                                                             : '/';
      if (formatDateParts(buf, sizeof(buf), 1980u + (date >> 9), (date >> 5) & 15u, date & 31u, SETTINGS.dateFormat,
                          sep)) {
        values[i] = buf;
      }
    }
  }
  for (int i = 0; i < count; ++i) {
    fui::ListItem item;
    item.label = labels[i].c_str();
    if (!values[i].empty()) item.value = values[i].c_str();
    if (tab == Tab::Notes) {
      item.icon = i == 0 ? fui::bitmapFromIcon(icon_notebook_pen_24) : listIconFor(UIIcon::Text, 24);
    }
    item.actionValue = static_cast<int16_t>(i);
    items.push_back(item);
    if (i == 0 && hasHeader()) {
      fui::ListItem sectionHeader;  // Settings-style section header between New note and the notes
      sectionHeader.label = uiListSectionHeaderLabel(headerLabel, tr(STR_ALL_NOTES));
      sectionHeader.isHeader = true;
      items.push_back(sectionHeader);
    }
  }

  fui::ListProps props;
  props.items = items.data();
  props.count = static_cast<uint16_t>(items.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  props.valueInset = 8;
  props.labelText = screen.theme().bodyText;
  props.headerText = screen.theme().bodyText;
  props.headerText.bold = true;
  configureUiListSectionHeaders(props, screen.theme());
  const auto rows = configureUiList(props, screen.theme(), screen.body());
  nav.visibleRows = rows > 0 ? rows : 1;
  syncListViewport(screen, props);
  screen.list(props);
}

void NotesActivity::drawChrome() {
  if (mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::drawCompact(renderer, headerTitle());
  } else {
    CompactHeader::drawTitle(renderer, headerTitle());
  }
}

void NotesActivity::drawFooter() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int x = metrics.contentSidePadding;
  const int pageH = renderer.getScreenHeight();
  const int mid = pageH / 2;
  const int statusY =
      pageH - metrics.buttonHintsHeight - metrics.verticalSpacing - renderer.getLineHeight(UI_10_FONT_ID);
  const char* confirm = "";
  const char* back = tr(STR_EXIT);

  if (!radio || startFailed) {
    renderer.drawCenteredText(UI_12_FONT_ID, mid - 20, tr(STR_BT_START_FAILED), true, EpdFontFamily::BOLD);
    renderer.drawCenteredText(UI_10_FONT_ID, mid + 20, tr(STR_BT_START_FAILED_HINT));
  } else if (pairingBusy()) {
    back = tr(STR_CANCEL);
    const int lineH = renderer.getLineHeight(UI_12_FONT_ID);
    if (passkeyPending) {
      char digits[24];
      std::snprintf(digits, sizeof(digits), "%06u", static_cast<unsigned>(passkey));
      char spaced[48] = {0};
      for (size_t i = 0, o = 0; digits[i] != '\0' && o + 2 < sizeof(spaced); ++i) {
        spaced[o++] = digits[i];
        spaced[o++] = ' ';
      }
      renderer.drawCenteredText(UI_12_FONT_ID, mid - lineH * 2, tr(STR_BT_ENTER_CODE));
      renderer.drawCenteredText(UI_12_FONT_ID, mid, spaced, true, EpdFontFamily::BOLD);
    } else {
      renderer.drawCenteredText(UI_12_FONT_ID, mid - lineH, tr(STR_CONNECTING), true, EpdFontFamily::BOLD);
    }
  } else {
    if (tab == Tab::Notes && noteCount == 0) renderer.drawCenteredText(UI_10_FONT_ID, mid, tr(STR_NO_NOTES));
    const Tab next = tab == Tab::Notes ? Tab::Keyboard : Tab::Notes;
    if (focus == 0) {
      confirm = next == Tab::Notes ? tr(STR_NOTES) : tr(STR_BT_TAB_KEYBOARD);  // names the tab Select switches to
    } else if (tab == Tab::Notes) {
      confirm = tr(STR_OPEN);
      if (statusMsg[0] != '\0') renderer.drawText(UI_10_FONT_ID, x, statusY, statusMsg);
    } else {
      const int paired = pairedRows();
      const int found = foundRows();
      const int sel = focus - 1;
      confirm = sel < paired ? tr(STR_OPTIONS) : sel < paired + found ? tr(STR_CONNECT) : tr(STR_BT_RESCAN);
      if (connectFailed) {
        renderer.drawText(UI_10_FONT_ID, x, statusY, tr(STR_BT_CONNECT_FAILED));
      } else if (radio->isScanning()) {
        // The pairing-mode instruction is the empty state; with devices listed it stays as a quiet status line.
        if (paired + found == 0) {
          renderer.drawCenteredText(UI_12_FONT_ID, mid, tr(STR_BT_PAIRING_MODE));
        } else {
          renderer.drawText(UI_10_FONT_ID, x, statusY, tr(STR_BT_PAIRING_MODE));
        }
      }
    }
  }
  const bool navigable = radio && !startFailed && !pairingBusy();
  const auto labels = mappedInput.mapLabels(mappedInput.withBackArrow(back), confirm, navigable ? tr(STR_DIR_UP) : "",
                                            navigable ? tr(STR_DIR_DOWN) : "");
  GUI.drawButtonHints(renderer, hint(labels.btn1), hint(labels.btn2), hint(labels.btn3), hint(labels.btn4));
}
