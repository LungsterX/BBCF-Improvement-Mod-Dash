#pragma once
#include <string>

std::string DownloadUrl(std::wstring& wUrl);

// Returns number of bytes read
unsigned long DownloadUrlBinary(std::wstring& wUrl, void** outBuffer);


int UploadReplayBinary();

// Same replay buffer, sent to the Dash Button replay database (DashReplay* settings).
int UploadDashReplayBinary();