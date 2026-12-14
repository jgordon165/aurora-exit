# Aurora Exit. Two builds from one tree:
#   the plugin, with xsdk's toolchain:  cmake -DCMAKE_TOOLCHAIN_FILE=extern/xsdk/cmake/xsdk.cmake (scripts/build.py)
#   the host tests, with anything else: cmake -S . -B build/host && ctest --test-dir build/host
cmake_minimum_required(VERSION 3.25)
project(aurora_exit C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_EXTENSIONS ON)
set(WARNINGS -Wall -Wextra -Werror)

if(XSDK)
	# Its base: on 4 KB pages, clear of every other module. 0x91429000-0x91680000 holds no system module on kernel
	# 17559, xsdk's USB Ethernet plugin sits at 0x91440000 and its exFAT module at 0x91580000; scripts/build.py fails
	# an image that reaches the latter.
	set(AURORA_EXIT_BASE 0x91500000)
	add_library(aurora_exit OBJECT src/aurora_exit.c src/ae_core.c src/ae_patch.c)
	target_compile_options(aurora_exit PRIVATE ${WARNINGS} -O2)
	xsdk_add_plugin(aurora_exit BASE ${AURORA_EXIT_BASE})
else()
	enable_testing()
	add_executable(test_ae tests/test_ae.c src/ae_core.c src/ae_patch.c)
	target_compile_options(test_ae PRIVATE ${WARNINGS})
	add_test(NAME test_ae COMMAND test_ae)
endif()
