// Copyright 2026 The Dawn & Tint Authors
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
//  1. Redistributions of source code must retain the above copyright notice, this
//     list of conditions and the following disclaimer.
//
//  2. Redistributions in binary form must reproduce the above copyright notice,
//     this list of conditions and the following disclaimer in the documentation
//     and/or other materials provided with the distribution.
//
//  3. Neither the name of the copyright holder nor the names of its
//     contributors may be used to endorse or promote products derived from
//     this software without specific prior written permission.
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

package main

import (
	"path/filepath"
	"testing"

	"dawn.googlesource.com/dawn/tools/src/execwrapper"
	"dawn.googlesource.com/dawn/tools/src/fileutils"
	"dawn.googlesource.com/dawn/tools/src/oswrapper"
	"github.com/stretchr/testify/require"
)

func TestCheckGnArgs(t *testing.T) {
	tests := []struct {
		name    string
		gnJson  string
		fuzzers []string
		wantErr bool
	}{
		{
			name: "Correct baseline flags",
			gnJson: `[
				{"name": "use_libfuzzer", "current": {"value": "true"}},
				{"name": "tint_build_wgsl_reader", "current": {"value": "true"}},
				{"name": "use_clang_coverage", "current": {"value": "true"}},
				{"name": "optimize_for_fuzzing", "current": {"value": "false"}}
			]`,
			fuzzers: []string{"tint_wgsl_fuzzer"},
			wantErr: false,
		},
		{
			name: "Missing use_clang_coverage",
			gnJson: `[
				{"name": "use_libfuzzer", "current": {"value": "true"}},
				{"name": "tint_build_wgsl_reader", "current": {"value": "true"}},
				{"name": "optimize_for_fuzzing", "current": {"value": "false"}}
			]`,
			fuzzers: []string{"tint_wgsl_fuzzer"},
			wantErr: true,
		},
		{
			name: "optimize_for_fuzzing is true",
			gnJson: `[
				{"name": "use_libfuzzer", "current": {"value": "true"}},
				{"name": "tint_build_wgsl_reader", "current": {"value": "true"}},
				{"name": "use_clang_coverage", "current": {"value": "true"}},
				{"name": "optimize_for_fuzzing", "current": {"value": "true"}}
			]`,
			fuzzers: []string{"tint_wgsl_fuzzer"},
			wantErr: true,
		},
		{
			name: "Correct IR flags",
			gnJson: `[
				{"name": "use_libfuzzer", "current": {"value": "true"}},
				{"name": "tint_build_wgsl_reader", "current": {"value": "true"}},
				{"name": "use_clang_coverage", "current": {"value": "true"}},
				{"name": "optimize_for_fuzzing", "current": {"value": "false"}},
				{"name": "tint_build_ir_binary", "current": {"value": "true"}},
				{"name": "tint_has_protobuf", "current": {"value": "true"}}
			]`,
			fuzzers: []string{"tint_ir_fuzzer"},
			wantErr: false,
		},
		{
			name: "Missing IR protobuf flag",
			gnJson: `[
				{"name": "use_libfuzzer", "current": {"value": "true"}},
				{"name": "tint_build_wgsl_reader", "current": {"value": "true"}},
				{"name": "use_clang_coverage", "current": {"value": "true"}},
				{"name": "optimize_for_fuzzing", "current": {"value": "false"}},
				{"name": "tint_build_ir_binary", "current": {"value": "true"}}
			]`,
			fuzzers: []string{"tint_ir_fuzzer"},
			wantErr: true,
		},
	}

	for _, tc := range tests {
		t.Run(tc.name, func(t *testing.T) {
			fs := oswrapper.CreateFSTestOSWrapper()
			ew := execwrapper.NewTestExecWrapperForSuccess([]byte(tc.gnJson), nil)

			cfg := &taskConfig{
				mainConfig: mainConfig{
					build:       "/build",
					osWrapper:   fs,
					execWrapper: ew,
				},
			}

			_, err := checkGnArgs(cfg, tc.fuzzers)
			if tc.wantErr {
				require.Error(t, err)
			} else {
				require.NoError(t, err)
			}
		})
	}
}

func TestGenerateTasksForFuzzer(t *testing.T) {
	secs := 3600
	runs := 100000
	customIters := 2

	corpus := CorpusDef{Name: "tint_tests", Path: "tint_tests_dir"}

	settings := &ExperimentSettings{
		DefaultIterations: 5,
		Durations: []DurationDef{
			{Seconds: &secs},
			{Runs: &runs, Iterations: &customIters},
		},
	}

	tasks, err := calculateExperimentTasksForFuzzer("tint_wgsl_fuzzer", corpus, "/root/corpora", "/root/results/default", settings)

	require.NoError(t, err)
	require.Len(t, tasks, 7)

	require.Equal(t, "tint_wgsl_fuzzer", tasks[0].FuzzerName)
	require.Equal(t, "tint_tests", tasks[0].CorpusName)
	require.Equal(t, filepath.Join("/root/corpora", "tint_tests_dir"), tasks[0].CorpusPath)
	require.Equal(t, ExperimentLimitTypeSeconds, tasks[0].LimitType)
	require.Equal(t, 3600, tasks[0].LimitValue)
	require.Equal(t, 1, tasks[0].Iteration)
	require.Equal(t, filepath.Join("/root/results/default", "tint_wgsl_fuzzer", "tint_tests", "seconds_3600", "iter_1"), tasks[0].TaskDir)

	lastIdx := len(tasks) - 1
	require.Equal(t, ExperimentLimitTypeRuns, tasks[lastIdx].LimitType)
	require.Equal(t, 100000, tasks[lastIdx].LimitValue)
	require.Equal(t, 2, tasks[lastIdx].Iteration)
	require.Equal(t, filepath.Join("/root/results/default", "tint_wgsl_fuzzer", "tint_tests", "runs_100000", "iter_2"), tasks[lastIdx].TaskDir)
}

func TestLoadExperimentSettings(t *testing.T) {
	tests := []struct {
		name        string
		setupFS     func(fs oswrapper.FSTestOSWrapper)
		wantErr     bool
		errContains string
		validate    func(t *testing.T, settings ExperimentSettings)
	}{
		{
			name: "Valid experiment config",
			setupFS: func(fs oswrapper.FSTestOSWrapper) {
				_ = fs.MkdirAll("/root/corpora/bench", 0755)
				_ = fs.MkdirAll("/root/corpora/test_corp", 0755)
				_ = fs.WriteFile("/root/experiment.json", []byte(`{
					"name": "test_exp",
					"hash": "abcdef",
					"fuzzers": ["tint_wgsl_fuzzer"],
					"wgsl_normalization_corpus": "bench",
					"wgsl_corpora": [
						{"name": "corp1", "path": "test_corp"}
					],
					"default_iterations": 2,
					"durations": [
						{"seconds": 10},
						{"runs": 1000}
					]
				}`), 0644)
			},
			wantErr: false,
			validate: func(t *testing.T, settings ExperimentSettings) {
				require.Nil(t, settings.NormalizationDuration)
			},
		},
		{
			name: "Valid experiment config with benchmark duration",
			setupFS: func(fs oswrapper.FSTestOSWrapper) {
				_ = fs.MkdirAll("/root/corpora/bench", 0755)
				_ = fs.MkdirAll("/root/corpora/test_corp", 0755)
				_ = fs.WriteFile("/root/experiment.json", []byte(`{
					"name": "test_exp",
					"hash": "abcdef",
					"fuzzers": ["tint_wgsl_fuzzer"],
					"wgsl_normalization_corpus": "bench",
					"wgsl_corpora": [
						{"name": "corp1", "path": "test_corp"}
					],
					"default_iterations": 2,
					"durations": [
						{"seconds": 10},
						{"runs": 1000}
					],
					"normalization_duration": 45
				}`), 0644)
			},
			wantErr: false,
			validate: func(t *testing.T, settings ExperimentSettings) {
				require.NotNil(t, settings.NormalizationDuration)
				require.Equal(t, 45, *settings.NormalizationDuration)
			},
		},
		{
			name: "Valid experiment config with burn-in duration and enabled",
			setupFS: func(fs oswrapper.FSTestOSWrapper) {
				_ = fs.MkdirAll("/root/corpora/bench", 0755)
				_ = fs.MkdirAll("/root/corpora/test_corp", 0755)
				_ = fs.WriteFile("/root/experiment.json", []byte(`{
					"name": "test_exp",
					"hash": "abcdef",
					"fuzzers": ["tint_wgsl_fuzzer"],
					"wgsl_normalization_corpus": "bench",
					"wgsl_corpora": [
						{"name": "corp1", "path": "test_corp"}
					],
					"default_iterations": 2,
					"durations": [
						{"seconds": 10}
					],
					"burnin_duration": 120,
					"burnin_enabled": false
				}`), 0644)
			},
			wantErr: false,
			validate: func(t *testing.T, config ExperimentSettings) {
				require.NotNil(t, config.BurnInDuration)
				require.Equal(t, 120, *config.BurnInDuration)
				require.NotNil(t, config.BurnInEnabled)
				require.False(t, *config.BurnInEnabled)
			},
		},
		{
			name: "Invalid experiment config (both limit types set)",
			setupFS: func(fs oswrapper.FSTestOSWrapper) {
				_ = fs.MkdirAll("/root/corpora/bench", 0755)
				_ = fs.MkdirAll("/root/corpora/test_corp", 0755)
				_ = fs.WriteFile("/root/experiment.json", []byte(`{
					"name": "test_exp",
					"hash": "abcdef",
					"fuzzers": ["tint_wgsl_fuzzer"],
					"wgsl_normalization_corpus": "bench",
					"wgsl_corpora": [
						{"name": "corp1", "path": "test_corp"}
					],
					"default_iterations": 2,
					"durations": [
						{"seconds": 10, "runs": 1000}
					]
				}`), 0644)
			},
			wantErr:     true,
			errContains: "has both 'seconds' and 'runs' defined",
		},
		{
			name: "Invalid experiment config (neither limit type set)",
			setupFS: func(fs oswrapper.FSTestOSWrapper) {
				_ = fs.MkdirAll("/root/corpora/bench", 0755)
				_ = fs.MkdirAll("/root/corpora/test_corp", 0755)
				_ = fs.WriteFile("/root/experiment.json", []byte(`{
					"name": "test_exp",
					"hash": "abcdef",
					"fuzzers": ["tint_wgsl_fuzzer"],
					"wgsl_normalization_corpus": "bench",
					"wgsl_corpora": [
						{"name": "corp1", "path": "test_corp"}
					],
					"default_iterations": 2,
					"durations": [
						{"iterations": 5}
					]
				}`), 0644)
			},
			wantErr:     true,
			errContains: "must define either 'seconds' or 'runs'",
		},
		{
			name: "Missing config file",
			setupFS: func(fs oswrapper.FSTestOSWrapper) {
				_ = fs.MkdirAll("/root", 0755)
			},
			wantErr:     true,
			errContains: "experiment configuration file '" + filepath.Join("/root", "experiment.json") + "' not found",
		},
		{
			name: "No fuzzers specified",
			setupFS: func(fs oswrapper.FSTestOSWrapper) {
				_ = fs.MkdirAll("/root", 0755)
				_ = fs.WriteFile("/root/experiment.json", []byte(`{
					"name": "test_exp",
					"hash": "abcdef",
					"fuzzers": [],
					"default_iterations": 2,
					"durations": [
						{"seconds": 10}
					]
				}`), 0644)
			},
			wantErr:     true,
			errContains: "no fuzzers specified in 'fuzzers' list",
		},
		{
			name: "Unsupported fuzzer",
			setupFS: func(fs oswrapper.FSTestOSWrapper) {
				_ = fs.MkdirAll("/root", 0755)
				_ = fs.WriteFile("/root/experiment.json", []byte(`{
					"name": "test_exp",
					"hash": "abcdef",
					"fuzzers": ["invalid_fuzzer_name"],
					"default_iterations": 2,
					"durations": [
						{"seconds": 10}
					]
				}`), 0644)
			},
			wantErr:     true,
			errContains: "unsupported fuzzer 'invalid_fuzzer_name'",
		},
		{
			name: "Missing WGSL benchmark corpus",
			setupFS: func(fs oswrapper.FSTestOSWrapper) {
				_ = fs.MkdirAll("/root", 0755)
				_ = fs.WriteFile("/root/experiment.json", []byte(`{
					"name": "test_exp",
					"hash": "abcdef",
					"fuzzers": ["tint_wgsl_fuzzer"],
					"wgsl_corpora": [
						{"name": "corp1", "path": "test_corp"}
					],
					"default_iterations": 2,
					"durations": [
						{"seconds": 10}
					]
				}`), 0644)
			},
			wantErr:     true,
			errContains: "wgsl_normalization_corpus is required in experiment.json because WGSL fuzzers are specified",
		},
		{
			name: "Missing WGSL corpora",
			setupFS: func(fs oswrapper.FSTestOSWrapper) {
				_ = fs.MkdirAll("/root", 0755)
				_ = fs.WriteFile("/root/experiment.json", []byte(`{
					"name": "test_exp",
					"hash": "abcdef",
					"fuzzers": ["tint_wgsl_fuzzer"],
					"wgsl_normalization_corpus": "bench",
					"wgsl_corpora": [],
					"default_iterations": 2,
					"durations": [
						{"seconds": 10}
					]
				}`), 0644)
			},
			wantErr:     true,
			errContains: "at least one wgsl_corpora definition is required in experiment.json because WGSL fuzzers are specified",
		},
		{
			name: "WGSL benchmark corpus directory missing",
			setupFS: func(fs oswrapper.FSTestOSWrapper) {
				_ = fs.MkdirAll("/root", 0755)
				_ = fs.WriteFile("/root/experiment.json", []byte(`{
					"name": "test_exp",
					"hash": "abcdef",
					"fuzzers": ["tint_wgsl_fuzzer"],
					"wgsl_normalization_corpus": "bench",
					"wgsl_corpora": [
						{"name": "corp1", "path": "test_corp"}
					],
					"default_iterations": 2,
					"durations": [
						{"seconds": 10}
					]
				}`), 0644)
			},
			wantErr:     true,
			errContains: "wgsl normalization corpus directory 'bench' not found under corpora root",
		},
		{
			name: "WGSL corpus directory missing",
			setupFS: func(fs oswrapper.FSTestOSWrapper) {
				_ = fs.MkdirAll("/root/corpora/bench", 0755)
				_ = fs.WriteFile("/root/experiment.json", []byte(`{
					"name": "test_exp",
					"hash": "abcdef",
					"fuzzers": ["tint_wgsl_fuzzer"],
					"wgsl_normalization_corpus": "bench",
					"wgsl_corpora": [
						{"name": "corp1", "path": "test_corp"}
					],
					"default_iterations": 2,
					"durations": [
						{"seconds": 10}
					]
				}`), 0644)
			},
			wantErr:     true,
			errContains: "wgsl corpus directory 'test_corp' not found under corpora root",
		},
	}

	for _, tc := range tests {
		t.Run(tc.name, func(t *testing.T) {
			fs := oswrapper.CreateFSTestOSWrapper()
			tc.setupFS(fs)

			cfg := &taskConfig{
				mainConfig: mainConfig{
					osWrapper: fs,
				},
			}

			settings, err := loadExperimentSettings(cfg, "/root")
			if tc.wantErr {
				require.Error(t, err)
				require.Contains(t, err.Error(), tc.errContains)
			} else {
				require.NoError(t, err)
				require.Equal(t, "test_exp", settings.Name)
				if tc.validate != nil {
					tc.validate(t, settings)
				}
			}
		})
	}
}

func TestPrepareBinariesWithRuntimeDeps(t *testing.T) {
	fs := oswrapper.CreateFSTestOSWrapper()

	// Create a test build directory and the fuzzer binary
	_ = fs.MkdirAll("/build", 0755)
	_ = fs.WriteFile("/build/tint_wgsl_fuzzer"+fileutils.ExeExt, []byte("fuzzer-binary"), 0755)

	// Create mock LLVM tools
	_ = fs.MkdirAll("third_party/llvm-build/Release+Asserts/bin", 0755)
	_ = fs.WriteFile("third_party/llvm-build/Release+Asserts/bin/llvm-profdata"+fileutils.ExeExt, []byte("mock-profdata"), 0755)
	_ = fs.WriteFile("third_party/llvm-build/Release+Asserts/bin/llvm-cov"+fileutils.ExeExt, []byte("mock-cov"), 0755)

	// Create runtime_deps file
	depsContent := "tint_wgsl_fuzzer" + fileutils.ExeExt + "\nlib/libswiftshader.so\nlibvulkan.so.1\nsrc/some_other_dep.dat\nlvp_icd.json\n"
	_ = fs.WriteFile("/build/tint_wgsl_fuzzer.runtime_deps", []byte(depsContent), 0644)

	// Create test runtime dependencies to copy
	_ = fs.MkdirAll("/build/lib", 0755)
	_ = fs.WriteFile("/build/lib/libswiftshader.so", []byte("swiftshader-binary"), 0755)
	_ = fs.WriteFile("/build/libvulkan.so.1", []byte("vulkan-binary"), 0755)
	_ = fs.WriteFile("/build/lvp_icd.json", []byte("icd-json"), 0644)
	_ = fs.MkdirAll("/build/src", 0755)
	_ = fs.WriteFile("/build/src/some_other_dep.dat", []byte("some-data"), 0644)

	ew := execwrapper.NewTestExecWrapperForSuccess([]byte("main\n"), nil)

	cfg := &taskConfig{
		mainConfig: mainConfig{
			build:       "/build",
			osWrapper:   fs,
			execWrapper: ew,
		},
	}

	settings := &ExperimentSettings{
		Hash: "mock-hash",
	}

	binDir := "/experiment/bin"
	err := prepareBinaries(cfg, settings, binDir, []string{"tint_wgsl_fuzzer"})
	require.NoError(t, err)

	// Verify binary was copied
	require.True(t, fileutils.IsFile("/experiment/bin/tint_wgsl_fuzzer"+fileutils.ExeExt, fs))
	contentBin, _ := fs.ReadFile("/experiment/bin/tint_wgsl_fuzzer" + fileutils.ExeExt)
	require.Equal(t, "fuzzer-binary", string(contentBin))

	// Verify runtime dependencies were copied
	require.True(t, fileutils.IsFile("/experiment/bin/lib/libswiftshader.so", fs))
	contentLib, _ := fs.ReadFile("/experiment/bin/lib/libswiftshader.so")
	require.Equal(t, "swiftshader-binary", string(contentLib))

	// Verify versioned runtime dependencies were copied
	require.True(t, fileutils.IsFile("/experiment/bin/libvulkan.so.1", fs))
	contentVul, _ := fs.ReadFile("/experiment/bin/libvulkan.so.1")
	require.Equal(t, "vulkan-binary", string(contentVul))

	// Verify lvp_icd.json was copied
	require.True(t, fileutils.IsFile("/experiment/bin/lvp_icd.json", fs))
	contentIcd, _ := fs.ReadFile("/experiment/bin/lvp_icd.json")
	require.Equal(t, "icd-json", string(contentIcd))

	// Verify non-library dependencies were NOT copied
	require.False(t, fileutils.IsFile("/experiment/bin/src/some_other_dep.dat", fs))

	// Verify LLVM tools were copied
	require.True(t, fileutils.IsFile("/experiment/bin/llvm-profdata"+fileutils.ExeExt, fs))
	contentProfdata, _ := fs.ReadFile("/experiment/bin/llvm-profdata" + fileutils.ExeExt)
	require.Equal(t, "mock-profdata", string(contentProfdata))

	require.True(t, fileutils.IsFile("/experiment/bin/llvm-cov"+fileutils.ExeExt, fs))
	contentCov, _ := fs.ReadFile("/experiment/bin/llvm-cov" + fileutils.ExeExt)
	require.Equal(t, "mock-cov", string(contentCov))
}

func TestPrepareBinariesNoRuntimeDeps(t *testing.T) {
	fs := oswrapper.CreateFSTestOSWrapper()

	// Create a test build directory and the fuzzer binary
	_ = fs.MkdirAll("/build", 0755)
	_ = fs.WriteFile("/build/tint_wgsl_fuzzer"+fileutils.ExeExt, []byte("fuzzer-binary"), 0755)

	// Create mock LLVM tools
	_ = fs.MkdirAll("third_party/llvm-build/Release+Asserts/bin", 0755)
	_ = fs.WriteFile("third_party/llvm-build/Release+Asserts/bin/llvm-profdata"+fileutils.ExeExt, []byte("mock-profdata"), 0755)
	_ = fs.WriteFile("third_party/llvm-build/Release+Asserts/bin/llvm-cov"+fileutils.ExeExt, []byte("mock-cov"), 0755)

	ew := execwrapper.NewTestExecWrapperForSuccess([]byte("main\n"), nil)

	cfg := &taskConfig{
		mainConfig: mainConfig{
			build:       "/build",
			osWrapper:   fs,
			execWrapper: ew,
		},
	}

	settings := &ExperimentSettings{
		Hash: "mock-hash",
	}

	binDir := "/experiment/bin"
	err := prepareBinaries(cfg, settings, binDir, []string{"tint_wgsl_fuzzer"})
	require.NoError(t, err)

	// Verify fuzzer binary was copied
	require.True(t, fileutils.IsFile("/experiment/bin/tint_wgsl_fuzzer"+fileutils.ExeExt, fs))
	contentBin, _ := fs.ReadFile("/experiment/bin/tint_wgsl_fuzzer" + fileutils.ExeExt)
	require.Equal(t, "fuzzer-binary", string(contentBin))

	// Verify LLVM tools were copied
	require.True(t, fileutils.IsFile("/experiment/bin/llvm-profdata"+fileutils.ExeExt, fs))
	contentProfdata, _ := fs.ReadFile("/experiment/bin/llvm-profdata" + fileutils.ExeExt)
	require.Equal(t, "mock-profdata", string(contentProfdata))

	require.True(t, fileutils.IsFile("/experiment/bin/llvm-cov"+fileutils.ExeExt, fs))
	contentCov, _ := fs.ReadFile("/experiment/bin/llvm-cov" + fileutils.ExeExt)
	require.Equal(t, "mock-cov", string(contentCov))
}

func TestAppendLibraryArgs(t *testing.T) {
	fs := oswrapper.CreateFSTestOSWrapper()
	binDir, err := filepath.Abs("/experiment/bin")
	require.NoError(t, err)

	// 1. Empty bin directory
	require.NoError(t, fs.MkdirAll(binDir, 0755))
	args := []string{"arg1", "arg2"}
	args = appendLibraryArgs(args, binDir, fs)
	require.Equal(t, []string{"arg1", "arg2"}, args)

	// 2. With DXC and ICD files in bin root
	require.NoError(t, fs.WriteFile(filepath.Join(binDir, "libdxcompiler.so"), []byte("dxc"), 0755))
	require.NoError(t, fs.WriteFile(filepath.Join(binDir, "lvp_icd.json"), []byte("icd"), 0644))
	require.NoError(t, fs.WriteFile(filepath.Join(binDir, "vk_swiftshader_icd.json"), []byte("swiftshader-icd"), 0644))

	args = []string{"arg1", "arg2"}
	args = appendLibraryArgs(args, binDir, fs)
	require.Contains(t, args, "--dxc="+filepath.Join(binDir, "libdxcompiler.so"))
	require.Contains(t, args, "--vk_icd="+filepath.Join(binDir, "lvp_icd.json"))
	require.NotContains(t, args, "--vk_icd="+filepath.Join(binDir, "vk_swiftshader_icd.json"))

	// 3. With DXC and ICD files in subdirectories (nested)
	fs2 := oswrapper.CreateFSTestOSWrapper()
	require.NoError(t, fs2.MkdirAll(filepath.Join(binDir, "lib"), 0755))
	require.NoError(t, fs2.MkdirAll(filepath.Join(binDir, "config"), 0755))
	require.NoError(t, fs2.WriteFile(filepath.Join(binDir, "lib", "libdxcompiler.so"), []byte("dxc"), 0755))
	require.NoError(t, fs2.WriteFile(filepath.Join(binDir, "config", "lvp_icd.json"), []byte("icd"), 0644))
	require.NoError(t, fs2.WriteFile(filepath.Join(binDir, "config", "vk_swiftshader_icd.json"), []byte("swiftshader-icd"), 0644))

	args2 := []string{"arg1", "arg2"}
	args2 = appendLibraryArgs(args2, binDir, fs2)
	require.Contains(t, args2, "--dxc="+filepath.Join(binDir, "lib", "libdxcompiler.so"))
	require.Contains(t, args2, "--vk_icd="+filepath.Join(binDir, "config", "lvp_icd.json"))
	require.NotContains(t, args2, "--vk_icd="+filepath.Join(binDir, "config", "vk_swiftshader_icd.json"))
}

func TestCompressAndDecompressFileGzip_RoundTrip(t *testing.T) {
	fs := oswrapper.CreateFSTestOSWrapper()
	require.NoError(t, fs.MkdirAll("/work", 0755))
	original := []byte("sample profile payload for gzip round-trip verification")
	require.NoError(t, fs.WriteFile("/work/input.profdata", original, 0644))

	require.NoError(t, compressFileGzip("/work/output.profdata.gz", "/work/input.profdata", fs))
	require.NoError(t, decompressFileGzip("/work/roundtrip.profdata", "/work/output.profdata.gz", fs))

	got, err := fs.ReadFile("/work/roundtrip.profdata")
	require.NoError(t, err)
	require.Equal(t, original, got)
}

func TestHasValidProfdataGz_NonEmpty(t *testing.T) {
	fs := oswrapper.CreateFSTestOSWrapper()
	require.NoError(t, fs.MkdirAll("/iter", 0755))
	require.NoError(t, fs.WriteFile("/iter/"+kExperimentProfdataGzFile, []byte("compressed-data"), 0644))

	require.True(t, hasValidProfdataGz("/iter", fs))
}

func TestHasValidProfdataGz_Empty(t *testing.T) {
	fs := oswrapper.CreateFSTestOSWrapper()
	require.NoError(t, fs.MkdirAll("/iter", 0755))
	require.NoError(t, fs.WriteFile("/iter/"+kExperimentProfdataGzFile, []byte{}, 0644))

	require.False(t, hasValidProfdataGz("/iter", fs))
}

func TestHasValidProfdataGz_Missing(t *testing.T) {
	fs := oswrapper.CreateFSTestOSWrapper()
	require.NoError(t, fs.MkdirAll("/iter", 0755))

	require.False(t, hasValidProfdataGz("/iter", fs))
}

func TestIsCrashArtifactName(t *testing.T) {
	tests := []struct {
		name string
		want bool
	}{
		{"crash-da39a3ee", true},
		{"timeout-01234567", true},
		{"oom-abcdef01", true},
		{"leak-89abcdef", true},
		{"slow-unit-deadbeef", true},
		{"fuzzer.log", false},
		{"state.json", false},
		{"coverage.profdata.gz", false},
	}
	for _, tc := range tests {
		t.Run(tc.name, func(t *testing.T) {
			require.Equal(t, tc.want, isCrashArtifactName(tc.name))
		})
	}
}

func TestCollectCrashArtifacts_CopiesMatchingFiles(t *testing.T) {
	fs := oswrapper.CreateFSTestOSWrapper()
	taskDir := "/experiment/results/default/tint_wgsl_fuzzer/wgsl_full/runs_5000/iter_1"
	require.NoError(t, fs.MkdirAll(taskDir, 0755))
	require.NoError(t, fs.WriteFile(filepath.Join(taskDir, "crash-abc123"), []byte("bad wgsl"), 0644))
	require.NoError(t, fs.WriteFile(filepath.Join(taskDir, "timeout-def456"), []byte("slow wgsl"), 0644))
	require.NoError(t, fs.WriteFile(filepath.Join(taskDir, "fuzzer.log"), []byte("log"), 0644))

	cfg := &taskConfig{
		mainConfig: mainConfig{
			experimentPath: "/experiment",
			osWrapper:      fs,
		},
	}
	task := ExperimentTask{
		FuzzerName: "tint_wgsl_fuzzer",
		TaskDir:    taskDir,
	}

	require.NoError(t, collectCrashArtifacts(cfg, task))

	crashBytes, err := fs.ReadFile("/experiment/crashes/tint_wgsl_fuzzer/crash-abc123")
	require.NoError(t, err)
	require.Equal(t, "bad wgsl", string(crashBytes))

	timeoutBytes, err := fs.ReadFile("/experiment/crashes/tint_wgsl_fuzzer/timeout-def456")
	require.NoError(t, err)
	require.Equal(t, "slow wgsl", string(timeoutBytes))

	require.False(t, fileutils.IsFile("/experiment/crashes/tint_wgsl_fuzzer/fuzzer.log", fs))
}

func TestCollectCrashArtifacts_NoCrashesDoesNotCreateDir(t *testing.T) {
	fs := oswrapper.CreateFSTestOSWrapper()
	taskDir := "/experiment/results/default/tint_wgsl_fuzzer/wgsl_full/runs_5000/iter_1"
	require.NoError(t, fs.MkdirAll(taskDir, 0755))
	require.NoError(t, fs.WriteFile(filepath.Join(taskDir, "fuzzer.log"), []byte("log"), 0644))

	cfg := &taskConfig{
		mainConfig: mainConfig{
			experimentPath: "/experiment",
			osWrapper:      fs,
		},
	}
	task := ExperimentTask{
		FuzzerName: "tint_wgsl_fuzzer",
		TaskDir:    taskDir,
	}

	require.NoError(t, collectCrashArtifacts(cfg, task))
	require.False(t, fileutils.IsDir("/experiment/crashes", fs))
}

func TestCollectCrashArtifacts_SkipsExistingDuplicate(t *testing.T) {
	fs := oswrapper.CreateFSTestOSWrapper()
	taskDir := "/experiment/results/default/tint_wgsl_fuzzer/wgsl_full/runs_5000/iter_2"
	require.NoError(t, fs.MkdirAll(taskDir, 0755))
	require.NoError(t, fs.MkdirAll("/experiment/crashes/tint_wgsl_fuzzer", 0755))
	require.NoError(t, fs.WriteFile("/experiment/crashes/tint_wgsl_fuzzer/crash-abc123", []byte("existing"), 0644))
	require.NoError(t, fs.WriteFile(filepath.Join(taskDir, "crash-abc123"), []byte("new"), 0644))

	cfg := &taskConfig{
		mainConfig: mainConfig{
			experimentPath: "/experiment",
			osWrapper:      fs,
		},
	}
	task := ExperimentTask{
		FuzzerName: "tint_wgsl_fuzzer",
		TaskDir:    taskDir,
	}

	require.NoError(t, collectCrashArtifacts(cfg, task))
	got, err := fs.ReadFile("/experiment/crashes/tint_wgsl_fuzzer/crash-abc123")
	require.NoError(t, err)
	require.Equal(t, "existing", string(got))
}

func TestQueueRemainingExperimentTasks_SkipsCompletedWithProfdataGz(t *testing.T) {
	fs := oswrapper.CreateFSTestOSWrapper()
	taskDir := "/experiment/results/default/tint_wgsl_fuzzer/wgsl_full/runs_5000/iter_1"
	require.NoError(t, fs.MkdirAll(taskDir, 0755))
	require.NoError(t, fs.WriteFile(filepath.Join(taskDir, kExperimentTaskStateFile), []byte(`{"status":"completed"}`), 0644))
	require.NoError(t, fs.WriteFile(filepath.Join(taskDir, kExperimentProfdataGzFile), []byte("gz-data"), 0644))

	cfg := &taskConfig{mainConfig: mainConfig{osWrapper: fs}}
	pending := queueRemainingExperimentTasks(cfg, []ExperimentTask{{TaskDir: taskDir}})
	require.Empty(t, pending)
}

func TestQueueRemainingExperimentTasks_RequeuesCompletedWithoutProfdataGz(t *testing.T) {
	fs := oswrapper.CreateFSTestOSWrapper()
	taskDir := "/experiment/results/default/tint_wgsl_fuzzer/wgsl_full/runs_5000/iter_1"
	require.NoError(t, fs.MkdirAll(taskDir, 0755))
	require.NoError(t, fs.WriteFile(filepath.Join(taskDir, kExperimentTaskStateFile), []byte(`{"status":"completed"}`), 0644))

	cfg := &taskConfig{mainConfig: mainConfig{osWrapper: fs}}
	pending := queueRemainingExperimentTasks(cfg, []ExperimentTask{{TaskDir: taskDir}})
	require.Len(t, pending, 1)
}

func TestCleanExperiment_RemovesGeneratedFilesPreservesConfigAndCorpora(t *testing.T) {
	fs := oswrapper.CreateFSTestOSWrapper()
	require.NoError(t, fs.MkdirAll("/experiment/corpora/wgsl", 0755))
	require.NoError(t, fs.WriteFile("/experiment/corpora/wgsl/a.wgsl", []byte("fn f() {}"), 0644))
	require.NoError(t, fs.WriteFile("/experiment/experiment.json", []byte(`{"name":"test"}`), 0644))
	require.NoError(t, fs.MkdirAll("/experiment/bin", 0755))
	require.NoError(t, fs.WriteFile("/experiment/bin/tint_wgsl_fuzzer", []byte("bin"), 0755))
	require.NoError(t, fs.MkdirAll("/experiment/results/default", 0755))
	require.NoError(t, fs.WriteFile("/experiment/results/default/normalization_scores.json", []byte("{}"), 0644))
	require.NoError(t, fs.MkdirAll("/experiment/crashes/tint_wgsl_fuzzer", 0755))
	require.NoError(t, fs.WriteFile("/experiment/crashes/tint_wgsl_fuzzer/crash-1", []byte("crash"), 0644))
	require.NoError(t, fs.MkdirAll("/experiment/coverage/default", 0755))
	require.NoError(t, fs.WriteFile("/experiment/experiment_report.md", []byte("# report"), 0644))
	require.NoError(t, fs.WriteFile("/experiment/raw_iteration_data.csv", []byte("csv"), 0644))
	require.NoError(t, fs.WriteFile("/experiment/calculated_statistics.csv", []byte("stats"), 0644))

	cfg := &taskConfig{
		mainConfig: mainConfig{
			experimentPath: "/experiment",
			osWrapper:      fs,
		},
	}

	require.NoError(t, cleanExperiment(cfg))
	require.True(t, fileutils.IsFile("/experiment/experiment.json", fs))
	require.True(t, fileutils.IsFile("/experiment/corpora/wgsl/a.wgsl", fs))
	require.False(t, fileutils.IsDir("/experiment/bin", fs))
	require.False(t, fileutils.IsDir("/experiment/results", fs))
	require.False(t, fileutils.IsDir("/experiment/crashes", fs))
	require.False(t, fileutils.IsDir("/experiment/coverage", fs))
	require.False(t, fileutils.IsFile("/experiment/experiment_report.md", fs))
	require.False(t, fileutils.IsFile("/experiment/raw_iteration_data.csv", fs))
	require.False(t, fileutils.IsFile("/experiment/calculated_statistics.csv", fs))
}
