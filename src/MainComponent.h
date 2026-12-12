#pragma once

#include "AblautClient.h"
#include "Engine.h"
#include "Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

// One row per language: where its audio comes from and goes to, and which
// ablaut channels it sends to and receives from.
class LanguageRow : public juce::Component {
public:
  LanguageRow(std::shared_ptr<Language> lang, std::function<void()> onChange, std::function<void()> onRemove);

  void setNumber(int n);
  void setDeviceChannels(const juce::StringArray& inputs, const juce::StringArray& outputs);
  void setEventChannels(const ablaut::EventLink& event, const juce::Array<ablaut::EventChannel>& channels);
  void refreshStatus();
  void applySettings();

  void paint(juce::Graphics&) override;
  void resized() override;

  static constexpr int kHeight = 2 * 26 + 3 * 6;
  std::shared_ptr<Language> language;

private:
  static void fillRoutes(juce::ComboBox& box, const juce::StringArray& names, bool input, int wanted);
  void fillChannels(juce::ComboBox& box, const juce::TextEditor& link, bool speak);

  std::function<void()> changed;
  ablaut::EventLink event;
  juce::Array<ablaut::EventChannel> eventChannels;

  juce::Label number, sendLabel{{}, "Send"}, returnLabel{{}, "Receive"}, sendStatus, returnStatus;
  juce::ComboBox sendRoute, returnRoute, sendChannel, returnChannel;
  juce::TextEditor sendLink, sendPassword, returnLink, returnPassword;
  theme::Meter sendMeter, returnMeter;
  juce::TextButton removeButton{"Remove"};
};

class MainComponent : public juce::Component, private juce::Timer {
public:
  explicit MainComponent(Engine& engine);
  ~MainComponent() override;

  void restore(const juce::XmlElement* xml);
  std::unique_ptr<juce::XmlElement> store() const;

  bool autoConnect() const { return autoConnectBox.getToggleState(); }

  // For the self-check: pick devices without the user.
  void selectFirstLoopback();
  void selectAsio(const juce::String& driver);

  void paint(juce::Graphics&) override;
  void resized() override;

private:
  enum Driver { kWindows = 1, kAsio = 2 };
  bool asioMode() const { return driverBox.getSelectedId() == kAsio; }

  void refreshDevices();
  void applyDevices();
  void updateDeviceChannels();
  void addLanguage(const juce::XmlElement* saved);
  void removeLanguage(LanguageRow* row);
  void layoutRows();
  void loadChannels();
  void timerCallback() override;

  Engine& engine;
  theme::LookAndFeel lookAndFeel;
  juce::Image logo;

  // Header
  juce::Label title{{}, "Ablaut Companion"};
  juce::TextButton connectButton{"Connect"};
  juce::ToggleButton autoConnectBox{"Connect when the app starts"}, startWithWindows{"Start with Windows"};

  // Devices
  juce::Label driverLabel{{}, "Driver"}, inputLabel{{}, "Audio in"}, outputLabel{{}, "Audio out"};
  juce::Label inputStatus, outputStatus;
  juce::ComboBox driverBox, inputBox, outputBox;
  juce::TextButton refreshButton{"Refresh devices"};
  juce::Array<wasapi::Device> inputs, outputs;
  juce::StringArray asioDrivers;
  juce::String wantedInput, wantedOutput, wantedAsio, asioError;
  juce::StringArray shownInputs, shownOutputs;

  // Event
  juce::Label eventLabel{{}, "Event link"}, eventStatus;
  juce::TextEditor eventLink;
  juce::TextButton loadButton{"Load channels"};
  ablaut::EventLink loadedEvent;
  juce::Array<ablaut::EventChannel> channels;

  // Languages
  juce::Label languagesTitle{{}, "LANGUAGES"};
  juce::Label headRoute{{}, "Device channel"}, headChannel{{}, "ablaut channel"}, headLink{{}, "Link"},
      headPassword{{}, "Password"}, headLevel{{}, "Level / status"};
  juce::TextButton addButton{"Add language"};
  juce::Viewport viewport;
  juce::Component rowHolder;
  std::vector<std::unique_ptr<LanguageRow>> rows;

  // Receive controls
  juce::Label gainLabel{{}, "Receive level"}, bufferLabel{{}, "Buffer"};
  juce::Slider gain, buffer;
};
