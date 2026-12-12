// Ablaut Companion: a Windows tray app that sends any number of languages to
// ablaut and plays any number back, each on its own device channel. Audio in
// and out through Windows audio (including what a playback device plays) or
// ASIO. vMix (or anything else) can stay open while it is updated.

#include "Engine.h"
#include "MainComponent.h"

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
  Tray(std::function<void()> open, std::function<void()> quit) : onOpen(std::move(open)), onQuit(std::move(quit)) {
    const auto icon = juce::ImageCache::getFromMemory(BinaryData::ablautmark_png, BinaryData::ablautmark_pngSize);
    setIconImage(icon, icon);
    setIconTooltip("Ablaut Companion");
  }

  void mouseDown(const juce::MouseEvent& e) override {
    if (e.mods.isPopupMenu()) {
      juce::PopupMenu m;
      m.addItem("Open Ablaut Companion", onOpen);
      m.addSeparator();
      m.addItem("Quit", onQuit);
      juce::Process::makeForegroundProcess();
      m.showMenuAsync(juce::PopupMenu::Options());
    } else {
      onOpen();
    }
  }

private:
  std::function<void()> onOpen, onQuit;
};

} // namespace

class CompanionApp : public juce::JUCEApplication, private juce::Timer {
public:
  const juce::String getApplicationName() override { return "Ablaut Companion"; }
  const juce::String getApplicationVersion() override { return "0.2.0"; }
  // One instance, except for the self-check, which may run next to it.
  bool moreThanOneInstanceAllowed() override { return getCommandLineParameters().contains("--snapshot"); }

  void initialise(const juce::String& commandLine) override {
    if (commandLine.contains("--snapshot"))
      snapshotFile = commandLine.fromFirstOccurrenceOf("--snapshot", false, false)
                         .upToFirstOccurrenceOf("--asio", false, false)
                         .upToFirstOccurrenceOf("--connect", false, false)
                         .trim()
                         .unquoted();

    engine = std::make_unique<Engine>();
    content = std::make_unique<MainComponent>(*engine);

    if (snapshotFile.isNotEmpty()) {
      runSnapshot(commandLine);
      return;
    }
    auto xml = juce::XmlDocument::parse(settingsFile());
    content->restore(xml.get());

    window = std::make_unique<MainWindow>(content.get());
    tray = std::make_unique<Tray>([this] { showWindow(); }, [this] { systemRequestedQuit(); });
    if (!commandLine.contains("--minimized"))
      showWindow();
    startTimer(5000);
  }

  void shutdown() override {
    stopTimer();
    save();
    if (engine != nullptr) { // null when another instance was already running
      engine->stop();
      engine->disconnect();
    }
    tray.reset();
    window.reset();
    content.reset();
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
    window->toFront(true);
  }

  // --snapshot <file.png> [--asio "<driver>"]: a self-check for development.
  // Three languages on the first playback device (or the ASIO driver) and the
  // test event's channel list; after 3 s it renders the window and quits,
  // without touching the saved settings.
  void runSnapshot(const juce::String& commandLine) {
    juce::XmlElement xml("AblautCompanion");
    xml.setAttribute("event", "https://voice.silvans.ch/listen/test");
    xml.setAttribute("autoConnect", commandLine.contains("--connect"));
    for (int i = 0; i < 3; ++i) {
      auto* l = xml.createNewChildElement("Language");
      l->setAttribute("sendRoute", i);
      l->setAttribute("returnRoute", i == 2 ? Route::kPair : Route::kNone);
      l->setAttribute("sendLink", i == 0 ? "https://voice.silvans.ch/speak/test/test2" : "");
      l->setAttribute("returnLink", i == 2 ? "https://voice.silvans.ch/listen/test/test2" : "");
    }
    content->restore(&xml);
    if (commandLine.contains("--asio"))
      content->selectAsio(commandLine.fromFirstOccurrenceOf("--asio", false, false)
                              .upToFirstOccurrenceOf("--snapshot", false, false)
                              .upToFirstOccurrenceOf("--connect", false, false)
                              .trim()
                              .unquoted());
    else
      content->selectFirstLoopback();

    juce::Timer::callAfterDelay(commandLine.contains("--connect") ? 8000 : 3000, [this] {
      auto image = content->createComponentSnapshot(content->getLocalBounds(), true, 1.0f);
      juce::File file(snapshotFile);
      file.deleteFile();
      {
        juce::FileOutputStream out(file);
        juce::PNGImageFormat().writeImageToStream(image, out);
      }
      juce::String info;
      info << "inputs: " << engine->inputChannels().joinIntoString(", ") << "\n"
           << "outputs: " << engine->outputChannels().joinIntoString(", ") << "\n"
           << "capture: " << engine->capture.status() << "\n"
           << "render: " << engine->render.status() << "\n"
           << "asio: " << engine->asioStatus() << "\n";
      for (auto& lang : engine->languages()) {
        const auto st = lang->lane.getStatus();
        info << "language: send " << st.send << " / receive " << st.ret << "\n";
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
  std::unique_ptr<MainComponent> content;
  std::unique_ptr<MainWindow> window;
  std::unique_ptr<Tray> tray;
  juce::String lastSaved, snapshotFile;
};

// START_JUCE_APPLICATION, spelled out: the engine's shared code marks this
// build as a plugin, where the macro is refused.
JUCE_CREATE_APPLICATION_DEFINE(CompanionApp)
JUCE_MAIN_FUNCTION_DEFINITION
