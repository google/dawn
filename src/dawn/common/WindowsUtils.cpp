// Copyright 2021 The Dawn & Tint Authors
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
// 1. Redistributions of source code must retain the above copyright notice, this
//    list of conditions and the following disclaimer.
//
// 2. Redistributions in binary form must reproduce the above copyright notice,
//    this list of conditions and the following disclaimer in the documentation
//    and/or other materials provided with the distribution.
//
// 3. Neither the name of the copyright holder nor the names of its
//    contributors may be used to endorse or promote products derived from
//    this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
// DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
// FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
// DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
// SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
// CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
// OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include "src/dawn/common/WindowsUtils.h"

#include "src/utils/windows_with_undefs.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <thread>

#include "src/utils/log.h"
#include "src/utils/numeric.h"

namespace dawn {

namespace {

template <typename ReleaseFn>
bool ReleaseWindowsHostMemoryWithRetry(const char* operation, ReleaseFn&& releaseFn) {
    if (releaseFn()) {
        return true;
    }

    // Cap by wall-clock time rather than retry count so the budget is independent of the Windows
    // timer resolution, and sleep between attempts instead of spinning to avoid kernel lock
    // contention.
    constexpr auto kTimeout = std::chrono::milliseconds(5000);
    DWORD error = GetLastError();
    const auto deadline = std::chrono::steady_clock::now() + kTimeout;
    uint32_t retries = 0;

    for (;;) {
        if (error != ERROR_INVALID_PARAMETER) {
            ErrorLog() << operation << " failed with Win32 error " << error << " after " << retries
                       << " retries";
            SetLastError(error);
            return false;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            ErrorLog() << operation << " timed out after " << kTimeout.count() << " ms (" << retries
                       << " retries) with Win32 error " << error;
            SetLastError(error);
            return false;
        }
        ++retries;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (releaseFn()) {
            return true;
        }
        error = GetLastError();
    }
}

}  // namespace

std::string WCharToUTF8(const wchar_t* input) {
    // The -1 argument asks WideCharToMultiByte to use the null terminator to know the size of
    // input. It will return a size that includes the null terminator.
    int requiredSize = WideCharToMultiByte(CP_UTF8, 0, input, -1, nullptr, 0, nullptr, nullptr);

    std::string result;
    result.resize(sign_cast(requiredSize - 1));
    WideCharToMultiByte(CP_UTF8, 0, input, -1, result.data(), requiredSize, nullptr, nullptr);

    return result;
}

std::wstring UTF8ToWStr(const char* input) {
    // The -1 argument asks MultiByteToWideChar to use the null terminator to know the size of
    // input. It will return a size that includes the null terminator.
    int requiredSize = MultiByteToWideChar(CP_UTF8, 0, input, -1, nullptr, 0);

    std::wstring result;
    result.resize(sign_cast(requiredSize - 1));
    MultiByteToWideChar(CP_UTF8, 0, input, -1, result.data(), requiredSize);

    return result;
}

bool VirtualFreeWithRetry(void* ptr) {
    return ReleaseWindowsHostMemoryWithRetry("VirtualFree",
                                             [ptr]() { return VirtualFree(ptr, 0, MEM_RELEASE); });
}

bool UnmapViewOfFileWithRetry(const void* ptr) {
    return ReleaseWindowsHostMemoryWithRetry("UnmapViewOfFile",
                                             [ptr]() { return UnmapViewOfFile(ptr); });
}

}  // namespace dawn
