# Tests of the opl command: its exit status and what it writes to each stream.
#
#   cmake -DOPL=<the command> -DVERSION=<x.y.z> -DCODES=<codes directory>
#         -DWORK=<scratch directory> -P test_cli.cmake

cmake_minimum_required(VERSION 3.18)

# Runs the command in WORK, and sets status, out and err for the caller.
function(run)
    execute_process(COMMAND "${OPL}" ${ARGN}
        WORKING_DIRECTORY "${WORK}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 60      # a script that never ends fails the test
    )
    string(REPLACE "\r\n" "\n" out "${out}")
    string(REPLACE "\r\n" "\n" err "${err}")
    set(status "${status}" PARENT_SCOPE)
    set(out "${out}" PARENT_SCOPE)
    set(err "${err}" PARENT_SCOPE)
endfunction()

function(expect what actual expected)
    if(NOT "${actual}" STREQUAL "${expected}")
        message(SEND_ERROR "${what}: expected [${expected}] but got [${actual}]")
    endif()
endfunction()

function(expect_match what actual regex)
    if(NOT "${actual}" MATCHES "${regex}")
        message(SEND_ERROR "${what}: [${actual}] does not match [${regex}]")
    endif()
endfunction()

# The whole result of one run.
macro(check what expected_status expected_out expected_err)
    run(${ARGN})
    expect("${what}, status" "${status}" "${expected_status}")
    expect("${what}, stdout" "${out}" "${expected_out}")
    expect("${what}, stderr" "${err}" "${expected_err}")
endmacro()

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/lib")
file(WRITE "${WORK}/hello.opl" "print(\"hello\", 1 + 2)\n")
file(WRITE "${WORK}/-dash.opl" "print(\"dash\")\n")
file(WRITE "${WORK}/shebang.opl" "#!/usr/bin/env opl\nprint(\"ok\")\n")
file(WRITE "${WORK}/empty.opl" "")
file(WRITE "${WORK}/lib/util.opl" "function twice(x)\n    return x * 2\nend\n")
file(WRITE "${WORK}/main.opl" "require \"lib/util.opl\"\nprint(twice(21))\n")
file(WRITE "${WORK}/syntax.opl" "print(\"never\")\nx = )\n")
file(WRITE "${WORK}/fails.opl" "print(\"before\")\nprint(nothing)\n")

# Running scripts
check("script" 0 "hello 3\n" "" hello.opl)
check("empty script" 0 "" "" empty.opl)
check("shebang line" 0 "ok\n" "" shebang.opl)
check("require" 0 "42\n" "" main.opl)
check("end of options" 0 "dash\n" "" -- -dash.opl)
check("sample with required files" 0 "loading math\n12 25\n1\n" "" "${CODES}/require/main.opl")

# Every sample runs to its end. These two print nothing.
check("sample assign" 0 "" "" "${CODES}/assign.opl")
check("sample assign_full" 0 "" "" "${CODES}/assign_full.opl")
run("${CODES}/class.opl")
expect("sample class, status" "${status}" 0)
expect("sample class, stderr" "${err}" "")

# Errors of a script
check("missing file" 1 "" "missing.opl: cannot open the file\n" missing.opl)
check("directory" 1 "" "lib: cannot open the file\n" lib)
run(syntax.opl)
expect("syntax error, status" "${status}" 1)
expect("syntax error, stdout" "${out}" "")
expect_match("syntax error, stderr" "${err}" "^syntax\\.opl:2:5: [^\n]+\n$")
set(trace "runtime error: undefined variable 'nothing'\n  at <main>, line 2\n")
check("runtime error" 1 "before\n" "${trace}" fails.opl)

# The message follows the output when the two streams are one.
execute_process(COMMAND "${OPL}" fails.opl
    WORKING_DIRECTORY "${WORK}"
    OUTPUT_VARIABLE both
    ERROR_VARIABLE both
)
string(REPLACE "\r\n" "\n" both "${both}")
expect("order of the streams" "${both}" "before\n${trace}")

# Command line
check("version" 0 "opl ${VERSION}\n" "" --version)
check("short version" 0 "opl ${VERSION}\n" "" -v)
foreach(option --help -h)
    run(${option})
    expect("${option}, status" "${status}" 0)
    expect_match("${option}, stdout" "${out}" "^Usage: opl ")
    expect("${option}, stderr" "${err}" "")
endforeach()
foreach(line "" "--")
    run(${line})
    expect("no script '${line}', status" "${status}" 2)
    expect("no script '${line}', stdout" "${out}" "")
    expect_match("no script '${line}', stderr" "${err}" "^Usage: opl ")
endforeach()
run(--nothing)
expect("unknown option, status" "${status}" 2)
expect_match("unknown option, stderr" "${err}" "^opl: unknown option '--nothing'\n")
run(hello.opl extra)
expect("extra argument, status" "${status}" 2)
expect("extra argument, stdout" "${out}" "")
expect_match("extra argument, stderr" "${err}" "^opl: unexpected argument 'extra'\n")
