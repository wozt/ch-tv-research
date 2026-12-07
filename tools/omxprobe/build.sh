#!/bin/sh
set -eu

cd "$(dirname "$0")"

flags='-std=c11 -Wall -Wextra -Werror -pedantic'

case ${1:-build} in
    build)
        target_compiler=${CROSS_CC:-arm-linux-gnueabihf-gcc}
        output=${2:-omxprobe}
        "$target_compiler" $flags -static -s omx_mock.c omxprobe.c -o "$output"
        ;;
    test)
        host_compiler=${CC:-gcc}
        "$host_compiler" $flags omx_mock.c test_omx_mock.c -o omx_mock_test
        ./omx_mock_test
        "$host_compiler" $flags omx_mock.c omxprobe.c -o omxprobe
        ./omxprobe --self-test
        ;;
    *)
        echo "usage: $0 [build [output]|test]" >&2
        exit 2
        ;;
esac
