// Copyright (c) 2026 Herman van Hazendonk <github.com@herrie.org>
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// SPDX-License-Identifier: Apache-2.0

/*
 * The Settings app ships two ways: the separate per-category apps (the
 * default) and one unified app, chosen by the "unifiedSettingsApp" tweak.
 * ApplicationManager::applyUnifiedSettingsLayout() shows one set and hides the
 * other and posts the launch-point changes; parseUnifiedSettingsTweak() reads
 * the tweak value out of the tweaks service's reply.
 *
 * Three apps are scanned from a folder of the test's own: the unified
 * org.webosports.app.settings (shipped hidden), the per-category
 * org.webosports.app.settings.wifi, and com.example.other, which neither of
 * the two sets should ever touch.
 */

#include "check.h"
#include "fake_ls2.h"

#include "ApplicationManager.h"
#include "ApplicationDescription.h"
#include "EventReporter.h"
#include "Settings.h"

#include <QCoreApplication>

#include <json.h>

#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

namespace
{

const char *UNIFIED = "org.webosports.app.settings";
const char *CATEGORY = "org.webosports.app.settings.wifi";
const char *OTHER = "com.example.other";

int removeEntry(const char *path, const struct stat *, int, struct FTW *)
{
    return remove(path);
}

struct AppsFolder
{
    std::string path;

    AppsFolder()
    {
        const char *base = getenv("TMPDIR");
        std::string pattern = std::string(base && *base ? base : "/tmp") + "/unified-settings-XXXXXX";
        char *made = mkdtemp(&pattern[0]);
        path = made ? made : "";
    }

    ~AppsFolder()
    {
        if (!path.empty() && nftw(path.c_str(), removeEntry, 16, FTW_DEPTH | FTW_PHYS) != 0)
            perror(path.c_str());
    }
};

bool writeFile(const std::string &path, const std::string &content)
{
    FILE *f = fopen(path.c_str(), "w");
    if (!f)
        return false;
    const bool ok = fwrite(content.data(), 1, content.size(), f) == content.size();
    return fclose(f) == 0 && ok;
}

//! A minimal web app in appsDir/<id>, optionally shipped hidden.
bool writeApp(const std::string &appsDir, const char *id, bool hidden)
{
    const std::string dir = appsDir + "/" + id;
    if (mkdir(dir.c_str(), 0700) != 0)
        return false;
    std::string appinfo = std::string("{\"id\":\"") + id + "\",\"version\":\"1.0.0\","
                          "\"type\":\"web\",\"title\":\"" + id + "\",\"main\":\"index.html\","
                          "\"icon\":\"icon.png\"";
    if (hidden)
        appinfo += ",\"visible\":false";
    appinfo += "}";
    return writeFile(dir + "/appinfo.json", appinfo)
        && writeFile(dir + "/index.html", "<html></html>")
        && writeFile(dir + "/icon.png", "x");
}

const AppsFolder &folder()
{
    static AppsFolder f;
    return f;
}

void setUp()
{
    static bool scanned = false;
    if (!scanned) {
        static int argc = 1;
        static char name[] = "luna-appmanager-tests";
        static char *argv[] = { name, NULL };
        if (!QCoreApplication::instance())
            new QCoreApplication(argc, argv);

        // A rescan (any scan after another suite's first one) reports added
        // apps through EventReporter, which the daemon sets up at startup;
        // do the same here. With use-stats off it holds no bus handle, so it
        // is a safe no-op.
        EventReporter::init(NULL);

        const AppsFolder &f = folder();
        CHECK(!f.path.empty());
        CHECK_EQ(mkdir((f.path + "/apps").c_str(), 0700), 0);
        CHECK_EQ(mkdir((f.path + "/launchpoints").c_str(), 0700), 0);

        const std::string apps = f.path + "/apps";
        CHECK(writeApp(apps, UNIFIED, true));
        CHECK(writeApp(apps, CATEGORY, false));
        CHECK(writeApp(apps, OTHER, false));

        Settings *settings = Settings::LunaSettings();
        settings->uiType = Settings::UI_MINIMAL;
        settings->lunaAppsPath = apps + "/";
        settings->lunaAppsPaths.clear();
        settings->lunaAppsPaths.push_back(settings->lunaAppsPath);
        settings->lunaLaunchPointsPath = f.path + "/launchpoints/";
        ApplicationManager::instance()->scan();
        scanned = true;
    }
    fakels::clearCalls();
    fakels::clearReplies();
}

bool visible(const char *id)
{
    ApplicationDescription *d = ApplicationManager::instance()->getAppById(id);
    CHECK(d != NULL);
    return d && d->isVisible();
}

} // namespace

// --- the visibility flip ---

TEST(UnifiedSettings, theAppsAreThere)
{
    setUp();
    CHECK(ApplicationManager::instance()->getAppById(UNIFIED) != NULL);
    CHECK(ApplicationManager::instance()->getAppById(CATEGORY) != NULL);
    CHECK(ApplicationManager::instance()->getAppById(OTHER) != NULL);
}

TEST(UnifiedSettings, separateAppsAreTheDefault)
{
    setUp();
    ApplicationManager::instance()->applyUnifiedSettingsLayout(false);
    CHECK(!visible(UNIFIED));
    CHECK(visible(CATEGORY));
    CHECK(visible(OTHER));
}

TEST(UnifiedSettings, unifiedShowsOneAppAndHidesTheCategories)
{
    setUp();
    ApplicationManager::instance()->applyUnifiedSettingsLayout(true);
    CHECK(visible(UNIFIED));
    CHECK(!visible(CATEGORY));
    CHECK(visible(OTHER));   // an unrelated app is left alone
}

TEST(UnifiedSettings, togglingBackRestoresTheSeparateApps)
{
    setUp();
    ApplicationManager::instance()->applyUnifiedSettingsLayout(true);
    ApplicationManager::instance()->applyUnifiedSettingsLayout(false);
    CHECK(!visible(UNIFIED));
    CHECK(visible(CATEGORY));
    CHECK(visible(OTHER));
}

TEST(UnifiedSettings, aChangePostsLaunchPointChanges)
{
    setUp();
    ApplicationManager::instance()->applyUnifiedSettingsLayout(false);   // known baseline
    fakels::clearReplies();
    ApplicationManager::instance()->applyUnifiedSettingsLayout(true);

    const std::vector<std::string> posts = fakels::subscriptionReplies("launchPointChanges");
    bool unifiedAdded = false, categoryRemoved = false;
    for (size_t i = 0; i < posts.size(); ++i) {
        if (posts[i].find("\"added\"") != std::string::npos && posts[i].find(UNIFIED) != std::string::npos)
            unifiedAdded = true;
        if (posts[i].find("\"removed\"") != std::string::npos && posts[i].find(CATEGORY) != std::string::npos)
            categoryRemoved = true;
    }
    CHECK(unifiedAdded);
    CHECK(categoryRemoved);
}

// --- reading the tweak payload ---

TEST(UnifiedSettings, tweakReplyIsRead)
{
    bool unified = false;
    CHECK(ApplicationManager::parseUnifiedSettingsTweak(
        "{\"returnValue\":true,\"unifiedSettingsApp\":true,\"subscribed\":true}", unified));
    CHECK(unified);

    unified = true;
    CHECK(ApplicationManager::parseUnifiedSettingsTweak(
        "{\"returnValue\":true,\"unifiedSettingsApp\":false}", unified));
    CHECK(!unified);
}

TEST(UnifiedSettings, anUnsetTweakIsTheDefault)
{
    bool unified = true;
    CHECK(ApplicationManager::parseUnifiedSettingsTweak(
        "{\"returnValue\":true,\"subscribed\":true}", unified));
    CHECK(!unified);   // a missing key means the separate apps
}

TEST(UnifiedSettings, aChangeNotificationIsRead)
{
    bool unified = false;
    CHECK(ApplicationManager::parseUnifiedSettingsTweak(
        "{\"owner\":\"luna-next-cardshell\",\"unifiedSettingsApp\":true}", unified));
    CHECK(unified);
}

TEST(UnifiedSettings, anUnrelatedChangeIsIgnored)
{
    bool unified = false;
    CHECK(!ApplicationManager::parseUnifiedSettingsTweak(
        "{\"owner\":\"luna-next-cardshell\"}", unified));
}

TEST(UnifiedSettings, aRefusalOrGarbageIsIgnored)
{
    bool unified = false;
    CHECK(!ApplicationManager::parseUnifiedSettingsTweak(
        "{\"returnValue\":false,\"errorText\":\"no\"}", unified));
    CHECK(!ApplicationManager::parseUnifiedSettingsTweak("not json", unified));
    CHECK(!ApplicationManager::parseUnifiedSettingsTweak(NULL, unified));
}
