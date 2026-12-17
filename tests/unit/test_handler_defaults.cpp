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
 * A saved handler table is restored in place of the image's
 * command-resource-handlers.json, so after an update it can name apps the
 * image no longer has. MimeSystem::updateSystemDefaults() moves those defaults
 * to the app the image names now, and leaves every other handler alone;
 * ApplicationManager::updateHandlerDefaults() does so for the apps it scanned
 * and saves the table.
 *
 * "old" is the app a saved default names, "new" the one the image names, and
 * "other" an app that registered itself or that the user chose.
 */

#include "check.h"
#include "fake_ls2.h"

#include "ApplicationManager.h"
#include "EventReporter.h"
#include "MimeSystem.h"
#include "Settings.h"

#include <QCoreApplication>

#include <json.h>

#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <set>

namespace
{

const char *IMAGE =
    "{\"redirects\":[{\"url\":\"^https?:\",\"appId\":\"new\"}],"
    "\"commands\":[{\"url\":\"^tel:\",\"appId\":\"new\"}],"
    "\"resources\":[{\"extn\":\"ipk\",\"mime\":\"application/ipk\",\"appId\":\"new\",\"streamable\":false}]}";

int removeEntry(const char *path, const struct stat *, int, struct FTW *)
{
    return remove(path);
}

//! A folder of the test's own, with the image's table in it.
struct Folder
{
    std::string path;

    Folder()
    {
        const char *base = getenv("TMPDIR");
        std::string pattern = std::string(base && *base ? base : "/tmp") + "/handler-defaults-XXXXXX";
        char *made = mkdtemp(&pattern[0]);
        path = made ? made : "";
    }

    ~Folder()
    {
        if (!path.empty() && nftw(path.c_str(), removeEntry, 16, FTW_DEPTH | FTW_PHYS) != 0)
            perror(path.c_str());
    }

    std::string write(const std::string &name, const std::string &content) const
    {
        const std::string file = path + "/" + name;
        FILE *f = fopen(file.c_str(), "w");
        CHECK(f != NULL);
        if (f) {
            CHECK_EQ(fwrite(content.data(), 1, content.size(), f), content.size());
            CHECK_EQ(fclose(f), 0);
        }
        return file;
    }
};

std::string tel(const std::string &app, int index, bool isDefault)
{
    return "{\"url\":\"^tel:\",\"appId\":\"" + app + "\",\"index\":" + std::to_string(index)
        + (isDefault ? ",\"tag\":\"system-default\"" : "") + ",\"schemeForm\":true}";
}

std::string ipk(const std::string &app, int index, bool isDefault)
{
    return "{\"mime\":\"application/ipk\",\"extension\":\"ipk\",\"appId\":\"" + app + "\",\"streamable\":false,\"index\":"
        + std::to_string(index) + (isDefault ? ",\"tag\":\"system-default\"" : "") + "}";
}

std::string handlers(const std::string &primary, const std::string &alternates)
{
    return "{\"primary\":" + primary + (alternates.empty() ? "" : ",\"alternates\":[" + alternates + "]") + "}";
}

//! A saved table with these handlers for tel: links and for ipk files.
std::string saved(const std::string &telHandlers, const std::string &ipkHandlers)
{
    return "{\"schemaVersion\":2,\"extensionMap\":[{\"ipk\":\"application/ipk\"}],"
        "\"redirects\":[{\"url\":\"^tel:\",\"handlers\":" + telHandlers + "}],"
        "\"resources\":[{\"mimeType\":\"application/ipk\",\"handlers\":" + ipkHandlers + "}]}";
}

void restore(const std::string &table)
{
    json_object *root = json_tokener_parse(table.c_str());
    CHECK(root != NULL);
    std::string error;
    CHECK(MimeSystem::instance()->restoreMimeTable(root, error));
    json_object_put(root);
}

int update(const std::set<std::string> &installed)
{
    const Folder folder;
    return MimeSystem::instance()->updateSystemDefaults(folder.write("image.json", IMAGE),
        [&installed](const std::string &appId) { return installed.count(appId) != 0; });
}

//! The handlers in order, the default marked: "new* other".
template <class Handler>
std::string list(const Handler &active, const std::vector<Handler> &others)
{
    std::string all = active.appId() + (active.tag() == "system-default" ? "*" : "");
    for (size_t i = 0; i < others.size(); ++i)
        all += " " + others[i].appId() + (others[i].tag() == "system-default" ? "*" : "");
    return all;
}

std::string telHandlers()
{
    RedirectHandler active;
    std::vector<RedirectHandler> others;
    MimeSystem::instance()->getAllHandlersForRedirect("^tel:", true, active, others);
    return list(active, others);
}

std::string ipkHandlers()
{
    ResourceHandler active;
    std::vector<ResourceHandler> others;
    MimeSystem::instance()->getAllHandlersForResource("application/ipk", active, others);
    return list(active, others);
}

} // namespace

TEST(HandlerDefaults, theDefaultOfAnAppThatIsGoneMoves)
{
    restore(saved(handlers(tel("old", 1, true), ""), handlers(ipk("old", 2, true), "")));
    CHECK_EQ(update({"new"}), 2);
    CHECK_EQ(telHandlers(), std::string("new*"));
    CHECK_EQ(ipkHandlers(), std::string("new*"));
    CHECK_EQ(MimeSystem::instance()->getActiveAppIdForRedirect("tel:123", false, false), std::string("new"));
    CHECK(!MimeSystem::instance()->getActiveHandlerForResource("application/ipk").stream());
    CHECK_EQ(update({"new"}), 0);   // and only once
}

TEST(HandlerDefaults, anInstalledDefaultStays)
{
    restore(saved(handlers(tel("old", 1, true), ""), handlers(ipk("old", 2, true), "")));
    CHECK_EQ(update({"old", "new"}), 0);
    CHECK_EQ(telHandlers(), std::string("old*"));
    CHECK_EQ(ipkHandlers(), std::string("old*"));
}

TEST(HandlerDefaults, nothingMovesToAnAppThatIsNotInstalled)
{
    restore(saved(handlers(tel("old", 1, true), ""), handlers(ipk("old", 2, true), "")));
    CHECK_EQ(update({}), 0);
    CHECK_EQ(telHandlers(), std::string("old*"));
    CHECK_EQ(ipkHandlers(), std::string("old*"));
}

TEST(HandlerDefaults, aChosenHandlerStaysInFront)
{
    restore(saved(handlers(tel("other", 1, false), tel("old", 2, true)),
                  handlers(ipk("other", 3, false), ipk("old", 4, true))));
    CHECK_EQ(update({"new", "other"}), 2);
    CHECK_EQ(telHandlers(), std::string("other new*"));
    CHECK_EQ(ipkHandlers(), std::string("other new*"));
}

TEST(HandlerDefaults, theNewDefaultGoesBeforeOtherHandlers)
{
    restore(saved(handlers(tel("old", 1, true), tel("other", 2, false)),
                  handlers(ipk("old", 3, true), ipk("other", 4, false))));
    CHECK_EQ(update({"new", "other"}), 2);
    CHECK_EQ(telHandlers(), std::string("new* other"));
    CHECK_EQ(ipkHandlers(), std::string("new* other"));
}

// The Q25's ipk handlers: Preware 2 had registered itself, with the default of
// the Preware it replaced behind it.
TEST(HandlerDefaults, anAppThatRegisteredItselfBecomesTheDefault)
{
    restore(saved(handlers(tel("new", 1, false), tel("old", 2, true)),
                  handlers(ipk("old", 3, true), ipk("other", 4, false) + "," + ipk("new", 5, false))));
    CHECK_EQ(update({"new", "other"}), 2);
    CHECK_EQ(telHandlers(), std::string("new*"));
    CHECK_EQ(ipkHandlers(), std::string("new* other"));
}

TEST(HandlerDefaults, handlersWithoutADefaultAreLeftAlone)
{
    restore(saved(handlers(tel("old", 1, false), ""), handlers(ipk("old", 2, false), "")));
    CHECK_EQ(update({"new"}), 0);
    CHECK_EQ(telHandlers(), std::string("old"));
    CHECK_EQ(ipkHandlers(), std::string("old"));
}

// swapRedirectHandler() and the like address a handler by its index.
TEST(HandlerDefaults, everyHandlerKeepsAnIndexOfItsOwn)
{
    restore(saved(handlers(tel("old", 1, true), tel("other", 2, false)),
                  handlers(ipk("old", 3, true), ipk("other", 4, false))));
    CHECK_EQ(update({"new", "other"}), 2);

    MimeSystem *mime = MimeSystem::instance();
    for (int i = 0; i < 4; ++i)
        mime->addRedirectHandler("^tel:", "later" + std::to_string(i), NULL, true, false);
    RedirectHandler tel;
    ResourceHandler ipk;
    std::vector<RedirectHandler> tels;
    std::vector<ResourceHandler> ipks;
    mime->getAllHandlersForRedirect("^tel:", true, tel, tels);
    mime->getAllHandlersForResource("application/ipk", ipk, ipks);
    std::set<uint32_t> indexes = { tel.index(), ipk.index() };
    for (size_t i = 0; i < tels.size(); ++i)
        indexes.insert(tels[i].index());
    for (size_t i = 0; i < ipks.size(); ++i)
        indexes.insert(ipks[i].index());
    CHECK_EQ(tels.size() + ipks.size(), size_t(6));
    CHECK_EQ(indexes.size(), size_t(8));

    // Choosing the other handler, by index, still works after the move.
    for (size_t i = 0; i < tels.size(); ++i) {
        if (tels[i].appId() == "other")
            CHECK_EQ(mime->swapRedirectHandler("^tel:", tels[i].index()), 1);
    }
    CHECK_EQ(mime->getActiveAppIdForRedirect("tel:123", false, false), std::string("other"));
}

// As when the image's table is loaded: the first entry is the default.
TEST(HandlerDefaults, onlyTheFirstEntryForALinkCounts)
{
    restore(saved(handlers(tel("old", 1, true), ""), handlers(ipk("old", 2, true), "")));
    const Folder folder;
    const std::string image = folder.write("image.json",
        "{\"commands\":[{\"url\":\"^tel:\",\"appId\":\"new\"},{\"url\":\"^tel:\",\"appId\":\"second\"}],"
        "\"resources\":[{\"extn\":\"ipk\",\"mime\":\"application/ipk\",\"appId\":\"new\",\"streamable\":false},"
        "{\"extn\":\"ipk\",\"mime\":\"Application/IPK\",\"appId\":\"second\",\"streamable\":false}]}");
    CHECK_EQ(MimeSystem::instance()->updateSystemDefaults(image,
        [](const std::string &appId) { return appId == "second"; }), 0);
    CHECK_EQ(telHandlers(), std::string("old*"));
    CHECK_EQ(ipkHandlers(), std::string("old*"));
}

TEST(HandlerDefaults, aMissingOrBrokenImageTableChangesNothing)
{
    restore(saved(handlers(tel("old", 1, true), ""), handlers(ipk("old", 2, true), "")));
    const Folder folder;
    const auto all = [](const std::string &appId) { return appId != "old"; };
    CHECK_EQ(MimeSystem::instance()->updateSystemDefaults(folder.path + "/none.json", all), 0);
    CHECK_EQ(MimeSystem::instance()->updateSystemDefaults(folder.write("bad.json", "{\"commands\":"), all), 0);
    CHECK_EQ(MimeSystem::instance()->updateSystemDefaults(folder.write("odd.json",
        "{\"commands\":{},\"redirects\":[7],\"resources\":[{\"extn\":\"ipk\"}]}"), all), 0);
    CHECK_EQ(telHandlers(), std::string("old*"));
}

TEST(HandlerDefaults, aMovedDefaultIsSaved)
{
    static int argc = 1;
    static char name[] = "luna-appmanager-tests";
    static char *argv[] = { name, NULL };
    if (!QCoreApplication::instance())
        new QCoreApplication(argc, argv);
    EventReporter::init(NULL);

    const Folder folder;
    CHECK_EQ(mkdir((folder.path + "/apps").c_str(), 0700), 0);
    CHECK_EQ(mkdir((folder.path + "/apps/new").c_str(), 0700), 0);
    CHECK_EQ(mkdir((folder.path + "/launchpoints").c_str(), 0700), 0);
    folder.write("apps/new/appinfo.json", "{\"id\":\"new\",\"version\":\"1.0.0\",\"type\":\"web\",\"title\":\"new\","
                 "\"main\":\"index.html\",\"icon\":\"icon.png\"}");
    folder.write("apps/new/index.html", "<html></html>");
    folder.write("apps/new/icon.png", "x");

    Settings *settings = Settings::LunaSettings();
    const std::string image = settings->lunaCmdHandlerPath, active = settings->lunaCmdHandlerSavedPath;
    settings->uiType = Settings::UI_MINIMAL;
    settings->lunaAppsPath = folder.path + "/apps/";
    settings->lunaAppsPaths.clear();
    settings->lunaAppsPaths.push_back(settings->lunaAppsPath);
    settings->lunaLaunchPointsPath = folder.path + "/launchpoints/";
    settings->lunaCmdHandlerPath = folder.write("image.json", IMAGE);
    settings->lunaCmdHandlerSavedPath = folder.path + "/saved.json";
    ApplicationManager::instance()->scan();
    CHECK(ApplicationManager::instance()->getAppById("new") != NULL);

    restore(saved(handlers(tel("old", 1, true), ""), handlers(ipk("old", 2, true), "")));
    ApplicationManager::instance()->updateHandlerDefaults();

    std::string error;
    CHECK(MimeSystem::instance()->clearMimeTable());
    CHECK(MimeSystem::instance()->restoreMimeTable(settings->lunaCmdHandlerSavedPath, error));
    CHECK_EQ(telHandlers(), std::string("new*"));
    CHECK_EQ(ipkHandlers(), std::string("new*"));

    // Nothing to move: no table is saved.
    CHECK_EQ(unlink(settings->lunaCmdHandlerSavedPath.c_str()), 0);
    ApplicationManager::instance()->updateHandlerDefaults();
    CHECK(access(settings->lunaCmdHandlerSavedPath.c_str(), F_OK) != 0);

    settings->lunaCmdHandlerPath = image;
    settings->lunaCmdHandlerSavedPath = active;
}
