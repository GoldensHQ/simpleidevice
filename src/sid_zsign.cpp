/*
 * zsign.c  (C++ implementation)
 * IPA signing via the vendored zsign engine.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

extern "C" {
#include "sid_internal.h"
#include "simpleidevice/zsign.h"
}

#include "common.h"
#include "bundle.h"
#include "openssl.h"
#include "archive.h"
#include "metadata.h"
#include "fs.h"
#include "util.h"

#include <string>
#include <vector>

using std::string;

sid_error_t sid_zsign_sign(const char *input_path,
                           const char *output_path,
                           const sid_zsign_options_t *options)
{
	if (!input_path || !output_path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_zsign_sign: input/output path is NULL");
	}

	bool bAdhoc = (options && options->adhoc) ? true : false;
	string strCertFile = (options && options->cert_file) ? options->cert_file : "";
	string strPKeyFile = (options && options->pkey_file) ? options->pkey_file : "";
	string strProvFile = (options && options->prov_file) ? options->prov_file : "";
	string strPassword = (options && options->password) ? options->password : "";
	string strBundleId = (options && options->bundle_id) ? options->bundle_id : "";
	string strBundleVersion = (options && options->bundle_version) ? options->bundle_version : "";
	string strDisplayName = (options && options->display_name) ? options->display_name : "";
	string strEntitleFile = (options && options->entitlements_file) ? options->entitlements_file : "";
	string strTempFolder = (options && options->temp_folder) ? options->temp_folder : ZFile::GetTempFolder();
	bool bSHA256Only = (options && options->sha256_only == 0) ? false : true;
	if (options && options->legacy_sha1) {
		bSHA256Only = false;
	}

	if (!ZFile::IsFolder(strTempFolder.c_str())) {
		return sid_fail(SID_E_INVALID_CONF, "invalid temp folder: %s", strTempFolder.c_str());
	}

	string strPath = ZFile::GetFullPath(input_path);
	if (!ZFile::IsFileExists(strPath.c_str())) {
		return sid_fail(SID_E_IO, "input not found: %s", strPath.c_str());
	}

	bool bZipFile = ZFile::IsZipFile(strPath.c_str());
	if (!bZipFile && !ZFile::IsFolder(strPath.c_str())) {
		return sid_fail(SID_E_INVALID_ARG, "input must be an .ipa or a folder: %s", strPath.c_str());
	}

	ZSignAsset zsa;
	if (!zsa.Init(strCertFile, strPKeyFile, strProvFile, strEntitleFile, strPassword,
	              bAdhoc, bSHA256Only, false)) {
		return sid_fail(SID_E_INVALID_CONF, "failed to initialise signing asset");
	}

	string strOutputFile = ZFile::GetFullPath(output_path);

	bool bTempFolder = false;
	bool bEnableCache = true;
	string strFolder = strPath;
	if (bZipFile) {
		bTempFolder = true;
		bEnableCache = false;
		strFolder = ZFile::GetRealPathV("%s/zsign_folder_%llu", strTempFolder.c_str(),
		                               ZUtil::GetMicroSecond());
		if (!Zip::Extract(strPath.c_str(), strFolder.c_str())) {
			return sid_fail(SID_E_IO, "failed to extract %s", strPath.c_str());
		}
	}

	ZBundle bundle;
	bundle.m_bEnableDocuments = false;

	bool bRet;
	bRet = bundle.SignFolder(&zsa, strFolder, strBundleId, strBundleVersion, strDisplayName,
	                         std::vector<string>(), std::vector<string>(),
	                         true, false, bEnableCache, false);

	if (bRet && !strOutputFile.empty()) {
		size_t pos = bundle.m_strAppFolder.rfind("Payload");
		if (pos != string::npos && pos > 0) {
			string strBaseFolder = bundle.m_strAppFolder.substr(0, pos - 1);
			if (!Zip::Archive(strBaseFolder.c_str(), strOutputFile.c_str(), 0)) {
				bRet = false;
			}
		} else {
			bRet = false;
		}
	}

	if (bTempFolder) {
		ZFile::RemoveFolder(strFolder.c_str());
	}

	if (!bRet) {
		return sid_fail(SID_E_UNKNOWN, "signing failed");
	}
	return SID_E_SUCCESS;
}
