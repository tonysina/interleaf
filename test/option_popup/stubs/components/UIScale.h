#pragma once

struct UIScaleSpec {
  int bodyFontId = 12;
};

inline UIScaleSpec uiScaleSpec() { return {}; }

// Scale 12 in this host test: fonts keep the size they were chosen for.
inline int uiScaledFontId(const int fontIdAt12, int = 2) { return fontIdAt12; }
