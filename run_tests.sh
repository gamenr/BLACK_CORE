#!/bin/sh
# Portable C++20 test suite. Run from repository root: ./run_tests.sh
set -eu
CXX=${CXX:-g++}
CXXFLAGS=${CXXFLAGS:-'-std=c++20 -Wall -Wextra -Wpedantic -O2'}
mkdir -p .test-bin
build_run() {
    name=$1
    source=$2
    echo "[BUILD] $name"
    # Intentional word splitting permits callers to supply multiple compiler flags.
    # shellcheck disable=SC2086
    "$CXX" $CXXFLAGS -pthread -I src "$source" -o ".test-bin/$name"
    echo "[TEST]  $name"
    ".test-bin/$name"
}
build_run worker_executor_test tests/worker_executor_test.cpp
build_run netconfig_logic_test tests/netconfig_logic_test.cpp
build_run fivemqos_test tests/fivemqos_test.cpp
build_run dnsproto_tests tests/dnsproto_tests.cpp
build_run json_test tests/json_test.cpp
build_run clean_test tests/clean_test.cpp
build_run autoswitch_test tests/autoswitch_test.cpp
build_run backup_validation_test tests/backup_validation_test.cpp
build_run txstore_test tests/txstore_test.cpp
build_run txstore_safety_test tests/txstore_safety_test.cpp
build_run updatelogic_test tests/updatelogic_test.cpp
build_run audit_test tests/audit_test.cpp

echo 'All portable tests passed.'
