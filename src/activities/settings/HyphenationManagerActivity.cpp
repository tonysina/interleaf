#include "HyphenationManagerActivity.h"

#include <Epub/hyphenation/LanguageRegistry.h>
#include <I18n.h>
#include <Logging.h>

#include <cstdio>
#include <cstring>

#include "CrossPointState.h"
#include "HyphenationPackStore.h"
#include "SilentRestart.h"

HyphenationManagerActivity::HyphenationManagerActivity(GfxRenderer& renderer, MappedInputManager& input,
                                                       const char* wanted)
    : Activity("HyphenationManager", renderer, input) {
  if (wanted && std::strlen(wanted) == 2) std::memcpy(wanted_, wanted, sizeof(wanted_));
}
void HyphenationManagerActivity::onEnter() {
  Activity::onEnter();
  // Allocate labels once per activity. They outlive popup renders but need not
  // consume permanent RAM or the small C3 main-task stack.
  catalog_ = makeUniqueNoThrow<Catalog>();
  if (!catalog_) {
    LOG_ERR("HYPH", "OOM: %u byte language list", unsigned(sizeof(Catalog)));
    finish();
    return;
  }
  showLanguages();
}
void HyphenationManagerActivity::onExit() {
  popup_.clear();
  catalog_.reset();
  Activity::onExit();
}
void HyphenationManagerActivity::showLanguages() {
  RenderLock lock(*this);
  const auto languages = getLanguageEntries();
  if (languages.size > HYPHENATION_LANGUAGE_COUNT) {
    LOG_ERR("HYPH", "Language list exceeds catalog capacity");
    finish();
    return;
  }
  int builtInIndex = -1;
  catalog_->rowCount = 0;
  for (size_t i = 0; i < languages.size; ++i) {
    const auto& entry = languages.data[i];
    const bool installed = HyphenationPackStore::isInstalled(entry.primaryTag);
    // Built-in English and packs on SD only; an installed pack stays listed so it can still be deleted.
    if (!entry.hyphenator && !installed && !HyphenationPackStore::hasSource(entry.primaryTag)) continue;
    const size_t row = catalog_->rowCount++;
    catalog_->rows[row] = static_cast<uint8_t>(i);
    catalog_->installed[row] = installed;
    if (entry.hyphenator) builtInIndex = static_cast<int>(row);
    if (!std::strcmp(wanted_, entry.primaryTag)) selected_ = static_cast<int>(row);
  }
  catalog_->localCount = HyphenationPackStore::listLocalPacks(catalog_->local, LOCAL_CAPACITY);
  for (size_t i = 0; i < catalog_->localCount; ++i) {
    if (!std::strcmp(wanted_, catalog_->local[i].code)) selected_ = static_cast<int>(catalog_->rowCount + i);
  }
  if (selected_ < 0 || size_t(selected_) >= catalog_->rowCount + catalog_->localCount) selected_ = 0;
  wanted_[0] = '\0';
  popup_.showBorrowed(
      StrId::STR_HYPHENATION_PACKS,
      OptionLabels(this, catalog_->rowCount + catalog_->localCount,
                   [](const void* context, size_t index) {
                     return static_cast<const HyphenationManagerActivity*>(context)->labelAt(index);
                   }),
      selected_,
      [this](int index) {
        selected_ = index;
        pending_ = Pending::Select;
      },
      OptionPopup::Note(tr(STR_HYPHENATION_APPLY_HINT), ""));
  popup_.setInertOptionIndex(builtInIndex);
  popup_.setCancelCallback([this] { finish(); });
  requestUpdate();
}
const char* HyphenationManagerActivity::codeAt(size_t index) const {
  if (index < catalog_->rowCount) return getLanguageEntries().data[catalog_->rows[index]].primaryTag;
  index -= catalog_->rowCount;
  return index < catalog_->localCount ? catalog_->local[index].code : nullptr;
}
const char* HyphenationManagerActivity::nameAt(size_t index) const {
  const char* code = codeAt(index);
  if (!code) return "";
  const auto* entry = findLanguageEntry(code);
  if (entry && entry->displayName) return entry->displayName;
  const char uiCode[] = {static_cast<char>(code[0] - 'a' + 'A'), static_cast<char>(code[1] - 'a' + 'A'), '\0'};
  const auto language = I18n::languageFromCode(uiCode);
  return language == Language::EN && std::strcmp(code, "en") ? code : I18N.getLanguageName(language);
}
const char* HyphenationManagerActivity::labelAt(size_t index) const {
  const char* code = codeAt(index);
  if (!code) return "";
  const size_t rows = catalog_->rowCount;
  const bool builtIn = index < rows && getLanguageEntries().data[catalog_->rows[index]].hyphenator;
  const bool installed = index < rows ? catalog_->installed[index] : catalog_->local[index - rows].installed;
  const char* status = builtIn     ? tr(STR_HYPHENATION_BUILT_IN)
                       : installed ? tr(STR_INSTALLED)
                                   : tr(STR_HYPHENATION_INSTALL_ACTION);
  // This is a normal borrowed list, not a paired action popup. It measures
  // and draws each label immediately under the activity's render lock.
  const char* name = nameAt(index);
  if (std::strcmp(name, code))
    std::snprintf(label_, sizeof(label_), "%s (%s): %s", name, code, status);
  else
    std::snprintf(label_, sizeof(label_), "%s: %s", code, status);
  return label_;
}
void HyphenationManagerActivity::select() {
  const char* code = selected_ < 0 ? nullptr : codeAt(size_t(selected_));
  const auto* entry = findLanguageEntry(code);
  if (!code || (entry && entry->hyphenator)) return;
  const bool hasSource = HyphenationPackStore::hasSource(code);
  if (!HyphenationPackStore::isInstalled(code)) {
    if (hasSource)
      apply(false);
    else
      showLanguages();
    return;
  }
  RenderLock lock(*this);
  const bool canUpdate = hasSource;
  const char* options[] = {tr(STR_UPDATE), tr(STR_DELETE), tr(STR_CANCEL)};
  const int firstOption = canUpdate ? 0 : 1;
  popup_.show(
      nameAt(size_t(selected_)), options + firstOption, 3 - firstOption, 2 - firstOption,
      [this, firstOption](int index) {
        switch (index + firstOption) {
          case 0:
            pending_ = Pending::Install;
            break;
          case 1:
            pending_ = Pending::Remove;
            break;
          default:
            pending_ = Pending::List;
            break;
        }
      },
      OptionPopup::Note(tr(STR_HYPHENATION_APPLY_HINT), ""));
  if (!canUpdate) popup_.setConfirmationActionIndex(0);
  popup_.setCancelCallback([this] { pending_ = Pending::List; });
  requestUpdate();
}
void HyphenationManagerActivity::apply(bool remove) {
  RenderLock lock(*this);
  const char* code = selected_ < 0 ? nullptr : codeAt(size_t(selected_));
  const auto* entry = findLanguageEntry(code);
  if (!code || (entry && entry->hyphenator)) return;
  popup_.clear();
  GUI.drawPopup(renderer, tr(STR_LOADING), true);
  // Do not commit a pack if SD state cannot be saved for the following restart.
  auto result = hyphenation_pack::Result::Io;
  APP_STATE.pendingOverlayResume.clear();
  if (APP_STATE.saveToFile())
    result = remove ? HyphenationPackStore::remove(code) : HyphenationPackStore::install(code);
  if (result == hyphenation_pack::Result::Ok) {
    // The running reader and its suspended layouts still point to the old bank.
    // Activation happens only on boot; no mapped pointers are invalidated here.
    silentRestart();
    return;
  }
  if (result == hyphenation_pack::Result::Unchanged) {
    pending_ = Pending::List;
    return;
  }
  LOG_ERR("HYPH", "Pack operation: %s", hyphenation_pack::resultName(result));
  const StrId options[] = {StrId::STR_OK};
  popup_.show(
      StrId::STR_HYPHENATION_PACKS, options, 1, 0, [this](int) { pending_ = Pending::List; },
      OptionPopup::Note(tr(STR_UPDATE_FAILED), tr(STR_HYPHENATION_FAILED)));
  popup_.setCancelCallback([this] { pending_ = Pending::List; });
  requestUpdate();
}
void HyphenationManagerActivity::loop() {
  // Do not replace a popup from inside its own selection callback.
  const auto pending = pending_;
  pending_ = Pending::None;
  switch (pending) {
    case Pending::List:
      showLanguages();
      return;
    case Pending::Select:
      select();
      return;
    case Pending::Install:
      apply(false);
      return;
    case Pending::Remove:
      apply(true);
      return;
    case Pending::None:
      break;
  }
  popup_.handleInput(mappedInput, [this] { requestUpdate(); });
}
void HyphenationManagerActivity::render(RenderLock&&) {
  if (!popup_.isActive()) return;
  renderer.clearScreen();
  popup_.processRender(renderer, mappedInput);
}
