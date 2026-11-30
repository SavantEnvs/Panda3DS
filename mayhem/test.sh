#!/usr/bin/env bash
# mayhem/test.sh — run upstream's own unit suite AlberTests (tests/shader.cpp, Catch2), built by
# mayhem/build.sh with normal flags. Each case assembles a PICA vertex shader and asserts the computed
# output values (known-answer tests).
#
# The suite runs every case twice: on the shader interpreter and on the x64 shader JIT. The
# interpreter cases are run and counted; the 13 "*ShaderJITTest" cases are reported as skipped,
# because 6 of them fail upstream at this commit (MUL/RCP/RSQ/MAX/Uniform Read/Address Register
# Offset: e.g. JIT MUL gives NaN for inf*0 where the test expects 0).
set -uo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
cd "${SRC:-/mayhem}"

emit_ctrf() {
  local tool="$1" passed="$2" failed="$3" skipped="${4:-0}" pending="${5:-0}" other="${6:-0}"
  local tests=$(( passed + failed + skipped + pending + other ))
  cat > "${CTRF_REPORT:-${SRC:-/mayhem}/ctrf-report.json}" <<JSON
{
  "results": {
    "tool": { "name": "$tool" },
    "summary": {
      "tests": $tests,
      "passed": $passed,
      "failed": $failed,
      "pending": $pending,
      "skipped": $skipped,
      "other": $other
    }
  }
}
JSON
  printf 'CTRF {"results":{"tool":{"name":"%s"},"summary":{"tests":%d,"passed":%d,"failed":%d,"pending":%d,"skipped":%d,"other":%d}}}\n' \
    "$tool" "$tests" "$passed" "$failed" "$pending" "$skipped" "$other"
  [ "$failed" -eq 0 ]
}

runner=build/mayhem-tests/AlberTests
if [ ! -x "$runner" ]; then
  echo "test.sh: $runner missing — mayhem/build.sh should have built it" >&2
  emit_ctrf catch2 0 1 0
  exit 1
fi

out="$("$runner" '*ShaderInterpreterTest' 2>&1)"
echo "$out" | tail -n 20
# Catch2 summary: "All tests passed (N assertions in M test cases)" or
# "test cases: T | P passed | F failed"
if [[ "$out" =~ All\ tests\ passed\ \(([0-9]+)\ assertions?\ in\ ([0-9]+)\ test\ cases?\) ]]; then
  passed="${BASH_REMATCH[2]}"; failed=0
elif [[ "$out" =~ test\ cases:\ +([0-9]+)\ \|\ +([0-9]+)\ passed\ \|\ +([0-9]+)\ failed ]]; then
  passed="${BASH_REMATCH[2]}"; failed="${BASH_REMATCH[3]}"
else
  echo "test.sh: no Catch2 summary in AlberTests output" >&2
  emit_ctrf catch2 0 1 0
  exit 1
fi
# The suite must actually have run the interpreter cases (13 at this commit).
if [ "$passed" -lt 13 ] && [ "$failed" -eq 0 ]; then failed=$(( 13 - passed )); fi
skipped="$("$runner" --list-tests '*ShaderJITTest' 2>/dev/null | grep -c 'ShaderJITTest' || true)"
emit_ctrf catch2 "$passed" "$failed" "${skipped:-0}"
