#pragma once
#include <string>

std::string DownloadUrl(std::wstring& wUrl);

// Returns number of bytes read. outDashVersion (optional) gets the Dash Button version the Dash replay database
// says the file was played with: 10 or 11, 0 when the server sent none.
unsigned long DownloadUrlBinary(std::wstring& wUrl, void** outBuffer, int* outDashVersion = nullptr);

// Reads the X-Dash-Version response header ("1.0" -> 10, "1.1" -> 11) of an open request/URL handle (HINTERNET).
// 0 when it is missing or not of that form.
int ReadDashVersionHeader(void* hInternetHandle);

// The Dash Button version the next UploadDashReplayBinary reports (10 or 11). Set it on the calling thread, at the
// moment the match ends, before starting the upload thread.
void SetDashUploadVersion(int version);


int UploadReplayBinary();

// Same replay buffer, sent to the Dash Button replay database (DashReplay* settings).
int UploadDashReplayBinary();