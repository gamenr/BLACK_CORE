#!/bin/sh
# Portable (non-Windows) tests. Run from this folder: ./run_tests.sh   (needs g++ with C++20)
set -e
g++ -std=c++20 -Wall -Wextra -fsanitize=address,undefined -O1 -o tests/test_portable tests/test_portable.cpp
g++ -std=c++20 -Wall -Wextra -fsanitize=address,undefined -O1 -o tests/test_new      tests/test_new.cpp
./tests/test_portable
./tests/test_new
