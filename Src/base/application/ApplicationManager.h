/* @@@LICENSE
*
*      Copyright (c) 2008-2013 LG Electronics, Inc.
*
* Licensed under the Apache License, Version 2.0 (the "License");
* you may not use this file except in compliance with the License.
* You may obtain a copy of the License at
*
* http://www.apache.org/licenses/LICENSE-2.0
*
* Unless required by applicable law or agreed to in writing, software
* distributed under the License is distributed on an "AS IS" BASIS,
* WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
* See the License for the specific language governing permissions and
* limitations under the License.
*
* LICENSE@@@ */




#ifndef ApplicationManager_h_
#define ApplicationManager_h_

#include "Common.h"

#include <vector>
#include <string>
#include <list>
#include <map>
#include <set>

#include <luna-service2/lunaservice.h>
#include "Mutex.h"
#include "MimeSystem.h"
#include "ApplicationProcessManager.h"

#include <QObject>
#include <QBitArray>

class ApplicationDescription;
class PackageDescription;
class ServiceDescription;
class LaunchPoint;
class CommandHandler;
class ResourceHandler;
class RedirectHandler;

//LAUNCHER3-ADDED:
namespace LaunchPointUpdatedReason
{
	enum Enum
	{
		INVALID = 0,
		Status,
		Progress,
		Icon,
		SIZEOF
	};
}

namespace LaunchPointAddedReason
{
	enum Enum
	{
		INVALID = 0,
		InstallerStatusUpdate,
		PostLaunchPointUpdateAdded,		// temp flag - see AppMonitor::slotLaunchPointAdded
		SIZEOF
	};
}

namespace LaunchPointRemovedReason
{
	enum Enum
	{
		INVALID = 0,
		InstallerStatusUpdate,
		SIZEOF
	};
}

// sort items in the search set by title
struct cmptitle {
	bool operator()(const LaunchPoint*,const LaunchPoint*) const;
};
typedef std::set<const LaunchPoint*,cmptitle> SearchSet;

class ApplicationManager : public QObject
{
	Q_OBJECT

public:

	typedef std::vector<const LaunchPoint *> LaunchPointCollection;

	~ApplicationManager();

	static ApplicationManager* instance();

	bool init();

	// Moves the saved default handlers of apps that are gone to the apps the
	// image names now, and saves them. Needs the apps scanned.
	void updateHandlerDefaults();
	void scan();
	void postInstallScan(const std::string& appId);
	void postInstallScan(json_object * pPackageInfoJson, const std::string& packageFolder);
	//! Has SAM scan these apps again: it adds or updates the ones whose folder
	//! is there and drops the others. SAM only hears of the installs that go
	//! through appinstalld, so without this an app installed or removed here
	//! stays unknown to it, or listed, until SAM restarts.
	void rescanWithSam(const std::vector<std::string>& appIds);

	void launchBootTimeApps();
	bool isLaunchAtBootApp(const std::string& appId);

	// Launches appId, or relaunches it if it runs already; the outcome goes to
	// done (see ApplicationProcessManager::launch)
	void launch(const std::string& appId, const std::string& params,
	            const LaunchCallback& done = LaunchCallback());

	bool registerApplication(const std::string& appId, LSMessage *message);

	ApplicationDescription* getAppById(const std::string& id);
	ApplicationDescription* getAppByIdHardwareCompatibleAppsOnly(const std::string& id);
	ApplicationDescription* getAppByMime(const std::string& mime);
	ApplicationDescription* getPendingAppById(const std::string& id);

	PackageDescription* getPackageInfoByAppId(const std::string& anyAppIdInPackage);
	PackageDescription* getPackageInfoByServiceId(const std::string& anyServiceIdInPackage);
	PackageDescription* getPackageInfoByPackageId(const std::string& packageId);

	ServiceDescription* getServiceInfoByServiceId(const std::string& serviceId);

	bool getAppsByPackageId(const std::string& packageId, std::vector<ApplicationDescription *>& r_apps);
	bool getServicesByPackageId(const std::string& packageId, std::vector<ServiceDescription *>& r_services);

	void searchLaunchPoints(SearchSet& matchedByTitle, SearchSet& matchedByKeyword, const std::string& searchTerm) const;

	bool 					removePendingApp(const std::string& id);
	bool                    removePackage(const std::string& id,int cause);
	const LaunchPoint*      getLaunchPointById(const std::string& launchPointId);
	const LaunchPoint*      getLaunchPointByIdHardwareCompatibleAppsOnly(const std::string& launchPointId);

	std::string addLaunchPoint(const std::string& id,
							   const std::string& title,
							   const std::string& menuName,
							   const std::string& icon,
							   const std::string& params,
							   const bool removable=true);
	bool        removeLaunchPoint(const std::string& launchPointId,std::string& extendedReturnCause);
	// NOTE: this will need to be extended in the future to support other field updates
	bool		updateLaunchPointIcon(const std::string& launchPointId, const std::string& newIconPath);

	bool enableDockModeLaunchPoint (const char* appId);
	bool disableDockModeLaunchPoint (const char* appId);

	LaunchPointCollection dockLaunchPoints(bool *needsUpdate = NULL);
	LaunchPointCollection allLaunchPoints();
	LaunchPointCollection allPendingLaunchPoints();
	LaunchPointCollection allDockModeLaunchPoints();

	const std::set<const LaunchPoint*>& enabledDockModeLaunchPoints() const { return m_dockModeLaunchPoints; }

	std::vector<ApplicationDescription*> allApps();
	std::map<std::string, PackageDescription*> allPackages();


	std::string				mimeTableAsJsonString();

	void relayStatus(const std::string& jsonPayload,const unsigned long ticketId);

	static ApplicationDescription* checkAppAgainstWhiteList( ApplicationDescription* appDesc );
	bool isTrustedInstallerApp (const std::string& uri) const;
	bool isTrustedPalmApp(const ApplicationDescription* appDesc) const;
	bool isTrustedPalmApp(const std::string& appId);

	//LAUNCHER3-ADDED:  this is intended to be a one-stop shopping point to tell the launcher if this is an app which
	//		ships with the platform (either HPalm's own app or a "2nd party" contractor/partner app which should be treated the same way)
	//		For now it will just be a passthrough to isTrustedPalm().
	bool isFactoryPlatformApp(const std::string& appId);

	struct DownloadRequest {
		unsigned long m_ticket;
		std::string m_overrideHandlerAppId;
		std::string m_mime;
		bool m_isSubscribed;
		// May the download be installed if it turns out to be an ipk? Only
		// for com.palm.appinstaller/install and trusted installer apps: the
		// name of a download is only known once it is done (a redirect
		// renames it), so open's check of the target URL is not enough.
		bool m_mayInstall;

		// For open: the download is installed only if mayInstall.
		DownloadRequest (unsigned long ticket, const std::string& ovrHandlerAppId, const std::string& strMime, bool isSubscribed, bool mayInstall)
		: m_ticket(ticket), m_overrideHandlerAppId (ovrHandlerAppId), m_mime (strMime), m_isSubscribed (isSubscribed), m_mayInstall (mayInstall)
		{  }

		// For com.palm.appinstaller/install: the download is installed.
		DownloadRequest (unsigned long ticket, bool isSubscribed)
		: m_ticket (ticket), m_isSubscribed (isSubscribed), m_mayInstall (true)
		{  }
	};

	static unsigned long s_ticketGenerator;

	static unsigned long generateNewTicket();

	static bool cbDownloadManagerUpdate (LSHandle* lsHandle, LSMessage* msg, void* user_data);
	static bool isRemoteFile (const char* uri);
	static bool isAppPackage(const char* uri);

	static bool getAppEntryPointFromAppinfoFile(const std::string& baseDirOfApp,std::string& r_entryPointPath);

	static bool cbAppInstallServiceConnection (LSHandle* lshandle, LSMessage* msg, void* user_data);
	static bool cbApplicationStatusCallback (LSHandle* lsHandle, LSMessage* msg, void* user_data);
	void handleApplicationStatusUpdates(LSMessage* msg);

	// The Settings app ships two ways: the separate per-category apps (the
	// default) and one unified app. The "unifiedSettingsApp" tweak chooses
	// between them; we follow it and flip the launch points' visibility so
	// the launcher shows one set or the other.
	static bool cbUnifiedSettingsTweakConnection (LSHandle* lshandle, LSMessage* msg, void* user_data);
	static bool cbUnifiedSettingsTweak (LSHandle* lshandle, LSMessage* msg, void* user_data);
	void handleUnifiedSettingsTweak(LSMessage* msg);
	void applyUnifiedSettingsLayout(bool unified);
	// Reads the unifiedSettingsApp value out of a tweaks /get reply or a
	// change it pushes. Returns true and sets 'unified' when the payload
	// settles on a value (a missing key is the default, false); false to
	// leave the layout as it is. Static and payload-only, so it is unit-tested
	// on its own.
	static bool parseUnifiedSettingsTweak(const char* payload, bool& unified);

	enum ExecuteLockOperation {
		ExecuteUnlock,
		ExecuteLock,
		ExecuteLockAndTerminate
	};
	static void executeLockApp(const std::string& appId,ExecuteLockOperation op);

	void dbgEmitSignalLaunchPointUpdated(const LaunchPoint * lp,const QBitArray& statusBits);
	static QString dbgOutputLaunchpointUpdateReasons(const QBitArray& reasons);

	void postApplicationHasBeenTerminated(const std::string& title, const std::string& menuname, const std::string& id);

	LSHandle* getServiceHandle() { return m_service; }
Q_SIGNALS:

	//LAUNCHER3-ADD: (modified)
	void signalLaunchPointRemoved(const LaunchPoint*,QBitArray reasons = QBitArray());
	void signalLaunchPointUpdated(const LaunchPoint*,QBitArray reasons = QBitArray());
	void signalLaunchPointAdded(const LaunchPoint*,QBitArray reasons = QBitArray());

	//LAUNCHER3-ADD:
	void signalInitialScanStart();
	void signalInitialScanEnd();
	void signalScanFoundApp(const ApplicationDescription *);
	void signalScanFoundAuxiliaryLaunchPoint(const ApplicationDescription *,const LaunchPoint *);

	//--end

	void signalDockModeLaunchPointEnabled (const LaunchPoint*);
	void signalDockModeLaunchPointDisabled (const LaunchPoint*);

public Q_SLOTS:

	void slotBuiltInAppEntryPoint_DockMode(const std::string& argsAsStringEncodedJson);
	void slotBuiltInAppEntryPoint_VoiceDial(const std::string& argsAsStringEncodedJson);
	void slotVoiceDialAllowSettingChanged(bool v);

	void slotBuiltInAppEntryPoint_Launchermode0(const std::string& argsAsStringEncodedJson);

private:

	void scanForApplications();
	void scanForPackages();
	void createPackageDescriptionForOldApps();
	void scanForServices();
	void scanForSystemApplications();
	void scanForPendingApplications();
	void scanForLaunchPoints(std::string launchPointFolder);
	void scanApplicationsFolders(const std::string& appFolders);
	void scanApplicationsFolders(const std::string& appFoldersPath,std::map<std::string,ApplicationDescription *>& foundApps);
	ApplicationDescription* scanOneApplicationFolder(const std::string& appFolderPath);
	PackageDescription* scanOnePackageFolder(const std::string& packageFolderPath);
	ServiceDescription* scanOneServiceFolder(const std::string& serviceFolderPath);

	ApplicationDescription* installApp(const std::string& appId);
	ApplicationDescription* installSysApp(const std::string& appId);
	bool                    removeApp(const std::string& id,int cause);
	bool					removeSysApp(const std::string& id);

	//discoverAppChanges: temporal non-safety; apps may change state after the lists are generated. Call under proper locks
	void discoverAppChanges(std::vector<ApplicationDescription *>& added,std::vector<ApplicationDescription *>& removed,std::vector<ApplicationDescription *>& changed);

	ApplicationDescription* getAppById( const std::string& appId,const std::map<std::string,ApplicationDescription *>& appMap);

	void scanFolderResursively( const std::string& path );
	void clear();
	void dumpStats();
	std::string findUniqueFileName(const std::string& folder);
	bool isNumber(const std::string& str) const;
	static bool isValidMimeType( const std::string& mime );
	static bool isGenericMimeType( const std::string& mime );
	static std::string getContentType(const std::string& mime);
	static bool urlSchemeIsFile( const std::string& url );
	static std::string deriveMimeTypeFromFileMagic( const std::string& localFilePath );

	static void createOrUpdatePackageManifest(PackageDescription* packageDesc);

	static void serviceInstallerInstallApp(const std::string& id, const std::string& type, const std::string& root);
	static void serviceInstallerUninstallApp(const std::string& id, const std::string& type, const std::string& root);

	void runAppInstallScripts();
	void loadHiddenApps();
	void hideApp(const std::string& appId);
	bool isAppHidden(const std::string& appId) const;
	bool isSysappAllowed(const std::string& sysappId,const std::string& sourcePath);

	void executeLockAppLoaded(const std::string& appId,ExecuteLockOperation op);
	static std::set<std::string> s_appExeclockSet;
	static Mutex s_mutexExecLockFunctions;

	std::set<std::string> m_hiddenApps;
	std::vector<ApplicationDescription*> m_registeredApps;
	std::vector<ApplicationDescription*> m_systemApps;
	std::vector<ApplicationDescription*> m_pendingApps;

	std::set<const LaunchPoint*> m_dockModeLaunchPoints;

	std::map<std::string, PackageDescription*> m_registeredPackages;
	std::map<std::string, ServiceDescription*> m_registeredServices;

	Mutex m_mutex;

	bool	startService();
	void	stopService();
	void    postLaunchPointChange(const LaunchPoint* lp, const std::string& change);
	void    keepIconWithSam(const LaunchPoint* lp);
	static bool cbKeepIconWithSam(LSHandle* lsHandle, LSMessage* message, void* userData);
	static bool cbRescanWithSam(LSHandle* lsHandle, LSMessage* message, void* userData);
	LSHandle*	m_service;
	static long s_ticketId;
	bool m_initialScan;
	bool m_unifiedSettings;   // last-applied value of the unifiedSettingsApp tweak

	void focusApplication(const std::string& appId);

	ApplicationManager( );
	ApplicationManager& operator=( const ApplicationManager& );
	ApplicationManager( const ApplicationManager& );
};

// Calback for the ListRunningApps response generated by the AppManager service
void appManagerCallback_listRunningApps( const std::string& runnigAppsJsonArray );

#endif // ApplicationManager_h_
