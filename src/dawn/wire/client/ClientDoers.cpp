// Copyright 2019 The Dawn & Tint Authors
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

#include <limits>

#include "src/dawn/common/Ref.h"
#include "src/dawn/wire/client/Client.h"
#include "src/dawn/wire/client/Device.h"
#include "src/utils/assert.h"

namespace dawn::wire::client {

WireResult Client::DoDeviceUncapturedErrorCallback(Ref<Device> device,
                                                   wgpu::ErrorType errorType,
                                                   StringView message) {
    switch (errorType) {
        case wgpu::ErrorType::NoError:
        case wgpu::ErrorType::Validation:
        case wgpu::ErrorType::OutOfMemory:
        case wgpu::ErrorType::Internal:
        case wgpu::ErrorType::Unknown:
            break;
        default:
            return WireResult::FatalError;
    }
    if (device == nullptr) {
        // The device might have been deleted or recreated so this isn't an error.
        return WireResult::Success;
    }
    device->HandleError(errorType, message);
    return WireResult::Success;
}

WireResult Client::DoDeviceLoggingCallback(Ref<Device> device,
                                           wgpu::LoggingType loggingType,
                                           StringView message) {
    if (device == nullptr) {
        // The device might have been deleted or recreated so this isn't an error.
        return WireResult::Success;
    }
    device->HandleLogging(loggingType, message);
    return WireResult::Success;
}

}  // namespace dawn::wire::client
