// Ablaut Companion: a Windows tray app that sends any number of languages to
// ablaut and plays any number back, each on its own device channel. Audio in
// and out through Windows audio (including what a playback device plays) or
// ASIO. vMix (or anything else) can stay open while it is updated.

#include "Engine.h"
#include "MainComponent.h"
#include "Updater.h"

#include <BinaryData.h>
#include <juce_gui_extra/juce_gui_extra.h>

namespace {

juce::File settingsFile() {
  return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
      .getChildFile("Ablaut")
      .getChildFile("Companion.xml");
}

class MainWindow : public juce::DocumentWindow {
public:
  explicit MainWindow(juce::Component* content)
      : juce::DocumentWindow("Ablaut Companion", theme::kBg,
                             juce::DocumentWindow::minimiseButton | juce::DocumentWindow::closeButton) {
    setUsingNativeTitleBar(true);
    setContentNonOwned(content, true);
    setResizable(true, false);
    setResizeLimits(content->getWidth(), 520, content->getWidth(), 4000);
    centreWithSize(getWidth(), getHeight());
  }

  // Closing only hides the window: the app keeps running in the tray.
  void closeButtonPressed() override { setVisible(false); }
};

class Tray : public juce::SystemTrayIconComponent {
public:
  Tray(Updater& u, std::function<void()> open, std::function<void()> update, std::function<void()> quit)
      : updater(u), onOpen(std::move(open)), onUpdate(std::move(update)), onQuit(std::move(quit)) {
    const auto icon = juce::ImageCache::getFromMemory(BinaryData::ablautmark_png, BinaryData::ablautmark_pngSize);
    setIconImage(icon, icon);
    setIconTooltip("Ablaut Companion");
  }

  void mouseDown(const juce::MouseEvent& e) override {
    if (e.mods.isPopupMenu()) {
      juce::PopupMenu m;
      m.addItem("Open Ablaut Companion", onOpen);
      const auto st = updater.status();
      if (st.state == Updater::State::available)
        m.addItem("Update to " + st.version + "...", onUpdate);
      m.addSeparator();
      m.addItem("Quit", onQuit);
      juce::Process::makeForegroundProcess();
      m.showMenuAsync(juce::PopupMenu::Options());
    } else {
      onOpen();
    }
  }

private:
  Updater& updater;
  std::function<void()> onOpen, onUpdate, onQuit;
};

} // namespace

class CompanionApp : public juce::JUCEApplication, private juce::Timer {
public:
  const juce::String getApplicationName() override { return "Ablaut Companion"; }
  const juce::String getApplicationVersion() override { return COMPANION_VERSION; }
  // One instance, except for the self-check, which may run next to it.
  bool moreThanOneInstanceAllowed() override { return getCommandLineParameters().contains("--snapshot"); }

  void initialise(const juce::String& commandLine) override {
    // A crash leaves its stack next to the settings, for a bug report.
    juce::SystemStats::setApplicationCrashHandler([](void*) {
      settingsFile().getSiblingFile("Companion-crash.txt").replaceWithText(juce::SystemStats::getStackBacktrace());
    });
    if (commandLine.contains("--snapshot"))
      snapshotFile = commandLine.fromFirstOccurrenceOf("--snapshot", false, false)
                         .upToFirstOccurrenceOf("--asio", false, false)
                         .upToFirstOccurrenceOf("--connect", false, false)
                         .upToFirstOccurrenceOf("--video", false, false)
                         .trim()
                         .unquoted();

    engine = std::make_unique<Engine>();
    if (snapshotFile.isEmpty()) {
      // --update-from <version>: for development, offers the latest release as
      // if this were that older version.
      const auto from = commandLine.fromFirstOccurrenceOf("--update-from", false, false).trim();
      updater = std::make_unique<Updater>(from.isEmpty() ? getApplicationVersion()
                                                         : from.upToFirstOccurrenceOf(" ", false, false));
    }
    content = std::make_unique<MainComponent>(*engine, updater.get());

    if (snapshotFile.isNotEmpty()) {
      runSnapshot(commandLine);
      return;
    }
    auto xml = juce::XmlDocument::parse(settingsFile());
    content->restore(xml.get());
    // The installer adds this after an update that interrupted a connection.
    if (commandLine.contains("--reconnect") && !engine->wantsConnection())
      engine->connect();

    window = std::make_unique<MainWindow>(content.get());
    tray = std::make_unique<Tray>(*updater, [this] { showWindow(); },
                                  [this] {
                                    showWindow();
                                    content->askToUpdate();
                                  },
                                  [this] { systemRequestedQuit(); });
    if (!commandLine.contains("--minimized"))
      showWindow();
    startTimer(5000);
  }

  void shutdown() override {
    stopTimer();
    save();
    tray.reset();
    window.reset();
    content.reset(); // the rows go before the languages they show
    updater.reset();
    if (engine != nullptr) { // null when another instance was already running
      engine->disconnect();
      engine->closeAll();
    }
    engine.reset();
  }

  void anotherInstanceStarted(const juce::String&) override {
    if (window != nullptr)
      showWindow();
  }
  void systemRequestedQuit() override { quit(); }

private:
  void showWindow() {
    window->setVisible(true);
    window->setMinimised(false);
    // Started a second time, this copy runs in the background, where Windows
    // refuses it the focus and leaves the window behind the others. Going
    // topmost for a moment puts it in front anyway.
    window->setAlwaysOnTop(true);
    window->setAlwaysOnTop(false);
    window->toFront(true);
  }

  // --snapshot <file.png> [--asio "<driver>"] [--connect]: a self-check for
  // development, without touching the saved settings. Four languages on mixed
  // devices: 1 sends from ASIO channel 1, 2 from the first playback device
  // (left and right mixed), 3 receives on ASIO outputs 1+2, 4 sends from the
  // first recording device. With --connect, 1 sends to the test event's
  // test2 channel and 3 plays it back. After a few seconds it renders the
  // window, writes the statuses next to it, and quits.
  void runSnapshot(const juce::String& commandLine) {
    const auto asioName = commandLine.fromFirstOccurrenceOf("--asio", false, false)
                              .upToFirstOccurrenceOf("--snapshot", false, false)
                              .upToFirstOccurrenceOf("--connect", false, false)
                              .upToFirstOccurrenceOf("--video", false, false)
                              .trim()
                              .unquoted();
    juce::String loopback, recording;
    for (const auto& d : engine->sendDevices()) {
      if (d.kind == Engine::DeviceInfo::loopback && loopback.isEmpty())
        loopback = d.key;
      if (d.kind == Engine::DeviceInfo::windowsIn && recording.isEmpty())
        recording = d.key;
    }
    const juce::String asioKey = asioName.isNotEmpty() ? "asio:" + asioName : juce::String();
    // --video "<name>": language 1 also sends that camera.
    const auto videoName = commandLine.fromFirstOccurrenceOf("--video", false, false)
                               .upToFirstOccurrenceOf("--", false, false)
                               .trim()
                               .unquoted();
    juce::String videoKey;
    for (const auto& d : engine->videoDevices())
      if (videoName.isNotEmpty() && d.name == videoName)
        videoKey = d.key;

    juce::XmlElement xml("AblautCompanion");
    xml.setAttribute("event", "https://voice.silvans.ch/listen/test");
    xml.setAttribute("autoConnect", commandLine.contains("--connect"));
    auto add = [&xml](const juce::String& sendKey, int sendRoute, const juce::String& returnKey, int returnRoute,
                      const juce::String& sendLink, const juce::String& returnLink) {
      auto* l = xml.createNewChildElement("Language");
      l->setAttribute("sendDevice", sendKey);
      l->setAttribute("sendRoute", sendRoute);
      l->setAttribute("returnDevice", returnKey);
      l->setAttribute("returnRoute", returnRoute);
      l->setAttribute("sendLink", sendLink);
      l->setAttribute("returnLink", returnLink);
    };
    add(asioKey, 0, {}, Route::kNone, "https://voice.silvans.ch/speak/test/test2", {});
    xml.getChildElement(0)->setAttribute("videoDevice", videoKey);
    add(loopback, Route::kPair, {}, Route::kNone, {}, {});
    add({}, Route::kNone, asioKey, Route::kPair, {}, "https://voice.silvans.ch/listen/test/test2");
    add(recording, 0, {}, Route::kNone, {}, {});
    content->restore(&xml);

    const int wait = commandLine.contains("--hold") ? 60000 : commandLine.contains("--connect") ? 8000 : 3000;
    juce::Timer::callAfterDelay(wait, [this] {
      auto image = content->createComponentSnapshot(content->getLocalBounds(), true, 1.0f);
      juce::File file(snapshotFile);
      file.deleteFile();
      {
        juce::FileOutputStream out(file);
        juce::PNGImageFormat().writeImageToStream(image, out);
      }
      juce::String info;
      info << "asio: " << engine->asioDetails() << "\n";
      for (auto& lang : engine->languages()) {
        const auto st = lang->lane.getStatus();
        info << "language: send [" << lang->sendKey << " " << lang->sendRoute.load() << ": "
             << engine->deviceStatus(lang->sendKey) << ", "
             << engine->channelNames(lang->sendKey, true).size() << " ch] " << st.send << " / receive ["
             << lang->returnKey << " " << lang->returnRoute.load() << ": " << engine->deviceStatus(lang->returnKey)
             << "] " << st.ret << ", level " << lang->lane.sendLevel.load() << " / video ["
             << engine->deviceStatus(lang->videoKey) << "]\n";
      }
      file.withFileExtension("txt").replaceWithText(info);
      quit();
    });
  }

  void timerCallback() override { save(); }

  // Saves when anything changed.
  void save() {
    if (content == nullptr || snapshotFile.isNotEmpty())
      return;
    const auto text = content->store()->toString();
    if (text == lastSaved)
      return;
    settingsFile().getParentDirectory().createDirectory();
    if (settingsFile().replaceWithText(text))
      lastSaved = text;
  }

  std::unique_ptr<Engine> engine;
  std::unique_ptr<Updater> updater; // none in a self-check
  std::unique_ptr<MainComponent> content;
  std::unique_ptr<MainWindow> window;
  std::unique_ptr<Tray> tray;
  juce::String lastSaved, snapshotFile;
};

// START_JUCE_APPLICATION, spelled out: the engine's shared code marks this
// build as a plugin, where the macro is refused.
JUCE_CREATE_APPLICATION_DEFINE(CompanionApp)
JUCE_MAIN_FUNCTION_DEFINITION
