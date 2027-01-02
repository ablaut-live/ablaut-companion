#pragma once

#include "AblautClient.h"
#include "Engine.h"
#include "Theme.h"
#include "Updater.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

// One row per language. Each of its two lines picks a device, the device's
// channel, and an ablaut channel: Send from a device input to ablaut, Receive
// from ablaut to a device output.
class LanguageRow : public juce::Component {
public:
  LanguageRow(Engine& engine, std::shared_ptr<Language> lang, std::function<void()> onRemove);

  void setNumber(int n);
  void refreshDevices(); // after the device lists were scanned again
  void setEventChannels(const ablaut::EventLink& event, const juce::Array<ablaut::EventChannel>& channels);
  void refreshStatus();  // timer: statuses, meters, channel lists of devices that just opened
  void applySettings();

  void paint(juce::Graphics&) override;
  void resized() override;

  static constexpr int kHeight = 3 * 26 + 4 * 6;
  std::shared_ptr<Language> language;

private:
  struct Side {
    explicit Side(bool isSend) : send(isSend) {}
    bool send;
    juce::Label label, status;
    juce::ComboBox device, route, channel;
    juce::TextEditor link, password;
    theme::Meter meter;
    juce::StringArray shownNames;
    juce::Array<Engine::DeviceInfo> devices; // as listed in the device box
  };

  void setUp(Side& side);
  void fillVideo();
  void fillDevices(Side& side);
  void fillRoutes(Side& side);
  void fillChannels(Side& side);
  void deviceChosen(Side& side);
  void routeChosen(Side& side);
  const juce::String& key(const Side& side) const { return side.send ? language->sendKey : language->returnKey; }
  int route(const Side& side) const { return side.send ? language->sendRoute.load() : language->returnRoute.load(); }

  Engine& engine;
  ablaut::EventLink event;
  juce::Array<ablaut::EventChannel> eventChannels;

  juce::Label number;
  Side sendSide{true}, returnSide{false};
  juce::Label videoLabel{{}, "Video"}, videoHint, videoStatus;
  juce::ComboBox videoBox;
  juce::Label syncLabel{{}, "Sync"};
  juce::Slider sync;
  juce::Array<Engine::DeviceInfo> videoDevices; // as listed in videoBox
  juce::TextButton removeButton{"Remove"};
};

class MainComponent : public juce::Component, private juce::Timer {
public:
  MainComponent(Engine& engine, Updater* updater);
  ~MainComponent() override;

  void restore(const juce::XmlElement* xml);
  std::unique_ptr<juce::XmlElement> store() const;

  void askToUpdate();

  bool autoConnect() const { return autoConnectBox.getToggleState(); }

  void paint(juce::Graphics&) override;
  void resized() override;

private:
  void addLanguage(const juce::XmlElement* saved);
  void removeLanguage(const std::shared_ptr<Language>& lang);
  void layoutRows();
  void refreshDevices();
  void loadChannels();
  void refreshUpdate();
  void timerCallback() override;

  Engine& engine;
  Updater* updater; // none in a self-check
  theme::LookAndFeel lookAndFeel;
  juce::Image logo;

  // Header
  juce::Label title{{}, "Ablaut Companion"};
  juce::Label versionLabel;
  juce::TextButton updateButton; // only there when there is an update
  juce::TextButton connectButton{"Connect"};
  juce::ToggleButton autoConnectBox{"Connect when the app starts"}, startWithWindows{"Start with Windows"};

  // Event
  juce::Label eventLabel{{}, "Event link"}, eventStatus;
  juce::TextEditor eventLink;
  juce::TextButton loadButton{"Load channels"};
  ablaut::EventLink loadedEvent;
  juce::Array<ablaut::EventChannel> channels;

  // Languages
  juce::Label languagesTitle{{}, "LANGUAGES"}, asioInfo;
  juce::Label headDevice{{}, "Device"}, headRoute{{}, "Device channel"}, headChannel{{}, "ablaut channel"},
      headLink{{}, "Link"}, headPassword{{}, "Password"}, headLevel{{}, "Level / status"};
  juce::TextButton refreshButton{"Refresh devices"}, addButton{"Add language"};
  juce::Viewport viewport;
  juce::Component rowHolder;
  std::vector<std::unique_ptr<LanguageRow>> rows;

  // Receive controls
  juce::Label gainLabel{{}, "Receive level"}, bufferLabel{{}, "Buffer"};
  juce::Slider gain, buffer;
  juce::ToggleButton halfRate{"Video at half frame rate"};
};
