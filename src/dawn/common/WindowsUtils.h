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

#ifndef SRC_DAWN_COMMON_WINDOWSUTILS_H_
#define SRC_DAWN_COMMON_WINDOWSUTILS_H_

#include <string>

namespace dawn {

std::string WCharToUTF8(const wchar_t* input);

std::wstring UTF8ToWStr(const char* input);

// TODO(crbug.com/594518675): Work around a Windows D3D12/WDDM race where VirtualFree() or
// UnmapViewOfFile() can transiently fail with ERROR_INVALID_PARAMETER (NTSTATUS 0xC0000045 /
// STATUS_INVALID_PAGE_PROTECTION) right after ID3D12Heap::Release() drops the last reference on a
// heap opened via OpenExistingHeapFromAddress(). Checking ERROR_INVALID_PARAMETER avoids private
// ntdll imports; genuine bad-pointer failures still fail after a bounded timeout. Both functions
// log the Win32 error and retry count on failure.
bool VirtualFreeWithRetry(void* ptr);
bool UnmapViewOfFileWithRetry(const void* ptr);

}  // namespace dawn

#endif  // SRC_DAWN_COMMON_WINDOWSUTILS_H_
