#pragma once

#include <algorithm>

#include "MappedInputManager.h"

class ButtonNavigator {
 public:
  template <typename Callback>
  void onPreviousRelease(Callback&& callback) {
    if (previousRelease) {
      previousRelease = false;
      callback();
    }
  }
  template <typename Callback>
  void onNextRelease(Callback&& callback) {
    if (nextRelease) {
      nextRelease = false;
      callback();
    }
  }
  template <typename Callback>
  void onPreviousContinuous(Callback&&) {}
  template <typename Callback>
  void onNextContinuous(Callback&&) {}
  static int previousPageIndex(int index, int total, int) { return previousIndex(index, total); }
  static int nextPageIndex(int index, int total, int) { return nextIndex(index, total); }
  static int previousIndex(int index, int total, bool repeat = false) {
    if (total <= 0) return 0;
    return repeat ? std::max(0, index - 1) : (index + total - 1) % total;
  }
  static int nextIndex(int index, int total, bool repeat = false) {
    if (total <= 0) return 0;
    return repeat ? std::min(total - 1, index + 1) : (index + 1) % total;
  }
  static void injectNextRelease() { nextRelease = true; }

 private:
  inline static bool previousRelease = false;
  inline static bool nextRelease = false;
};
