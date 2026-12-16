// Android only: writes a finished WAV take to its public file as WAV or M4A.
#pragma once
#include <atomic>
#include <string>

namespace sb {

enum { kFormatM4a = 0, kFormatWav = 1 };
enum { kExportOk = 0, kExportReadError, kExportEncoderError, kExportNoSpace, kExportCheckFailed, kExportCancelled };

// Blocking; run on a worker thread. outFd stays open (the caller closes it).
int exportTake(const std::string& wavPath, int outFd, int format, std::atomic<float>& progress,
               const std::atomic<bool>& cancel);

}  // namespace sb
