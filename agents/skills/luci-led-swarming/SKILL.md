---
name: luci-led-swarming
description: >-
  Reproduce flaky Dawn tests, run ad-hoc targeted tests on LUCI/Swarming GPU
  bots, or bisect driver bugs using `led`, Swarming (`prpc`), and ResultDB
  (`rdb`). Use this skill when investigating CI/trybot flakes or running
  targeted tests on remote LUCI bots.
---

# LUCI `led` + Swarming Test Execution

Use this skill to reproduce flaky Dawn tests, run targeted test filters on
remote GPU bots, or bisect driver bugs on LUCI Swarming.

Choose the workflow that fits your task:

- **Full shard reproduction (`led get-swarm` -> `led launch`)**: Best when
  reproducing flakes with the original shard wrapper and ResultDB reporting.
- **Fast targeted re-run (`prpc` `Tasks.NewTask`)**: Best for rapid iteration
  (e.g., bisecting test filters or Dawn toggles) by reusing an existing CI or
  trybot shard's CAS binary without rebuilding.

## Prerequisites

- `depot_tools` on `PATH` (provides `led`, `prpc`, `rdb`, `luci-auth`, and
  `python3`).
- Authenticated with LUCI (`luci-auth login`, or per-tool `led auth-login`,
  `rdb auth-login`, `prpc login`) with permission to trigger Dawn/Chromium
  tryjobs.

## Bot Pool & Priority Guardrails

- **Confirm before large batches on hardware GPU pools**: Before launching many
  tasks (e.g., >10) on scarce physical GPU pools such as `chromium.tests.gpu`,
  confirm the batch size and target pool with the user.
- **Use ad-hoc priority (`35`)**: `led get-swarm` sets ad-hoc priority to `35`
  (above CI's `25` and trybot/CQ's `30`). Use `35` for manual `Tasks.NewTask`
  runs to avoid starving CQ with `<= 30`, and avoid setting too low (`45`+) on
  busy GPU pools where tasks may expire before running.
- **Cancel early on repro**: During baseline flake reproduction, cancel
  remaining `PENDING`/`RUNNING` tasks as soon as the target failure reproduces.

## Workflow 1: Full Shard Reproduction via `led`

### 1. Identify Which Shard Runs the Target Test

GTest shards tests modulo `GTEST_TOTAL_SHARDS`, so the shard index for a test
shifts across builds. Dawn builds also run multiple suites sharing the same
`testId` prefix (e.g., `dawn_end2end_tests`, `dawn_end2end_wire_tests`,
`dawn_end2end_validation_layers_tests`), so include `variant` to identify the
exact suite:

```bash
rdb query -test ".*<TestName>.*" -tr-fields "name,variant" -json build-<buildbucket_id> | python3 -c "import json, sys; [print(o['testResult'].get('variant', {}).get('def', {}).get('test_suite'), o['testResult']['name']) for o in map(json.loads, sys.stdin) if 'testResult' in o]"
```

Extract `<run_id>` from
`invocations/task-chromium-swarm.appspot.com-<run_id>/...` for the desired
`test_suite` (parameterized tests such as `Foo/0` and `Foo/1` can span multiple
shards; match the exact parameter suffix when reproducing a specific config).
Convert `<run_id>` to its parent `<task_id>` by replacing the final run-index
digit (`1`, or `2`+ on retries) with `0`, then inspect the task request to
confirm `GTEST_SHARD_INDEX`:

```bash
echo '{"task_id":"<task_id>"}' | prpc call chromium-swarm.appspot.com swarming.v2.Tasks.GetRequest
```

### 2. Export and Sanitize the Swarming Job JSON

Export the shard via `led get-swarm <task_id> > job.json`, then sanitize the
JSON before launching (task properties live under
`swarming.task.task_slices[0].properties`):

1. **Realm**: Set `swarming.task.realm` to `"dawn:try"` for standalone Dawn bots
   (or `"chromium:try"` for Chromium-side Dawn bots such as `win-dawn-rel`; if
   reusing a trybot task, keep its existing try realm).
2. **Disable deduplication**: Set `properties.idempotent` to `false` (critical:
   CI tasks set `true`, which deduplicates repeated runs instead of executing
   them).
3. **Clear pool-template-injected fields** to avoid
   `conflicts with pool's template` errors:
   - `properties.caches = []`
   - `properties.cipd_input.packages = []` (**keep** the `cipd_input` object
     itself; removing it or setting `cipd_input` to `null` causes a nil-pointer
     panic in `led`)
   - `properties.env_prefixes = []`
4. **Strip CI-only `rdb stream` flags**: Remove `-inherit-sources` and both
   consecutive elements `-baseline-id` and `<val>` from the `properties.command`
   array if present (leaving `-var bucket:ci` is harmless metadata unless you
   query ResultDB by bucket).
5. **Headless pool fallback**: For headless Linux/Windows GCE tasks
   (`gpu: none`, e.g., WARP/SwiftShader bots), if `pool: chromium.tests.gpu` is
   saturated, switch the `pool` dimension to `chromium.tests` (a much larger
   fleet of identical GCE VMs).
6. **Overriding `cas_input_root` (or switching back from `led edit-isolated`)**:
   `led get-swarm` populates both `swarming.cas_user_payload` and
   `properties.cas_input_root` with the same digest. If you change
   `properties.cas_input_root` directly in the JSON (or switch back after
   `led edit-isolated`), remove `swarming.cas_user_payload` so `led launch` does
   not fail with a `CasUserPayload` conflict.

### 3. Dry-Run, Launch, Monitor, and Inspect

- **Dry-run preview** (checks client-side JSON/proto structure and `led`
  transforms—such as `cipd_input` and `cas_user_payload`—without scheduling a
  bot; server-side checks like realm ACLs and pool-template conflicts only run
  on real launch):
  ```bash
  cat job.json | led launch -resultdb on -dump
  ```
- **Launch**:
  ```bash
  cat job.json | led launch -resultdb on
  ```
- **Poll task states in batches**:
  ```bash
  echo '{"task_ids":["<id1>","<id2>"]}' | prpc call chromium-swarm.appspot.com swarming.v2.Tasks.BatchGetResult
  ```
- **Inspect unexpected results via ResultDB**:
  ```bash
  rdb query -u -json task-chromium-swarm.appspot.com-<run_id>
  ```
- **Cancel remaining tasks once reproduced**:
  ```bash
  echo '{"task_id":"<task_id>","kill_running":true}' | prpc call chromium-swarm.appspot.com swarming.v2.Tasks.CancelTask
  ```

## Workflow 2: Fast Single-Filter Re-run via `prpc`

To quickly test a specific `--gtest_filter` or `--enable-toggles` combination on
an existing CI or trybot shard's CAS binary without rebuilding, fetch the shard
request via `Tasks.GetRequest` and submit a new task via `Tasks.NewTask` reusing
`casInputRoot`, `dimensions`, `serviceAccount`, and `relativeCwd` (converting
`:ci` realms to `:try`):

```python
import json
import shutil
import subprocess

prpc = shutil.which("prpc")  # Resolves prpc.bat on Windows and prpc on POSIX.
req = json.loads(
    subprocess.check_output(
        [
            prpc,
            "call",
            "chromium-swarm.appspot.com",
            "swarming.v2.Tasks.GetRequest",
        ],
        input=json.dumps({"task_id": "<shard_task_id>"}),
        text=True,
    )
)
props = req["taskSlices"][0]["properties"]

# Use ".\\dawn_end2end_tests.exe" on Windows bots, "./dawn_end2end_tests" on
# Linux/macOS desktop bots. Direct invocation works on Windows, macOS, and Linux
# X11 (--no-xvfb) bots; if a shard needs a wrapper (e.g., headless Linux
# testing/xvfb.py without --no-xvfb, or Android/mobile), preserve that wrapper
# or use Workflow 1. Carry over relevant flags from props["command"] (e.g.,
# --enable-backend-validation, --exclusive-device-type-preference).
body = {
    "name": "adhoc-verify",
    "priority": 35,
    "realm": req["realm"].replace(":ci", ":try"),
    "service_account": req.get("serviceAccount", ""),
    "task_slices": [
        {
            # Use >= 7200 on busy GPU pools; shorter expirations (e.g., 1800)
            # can expire behind CQ.
            "expiration_secs": 7200,
            "properties": {
                "cas_input_root": props["casInputRoot"],
                "command": [
                    "./dawn_end2end_tests",
                    "--gtest_filter=<Filter>",
                    # "--enable-toggles=<toggle>",  # Optional.
                ],
                "dimensions": props["dimensions"],
                "execution_timeout_secs": 60,
                "io_timeout_secs": 60,
                "relative_cwd": props.get("relativeCwd", ""),
            },
        }
    ],
}

print(
    subprocess.check_output(
        [
            prpc,
            "call",
            "chromium-swarm.appspot.com",
            "swarming.v2.Tasks.NewTask",
        ],
        input=json.dumps(body),
        text=True,
    )
)
```

## CLI Gotchas & Debugging Tips

- **Isolating hanging / crashing GPU tests**: `dawn_end2end_tests` ignores
  Chromium's `--test-launcher-batch-limit=1` and runs all matched tests
  sequentially in one process. Put potentially hanging or `BOT_DIED`-inducing
  cases in separate Swarming tasks with a short `execution_timeout_secs`
  (40-60s).
- **Protobuf JSON casing**: `prpc` responses use camelCase (`taskSlices`,
  `casInputRoot`, `exitCode`, `botId`, `taskId`, `relativeCwd`), while `NewTask`
  accepts either snake_case (`task_slices`, `cas_input_root`) or camelCase (so
  nested objects like `casInputRoot` and `dimensions` copied from `GetRequest`
  work as-is).
- **Decoding Swarming stdout**: `swarming.v2.Tasks.GetStdout` returns
  base64-encoded `output`. Pass optional `offset`/`length` to avoid fetching
  multi-MB logs when you only need a slice:
  ```bash
  echo '{"task_id":"<task_id>","offset":0,"length":65536}' | prpc call chromium-swarm.appspot.com swarming.v2.Tasks.GetStdout | python3 -c "import base64, json, sys; sys.stdout.buffer.write(base64.b64decode(json.load(sys.stdin).get('output', '')))"
  ```
- **ResultDB (`rdb query`) flags**: Use `-json`, `-u` (unexpected results),
  `-test ".*<Pattern>.*"`, and
  `-tr-fields "testId,status,variant,summaryHtml,failureReason"` (not `-tr` or
  `-test-id-regexp`).
- **Windows `.bat` wrappers (`pwsh` / Python)**: In `depot_tools` on Windows,
  `prpc`, `rdb`, `led`, and `python3` are `.bat` wrappers routed through
  `cmd.exe`:
  - In Python, resolve the binary with `shutil.which("prpc")` before calling
    `subprocess` rather than passing a bare `["prpc", ...]` without `shell=True`
    (which raises `FileNotFoundError`).
  - Avoid multiline `python3 -c '...'` or embedded double quotes inside
    single-quoted `python3 -c '...'` in `pwsh` (`python3.bat` truncates at
    newlines and strips inner double quotes). Use single-line outer double
    quotes with inner single quotes (as shown above), pipe to `python3 -`, or
    run a `.py` file.
  - When writing JSON via PowerShell `ConvertTo-Json`, pass `-Depth 20` (the
    default `-Depth 2` silently truncates nested fields).
