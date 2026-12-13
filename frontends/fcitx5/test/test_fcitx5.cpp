// Runs fcitx5 in-process with its test front end, switches to light-im and
// types, checking what is committed and shown.
#include <fcitx-utils/eventdispatcher.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/log.h>
#include <fcitx-utils/testing.h>
#include <fcitx/addonmanager.h>
#include <fcitx/candidatelist.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputmethodgroup.h>
#include <fcitx/inputmethodmanager.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>

#include "testfrontend_public.h"

#include <cstdlib>
#include <string>
#include <unistd.h>

using namespace fcitx;

namespace {

void type(AddonInstance* frontend, ICUUID uuid, const std::string& keys) {
    for (char c : keys) {
        std::string name(1, c);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key(name), false);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key(name), true);
    }
}

void press(AddonInstance* frontend, ICUUID uuid, const char* key) {
    frontend->call<ITestFrontend::keyEvent>(uuid, Key(key), false);
    frontend->call<ITestFrontend::keyEvent>(uuid, Key(key), true);
}

std::string preedit(InputContext* ic) {
    auto& panel = ic->inputPanel();
    return panel.clientPreedit().toString() + panel.preedit().toString();
}

void run(EventDispatcher* dispatcher, Instance* instance) {
    dispatcher->schedule([instance]() {
        FCITX_ASSERT(instance->addonManager().addon("lightim", true));
        auto group = instance->inputMethodManager().currentGroup();
        group.inputMethodList().clear();
        group.inputMethodList().push_back(InputMethodGroupItem("keyboard-us"));
        group.inputMethodList().push_back(InputMethodGroupItem("lightim"));
        group.setDefaultInputMethod("");
        instance->inputMethodManager().setGroup(group);

        auto* frontend = instance->addonManager().addon("testfrontend");
        auto uuid = frontend->call<ITestFrontend::createInputContext>("test");
        auto* ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        press(frontend, uuid, "Control+space");
        FCITX_ASSERT(instance->inputMethod(ic) == "lightim") << instance->inputMethod(ic);

        // Convert a sentence and commit it.
        frontend->call<ITestFrontend::pushCommitExpectation>("今日はいい天気ですね");
        type(frontend, uuid, "kyouhaiitenkidesune");
        FCITX_ASSERT(preedit(ic) == "きょうはいいてんきですね") << preedit(ic);
        press(frontend, uuid, "space");
        FCITX_ASSERT(preedit(ic) == "今日はいい天気ですね") << preedit(ic);
        press(frontend, uuid, "Return");
        FCITX_ASSERT(preedit(ic).empty());

        // The candidate list opens on the second Space; a digit picks.
        type(frontend, uuid, "kisha");
        press(frontend, uuid, "space");
        press(frontend, uuid, "space");
        auto list = ic->inputPanel().candidateList();
        FCITX_ASSERT(list && list->size() > 2);
        std::string third = list->candidate(2).text().toString();
        frontend->call<ITestFrontend::pushCommitExpectation>(third);
        press(frontend, uuid, "3");
        FCITX_ASSERT(preedit(ic).empty());

        // A typo is corrected at conversion time.
        frontend->call<ITestFrontend::pushCommitExpectation>("確認");
        type(frontend, uuid, "kakuynin");
        press(frontend, uuid, "space");
        press(frontend, uuid, "Return");

        // Enter while composing commits the kana; empty Enter passes through.
        frontend->call<ITestFrontend::pushCommitExpectation>("かな");
        type(frontend, uuid, "kana");
        press(frontend, uuid, "Return");
        FCITX_ASSERT(!frontend->call<ITestFrontend::sendKeyEvent>(uuid, Key("Return"), false));

        instance->exit();
    });
}

}  // namespace

int main() {
    char tmpl[] = "/tmp/lightim-fcitx5-XXXXXX";
    const char* home = mkdtemp(tmpl);
    FCITX_ASSERT(home);
    setenv("XDG_DATA_HOME", home, 1);
    setenv("LIGHTIM_DICT", LIGHTIM_TEST_DICT, 1);
    setupTestingEnvironment(TESTING_BINARY_DIR, {TESTING_BINARY_DIR}, {TESTING_BINARY_DIR "/test"});

    char arg0[] = "test_fcitx5";
    char arg1[] = "--disable=all";
    char arg2[] = "--enable=testim,testfrontend,lightim,testui";
    char* argv[] = {arg0, arg1, arg2};
    fcitx::Log::setLogRule("default=5,lightim=5");
    {
        Instance instance(3, argv);
        instance.addonManager().registerDefaultLoader(nullptr);
        EventDispatcher dispatcher;
        dispatcher.attach(&instance.eventLoop());
        run(&dispatcher, &instance);
        instance.exec();
    }
    // light-im saved what it learned when it was unloaded.
    const std::string dir = std::string(home) + "/light-im";
    FCITX_ASSERT(access((dir + "/history.tsv").c_str(), R_OK) == 0);
    unlink((dir + "/history.tsv").c_str());
    rmdir(dir.c_str());
    rmdir(home);
    return 0;
}
