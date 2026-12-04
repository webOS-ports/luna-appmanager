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
 * com.palm.appinstaller and SAM.
 *
 * ApplicationInstallerUtility from webOS OSE never prints the
 * "status: installing <id>" line the installer was written for, so after an
 * install the installer did not know which package it had installed: it
 * scanned nothing and the app stayed unknown. The id now comes from what opkg
 * prints for the package (ApplicationInstaller::packageIdFromInstallerOutput).
 *
 * SAM only hears of installs that go through appinstalld. An app installed or
 * removed here is handed to SAM's scanApp, or it stays unknown (or listed)
 * until SAM restarts.
 */

#include "check.h"
#include "fake_ls2.h"

#include "ApplicationInstaller.h"
#include "ApplicationManager.h"
#include "Settings.h"

#include <QCoreApplication>

#include <json.h>

namespace
{

const char *SAM_SCAN = "luna://com.webos.service.applicationmanager/scanApp";
const char *APP = "com.example.installed";

void setUp()
{
    static int argc = 1;
    static char name[] = "luna-appmanager-tests";
    static char *argv[] = { name, NULL };
    if (!QCoreApplication::instance())
        new QCoreApplication(argc, argv);
    Settings::LunaSettings()->uiType = Settings::UI_MINIMAL;
    // The service handle rescanWithSam() calls SAM with.
    ApplicationManager::instance();
    fakels::clearCalls();
}

std::string parsed(const std::string &line)
{
    std::string id = "untouched";
    return ApplicationInstaller::packageIdFromInstallerOutput(line, id) ? id : "(none:" + id + ")";
}

//! The appIds array of a scanApp payload, joined with commas.
std::string appIds(const std::string &payload)
{
    std::string joined;
    json_object *json = json_tokener_parse(payload.c_str());
    json_object *ids = NULL;
    if (json && json_object_object_get_ex(json, "appIds", &ids) && json_object_is_type(ids, json_type_array)) {
        for (size_t i = 0; i < json_object_array_length(ids); ++i) {
            if (i)
                joined += ",";
            joined += json_object_get_string(json_object_array_get_idx(ids, i));
        }
    }
    if (json)
        json_object_put(json);
    return joined;
}

} // namespace

// What opkg 0.9.0 prints for the package it is installing, as the installer
// reads it from the utility's stdout (with the newline still on).
TEST(InstallerOutput, opkgNamesThePackage)
{
    // libsolv solver, and the internal one (which ends the line with a dot)
    CHECK_EQ(parsed("Installing com.palm.app.enyo-findapps (6.3.3000) on root\n"),
             std::string("com.palm.app.enyo-findapps"));
    CHECK_EQ(parsed("Installing com.example.app (1.0.0) on root.\n"), std::string("com.example.app"));
    CHECK_EQ(parsed("Upgrading com.palm.app.preware2 (2.1.3+git0+d72b6132e6-r0) to "
                    "com.palm.app.preware2 (2.1.5+git0+484d569a19) on root\n"),
             std::string("com.palm.app.preware2"));
    CHECK_EQ(parsed("Upgrading com.example.app to com.example.app on root\n"), std::string("com.example.app"));
    CHECK_EQ(parsed("Upgrading com.example.app (1.0.1) on root.\n"), std::string("com.example.app"));
    CHECK_EQ(parsed("Downgrading com.example.app (0.9) on root.\n"), std::string("com.example.app"));
    CHECK_EQ(parsed("Reinstalling com.example.app (1.0.0) on root.\n"), std::string("com.example.app"));
    CHECK_EQ(parsed("Package com.example.app (1.0.0) installed in root is up to date.\n"),
             std::string("com.example.app"));
    CHECK_EQ(parsed("Installing com.example.app (1.0.0) on root\r\n"), std::string("com.example.app"));
}

// opkg prints other lines that start the same way but name no package to
// install, or not in that form.
TEST(InstallerOutput, otherLinesNameNothing)
{
    CHECK_EQ(parsed("Installing data files for com.example.app.\n"), std::string("(none:untouched)"));
    CHECK_EQ(parsed("Installing maintainer scripts.\n"), std::string("(none:untouched)"));
    CHECK_EQ(parsed("Installing libfoo 1.0 would break reverse dependency from bar.\n"),
             std::string("(none:untouched)"));
    CHECK_EQ(parsed("Package com.example.app (1.0.0) is installed on root and has the following files:\n"),
             std::string("(none:untouched)"));
    CHECK_EQ(parsed("Package com.example.app is not installed.\n"), std::string("(none:untouched)"));
    CHECK_EQ(parsed("Package com.example.app (1.0.0) installed in root\n"), std::string("(none:untouched)"));
    CHECK_EQ(parsed("Upgrading com.example.app from 1.0 to 1.1 on root.\n"), std::string("(none:untouched)"));
    CHECK_EQ(parsed("Configuring com.example.app.\n"), std::string("(none:untouched)"));
    CHECK_EQ(parsed("status: done\n"), std::string("(none:untouched)"));
    CHECK_EQ(parsed("Installing\n"), std::string("(none:untouched)"));
    CHECK_EQ(parsed(""), std::string("(none:untouched)"));
    CHECK_EQ(parsed("Installing ../../etc (1.0) on root\n"), std::string("(none:untouched)"));
    CHECK_EQ(parsed("Installing (1.0) (1.0) on root\n"), std::string("(none:untouched)"));
}

TEST(InstallSam, rescanHandsTheAppsToSam)
{
    setUp();
    std::vector<std::string> ids;
    ids.push_back("com.example.one");
    ids.push_back("com.example.two");
    ApplicationManager::instance()->rescanWithSam(ids);

    const std::vector<fakels::Call> calls = fakels::callsTo("/scanApp");
    CHECK_EQ(calls.size(), 1u);
    if (calls.empty())
        return;
    CHECK_EQ(calls[0].uri, std::string(SAM_SCAN));
    CHECK_EQ(appIds(calls[0].payload), std::string("com.example.one,com.example.two"));
}

TEST(InstallSam, noAppsNoCall)
{
    setUp();
    ApplicationManager::instance()->rescanWithSam(std::vector<std::string>());
    CHECK(fakels::callsTo("/scanApp").empty());
}

// SAM's answer, whatever it is, changes nothing here.
TEST(InstallSam, samRefusingIsOnlyLogged)
{
    setUp();
    ApplicationManager::instance()->rescanWithSam(std::vector<std::string>(1, APP));
    const std::vector<fakels::Call> calls = fakels::callsTo("/scanApp");
    CHECK_EQ(calls.size(), 1u);
    if (calls.empty())
        return;
    CHECK(fakels::reply(calls[0], "{\"returnValue\":true,\"apps\":[{\"appId\":\"com.example.installed\",\"installed\":true}]}"));
    CHECK(fakels::reply(calls[0], "{\"returnValue\":false,\"errorText\":\"appIds must be a non-empty array\"}"));
    CHECK(fakels::reply(calls[0], "not json"));
}

TEST(InstallSam, aBusThatRefusesTheCallIsSurvived)
{
    setUp();
    fakels::failNextCall();
    ApplicationManager::instance()->rescanWithSam(std::vector<std::string>(1, APP));
    // The bus refused it, so there is no call to answer; the next one goes out.
    CHECK(fakels::callsTo("/scanApp").empty());
    ApplicationManager::instance()->rescanWithSam(std::vector<std::string>(1, APP));
    CHECK_EQ(fakels::callsTo("/scanApp").size(), 1u);
}

// postInstallScan() itself is not played through here: on the way to SAM it
// hands the app to libserviceinstaller, which waits for a bus reply of its own
// that this fake bus does not give. The install is checked on a device.

// No id, nothing to scan: SAM is not asked about an empty list.
TEST(InstallSam, anInstallWithoutAnIdScansNothing)
{
    setUp();
    ApplicationManager::instance()->postInstallScan(std::string());
    CHECK(fakels::callsTo("/scanApp").empty());
}
