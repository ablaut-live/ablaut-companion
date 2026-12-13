#pragma once

// ablaut colours and widgets, matching the plugin window.

#include "ablaut_bridge.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace theme {

const juce::Colour kBg(0xff2f5d52);     // gradient, green end (top left)
const juce::Colour kBgBlue(0xff2e5a73); // gradient, blue end (bottom right)
const juce::Colour kPanel(0x380a1f1a);  // fields and meters
const juce::Colour kRow(0x14ffffff);    // language rows
const juce::Colour kRule(0x30ffffff);
const juce::Colour kText(0xffffffff);
const juce::Colour kHint(0xa6ffffff);
const juce::Colour kTeal(0xff187a67);
const juce::Colour kSend(0xff63b54b);
const juce::Colour kReturn(0xff25b3e3);
const juce::Colour kOk(0xff9be58a), kWarn(0xffe0a030), kBad(0xffe05a50);

inline juce::Colour stateColour(int state) {
  switch (state) {
  case ABLAUT_STATE_CONNECTED:
    return kOk;
  case ABLAUT_STATE_CONNECTING:
  case ABLAUT_STATE_RECONNECTING:
    return kWarn;
  case ABLAUT_STATE_FAILED:
    return kBad;
  default:
    return kText;
  }
}

// Status text colour: "Running" green, "Off" plain, "Starting" amber, else red.
inline juce::Colour statusColour(const juce::String& s) {
  if (s.startsWith("Running"))
    return kOk;
  if (s == "Off" || s.isEmpty())
    return kText;
  if (s.startsWith("Starting"))
    return kWarn;
  return kBad;
}

class LookAndFeel : public juce::LookAndFeel_V4 {
public:
  LookAndFeel() {
    setColourScheme(ColourScheme(kBg, kPanel, kPanel, kRule, kText, kTeal, juce::Colours::white, kTeal, kText));
    setColour(juce::ComboBox::backgroundColourId, kPanel);
    setColour(juce::ComboBox::outlineColourId, kRule);
    setColour(juce::ComboBox::arrowColourId, kOk);
    setColour(juce::PopupMenu::backgroundColourId, kBg);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, kTeal);
    setColour(juce::PopupMenu::textColourId, kText);
    setColour(juce::PopupMenu::highlightedTextColourId, kText);
    setColour(juce::TextButton::buttonColourId, kTeal);
    setColour(juce::TextButton::buttonOnColourId, kSend);
    setColour(juce::ToggleButton::tickColourId, kSend);
    setColour(juce::ToggleButton::textColourId, kText);
    setColour(juce::Slider::backgroundColourId, kPanel);
    setColour(juce::Slider::trackColourId, kReturn);
    setColour(juce::Slider::thumbColourId, kText);
    setColour(juce::Slider::textBoxOutlineColourId, kRule);
    setColour(juce::Slider::textBoxBackgroundColourId, kPanel);
    setColour(juce::TextEditor::backgroundColourId, kPanel);
    setColour(juce::TextEditor::textColourId, kText);
    setColour(juce::TextEditor::outlineColourId, kRule);
    setColour(juce::TextEditor::focusedOutlineColourId, kSend);
    setColour(juce::TextEditor::highlightColourId, kTeal);
    setColour(juce::CaretComponent::caretColourId, kSend);
    setColour(juce::Label::textColourId, kText);
    setColour(juce::ScrollBar::thumbColourId, kRule);
  }
};

inline void styleEditor(juce::TextEditor& t, const juce::String& hint, bool secret) {
  t.setTextToShowWhenEmpty(hint, kHint);
  if (secret)
    t.setPasswordCharacter((juce::juce_wchar)0x2022);
}

class Meter : public juce::Component {
public:
  void setLevel(float linear) {
    // Fast attack, ~300 ms release at a 15 Hz timer.
    const float next = linear > shown ? linear : shown * 0.75f;
    if (std::abs(next - shown) > 0.001f) {
      shown = next;
      repaint();
    }
  }
  void paint(juce::Graphics& g) override {
    auto r = getLocalBounds().toFloat();
    g.setColour(kPanel);
    g.fillRoundedRectangle(r, 3.0f);
    const float db = juce::Decibels::gainToDecibels(shown, -60.0f);
    const float frac = juce::jlimit(0.0f, 1.0f, (db + 60.0f) / 60.0f);
    g.setColour(db > -3.0f ? kBad : (db > -12.0f ? kWarn : kSend));
    g.fillRoundedRectangle(r.withWidth(r.getWidth() * frac), 3.0f);
  }

private:
  float shown = 0.0f;
};

} // namespace theme
