// Copyright 2026 The Dawn & Tint Authors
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

#include <span>

#include "src/tint/cmd/fuzz/common/fuzztest/init.h"
#include "src/tint/cmd/fuzz/ir/fuzz.h"
#include "src/tint/utils/macros/compiler.h"

TINT_BEGIN_DISABLE_ALL_WARNINGS();
#include "fuzztest/fuzztest.h"
#include "src/tint/utils/protos/ir_fuzz/ir_fuzz.pb.h"
TINT_END_DISABLE_ALL_WARNINGS();

namespace {

tint::fuzz::ir::Options options;

void IrModule(const tint::cmd::fuzz::ir::pb::Root& pb) {
    tint::fuzz::ir::DecodeAndRun(pb.module(), options, std::as_bytes(std::span(pb.data())));
}

FUZZ_TEST(IrMesaFuzzTest, IrModule)
    .WithDomains(fuzztest::Arbitrary<tint::cmd::fuzz::ir::pb::Root>().WithSeeds([] {
        return tint::fuzz::common::LoadProtoSeeds<tint::cmd::fuzz::ir::pb::Root>(
            fuzztest::Arbitrary<tint::cmd::fuzz::ir::pb::Root>());
    }));

}  // namespace

int main(int argc, char** argv) {
    return tint::fuzz::common::RunFuzzTestMain(tint::fuzz::common::FuzzerType::kIR, argc, argv,
                                               "IrMesaFuzzTest.IrModule", &options,
                                               tint::fuzz::common::FuzzerMode::kMesa);
}
