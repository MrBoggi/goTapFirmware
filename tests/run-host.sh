#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -f "$tmp/network-test"; rmdir "$tmp"' EXIT
c++ -std=c++17 -Wall -Wextra -Werror -pthread -Itests/host -Iinclude \
  src/network.cpp tests/host/network_test.cpp -o "$tmp/network-test"
timeout 10 "$tmp/network-test"
