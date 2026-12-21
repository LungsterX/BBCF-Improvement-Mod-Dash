#include "url_downloader.h"

#include "Core/info.h"
#include "Core/utils.h"
#include "Core/info.h"
#include "Core/Settings.h"
#include <vector>
#include <atomic>
#include "Overlay/Logger/ImGuiLogger.h"

#include <wininet.h>


#include <iostream>
#include "Core/interfaces.h"
#include <atlstr.h>

#pragma comment(lib,"wininet.lib")

std::string DownloadUrl(std::wstring& wUrl)
{
	std::string url(wUrl.begin(), wUrl.end());

	HINTERNET connect = InternetOpen(L"MyBrowser", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);

	if (!connect)
	{
		g_imGuiLogger->Log("[error] DownloadUrl failed. Connection Failed or Syntax error with URL\n'%s'\n", url.c_str());
		return "";
	}

	HINTERNET OpenAddress = InternetOpenUrl(connect, wUrl.c_str(), NULL, 0, INTERNET_FLAG_PRAGMA_NOCACHE | INTERNET_FLAG_KEEP_CONNECTION, 0);

	if (!OpenAddress)
	{
		DWORD ErrorNum = GetLastError();
		g_imGuiLogger->Log("[error] DownloadUrl failed. Failed to open URL\n'%s'\ncode: %d\n", url.c_str(), ErrorNum);
		InternetCloseHandle(connect);
		return "";
	}

	std::string receivedData = "";

	char DataReceived[4096];
	DWORD NumberOfBytesRead = 0;
	while (InternetReadFile(OpenAddress, DataReceived, 4096, &NumberOfBytesRead) && NumberOfBytesRead)
	{
		receivedData.append(DataReceived, NumberOfBytesRead);
	}

	InternetCloseHandle(OpenAddress);
	InternetCloseHandle(connect);

	return receivedData;
}

int ReadDashVersionHeader(void* hInternetHandle)
{
	if (!hInternetHandle)
		return 0;
	char buf[64] = "X-Dash-Version"; // in: the header name, out: its value
	DWORD len = sizeof(buf);
	if (!HttpQueryInfoA((HINTERNET)hInternetHandle, HTTP_QUERY_CUSTOM, buf, &len, NULL))
		return 0;
	if (len != 3 || buf[0] < '0' || buf[0] > '9' || buf[1] != '.' || buf[2] < '0' || buf[2] > '9')
		return 0;
	return (buf[0] - '0') * 10 + (buf[2] - '0');
}

namespace
{
	std::atomic<int> s_dashUploadVersion{ 0 };
}

void SetDashUploadVersion(int version)
{
	s_dashUploadVersion = version;
}

unsigned long DownloadUrlBinary(std::wstring& wUrl, void** outBuffer, int* outDashVersion)
{
	std::string url(wUrl.begin(), wUrl.end());

	HINTERNET connect = InternetOpen(L"MyBrowser", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);

	if (!connect)
	{
		g_imGuiLogger->Log(
			"[error] DownloadUrlBinary failed. Connection Failed or Syntax error with URL\n'%s'\n",
			url.c_str()
		);
		return 0;
	}

	HINTERNET OpenAddress = InternetOpenUrl(connect, wUrl.c_str(), NULL, 0, INTERNET_FLAG_PRAGMA_NOCACHE | INTERNET_FLAG_KEEP_CONNECTION, 0);

	if (!OpenAddress)
	{
		DWORD ErrorNum = GetLastError();
		g_imGuiLogger->Log(
			"[error] DownloadUrlBinary failed. Failed to open URL\n'%s'\ncode: %d\n",
			url.c_str(), ErrorNum
		);
		InternetCloseHandle(connect);
		return 0;
	}

	if (outDashVersion)
		*outDashVersion = ReadDashVersionHeader(OpenAddress);

	DWORD numberOfBytesRead = 0;
	DWORD returnedBytesRead = 0;
	bool result = false;
    char* inspection = (char*)*outBuffer;
	do
	{
		char buffer[2000];
		result = InternetReadFile(OpenAddress, buffer, sizeof(buffer), &numberOfBytesRead);

		// Re-allocate memory
		char* tempData = new char[returnedBytesRead + numberOfBytesRead];
		memcpy(tempData, *outBuffer, returnedBytesRead);
		memcpy(tempData + returnedBytesRead, buffer, numberOfBytesRead);
		SAFE_DELETE_ARRAY(*outBuffer);
		*outBuffer = tempData;

		returnedBytesRead += numberOfBytesRead;

	} while (result && numberOfBytesRead);

	InternetCloseHandle(OpenAddress);
	InternetCloseHandle(connect);

	return returnedBytesRead;
}

//int UploadReplayBinary() { return 1; }

int UploadReplayBinary() {
    HINTERNET hInternet = NULL, hConnect = NULL, hRequest = NULL;
 //   const wchar_t* serverAddress = L"50.118.225.175"; // IP address
    CA2W pszwide (g_modVals.uploadReplayDataHost.c_str());
    const wchar_t* serverAddress = pszwide;
    //INTERNET_PORT port = 5000; // Port number
    INTERNET_PORT port = g_modVals.uploadReplayDataPort;
    //const wchar_t* urlPath = L"/upload"; // Path on the server
    CA2W pszwide2 (g_modVals.uploadReplayDataEndpoint.c_str());
    const wchar_t* urlPath = pszwide2;
    //return 0;
    // Step 1: Open Internet session
    hInternet = InternetOpen(L"im", INTERNET_OPEN_TYPE_DIRECT, NULL, NULL, 0);
    if (!hInternet) {
        DWORD error_num = GetLastError();
        g_imGuiLogger->Log("[error] UploadReplayBinary failed. Failed to open internet session.\n\thost: '%s'\n\tendpoint: '%s'\n\tport: %d\n\ttls: %d\n\t%s\n",
            g_modVals.uploadReplayDataHost.c_str(),
            g_modVals.uploadReplayDataEndpoint.c_str(),
            g_modVals.uploadReplayDataPort,
            (int)g_modVals.uploadReplayDataUseTls,
            FormatWindowsError("Failed to open internet session.", error_num).c_str());
        return error_num;
    }
   //ok
   //  Step 2: Connect to the server
    g_imGuiLogger->Log("[Upload] UploadReplayBinary connecting.\n\thost: '%s'\n\tendpoint: '%s'\n\tport: %d\n\ttls: %d\n",
        g_modVals.uploadReplayDataHost.c_str(),
        g_modVals.uploadReplayDataEndpoint.c_str(),
        g_modVals.uploadReplayDataPort,
        (int)g_modVals.uploadReplayDataUseTls);
    hConnect = InternetConnect(hInternet, serverAddress, port, NULL, NULL, INTERNET_SERVICE_HTTP, 0, 0);
    if (!hConnect) {
        DWORD error_num = GetLastError();
        InternetCloseHandle(hInternet);
        g_imGuiLogger->Log("[error] UploadReplayBinary failed. Failed to connect to the server.\n\thost: '%s'\n\tendpoint: '%s'\n\tport: %d\n\ttls: %d\n\t%s\n",
            g_modVals.uploadReplayDataHost.c_str(),
            g_modVals.uploadReplayDataEndpoint.c_str(),
            g_modVals.uploadReplayDataPort,
            (int)g_modVals.uploadReplayDataUseTls,
            FormatWindowsError("Failed to connect.", error_num).c_str());
        return error_num;
    }
    //ok
    // Step 3: Open the request
    hRequest = HttpOpenRequest(hConnect, L"POST", urlPath, NULL, NULL, NULL, g_modVals.uploadReplayDataUseTls ? INTERNET_FLAG_SECURE : 0, 0);
    if (!hRequest) {
        DWORD error_num = GetLastError();
        InternetCloseHandle(hConnect);
        InternetCloseHandle(hInternet);
        g_imGuiLogger->Log("[error] UploadReplayBinary failed. Failed to open HTTP request.\n\thost: '%s'\n\tendpoint: '%s'\n\tport: %d\n\ttls: %d\n\t%s\n",
            g_modVals.uploadReplayDataHost.c_str(),
            g_modVals.uploadReplayDataEndpoint.c_str(),
            g_modVals.uploadReplayDataPort,
            (int)g_modVals.uploadReplayDataUseTls,
            FormatWindowsError("Failed to open HTTP request.", error_num).c_str());
        return error_num;
    }

    //ok
    // Step 4: Set request headers
    LPCWSTR headers = L"Content-Type: application/octet-stream\r\n";//L"Content-Type: multipart/form-data"; //L"Content-Type: application/octet-stream\r\n";
    if (!HttpAddRequestHeaders(hRequest, headers, wcslen(headers), HTTP_ADDREQ_FLAG_REPLACE | HTTP_ADDREQ_FLAG_ADD)) {
        DWORD error_num = GetLastError();
        InternetCloseHandle(hRequest);
        InternetCloseHandle(hConnect);
        InternetCloseHandle(hInternet);
        g_imGuiLogger->Log("[error] UploadReplayBinary failed. Failed to set request headers.\n\thost: '%s'\n\tendpoint: '%s'\n\tport: %d\n\ttls: %d\n\t%s\n",
            g_modVals.uploadReplayDataHost.c_str(),
            g_modVals.uploadReplayDataEndpoint.c_str(),
            g_modVals.uploadReplayDataPort,
            (int)g_modVals.uploadReplayDataUseTls,
            FormatWindowsError("Failed to set request headers.", error_num).c_str());
        return error_num;
    }

    // The mod version that recorded this replay, for the database's "replays per mod version"
    // statistic. It is a header so the 64 KiB body stays byte-identical: every server reads only
    // the body and ignores headers it does not know. This is the one upload path and it sends the
    // replay the game has just recorded (the save hook right after the match), so the running
    // version IS the recording version. An upload of an older file from disk must not send it.
    // Never fails the upload: without the header the server just stores no version.
    static const std::wstring versionHeader = []() {
        std::string version = MOD_VERSION;
        if (!version.empty() && (version[0] == 'v' || version[0] == 'V'))
            version.erase(0, 1);
        return L"X-BBCF-IM-Version: " + std::wstring(version.begin(), version.end()) + L"\r\n";
    }();
    if (!HttpAddRequestHeaders(hRequest, versionHeader.c_str(), (DWORD)versionHeader.size(), HTTP_ADDREQ_FLAG_ADD)) {
        g_imGuiLogger->Log("[Upload] version header not added (%lu); uploading without it\n", GetLastError());
    }

     //Get replay file data adress from memory
    int bbcf_base_adress = (int)GetBbcfBaseAdress();
    //char* file_data_in_mem = (char*)(bbcf_base_adress + 0x115b478);
    char* file_data_in_mem = (char*)(bbcf_base_adress + 0x11B0348);
    DWORD fileSize = 0x10000; //all replays without exception are 64kib
    // Allocate memory for file data
    LPBYTE fileData = new BYTE[fileSize];
    // DWORD bytesRead;
    if (! *file_data_in_mem) {
        delete[] fileData;
        return 1;
    }
   
    memcpy(fileData, file_data_in_mem, fileSize);
    //ok
    // Step 5: Send the request
    if (!HttpSendRequest(hRequest, NULL, 0, fileData, fileSize)) {
        DWORD error_num = GetLastError();
        InternetCloseHandle(hRequest);
        InternetCloseHandle(hConnect);
        InternetCloseHandle(hInternet);
        delete[] fileData;
        g_imGuiLogger->Log("[error] UploadReplayBinary failed. Failed to send request.\n\thost: '%s'\n\tendpoint: '%s'\n\tport: %d\n\ttls: %d\n\t%s\n",
            g_modVals.uploadReplayDataHost.c_str(),
            g_modVals.uploadReplayDataEndpoint.c_str(),
            g_modVals.uploadReplayDataPort,
            (int)g_modVals.uploadReplayDataUseTls,
            FormatWindowsError("Failed to send request.", error_num).c_str());
        return error_num;
    }

    //ok
    delete[] fileData;

    // Step 6: Check what the server actually said. HttpSendRequest succeeding only means
    // WinINet got *a* response back - it says nothing about whether the server accepted
    // the upload (2xx) or rejected/errored on it (4xx/5xx), so that has to be checked explicitly.
    DWORD statusCode = 0;
    DWORD statusCodeSize = sizeof(statusCode);
    HttpQueryInfo(hRequest, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &statusCode, &statusCodeSize, NULL);

    std::string responseBody;
    char responseBuffer[2048];
    DWORD bytesRead = 0;
    while (InternetReadFile(hRequest, responseBuffer, sizeof(responseBuffer) - 1, &bytesRead) && bytesRead) {
        responseBuffer[bytesRead] = 0;
        responseBody += responseBuffer;
    }

    InternetCloseHandle(hRequest);
    InternetCloseHandle(hConnect);
    InternetCloseHandle(hInternet);

    if (statusCode < 200 || statusCode >= 300) {
        g_imGuiLogger->Log("[error] UploadReplayBinary failed. Server rejected the upload.\n\thost: '%s'\n\tendpoint: '%s'\n\tport: %d\n\ttls: %d\n\tHTTP status: %d\n\tresponse body: %s\n",
            g_modVals.uploadReplayDataHost.c_str(),
            g_modVals.uploadReplayDataEndpoint.c_str(),
            g_modVals.uploadReplayDataPort,
            (int)g_modVals.uploadReplayDataUseTls,
            statusCode,
            responseBody.c_str());
        return statusCode;
    }

    g_imGuiLogger->Log("UploadReplayBinary successful.\n\thost: '%s'\n\tendpoint: '%s'\n\tport: %d\n\ttls: %d\n\tHTTP status: %d\n\tresponse body: %s\n",
        g_modVals.uploadReplayDataHost.c_str(),
        g_modVals.uploadReplayDataEndpoint.c_str(),
        g_modVals.uploadReplayDataPort,
        (int)g_modVals.uploadReplayDataUseTls,
        statusCode,
        responseBody.c_str());
    return 0;
}


// Sends the loaded replay (64 KiB, read only) to the Dash Button replay database. The server reads
// the players, characters and recorder from the file itself; the only extra thing sent is the mod version.
int UploadDashReplayBinary() {
    const std::string host = Settings::settingsIni.dashReplayHost;
    const std::string endpoint = Settings::settingsIni.dashReplayEndpoint;
    const int port = Settings::settingsIni.dashReplayPort;
    const bool tls = Settings::settingsIni.dashReplayUseTls;

    auto fail = [&](const char* what, DWORD err) {
        g_imGuiLogger->Log("[error] UploadDashReplayBinary failed. %s\n\thost: '%s'\n\tendpoint: '%s'\n\tport: %d\n\ttls: %d\n\t%s\n",
            what, host.c_str(), endpoint.c_str(), port, (int)tls, FormatWindowsError(what, err).c_str());
        return (int)err;
    };

    char* file_data_in_mem = (char*)((int)GetBbcfBaseAdress() + 0x11B0348);
    if (!*file_data_in_mem)
        return 1;
    const DWORD fileSize = 0x10000; // all replays are 64 KiB
    std::vector<BYTE> fileData(fileSize);
    memcpy(fileData.data(), file_data_in_mem, fileSize);

    CA2W wHost(host.c_str());
    CA2W wEndpoint(endpoint.c_str());
    HINTERNET hInternet = InternetOpen(L"im", INTERNET_OPEN_TYPE_DIRECT, NULL, NULL, 0);
    if (!hInternet)
        return fail("Failed to open internet session.", GetLastError());
    HINTERNET hConnect = InternetConnect(hInternet, wHost, (INTERNET_PORT)port, NULL, NULL, INTERNET_SERVICE_HTTP, 0, 0);
    if (!hConnect) {
        DWORD e = GetLastError();
        InternetCloseHandle(hInternet);
        return fail("Failed to connect.", e);
    }
    HINTERNET hRequest = HttpOpenRequest(hConnect, L"POST", wEndpoint, NULL, NULL, NULL, tls ? INTERNET_FLAG_SECURE : 0, 0);
    if (!hRequest) {
        DWORD e = GetLastError();
        InternetCloseHandle(hConnect);
        InternetCloseHandle(hInternet);
        return fail("Failed to open HTTP request.", e);
    }

    // X-BBCF-Mod-Version is the build; X-BBCF-Dash-Version is the Dash Button rules the match was actually played with
    // (a 1.1 build can play 1.0 rules), which is what the database files the replay under.
    std::string headers = std::string("Content-Type: application/octet-stream\r\nX-BBCF-Mod-Version: ") + MOD_VERSION + "\r\n";
    const int dashVersion = s_dashUploadVersion;
    if (dashVersion >= 10 && dashVersion <= 99)
        headers += "X-BBCF-Dash-Version: " + std::to_string(dashVersion / 10) + "." + std::to_string(dashVersion % 10) + "\r\n";
    CA2W wHeaders(headers.c_str());
    HttpAddRequestHeaders(hRequest, wHeaders, (DWORD)wcslen(wHeaders), HTTP_ADDREQ_FLAG_REPLACE | HTTP_ADDREQ_FLAG_ADD);

    if (!HttpSendRequest(hRequest, NULL, 0, fileData.data(), fileSize)) {
        DWORD e = GetLastError();
        InternetCloseHandle(hRequest);
        InternetCloseHandle(hConnect);
        InternetCloseHandle(hInternet);
        return fail("Failed to send request.", e);
    }

    DWORD statusCode = 0;
    DWORD statusCodeSize = sizeof(statusCode);
    HttpQueryInfo(hRequest, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &statusCode, &statusCodeSize, NULL);
    std::string responseBody;
    char responseBuffer[2048];
    DWORD bytesRead = 0;
    while (InternetReadFile(hRequest, responseBuffer, sizeof(responseBuffer) - 1, &bytesRead) && bytesRead) {
        responseBuffer[bytesRead] = 0;
        responseBody += responseBuffer;
    }
    InternetCloseHandle(hRequest);
    InternetCloseHandle(hConnect);
    InternetCloseHandle(hInternet);

    if (statusCode < 200 || statusCode >= 300) {
        g_imGuiLogger->Log("[error] UploadDashReplayBinary failed. Server rejected the upload.\n\thost: '%s'\n\tHTTP status: %d\n\tresponse body: %s\n",
            host.c_str(), statusCode, responseBody.c_str());
        return statusCode;
    }
    g_imGuiLogger->Log("[Upload] Dash Button replay uploaded.\n\thost: '%s'\n\tHTTP status: %d\n\tresponse body: %s\n",
        host.c_str(), statusCode, responseBody.c_str());
    return 0;
}
