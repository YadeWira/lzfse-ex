# Tests for the lzfse command line tool.
#
# Regression tests for the cases that used to crash or exhaust memory:
# an empty input file (double free / endless loop) and input that is not a
# valid LZFSE stream (the tool used to double its output buffer until malloc
# failed).
#
# Required variables:
#   LZFSE_CLI     - path to the built command line tool
#   LZFSE_WRAPPER - optional runner (Wine when cross-compiling for Windows)
#   LZFSE_WORK_DIR - scratch directory for this test

if(NOT LZFSE_CLI)
  message(FATAL_ERROR "LZFSE_CLI not set")
endif()

file(MAKE_DIRECTORY "${LZFSE_WORK_DIR}")

# See round-trip.cmake: the runner is passed as a '|'-separated list.
if(DEFINED LZFSE_WRAPPER AND NOT "${LZFSE_WRAPPER}" STREQUAL "")
  string(REPLACE "|" ";" LZFSE_WRAPPER "${LZFSE_WRAPPER}")
else()
  set(LZFSE_WRAPPER "")
endif()

function(lzfse_run out_var)
  execute_process(COMMAND ${LZFSE_WRAPPER} ${LZFSE_CLI} ${ARGN}
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error_output
    TIMEOUT 60)
  set(${out_var} "${result}" PARENT_SCOPE)
  set(${out_var}_stdout "${output}" PARENT_SCOPE)
  set(${out_var}_stderr "${error_output}" PARENT_SCOPE)
  if(result MATCHES "timeout")
    message(FATAL_ERROR "lzfse ${ARGN} hung (timeout)")
  endif()
endfunction()

# --- Empty input file: encode must produce a valid stream, decode it back ---
set(EMPTY "${LZFSE_WORK_DIR}/empty.bin")
set(EMPTY_CMP "${LZFSE_WORK_DIR}/empty.lzfse")
set(EMPTY_OUT "${LZFSE_WORK_DIR}/empty.out")
file(WRITE "${EMPTY}" "")

lzfse_run(result -encode -i "${EMPTY}" -o "${EMPTY_CMP}")
if(NOT result EQUAL 0)
  message(FATAL_ERROR "encoding an empty file failed (${result}): ${error_output}")
endif()

file(SIZE "${EMPTY_CMP}" empty_cmp_size)
if(empty_cmp_size EQUAL 0)
  message(FATAL_ERROR "encoding an empty file produced an empty stream")
endif()

lzfse_run(result -decode -i "${EMPTY_CMP}" -o "${EMPTY_OUT}")
if(NOT result EQUAL 0)
  message(FATAL_ERROR "decoding an empty stream failed (${result}): ${error_output}")
endif()

file(SIZE "${EMPTY_OUT}" empty_out_size)
if(NOT empty_out_size EQUAL 0)
  message(FATAL_ERROR "decoding an empty stream produced ${empty_out_size} bytes")
endif()

# --- Verbose mode on tiny inputs must not print inf/nan ------------------
lzfse_run(result -v -encode -i "${EMPTY}" -o "${EMPTY_CMP}")
if(NOT result EQUAL 0)
  message(FATAL_ERROR "verbose encoding of an empty file failed (${result})")
endif()
if(result_stderr MATCHES "inf|nan")
  message(FATAL_ERROR "verbose output for an empty file has inf/nan: ${result_stderr}")
endif()

set(ONE "${LZFSE_WORK_DIR}/one.bin")
set(ONE_CMP "${LZFSE_WORK_DIR}/one.lzfse")
file(WRITE "${ONE}" "A")
lzfse_run(result -v -encode -i "${ONE}" -o "${ONE_CMP}")
if(NOT result EQUAL 0)
  message(FATAL_ERROR "verbose encoding of a one-byte file failed (${result})")
endif()
if(result_stderr MATCHES "inf|nan")
  message(FATAL_ERROR "verbose output for a one-byte file has inf/nan: ${result_stderr}")
endif()

# --- Decoding an empty file is invalid input, not a crash or a hang -------
lzfse_run(result -decode -i "${EMPTY}" -o "${EMPTY_OUT}")
if(result MATCHES "timeout")
  message(FATAL_ERROR "decoding an empty file hung")
endif()
if(result EQUAL 0)
  message(FATAL_ERROR "decoding an empty file was reported as success")
endif()

# --- Garbage input must fail quickly -------------------------------------
set(GARBAGE "${LZFSE_WORK_DIR}/garbage.bin")
set(GARBAGE_OUT "${LZFSE_WORK_DIR}/garbage.out")
file(WRITE "${GARBAGE}" "not an lzfse stream, definitely not one at all")

lzfse_run(result -decode -i "${GARBAGE}" -o "${GARBAGE_OUT}")
if(result EQUAL 0)
  message(FATAL_ERROR "decoding garbage was reported as success")
endif()

# --- A failed run must not damage an existing output file ----------------
set(GUARD "${LZFSE_WORK_DIR}/guard.out")
file(WRITE "${GUARD}" "keep me")
lzfse_run(result -decode -i "${GARBAGE}" -o "${GUARD}")
if(result EQUAL 0)
  message(FATAL_ERROR "decoding garbage over an existing output was reported as success")
endif()
file(READ "${GUARD}" guard_data)
if(NOT "${guard_data}" STREQUAL "keep me")
  message(FATAL_ERROR "a failed run modified the existing output file")
endif()

# --- Output = input is refused, and the input is left intact -------------
set(SAME "${LZFSE_WORK_DIR}/same.bin")
file(WRITE "${SAME}" "the output must never be the input")
file(SHA256 "${SAME}" same_hash_before)
lzfse_run(result -encode -i "${SAME}" -o "${SAME}")
if(result EQUAL 0)
  message(FATAL_ERROR "using the input file as output was reported as success")
endif()
file(SHA256 "${SAME}" same_hash_after)
if(NOT same_hash_before STREQUAL same_hash_after)
  message(FATAL_ERROR "the input file was modified when used as output")
endif()

# The same check must catch a symbolic link to the input. Symlinks are only
# created on POSIX; the Windows build relies on file IDs and full paths.
if(UNIX)
  execute_process(
    COMMAND ${CMAKE_COMMAND} -E create_symlink "${SAME}"
            "${LZFSE_WORK_DIR}/same-link.bin"
    RESULT_VARIABLE same_link_result ERROR_QUIET)
  if(same_link_result EQUAL 0)
    lzfse_run(result -encode -i "${SAME}" -o "${LZFSE_WORK_DIR}/same-link.bin")
    if(result EQUAL 0)
      message(FATAL_ERROR "writing through a symlink to the input was reported as success")
    endif()
    file(SHA256 "${SAME}" same_hash_after_link)
    if(NOT same_hash_before STREQUAL same_hash_after_link)
      message(FATAL_ERROR "the input file was modified through a symlink")
    endif()
  endif()
endif()

# --- A successful run leaves no temporary file behind --------------------
set(REPLACED "${LZFSE_WORK_DIR}/replaced.lzfse")
set(REPLACED_OUT "${LZFSE_WORK_DIR}/replaced.out")
file(WRITE "${REPLACED}" "stale contents that must disappear")
lzfse_run(result -encode -i "${SAME}" -o "${REPLACED}")
if(NOT result EQUAL 0)
  message(FATAL_ERROR "encoding over an existing output failed (${result})")
endif()
file(GLOB leftovers "${REPLACED}.tmp.*")
if(leftovers)
  message(FATAL_ERROR "temporary files left behind: ${leftovers}")
endif()
lzfse_run(result -decode -i "${REPLACED}" -o "${REPLACED_OUT}")
if(NOT result EQUAL 0)
  message(FATAL_ERROR "decoding the replaced output failed (${result})")
endif()
file(SHA256 "${SAME}" same_hash_final)
file(SHA256 "${REPLACED_OUT}" replaced_hash)
if(NOT same_hash_final STREQUAL replaced_hash)
  message(FATAL_ERROR "the replaced output does not decode to the input")
endif()

# --- Normal roundtrip still works ----------------------------------------
set(INPUT "${LZFSE_WORK_DIR}/input.bin")
set(INPUT_CMP "${LZFSE_WORK_DIR}/input-roundtrip.lzfse")
set(INPUT_OUT "${LZFSE_WORK_DIR}/input-roundtrip.out")
file(WRITE "${INPUT}" "The quick brown fox jumps over the lazy dog. 0123456789")
lzfse_run(result -encode -i "${INPUT}" -o "${INPUT_CMP}")
if(NOT result EQUAL 0)
  message(FATAL_ERROR "encoding failed (${result})")
endif()
lzfse_run(result -decode -i "${INPUT_CMP}" -o "${INPUT_OUT}")
if(NOT result EQUAL 0)
  message(FATAL_ERROR "decoding failed (${result})")
endif()

file(SHA256 "${INPUT}" input_hash)
file(SHA256 "${INPUT_OUT}" output_hash)
if(NOT input_hash STREQUAL output_hash)
  message(FATAL_ERROR "roundtrip output does not match the input")
endif()

# --- Command interface (a, x, t, list, info, --version) ------------------
set(CMD_IN "${LZFSE_WORK_DIR}/cmd.bin")
set(CMD_CMP "${CMD_IN}.lzfse")
file(WRITE "${CMD_IN}" "command interface payload, repeat repeat repeat")
file(REMOVE "${CMD_CMP}")

lzfse_run(result a "${CMD_IN}")
if(NOT result EQUAL 0)
  message(FATAL_ERROR "the a command failed (${result}): ${result_stderr}")
endif()
if(NOT EXISTS "${CMD_CMP}")
  message(FATAL_ERROR "the a command did not create ${CMD_CMP}")
endif()

lzfse_run(result t "${CMD_CMP}")
if(NOT result EQUAL 0)
  message(FATAL_ERROR "the t command failed on a valid stream (${result})")
endif()

lzfse_run(result list "${CMD_CMP}")
if(NOT result EQUAL 0)
  message(FATAL_ERROR "the list command failed (${result})")
endif()
if(NOT result_stdout MATCHES "bvx")
  message(FATAL_ERROR "list did not describe any block: ${result_stdout}")
endif()

lzfse_run(result list --json "${CMD_CMP}")
if(NOT result EQUAL 0 OR NOT result_stdout MATCHES "\"summary\":true")
  message(FATAL_ERROR "list --json did not produce a summary")
endif()

lzfse_run(result info "${CMD_CMP}")
if(NOT result EQUAL 0 OR NOT result_stdout MATCHES "LZFSE stream")
  message(FATAL_ERROR "info did not recognize an LZFSE stream")
endif()

# A foreign file is not an error for info (exit 0, "not ours").
lzfse_run(result info "${GARBAGE}")
if(NOT result EQUAL 0)
  message(FATAL_ERROR "info on a foreign file must exit 0, got ${result}")
endif()
if(NOT result_stdout MATCHES "not ours")
  message(FATAL_ERROR "info did not report a foreign file: ${result_stdout}")
endif()

lzfse_run(result --version)
if(NOT result EQUAL 0 OR NOT result_stdout MATCHES "lzfse-ex")
  message(FATAL_ERROR "--version failed or printed nothing useful")
endif()

# Usage errors are exit 2.
lzfse_run(result a)
if(NOT result EQUAL 2)
  message(FATAL_ERROR "a without files must exit 2, got ${result}")
endif()
lzfse_run(result nosuchcommand)
if(NOT result EQUAL 2)
  message(FATAL_ERROR "an unknown command must exit 2, got ${result}")
endif()

# Without -f the derived output is not overwritten; with -f it is.
lzfse_run(result a "${CMD_IN}")
if(result EQUAL 0)
  message(FATAL_ERROR "a overwrote an existing output without -f")
endif()
lzfse_run(result a -f "${CMD_IN}")
if(NOT result EQUAL 0)
  message(FATAL_ERROR "a -f could not replace the output (${result})")
endif()

# x derives the name by removing the suffix.
set(RT_IN "${LZFSE_WORK_DIR}/derive.bin")
set(RT_CMP "${RT_IN}.lzfse")
file(REMOVE "${RT_CMP}" "${RT_IN}")
file(WRITE "${RT_IN}" "derive my name from the suffix")
lzfse_run(result a "${RT_IN}")
if(NOT result EQUAL 0)
  message(FATAL_ERROR "a failed while preparing the x derivation test")
endif()
file(SHA256 "${RT_IN}" derive_hash)
file(REMOVE "${RT_IN}")
lzfse_run(result x "${RT_CMP}")
if(NOT result EQUAL 0)
  message(FATAL_ERROR "x did not derive the output name (${result}): ${result_stderr}")
endif()
file(SHA256 "${RT_IN}" derive_out_hash)
if(NOT derive_hash STREQUAL derive_out_hash)
  message(FATAL_ERROR "x derived output does not match the original")
endif()

# Output = input through the command interface is refused too.
file(SHA256 "${CMD_IN}" cmd_hash_before)
lzfse_run(result a -f -o "${CMD_IN}" "${CMD_IN}")
if(result EQUAL 0)
  message(FATAL_ERROR "a wrote over its own input")
endif()
file(SHA256 "${CMD_IN}" cmd_hash_after)
if(NOT cmd_hash_before STREQUAL cmd_hash_after)
  message(FATAL_ERROR "a changed its input when asked to write over it")
endif()
